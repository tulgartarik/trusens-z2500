/*
 * fw_store.c - CC2640 / GD32 imaj deposu (bkz. fw_store.h)
 */
#include <string.h>
#include <stdio.h>
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "esp_log.h"
#include "esp_partition.h"
#include "nvs.h"
#include "fw_store.h"
#include "esp_proto.h"

static const char *TAG = "fw_store";

#define SLOT_MAGIC      0x31534C54UL   /* "TLS1" */
#define PART_SUBTYPE_CC 0x40
#define PART_SUBTYPE_GD 0x41
#define NVS_NS          "fwstore"
#define MAX_ATTEMPTS    (FW_MAX_FAILS * 2)

static const char *const s_labels[FW_TGT_NUM][2] = {
    { "cc_a", "cc_b" },
    { "gd_a", "gd_b" },
};

static SemaphoreHandle_t      s_mtx;
static const esp_partition_t *s_part[FW_TGT_NUM][2];
static fw_slot_t              s_slot[FW_TGT_NUM][2];
static uint32_t               s_want[FW_TGT_NUM];
static uint8_t                s_force[FW_TGT_NUM];
static uint8_t                s_fail[FW_TGT_NUM];
static uint8_t                s_att[FW_TGT_NUM];
static uint32_t               s_run[FW_TGT_NUM];
static uint8_t                s_res[FW_TGT_NUM];

#define LOCK()   xSemaphoreTake(s_mtx, portMAX_DELAY)
#define UNLOCK() xSemaphoreGive(s_mtx)

static void key(char *k, const char *name, int tgt, int slot)
{
    /* ornek: "slot0_1", "want1" */
    if (slot >= 0) {
        sprintf(k, "%s%d_%d", name, tgt, slot);
    } else {
        sprintf(k, "%s%d", name, tgt);
    }
}

static void nvs_put_u32(const char *name, int tgt, uint32_t v)
{
    nvs_handle h;
    char k[16];
    key(k, name, tgt, -1);
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_u32(h, k, v);
        nvs_commit(h);
        nvs_close(h);
    }
}

static uint32_t nvs_get_u32_def(nvs_handle h, const char *name, int tgt, uint32_t def)
{
    char k[16];
    uint32_t v;
    key(k, name, tgt, -1);
    return (nvs_get_u32(h, k, &v) == ESP_OK) ? v : def;
}

static void save_state(int t)
{
    /* kucuk alanlar tek u32'de: force | fail<<8 | att<<16 | res<<24 */
    nvs_put_u32("st", t, (uint32_t)s_force[t] | ((uint32_t)s_fail[t] << 8) |
                         ((uint32_t)s_att[t] << 16) | ((uint32_t)s_res[t] << 24));
}

static bool valid(int t, int i)
{
    return s_part[t][i] != NULL && s_slot[t][i].magic == SLOT_MAGIC;
}

static int find_ver(int t, uint32_t ver)
{
    int i;
    if (ver == 0) {
        return -1;
    }
    for (i = 0; i < 2; i++) {
        if (valid(t, i) && s_slot[t][i].version == ver) {
            return i;
        }
    }
    return -1;
}

static esp_err_t slot_meta_save(int t, int i)
{
    nvs_handle h;
    char k[16];
    esp_err_t err;
    key(k, "slot", t, i);
    err = nvs_open(NVS_NS, NVS_READWRITE, &h);
    if (err != ESP_OK) {
        return err;
    }
    if (s_slot[t][i].magic == SLOT_MAGIC) {
        err = nvs_set_blob(h, k, &s_slot[t][i], sizeof(fw_slot_t));
    } else {
        err = nvs_erase_key(h, k);
        if (err == ESP_ERR_NVS_NOT_FOUND) {
            err = ESP_OK;
        }
    }
    if (err == ESP_OK) {
        err = nvs_commit(h);
    }
    nvs_close(h);
    return err;
}

esp_err_t fw_store_init(void)
{
    nvs_handle h;
    int t, i;

    s_mtx = xSemaphoreCreateMutex();
    if (s_mtx == NULL) {
        return ESP_ERR_NO_MEM;
    }
    memset(s_slot, 0, sizeof(s_slot));
    for (t = 0; t < FW_TGT_NUM; t++) {
        for (i = 0; i < 2; i++) {
            s_part[t][i] = esp_partition_find_first(ESP_PARTITION_TYPE_DATA,
                               t == FW_TGT_CC ? PART_SUBTYPE_CC : PART_SUBTYPE_GD,
                               s_labels[t][i]);
            if (s_part[t][i] == NULL) {
                ESP_LOGE(TAG, "bolum yok: %s (partitions.csv?)", s_labels[t][i]);
            }
        }
    }
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) == ESP_OK) {
        for (t = 0; t < FW_TGT_NUM; t++) {
            uint32_t st;
            for (i = 0; i < 2; i++) {
                char k[16];
                size_t len = sizeof(fw_slot_t);
                key(k, "slot", t, i);
                if (nvs_get_blob(h, k, &s_slot[t][i], &len) != ESP_OK ||
                    len != sizeof(fw_slot_t) || s_slot[t][i].magic != SLOT_MAGIC ||
                    s_part[t][i] == NULL || s_slot[t][i].size > s_part[t][i]->size) {
                    memset(&s_slot[t][i], 0, sizeof(fw_slot_t));
                }
            }
            s_want[t] = nvs_get_u32_def(h, "want", t, 0);
            s_run[t]  = nvs_get_u32_def(h, "run", t, 0);
            st        = nvs_get_u32_def(h, "st", t, 0);
            s_force[t] = (uint8_t)st;
            s_fail[t]  = (uint8_t)(st >> 8);
            s_att[t]   = (uint8_t)(st >> 16);
            s_res[t]   = (uint8_t)(st >> 24);
            ESP_LOGI(TAG, "%s: A=v%u B=v%u istenen=v%u calisan=v%u hata=%u deneme=%u",
                     t == FW_TGT_CC ? "CC2640" : "GD32",
                     valid(t, 0) ? s_slot[t][0].version : 0,
                     valid(t, 1) ? s_slot[t][1].version : 0,
                     s_want[t], s_run[t], s_fail[t], s_att[t]);
        }
        nvs_close(h);
    }
    return ESP_OK;
}

uint32_t fw_store_capacity(int tgt)
{
    uint32_t a, b;
    if (tgt < 0 || tgt >= FW_TGT_NUM || !s_part[tgt][0] || !s_part[tgt][1]) {
        return 0;
    }
    a = s_part[tgt][0]->size;
    b = s_part[tgt][1]->size;
    return a < b ? a : b;
}

bool fw_store_has(int tgt, uint32_t version, const uint8_t sha256[32])
{
    int i;
    bool r;
    LOCK();
    i = find_ver(tgt, version);
    r = (i >= 0) && (memcmp(s_slot[tgt][i].sha256, sha256, 32) == 0);
    UNLOCK();
    return r;
}

esp_err_t fw_store_begin(int t, uint32_t size, int *slot_out)
{
    int v;
    esp_err_t err;

    if (size == 0 || size > fw_store_capacity(t)) {
        return ESP_ERR_INVALID_SIZE;
    }
    LOCK();
    /* kurban yuva: gecersiz olan; yoksa calisan surumu ya da su anki
       istenen surumu (yedek olarak) tutmayan */
    if (!valid(t, 0)) {
        v = 0;
    } else if (!valid(t, 1)) {
        v = 1;
    } else if (s_slot[t][0].version == s_run[t]) {
        v = 1;
    } else if (s_slot[t][1].version == s_run[t]) {
        v = 0;
    } else if (s_slot[t][0].version == s_want[t]) {
        v = 1;
    } else {
        v = 0;
    }
    memset(&s_slot[t][v], 0, sizeof(fw_slot_t));
    err = slot_meta_save(t, v);
    UNLOCK();
    if (err != ESP_OK) {
        return err;
    }
    err = esp_partition_erase_range(s_part[t][v], 0, (size + 0xFFFU) & ~0xFFFU);
    if (err == ESP_OK) {
        *slot_out = v;
        ESP_LOGI(TAG, "%s yuva %c siliniyor/yaziliyor (%u bayt)", s_labels[t][v],
                 'A' + v, size);
    }
    return err;
}

esp_err_t fw_store_write(int t, int slot, uint32_t offset, const void *data, uint32_t len)
{
    return esp_partition_write(s_part[t][slot], offset, data, len);
}

esp_err_t fw_store_commit(int t, int slot, uint32_t version, uint32_t size,
                          uint32_t crc32, const uint8_t sha256[32])
{
    esp_err_t err;
    LOCK();
    s_slot[t][slot].magic   = SLOT_MAGIC;
    s_slot[t][slot].version = version;
    s_slot[t][slot].size    = size;
    s_slot[t][slot].crc32   = crc32;
    memcpy(s_slot[t][slot].sha256, sha256, 32);
    err = slot_meta_save(t, slot);
    if (err != ESP_OK) {
        memset(&s_slot[t][slot], 0, sizeof(fw_slot_t));
    }
    UNLOCK();
    return err;
}

void fw_store_set_wanted(int t, uint32_t version, bool force)
{
    LOCK();
    if (s_want[t] != version) {
        s_want[t]  = version;
        s_fail[t]  = 0;
        s_att[t]   = 0;
        s_force[t] = force ? 1 : 0;
        nvs_put_u32("want", t, version);
        save_state(t);
    }
    /* ayni surum icin force sadece yeni bir manifestle (seq) acilir;
       bunu updater, seq degistiginde force=true ile cagirarak yapar */
    else if (force && !s_force[t]) {
        s_force[t] = 1;
        s_fail[t]  = 0;
        s_att[t]   = 0;
        save_state(t);
    }
    UNLOCK();
}

void fw_store_set_running(int t, uint32_t version)
{
    LOCK();
    if (s_run[t] != version) {
        s_run[t] = version;
        nvs_put_u32("run", t, version);
    }
    /* aktarim gozlendi ve artik istenen surum calisiyor -> basarili */
    if (version != 0 && version == s_want[t] && (s_att[t] || s_fail[t] || s_force[t])) {
        if (s_att[t]) {
            s_force[t] = 0;
        }
        s_att[t]  = 0;
        s_fail[t] = 0;
        save_state(t);
    }
    UNLOCK();
}

uint32_t fw_store_get_running(int t)
{
    return s_run[t];
}

void fw_store_result(int t, uint32_t version, uint8_t status)
{
    LOCK();
    s_res[t] = status;
    if (status == 0) {
        if (version == s_want[t]) {
            s_fail[t]  = 0;
            s_att[t]   = 0;
            s_force[t] = 0;
        }
        if (s_run[t] != version) {
            s_run[t] = version;
            nvs_put_u32("run", t, version);
        }
    } else if (version == s_want[t] && s_fail[t] < 255) {
        s_fail[t]++;
    }
    save_state(t);
    ESP_LOGW(TAG, "%s sonuc: v%u durum=%u (hata sayisi %u)",
             t == FW_TGT_CC ? "CC2640" : "GD32", version, status, s_fail[t]);
    UNLOCK();
}

uint8_t fw_store_last_result(int t)
{
    return s_res[t];
}

/* kilit altinda cagrilir */
static void offer_locked(int t, fw_offer_t *o)
{
    int w, pick = -1;
    bool fallback = false;

    memset(o, 0, sizeof(*o));
    o->slot = -1;
    w = find_ver(t, s_want[t]);
    if (w >= 0 && s_fail[t] < FW_MAX_FAILS && s_att[t] < MAX_ATTEMPTS) {
        pick = w;
    } else {
        int i;
        for (i = 0; i < 2; i++) {
            if (i != w && valid(t, i)) {
                pick = i;
                fallback = true;
            }
        }
        if (pick < 0 && w >= 0) {
            /* yedek yok: imaji bildir ama READY verme (calisan bozuksa ver) */
            pick = w;
            fallback = true;
        }
    }
    if (pick < 0) {
        return;
    }
    o->slot    = pick;
    o->version = s_slot[t][pick].version;
    o->size    = s_slot[t][pick].size;
    o->crc32   = s_slot[t][pick].crc32;
    if (!fallback && s_force[t]) {
        o->flags = ESP_FLAG_READY | ESP_FLAG_FORCE;
    } else if (o->version != s_run[t] && (pick != w || !fallback || s_run[t] == 0)) {
        o->flags = ESP_FLAG_READY;
    }
}

void fw_store_get_offer(int t, fw_offer_t *o)
{
    LOCK();
    offer_locked(t, o);
    if (t == FW_TGT_GD && (o->flags & ESP_FLAG_READY)) {
        fw_offer_t cc;
        offer_locked(FW_TGT_CC, &cc);
        if (cc.flags & ESP_FLAG_READY) {
            /* once CC2640 guncellenmeli */
            o->flags = 0;
        }
    }
    UNLOCK();
}

esp_err_t fw_store_read(int t, uint32_t version, uint32_t offset, void *buf, uint32_t *len)
{
    int i;
    esp_err_t err;
    uint32_t n = *len;

    LOCK();
    i = find_ver(t, version);
    if (i < 0) {
        UNLOCK();
        *len = 0;
        return ESP_ERR_NOT_FOUND;
    }
    if (offset >= s_slot[t][i].size) {
        UNLOCK();
        *len = 0;
        return ESP_ERR_INVALID_SIZE;
    }
    if (n > s_slot[t][i].size - offset) {
        n = s_slot[t][i].size - offset;
    }
    if (offset == 0 && version == s_want[t] && s_att[t] < 255) {
        s_att[t]++;               /* yeni bir aktarim denemesi */
        save_state(t);
    }
    err = esp_partition_read(s_part[t][i], offset, buf, n);
    UNLOCK();
    *len = (err == ESP_OK) ? n : 0;
    return err;
}

void fw_store_diag(int t, char *out, size_t n)
{
    fw_offer_t o;

    fw_store_get_offer(t, &o);
    LOCK();
    snprintf(out, n, "%u,%u,%u,%u,%u,%u,%u", valid(t, 0) ? s_slot[t][0].version : 0,
             valid(t, 1) ? s_slot[t][1].version : 0, s_want[t], o.version, o.flags,
             s_fail[t], s_att[t]);
    UNLOCK();
}
