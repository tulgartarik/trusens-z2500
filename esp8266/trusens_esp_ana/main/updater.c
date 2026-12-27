/*
 * updater.c - Trusens guncelleme gorevi
 *
 * Dongu (CONFIG_TRUSENS_CHECK_INTERVAL_MIN dakikada bir):
 *   1. <sunucu>/manifest.json ve <sunucu>/manifest.sig indirilir.
 *   2. Imza (ECDSA P-256, SHA-256) gomulu ota_pub.pem ile dogrulanir,
 *      product ve seq (tekrar oynatma korumasi) kontrol edilir.
 *   3. ESP surumu farkliysa diger OTA bolumune indirilir, SHA-256
 *      dogrulanir, acilis bolumu degistirilir, yeniden baslatilir.
 *      Yeni surum "deneme" olarak acilir; 3 acilista manifest
 *      alamazsa onceki bolume geri doner.
 *   4. CC2640 / GD32 imajlari depoda yoksa bos yuvaya indirilir,
 *      SHA-256 dogrulanir, sonra "istenen surum" yapilir ve CC2640'a
 *      NOTIFY gonderilir.
 *   5. Durum <sunucu>/report adresine POST edilir.
 */
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/event_groups.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_ota_ops.h"
#include "esp_http_client.h"
#include "nvs.h"
#include "reset_log.h"
#include "cJSON.h"
#include "mbedtls/pk.h"
#include "mbedtls/sha256.h"
#include "updater.h"
#include "fw_store.h"
#include "cc_uart.h"
#include "wifi.h"
#include "srvlink.h"

static const char *TAG = "updater";

#define NVS_NS          "trusens"
#define MANIFEST_MAX    2048
#define SIG_MAX         80
#define TRIAL_MAX_BOOTS 3
#define TRIAL_TIMEOUT_S 600
#define BIT_KICK        BIT0
#define BIT_CHECK       BIT1

extern const char ota_pub_pem_start[] asm("_binary_ota_pub_pem_start");

static EventGroupHandle_t s_ev;
static volatile uint8_t   s_server_state;
static volatile bool      s_busy;
static bool               s_trial;
static uint32_t           s_seq;
static uint8_t            s_miss;          /* art arda alinamayan manifest */
static esp_err_t          s_dl_err;        /* son indirme/kurulum hatasi, 0 = yok */
static char               s_dev_id[13];
static uint8_t            s_buf[1024];

/* ------------------------------------------------------------------ */
/* NVS yardimcilari                                                     */

static uint32_t cfg_get_u32(const char *k, uint32_t def)
{
    nvs_handle h;
    uint32_t v = def;
    if (nvs_open(NVS_NS, NVS_READONLY, &h) == ESP_OK) {
        if (nvs_get_u32(h, k, &v) != ESP_OK) {
            v = def;
        }
        nvs_close(h);
    }
    return v;
}

static void cfg_set_u32(const char *k, uint32_t v)
{
    nvs_handle h;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_u32(h, k, v);
        nvs_commit(h);
        nvs_close(h);
    }
}

/* ------------------------------------------------------------------ */
/* ESP deneme surumu / geri donus                                       */

void updater_boot_check(void)
{
    uint32_t trial = cfg_get_u32("trial", 0);
    uint32_t boots;

    if (trial != CONFIG_TRUSENS_FW_VERSION) {
        return;
    }
    boots = cfg_get_u32("tboots", 0) + 1;
    cfg_set_u32("tboots", boots);
    ESP_LOGW(TAG, "deneme surumu v%u, acilis %u/%u", CONFIG_TRUSENS_FW_VERSION,
             boots, TRIAL_MAX_BOOTS);
    if (boots > TRIAL_MAX_BOOTS) {
        const esp_partition_t *prev = esp_ota_get_next_update_partition(NULL);
        cfg_set_u32("bad", CONFIG_TRUSENS_FW_VERSION);
        cfg_set_u32("trial", 0);
        if (prev && esp_ota_set_boot_partition(prev) == ESP_OK) {
            ESP_LOGE(TAG, "v%u basarisiz, onceki bolume (%s) donuluyor",
                     CONFIG_TRUSENS_FW_VERSION, prev->label);
            esp_restart();
        }
        ESP_LOGE(TAG, "onceki bolum gecersiz, bu surumle devam");
        return;
    }
    s_trial = true;
}

static void trial_confirm(void)
{
    if (s_trial) {
        s_trial = false;
        cfg_set_u32("trial", 0);
        cfg_set_u32("tboots", 0);
        ESP_LOGI(TAG, "v%u onaylandi", CONFIG_TRUSENS_FW_VERSION);
    }
}

/* ------------------------------------------------------------------ */
/* HTTP                                                                 */

static void http_close(esp_http_client_handle_t cl)
{
    esp_http_client_close(cl);
    esp_http_client_cleanup(cl);
}

/* kucuk dosyayi bellege al; *len = alinan */
static esp_err_t http_get_small(const char *url, uint8_t *buf, size_t max, size_t *len)
{
    int cl_len, n;
    size_t got = 0;
    esp_http_client_handle_t cl = srv_get_open(url, &cl_len);

    if (cl == NULL) {
        return ESP_FAIL;
    }
    while (got < max && (n = esp_http_client_read(cl, (char *)buf + got, max - got)) > 0) {
        got += (size_t)n;
    }
    http_close(cl);
    if (got >= max || (cl_len > 0 && got != (size_t)cl_len)) {
        ESP_LOGE(TAG, "boyut hatasi (%u): %s", (unsigned)got, url);
        return ESP_ERR_INVALID_SIZE;
    }
    *len = got;
    return ESP_OK;
}

/* buyuk dosyayi akis halinde indir; her parca icin sink cagrilir,
   SHA-256 ve CRC32 hesaplanir */
typedef esp_err_t (*sink_fn)(void *ctx, uint32_t off, const uint8_t *p, uint32_t n);

static esp_err_t http_download(const char *url, uint32_t size, const uint8_t sha_exp[32],
                               sink_fn sink, void *ctx, uint32_t *crc_out)
{
    mbedtls_sha256_context sha;
    uint8_t sha_got[32];
    uint32_t off = 0, crc = 0;
    int cl_len, n;
    esp_err_t err = ESP_OK;
    esp_http_client_handle_t cl = srv_get_open(url, &cl_len);

    if (cl == NULL) {
        return ESP_FAIL;
    }
    if (cl_len > 0 && (uint32_t)cl_len != size) {
        ESP_LOGE(TAG, "sunucu boyutu %d, manifest %u", cl_len, size);
        http_close(cl);
        return ESP_ERR_INVALID_SIZE;
    }
    mbedtls_sha256_init(&sha);
    mbedtls_sha256_starts_ret(&sha, 0);
    while (off < size) {
        uint32_t want = size - off;
        if (want > sizeof(s_buf)) {
            want = sizeof(s_buf);
        }
        n = esp_http_client_read(cl, (char *)s_buf, (int)want);
        if (n <= 0) {
            ESP_LOGE(TAG, "indirme kesildi (%u/%u)", off, size);
            err = ESP_FAIL;
            break;
        }
        mbedtls_sha256_update_ret(&sha, s_buf, (size_t)n);
        crc = crc32_update(crc, s_buf, (uint32_t)n);
        err = sink(ctx, off, s_buf, (uint32_t)n);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "yazma hatasi 0x%x @%u", err, off);
            break;
        }
        off += (uint32_t)n;
        if ((off & 0xFFFF) < (uint32_t)n) {
            ESP_LOGI(TAG, "%u/%u", off, size);
        }
    }
    mbedtls_sha256_finish_ret(&sha, sha_got);
    mbedtls_sha256_free(&sha);
    http_close(cl);
    if (err == ESP_OK && memcmp(sha_got, sha_exp, 32) != 0) {
        ESP_LOGE(TAG, "SHA-256 uyusmuyor: %s", url);
        err = ESP_ERR_INVALID_CRC;
    }
    if (crc_out) {
        *crc_out = crc;
    }
    return err;
}

/* ------------------------------------------------------------------ */
/* Manifest                                                             */

typedef struct {
    bool     present;
    uint32_t version;
    uint32_t size;
    uint8_t  sha256[32];
    bool     force;
    char     file[96];
} m_img_t;

typedef struct {
    uint32_t seq;
    m_img_t  esp, cc, gd;
} manifest_t;

static bool verify_sig(const uint8_t *m, size_t ml, const uint8_t *sig, size_t sl)
{
    mbedtls_pk_context pk;
    uint8_t h[32];
    int r;

    mbedtls_pk_init(&pk);
    r = mbedtls_pk_parse_public_key(&pk, (const unsigned char *)ota_pub_pem_start,
                                    strlen(ota_pub_pem_start) + 1);
    if (r == 0 && !mbedtls_pk_can_do(&pk, MBEDTLS_PK_ECKEY)) {
        r = -1;
    }
    if (r == 0) {
        mbedtls_sha256_ret(m, ml, h, 0);
        r = mbedtls_pk_verify(&pk, MBEDTLS_MD_SHA256, h, sizeof(h), sig, sl);
    }
    mbedtls_pk_free(&pk);
    if (r != 0) {
        ESP_LOGE(TAG, "imza dogrulanamadi (-0x%04x)", (unsigned)-r);
    }
    return r == 0;
}

static int hexval(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static bool parse_img(const cJSON *root, const char *name, m_img_t *o)
{
    const cJSON *j = cJSON_GetObjectItem(root, name);
    const cJSON *v, *s, *h, *f, *fo;
    int i;

    memset(o, 0, sizeof(*o));
    if (j == NULL) {
        return true;                       /* bu hedef manifestte yok */
    }
    v  = cJSON_GetObjectItem(j, "version");
    s  = cJSON_GetObjectItem(j, "size");
    h  = cJSON_GetObjectItem(j, "sha256");
    f  = cJSON_GetObjectItem(j, "file");
    fo = cJSON_GetObjectItem(j, "force");
    if (!cJSON_IsNumber(v) || !cJSON_IsNumber(s) || !cJSON_IsString(h) || !cJSON_IsString(f) ||
        v->valuedouble < 1 || v->valuedouble > 4294967294.0 || s->valuedouble < 1 ||
        strlen(h->valuestring) != 64 || strlen(f->valuestring) >= sizeof(o->file)) {
        ESP_LOGE(TAG, "manifest: '%s' kaydi hatali", name);
        return false;
    }
    for (i = 0; i < 32; i++) {
        int a = hexval(h->valuestring[2 * i]), b = hexval(h->valuestring[2 * i + 1]);
        if (a < 0 || b < 0) {
            return false;
        }
        o->sha256[i] = (uint8_t)((a << 4) | b);
    }
    o->version = (uint32_t)v->valuedouble;
    o->size    = (uint32_t)s->valuedouble;
    o->force   = cJSON_IsTrue(fo);
    strcpy(o->file, f->valuestring);
    o->present = true;
    return true;
}

static esp_err_t fetch_manifest(manifest_t *m)
{
    static char mbuf[MANIFEST_MAX + 1];
    uint8_t sig[SIG_MAX];
    char q[96];
    size_t ml, sl;
    cJSON *root;
    const cJSON *p, *sq;
    bool ok;

    snprintf(q, sizeof(q), "manifest.json?id=%s&esp=%u&cc=%u&gd=%u", s_dev_id,
             CONFIG_TRUSENS_FW_VERSION, fw_store_get_running(FW_TGT_CC),
             fw_store_get_running(FW_TGT_GD));
    if (http_get_small(q, (uint8_t *)mbuf, MANIFEST_MAX, &ml) != ESP_OK) {
        return ESP_FAIL;
    }
    mbuf[ml] = 0;
    if (http_get_small("manifest.sig", sig, sizeof(sig), &sl) != ESP_OK) {
        return ESP_FAIL;
    }
    if (!verify_sig((const uint8_t *)mbuf, ml, sig, sl)) {
        srv_report_bad();
        return ESP_ERR_INVALID_STATE;
    }
    root = cJSON_Parse(mbuf);
    if (root == NULL) {
        ESP_LOGE(TAG, "manifest JSON hatali");
        return ESP_ERR_INVALID_ARG;
    }
    p  = cJSON_GetObjectItem(root, "product");
    sq = cJSON_GetObjectItem(root, "seq");
    ok = cJSON_IsString(p) && strcmp(p->valuestring, CONFIG_TRUSENS_PRODUCT) == 0 &&
         cJSON_IsNumber(sq) && sq->valuedouble >= 1;
    if (ok) {
        m->seq = (uint32_t)sq->valuedouble;
        ok = parse_img(root, "esp", &m->esp) && parse_img(root, "cc2640", &m->cc) &&
             parse_img(root, "gd32", &m->gd);
    } else {
        ESP_LOGE(TAG, "manifest product/seq hatali");
    }
    cJSON_Delete(root);
    if (!ok) {
        return ESP_ERR_INVALID_ARG;
    }
    if (m->seq < s_seq) {
        ESP_LOGE(TAG, "eski manifest reddedildi (seq %u < %u)", m->seq, s_seq);
        return ESP_ERR_INVALID_VERSION;
    }
    return ESP_OK;
}

/* ------------------------------------------------------------------ */
/* Indirme hedefleri                                                    */

static esp_err_t ota_sink(void *ctx, uint32_t off, const uint8_t *p, uint32_t n)
{
    (void)off;
    return esp_ota_write(*(esp_ota_handle_t *)ctx, p, n);
}

typedef struct {
    int tgt;
    int slot;
} store_ctx_t;

static esp_err_t store_sink(void *ctx, uint32_t off, const uint8_t *p, uint32_t n)
{
    store_ctx_t *c = (store_ctx_t *)ctx;
    return fw_store_write(c->tgt, c->slot, off, p, n);
}

static void self_update(const m_img_t *img)
{
    const esp_partition_t *part = esp_ota_get_next_update_partition(NULL);
    esp_ota_handle_t h = 0;
    esp_err_t err;
    int i;

    if (part == NULL || img->size > part->size) {
        ESP_LOGE(TAG, "ESP v%u bolume sigmiyor (%u bayt)", img->version, img->size);
        return;
    }
    ESP_LOGI(TAG, "ESP v%u -> v%u, %s bolumune", CONFIG_TRUSENS_FW_VERSION, img->version,
             part->label);
    err = esp_ota_begin(part, img->size, &h);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "esp_ota_begin 0x%x", err);
        return;
    }
    err = http_download(img->file, img->size, img->sha256, ota_sink, &h, NULL);
    if (esp_ota_end(h) != ESP_OK && err == ESP_OK) {
        err = ESP_ERR_INVALID_CRC;          /* imaj basligi/sagla toplami hatali */
    }
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "ESP guncellemesi basarisiz (0x%x)", err);
        return;
    }
    err = esp_ota_set_boot_partition(part);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "esp_ota_set_boot_partition 0x%x", err);
        return;
    }
    cfg_set_u32("trial", img->version);
    cfg_set_u32("tboots", 0);
    /* CC2640 GD32'ye imaj aktariyorsa bitmesini bekle (en fazla 2 dk) */
    for (i = 0; i < 120 && cc_uart_transfer_active(); i++) {
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
    ESP_LOGW(TAG, "yeniden baslatiliyor");
    vTaskDelay(pdMS_TO_TICKS(200));
    esp_restart();
}

/* 1 = yeni imaj indirildi, 0 = zaten var / yok, -1 = hata */
static int store_update(int tgt, const m_img_t *img, bool new_seq)
{
    store_ctx_t c;
    uint32_t crc = 0;
    esp_err_t err;
    const char *name = tgt == FW_TGT_CC ? "CC2640" : "GD32";

    if (!img->present) {
        return 0;
    }
    if (!fw_store_has(tgt, img->version, img->sha256)) {
        if (img->size > fw_store_capacity(tgt)) {
            ESP_LOGE(TAG, "%s v%u cok buyuk (%u > %u)", name, img->version, img->size,
                     fw_store_capacity(tgt));
            return -1;
        }
        ESP_LOGI(TAG, "%s v%u indiriliyor (%u bayt)", name, img->version, img->size);
        c.tgt = tgt;
        err = fw_store_begin(tgt, img->size, &c.slot);
        if (err == ESP_OK) {
            err = http_download(img->file, img->size, img->sha256, store_sink, &c, &crc);
        }
        if (err == ESP_OK) {
            err = fw_store_commit(tgt, c.slot, img->version, img->size, crc, img->sha256);
        }
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "%s indirme hatasi 0x%x", name, err);
            s_dl_err = err;
            return -1;
        }
        ESP_LOGI(TAG, "%s v%u hazir, crc32=%08x", name, img->version, crc);
        fw_store_set_wanted(tgt, img->version, img->force && new_seq);
        return 1;
    }
    fw_store_set_wanted(tgt, img->version, img->force && new_seq);
    return new_seq ? 1 : 0;
}

/* ------------------------------------------------------------------ */
/* Rapor                                                                */

static void report(void)
{
    char body[544], cc[80], gd[80];

    fw_store_diag(FW_TGT_CC, cc, sizeof(cc));
    fw_store_diag(FW_TGT_GD, gd, sizeof(gd));
    snprintf(body, sizeof(body),
             "{\"id\":\"%s\",\"seq\":%u,\"esp\":%u,\"cc\":%u,\"gd\":%u,"
             "\"cc_res\":%u,\"gd_res\":%u,\"cc_link\":%s,"
             "\"esp_rst\":%u,\"esp_boots\":%u,\"esp_rst_hist\":\"%08x\","
             "\"esp_prev_up\":%u,\"esp_up\":%u,"
             "\"cc_store\":\"%s\",\"gd_store\":\"%s\",\"dl_err\":%d,\"heap\":%u}",
             s_dev_id, s_seq, CONFIG_TRUSENS_FW_VERSION,
             fw_store_get_running(FW_TGT_CC), fw_store_get_running(FW_TGT_GD),
             fw_store_last_result(FW_TGT_CC), fw_store_last_result(FW_TGT_GD),
             cc_uart_last_info_age_ms() < 120000 ? "true" : "false",
             reset_log_reason(), reset_log_boots(), reset_log_hist(),
             reset_log_prev_uptime_s(), reset_log_uptime_s(), cc, gd, (int)s_dl_err,
             esp_get_free_heap_size());
    srv_post("report", body, 10000);
}

/* ------------------------------------------------------------------ */

static void check_once(void)
{
    manifest_t m;
    esp_err_t err;
    bool new_seq;
    int a, b;

    if (!wifi_wait_connected(30000)) {
        ESP_LOGW(TAG, "WiFi yok");
        s_miss += s_miss < 255;
        return;
    }
    srv_enroll();                          /* ilk kayit; kayitliysa hemen doner */
    s_busy = true;
    err = fetch_manifest(&m);
    if (err != ESP_OK) {
        s_server_state = 2;
        s_miss += s_miss < 255;
        s_busy = false;
        return;
    }
    s_server_state = 1;
    s_miss = 0;
    trial_confirm();                       /* sunucuya ulasabiliyoruz: surum saglam */
    srv_set_confirmed();
    new_seq = m.seq > s_seq;
    if (new_seq) {
        s_seq = m.seq;
        cfg_set_u32("mseq", s_seq);
    }
    ESP_LOGI(TAG, "manifest seq=%u esp=v%u cc=v%u gd=v%u", m.seq, m.esp.version,
             m.cc.version, m.gd.version);

    s_dl_err = ESP_OK;
    if (m.esp.present && m.esp.version != CONFIG_TRUSENS_FW_VERSION) {
        if (m.esp.version == cfg_get_u32("bad", 0)) {
            ESP_LOGW(TAG, "ESP v%u daha once basarisiz oldu, atlaniyor", m.esp.version);
        } else {
            self_update(&m.esp);           /* basarida geri donmez */
            s_dl_err = ESP_FAIL;           /* 5 dk sonra yeniden dene */
        }
    }
    a = store_update(FW_TGT_CC, &m.cc, new_seq);
    b = store_update(FW_TGT_GD, &m.gd, new_seq);
    if (a > 0 || b > 0) {
        cc_uart_notify();
    }
    s_busy = false;
    report();
}

/* bir sonraki kendiliginden kontrole kadar */
static uint32_t next_check_ms(void)
{
    if (s_trial || s_miss == 1 || !srv_enrolled()) {
        return 30000U;                     /* deneme surumunde ve kayit olana kadar sik dene */
    }
    if (s_miss == 2) {
        return 60000U;
    }
    if (s_miss > 2 || s_dl_err != ESP_OK) {
        return 300000U;
    }
    return CONFIG_TRUSENS_CHECK_INTERVAL_MIN * 60000U;
}

static void updater_task(void *arg)
{
    TickType_t start = xTaskGetTickCount();
    (void)arg;

    vTaskDelay(pdMS_TO_TICKS(3000));
    for (;;) {
        EventBits_t bits;
        check_once();
        if (s_trial && (xTaskGetTickCount() - start) > pdMS_TO_TICKS(TRIAL_TIMEOUT_S * 1000UL)) {
            ESP_LOGE(TAG, "deneme surumu %d sn icinde onaylanamadi", TRIAL_TIMEOUT_S);
            esp_restart();                 /* acilis sayaci artar, 3'ten sonra geri doner */
        }
        for (;;) {
            bits = xEventGroupWaitBits(s_ev, BIT_KICK | BIT_CHECK, pdTRUE, pdFALSE, pdMS_TO_TICKS(next_check_ms()));
            if (!(bits & BIT_KICK) || (bits & BIT_CHECK)) {
                break;                     /* sure doldu ya da istendi: tam kontrol */
            }
            if (wifi_is_connected()) {
                report();
            }
        }
    }
}

void updater_kick(void)
{
    if (s_ev) {
        xEventGroupSetBits(s_ev, BIT_KICK);
    }
}

void updater_check_now(void)
{
    if (s_ev) {
        xEventGroupSetBits(s_ev, BIT_CHECK);
    }
}

uint32_t updater_seq(void)
{
    return s_seq;
}

uint8_t updater_server_state(void)
{
    return s_server_state;
}

bool updater_is_busy(void)
{
    return s_busy;
}

void updater_start(void)
{
    s_ev  = xEventGroupCreate();
    s_seq = cfg_get_u32("mseq", 0);
    if (!s_trial) {
        srv_set_confirmed();
    }
    wifi_device_id(s_dev_id);
    ESP_LOGI(TAG, "cihaz %s, ESP v%u, son manifest seq %u", s_dev_id,
             CONFIG_TRUSENS_FW_VERSION, s_seq);
    xTaskCreate(updater_task, "updater", 8192, NULL, 5, NULL);
}
