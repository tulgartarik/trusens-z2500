/*
 * pair.c - telefon anahtarlari: CC2640 -> NVS sirasi -> sunucu (bkz. pair.h)
 */
#include <string.h>
#include <stdio.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "esp_log.h"
#include "nvs.h"
#include "pair.h"
#include "esp_proto.h"
#include "sensor.h"
#include "srvlink.h"
#include "wifi.h"

static const char *TAG = "pair";

#define NVS_NS      "trusens"
#define NVS_KEY     "pairq"
#define Q_MAX       6
#define ENT_LEN     (ESP_PAIR_REQ_LEN + ESP_PAIR_NAME_MAX)
#define RETRY_MS    5000U
#define RETRY_MAX   60000U

/* NVS'teki kayit: sayi + PAIR payload'lari */
typedef struct {
    uint8_t n;
    uint8_t e[Q_MAX][ENT_LEN];
} queue_t;

static SemaphoreHandle_t s_lock;
static queue_t  s_q;
static uint32_t s_gen;                   /* sira bastan kurulunca artar */
static bool     s_failed;
static uint32_t s_gap = RETRY_MS;
static TickType_t s_t;

static bool save(const queue_t *q)
{
    nvs_handle h;
    bool ok;

    if (nvs_open(NVS_NS, NVS_READWRITE, &h) != ESP_OK) {
        return false;
    }
    ok = nvs_set_blob(h, NVS_KEY, q, sizeof(*q)) == ESP_OK && nvs_commit(h) == ESP_OK;
    nvs_close(h);
    return ok;
}

void pair_init(void)
{
    nvs_handle h;
    size_t l = sizeof(s_q);

    s_lock = xSemaphoreCreateMutex();
    if (nvs_open(NVS_NS, NVS_READONLY, &h) != ESP_OK) {
        return;
    }
    if (nvs_get_blob(h, NVS_KEY, &s_q, &l) != ESP_OK || l != sizeof(s_q) || s_q.n > Q_MAX) {
        memset(&s_q, 0, sizeof(s_q));
    }
    nvs_close(h);
}

uint8_t pair_push(const uint8_t *pl, uint16_t len)
{
    static queue_t q;                    /* yalniz cc_uart gorevi; yigini korur */
    uint8_t st = ESP_ST_OK;
    uint8_t *e;
    int i;

    if (len < ESP_PAIR_REQ_LEN || pl[0] < ESP_PAIR_ADD || pl[0] > ESP_PAIR_RESET ||
        pl[17] > ESP_PAIR_NAME_MAX || len != ESP_PAIR_REQ_LEN + pl[17]) {
        return ESP_ST_BAD_REQ;
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    q = s_q;
    if (pl[0] != ESP_PAIR_ADD) {
        memset(&q, 0, sizeof(q));        /* oncekilerin hepsini gecersiz kilar */
    } else {
        for (i = 0; i < q.n; i++) {
            if (q.e[i][0] != ESP_PAIR_RESET && memcmp(&q.e[i][1], &pl[1], ESP_PAIR_KEY_LEN) == 0) {
                xSemaphoreGive(s_lock);
                return ESP_ST_OK;        /* zaten sirada */
            }
        }
    }
    if (q.n >= Q_MAX) {
        xSemaphoreGive(s_lock);
        return ESP_ST_BUSY;
    }
    e = q.e[q.n++];
    memset(e, 0, ENT_LEN);
    memcpy(e, pl, len);
    for (i = 0; i < pl[17]; i++) {       /* JSON'a oldugu gibi girer */
        uint8_t c = e[ESP_PAIR_REQ_LEN + i];
        if (c < 0x20 || c > 0x7E || c == '"' || c == '\\') {
            e[ESP_PAIR_REQ_LEN + i] = '?';
        }
    }
    if (save(&q)) {
        s_q = q;
        s_failed = false;
        s_gap = RETRY_MS;
        if (pl[0] != ESP_PAIR_ADD) {
            s_gen++;
        }
    } else {
        st = ESP_ST_BUSY;
    }
    xSemaphoreGive(s_lock);
    ESP_LOGI(TAG, "istek %u, sirada %u, durum %u", pl[0], s_q.n, st);
    sensor_wake();
    return st;
}

bool pair_pending(void)
{
    return s_q.n != 0 && srv_enrolled() &&
           (!s_failed || (xTaskGetTickCount() - s_t) >= pdMS_TO_TICKS(s_gap));
}

void pair_run(void)
{
    static queue_t q;                    /* yalniz sensor gorevi */
    uint8_t e[ENT_LEN];
    char id[13], key[2 * ESP_PAIR_KEY_LEN + 1], body[160];
    uint32_t gen;
    esp_err_t r;
    int i;

    xSemaphoreTake(s_lock, portMAX_DELAY);
    memcpy(e, s_q.e[0], sizeof(e));
    gen = s_gen;
    xSemaphoreGive(s_lock);

    wifi_device_id(id);
    if (e[0] == ESP_PAIR_RESET) {
        snprintf(body, sizeof(body), "{\"id\":\"%s\"}", id);
        r = srv_post("dev/reset", body, 5000);
    } else {
        for (i = 0; i < (int)ESP_PAIR_KEY_LEN; i++) {
            snprintf(&key[2 * i], 3, "%02x", e[1 + i]);
        }
        snprintf(body, sizeof(body), "{\"id\":\"%s\",\"key\":\"%s\",\"name\":\"%.*s\",\"only\":%s}",
                 id, key, (int)e[17], (const char *)&e[ESP_PAIR_REQ_LEN],
                 e[0] == ESP_PAIR_ONLY ? "true" : "false");
        r = srv_post("dev/pair", body, 5000);
    }

    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (gen == s_gen) {                  /* gonderirken sira bastan kurulmadiysa */
        s_failed = r != ESP_OK;
        s_t = xTaskGetTickCount();
        if (r == ESP_OK) {
            q = s_q;
            q.n--;
            memmove(q.e[0], q.e[1], (Q_MAX - 1) * ENT_LEN);
            memset(q.e[Q_MAX - 1], 0, ENT_LEN);
            /* yazilamazsa yeniden acilista bir kez daha gider, zararsiz */
            (void)save(&q);
            s_q = q;
            s_gap = RETRY_MS;
        } else {
            s_gap = s_gap * 2 < RETRY_MAX ? s_gap * 2 : RETRY_MAX;
        }
    }
    xSemaphoreGive(s_lock);
    ESP_LOGI(TAG, "sunucuya bildirim %u: %s", e[0], r == ESP_OK ? "tamam" : "olmadi");
}
