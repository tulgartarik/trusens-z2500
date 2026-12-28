/*
 * srvlink.c - sunucu baglantisi, bkz. srvlink.h
 *
 * Imza: X-Trusens-Sig = hex HMAC-SHA256(anahtar, METHOD \n yol \n ctr \n govde)
 * ctr = acilis sayisi (NVS) ve ardindan 9 haneli istek sayisi; hep artar.
 * Sunucu eski ctr'yi reddettigi icin istekler tek kilit altinda gonderilir.
 *
 * Cevap: X-Trusens-RSig = hex HMAC-SHA256(anahtar, R \n yol \n ctr \n durum \n govde)
 * ctr istegin ctr'sidir, bu yuzden eski bir cevap yeniden oynatilamaz.
 */
#include <string.h>
#include <stdio.h>
#include <strings.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "esp_log.h"
#include "esp_system.h"
#include "nvs.h"
#include "mbedtls/md.h"
#include "mbedtls/ecp.h"
#include "mbedtls/ecdh.h"
#include "srvlink.h"
#include "reset_log.h"
#include "wifi.h"
#include "updater.h"
#include "enroll_pub.h"

static const char *TAG = "srv";

#define NVS_NS        "trusens"
#define KEY_LEN       32
#define ENROLL_GAP_MS 60000U
#define FAIL_SWITCH   2

char srv_reply_buf[SRV_REPLY_MAX];

static SemaphoreHandle_t s_lock;
static uint8_t  s_key[KEY_LEN];
static bool     s_have_key;
static volatile bool s_enrolled;
static volatile bool s_need_enroll;       /* sunucu 401 verdi: kayit silinmis olabilir */
static volatile bool s_confirmed;
static bool     s_enroll_tried;
static TickType_t s_enroll_t;
static bool     s_use_lan;
static int      s_fails;
static uint32_t s_n;
static char     s_id[13];

static void to_hex(char *out, const uint8_t *p, int n)
{
    int i;
    for (i = 0; i < n; i++) {
        snprintf(&out[2 * i], 3, "%02x", p[i]);
    }
}

static const char *base_url(void)
{
    return (s_use_lan || !s_enrolled) ? CONFIG_TRUSENS_LAN_URL : CONFIG_TRUSENS_SERVER_URL;
}

static void make_url(char *out, size_t n, const char *from, const char *path)
{
    char base[128];
    size_t l;

    strncpy(base, from, sizeof(base) - 1);
    base[sizeof(base) - 1] = 0;
    l = strlen(base);
    while (l && base[l - 1] == '/') {
        base[--l] = 0;
    }
    snprintf(out, n, "%s/%s", base, path);
}

/* adresin yol kismi: sunucu adi ve ?sorgu haric */
static bool url_path(const char *url, const char **p, size_t *n)
{
    const char *s = strstr(url, "://");
    if (s == NULL || (s = strchr(s + 3, '/')) == NULL) {
        return false;
    }
    *p = s;
    *n = strcspn(s, "?");
    return true;
}

/* ctr: gonderilen sayac (cevap imzasi icin) */
static bool sign(esp_http_client_handle_t cl, const char *method, const char *url, const char *body,
                 char ctr[24])
{
    mbedtls_md_context_t md;
    const mbedtls_md_info_t *info = mbedtls_md_info_from_type(MBEDTLS_MD_SHA256);
    char hex[65];
    uint8_t mac[32];
    const char *p;
    size_t pl;
    int r;

    if (info == NULL || !url_path(url, &p, &pl)) {
        return false;
    }
    snprintf(ctr, 24, "%u%09u", (unsigned)reset_log_boots(), (unsigned)++s_n);
    mbedtls_md_init(&md);
    r = mbedtls_md_setup(&md, info, 1);
    if (r == 0) {
        mbedtls_md_hmac_starts(&md, s_key, KEY_LEN);
        mbedtls_md_hmac_update(&md, (const uint8_t *)method, strlen(method));
        mbedtls_md_hmac_update(&md, (const uint8_t *)"\n", 1);
        mbedtls_md_hmac_update(&md, (const uint8_t *)p, pl);
        mbedtls_md_hmac_update(&md, (const uint8_t *)"\n", 1);
        mbedtls_md_hmac_update(&md, (const uint8_t *)ctr, strlen(ctr));
        mbedtls_md_hmac_update(&md, (const uint8_t *)"\n", 1);
        mbedtls_md_hmac_update(&md, (const uint8_t *)body, strlen(body));
        r = mbedtls_md_hmac_finish(&md, mac);
    }
    mbedtls_md_free(&md);
    if (r != 0) {
        ESP_LOGE(TAG, "imza hatasi %d", r);
        return false;
    }
    to_hex(hex, mac, sizeof(mac));
    return esp_http_client_set_header(cl, "X-Trusens-Id", s_id) == ESP_OK &&
           esp_http_client_set_header(cl, "X-Trusens-Ctr", ctr) == ESP_OK &&
           esp_http_client_set_header(cl, "X-Trusens-Sig", hex) == ESP_OK;
}

typedef struct {
    char  *buf;                           /* NULL: govde saklanmaz */
    size_t max, len;
    bool   full;
    bool   check;                         /* imza hesaplaniyor (md) */
    bool   bad;
    char   sig[65];
    mbedtls_md_context_t md;
} reply_t;

static esp_err_t on_http(esp_http_client_event_t *e)
{
    reply_t *r = (reply_t *)e->user_data;

    if (e->event_id == HTTP_EVENT_ON_HEADER && r->check) {
        if (strcasecmp(e->header_key, "X-Trusens-RSig") == 0) {
            strncpy(r->sig, e->header_value, sizeof(r->sig) - 1);
        }
    } else if (e->event_id == HTTP_EVENT_ON_DATA) {
        if (r->check && mbedtls_md_hmac_update(&r->md, (const uint8_t *)e->data, (size_t)e->data_len) != 0) {
            r->bad = true;
        }
        if (r->buf == NULL) {
            return ESP_OK;
        }
        if (r->full || r->len + (size_t)e->data_len >= r->max) {
            r->full = true;
        } else {
            memcpy(&r->buf[r->len], e->data, (size_t)e->data_len);
            r->len += (size_t)e->data_len;
        }
    }
    return ESP_OK;
}

/* cevap imzasini hesaplamaya basla; yalniz 200 kabul edildigi icin durum sabittir */
static bool check_begin(reply_t *r, const char *url, const char *ctr)
{
    const mbedtls_md_info_t *info = mbedtls_md_info_from_type(MBEDTLS_MD_SHA256);
    const char *p;
    size_t pl;

    mbedtls_md_init(&r->md);
    r->check = true;
    return info != NULL && url_path(url, &p, &pl) &&
           mbedtls_md_setup(&r->md, info, 1) == 0 &&
           mbedtls_md_hmac_starts(&r->md, s_key, KEY_LEN) == 0 &&
           mbedtls_md_hmac_update(&r->md, (const uint8_t *)"R\n", 2) == 0 &&
           mbedtls_md_hmac_update(&r->md, (const uint8_t *)p, pl) == 0 &&
           mbedtls_md_hmac_update(&r->md, (const uint8_t *)"\n", 1) == 0 &&
           mbedtls_md_hmac_update(&r->md, (const uint8_t *)ctr, strlen(ctr)) == 0 &&
           mbedtls_md_hmac_update(&r->md, (const uint8_t *)"\n200\n", 5) == 0;
}

static bool check_end(reply_t *r)
{
    uint8_t mac[32], diff = 0;
    char hex[65];
    int i;

    if (r->bad || mbedtls_md_hmac_finish(&r->md, mac) != 0) {
        return false;
    }
    to_hex(hex, mac, sizeof(mac));
    for (i = 0; i < 64; i++) {
        diff |= (uint8_t)(hex[i] ^ r->sig[i]);
    }
    return diff == 0;
}

/* kilit altinda; HTTP kodu, baglanti hatasinda ya da cevap imzasi tutmazsa 0 */
static int post_url(const char *from, const char *path, const char *body, int timeout_ms, bool with_sig,
                    reply_t *reply)
{
    char url[200], ctr[24];
    esp_http_client_config_t c = { 0 };
    esp_http_client_handle_t cl;
    int st = 0;

    make_url(url, sizeof(url), from, path);
    c.url        = url;
    c.method     = HTTP_METHOD_POST;
    c.timeout_ms = timeout_ms;
    c.event_handler = on_http;
    c.user_data  = reply;
    cl = esp_http_client_init(&c);
    if (cl == NULL) {
        return 0;
    }
    esp_http_client_set_header(cl, "Content-Type", "application/json");
    esp_http_client_set_post_field(cl, body, (int)strlen(body));
    if ((!with_sig || (sign(cl, "POST", url, body, ctr) && check_begin(reply, url, ctr))) &&
        esp_http_client_perform(cl) == ESP_OK) {
        st = esp_http_client_get_status_code(cl);
    }
    esp_http_client_cleanup(cl);
    if (st == 200 && with_sig && !check_end(reply)) {
        ESP_LOGE(TAG, "%s: cevap imzasi yok ya da hatali", path);
        st = 0;
    }
    if (reply->check) {
        mbedtls_md_free(&reply->md);
    }
    return st;
}

static int rng(void *ctx, unsigned char *out, size_t n)
{
    (void)ctx;
    esp_fill_random(out, n);
    return 0;
}

/*
 * Kayit govdesi: {"id","epk","ct","mac"}
 *   epk = tek kullanimlik acik anahtar E, Z = ECDH(e, sunucu acik anahtari)
 *   ct  = dkey XOR HMAC(Z, "trusens-enroll-key" E)
 *   mac = HMAC(Z, "trusens-enroll-mac" id E ct)
 */
static bool build_enroll(char *out, size_t n)
{
    static const char LK[] = "trusens-enroll-key", LM[] = "trusens-enroll-mac";
    const mbedtls_md_info_t *md = mbedtls_md_info_from_type(MBEDTLS_MD_SHA256);
    mbedtls_ecp_group g;
    mbedtls_ecp_point e, s;
    mbedtls_mpi d, z;
    uint8_t zb[32], ct[KEY_LEN], mac[32];
    uint8_t m[sizeof(LM) - 1 + 12 + 65 + KEY_LEN], *p;
    char hex[131];
    size_t l;
    int i, r;

    mbedtls_ecp_group_init(&g);
    mbedtls_ecp_point_init(&e);
    mbedtls_ecp_point_init(&s);
    mbedtls_mpi_init(&d);
    mbedtls_mpi_init(&z);
    r = mbedtls_ecp_group_load(&g, MBEDTLS_ECP_DP_SECP256R1);
    if (r == 0) r = mbedtls_mpi_read_string(&s.X, 16, (memcpy(hex, &ENROLL_PUB[2], 64), hex[64] = 0, hex));
    if (r == 0) r = mbedtls_mpi_read_string(&s.Y, 16, &ENROLL_PUB[66]);
    if (r == 0) r = mbedtls_mpi_lset(&s.Z, 1);
    if (r == 0) r = mbedtls_ecp_check_pubkey(&g, &s);
    if (r == 0) r = mbedtls_ecp_gen_keypair(&g, &d, &e, rng, NULL);
    if (r == 0) r = mbedtls_ecdh_compute_shared(&g, &z, &s, &d, rng, NULL);
    if (r == 0) r = mbedtls_mpi_write_binary(&z, zb, sizeof(zb));

    p = m + sizeof(LK) - 1;
    memcpy(m, LK, sizeof(LK) - 1);
    if (r == 0) r = mbedtls_ecp_point_write_binary(&g, &e, MBEDTLS_ECP_PF_UNCOMPRESSED, &l, p, 65);
    if (r == 0) {
        to_hex(hex, p, 65);
        r = mbedtls_md_hmac(md, zb, sizeof(zb), m, sizeof(LK) - 1 + 65, ct);
    }
    if (r == 0) {
        for (i = 0; i < KEY_LEN; i++) {
            ct[i] ^= s_key[i];
        }
        memmove(m + sizeof(LM) - 1 + 12, p, 65);
        memcpy(m, LM, sizeof(LM) - 1);
        memcpy(m + sizeof(LM) - 1, s_id, 12);
        memcpy(m + sizeof(LM) - 1 + 12 + 65, ct, KEY_LEN);
        r = mbedtls_md_hmac(md, zb, sizeof(zb), m, sizeof(m), mac);
    }
    if (r == 0) {
        l = (size_t)snprintf(out, n, "{\"id\":\"%s\",\"epk\":\"%s\",\"ct\":\"", s_id, hex);
        to_hex(out + l, ct, KEY_LEN);
        l += 2 * KEY_LEN;
        l += (size_t)snprintf(out + l, n - l, "\",\"mac\":\"");
        to_hex(out + l, mac, sizeof(mac));
        strcpy(out + l + 2 * sizeof(mac), "\"}");
    } else {
        ESP_LOGE(TAG, "kayit sifreleme hatasi -0x%x", -r);
    }
    memset(zb, 0, sizeof(zb));
    mbedtls_mpi_free(&z);
    mbedtls_mpi_free(&d);
    mbedtls_ecp_point_free(&s);
    mbedtls_ecp_point_free(&e);
    mbedtls_ecp_group_free(&g);
    return r == 0;
}

bool srv_seal(const uint8_t key[SRV_SEAL_LEN], char *n, char *ek)
{
    static const char L[] = "trusens-pair-key";
    uint8_t m[sizeof(L) - 1 + SRV_SEAL_LEN], *r = m + sizeof(L) - 1, pad[32];
    int i;

    memcpy(m, L, sizeof(L) - 1);
    esp_fill_random(r, SRV_SEAL_LEN);
    if (mbedtls_md_hmac(mbedtls_md_info_from_type(MBEDTLS_MD_SHA256), s_key, KEY_LEN, m, sizeof(m), pad) != 0) {
        return false;
    }
    for (i = 0; i < SRV_SEAL_LEN; i++) {
        pad[i] ^= key[i];
    }
    to_hex(n, r, SRV_SEAL_LEN);
    to_hex(ek, pad, SRV_SEAL_LEN);
    return true;
}

static bool enroll_gap(void)
{
    return !s_enroll_tried || (xTaskGetTickCount() - s_enroll_t) >= pdMS_TO_TICKS(ENROLL_GAP_MS);
}

void srv_enroll(void)
{
    static char body[336];                 /* bir kez hesaplanir (~1 sn P-256) */
    reply_t r = { 0 };
    nvs_handle h;
    int st;

    if (!s_confirmed || !s_have_key || (s_enrolled && !s_need_enroll) || !enroll_gap()) {
        return;
    }
    s_enroll_tried = true;
    s_enroll_t = xTaskGetTickCount();
    s_need_enroll = false;
    if (body[0] == 0 && !build_enroll(body, sizeof(body))) {
        body[0] = 0;
        return;
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    st = post_url(CONFIG_TRUSENS_SERVER_URL, "dev/enroll", body, 10000, false, &r);
    if (st != 200 && st != 409) {
        st = post_url(CONFIG_TRUSENS_LAN_URL, "dev/enroll", body, 5000, false, &r);
    }
    xSemaphoreGive(s_lock);
    if (st != 200) {
        ESP_LOGW(TAG, "anahtar kaydi olmadi (HTTP %d)", st);
        return;
    }
    if (!s_enrolled && nvs_open(NVS_NS, NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_u32(h, "enr", 1);
        nvs_commit(h);
        nvs_close(h);
    }
    s_enrolled = true;
    ESP_LOGI(TAG, "cihaz anahtari kayitli");
}

bool srv_enrolled(void)
{
    return s_enrolled;
}

/* kilit altinda: sonucu isle, gerekirse adres degistir */
static void result_locked(int st)
{
    if (st == 200) {
        s_fails = 0;
        return;
    }
    if (!s_enrolled) {
        return;                          /* zaten yalniz ev agi adresi */
    }
    if (st == 401 && enroll_gap() && !s_need_enroll) {
        s_need_enroll = true;            /* anahtar sunucuda silinmis olabilir */
        updater_check_now();             /* kaydi o gorev yapar (srv_enroll) */
    }
    if (++s_fails >= FAIL_SWITCH) {
        s_fails = 0;
        s_use_lan = !s_use_lan;
        ESP_LOGW(TAG, "HTTP %d, diger adres deneniyor (%s)", st, s_use_lan ? "ev agi" : "internet");
    }
}

void srv_init(void)
{
    nvs_handle h;
    size_t l = KEY_LEN;
    uint32_t e = 0;

    s_lock = xSemaphoreCreateMutex();
    wifi_device_id(s_id);
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) != ESP_OK) {
        return;
    }
    if (nvs_get_blob(h, "dkey", s_key, &l) == ESP_OK && l == KEY_LEN) {
        s_have_key = true;
        s_enrolled = nvs_get_u32(h, "enr", &e) == ESP_OK && e == 1;
    } else {
        esp_fill_random(s_key, KEY_LEN);
        s_have_key = nvs_set_blob(h, "dkey", s_key, KEY_LEN) == ESP_OK;
        nvs_set_u32(h, "enr", 0);
        nvs_commit(h);
    }
    nvs_close(h);
}

void srv_set_confirmed(void)
{
    s_confirmed = true;
}

esp_err_t srv_post_reply(const char *path, const char *body, int timeout_ms, char *out, size_t max)
{
    reply_t r = { 0 };
    bool sig;
    int st;

    r.buf = out;
    r.max = max;

    if (!s_enrolled && s_confirmed) {
        if (out != NULL) {
            out[0] = 0;
        }
        return ESP_FAIL;                 /* once kayit */
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    sig = s_enrolled;
    st = post_url(base_url(), path, body, timeout_ms, sig, &r);
    result_locked(st);
    xSemaphoreGive(s_lock);
    if (out != NULL) {
        out[(st == 200 && sig && !r.full) ? r.len : 0] = 0;   /* imzasiz cevap islenmez */
    }
    if (st != 200) {
        ESP_LOGW(TAG, "%s gonderilemedi (HTTP %d)", path, st);
        return ESP_FAIL;
    }
    return ESP_OK;
}

esp_err_t srv_post(const char *path, const char *body, int timeout_ms)
{
    return srv_post_reply(path, body, timeout_ms, NULL, 0);
}

esp_http_client_handle_t srv_get_open(const char *path, int *content_len)
{
    char url[200], ctr[24];
    esp_http_client_config_t c = { 0 };
    esp_http_client_handle_t cl;
    bool full = strncmp(path, "http://", 7) == 0 || strncmp(path, "https://", 8) == 0;
    int st = 0;

    if (!full && !s_enrolled && s_confirmed) {
        return NULL;                     /* once kayit */
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (full) {
        snprintf(url, sizeof(url), "%s", path);
    } else {
        make_url(url, sizeof(url), base_url(), path);
    }
    c.url         = url;
    c.timeout_ms  = 15000;
    c.buffer_size = 1024;
    cl = esp_http_client_init(&c);
    if (cl != NULL) {
        if ((full || !s_enrolled || sign(cl, "GET", url, "", ctr)) && esp_http_client_open(cl, 0) == ESP_OK) {
            *content_len = esp_http_client_fetch_headers(cl);
            st = esp_http_client_get_status_code(cl);
        }
        if (st != 200) {
            ESP_LOGE(TAG, "HTTP %d: %s", st, url);
            esp_http_client_close(cl);
            esp_http_client_cleanup(cl);
            cl = NULL;
        }
    }
    if (!full) {
        result_locked(st);
    }
    xSemaphoreGive(s_lock);
    return cl;
}

void srv_report_bad(void)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    result_locked(0);
    xSemaphoreGive(s_lock);
}
