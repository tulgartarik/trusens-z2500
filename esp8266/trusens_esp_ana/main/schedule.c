/*
 * schedule.c - haftalik calisma programi, bkz. schedule.h
 */
#include <string.h>
#include <stdbool.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_attr.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "nvs.h"
#include "schedule.h"
#include "remote.h"
#include "fw_store.h"

static const char *TAG = "program";

#define NVS_NS      "trusens"
#define NVS_KEY     "sched"
#define RTC_MAGIC   0x54534348U     /* "HCST" */
#define WEEK_LEN    42
#define MODE_LEN    168             /* yarim saat basina 4 bit */
#define MODE_MAX    10
#define CFG_V7_LEN  52              /* v7 kaydi: mode alani yok */
#define RETRY_MS    30000U
#define CTRL_POWER  0x01            /* ota_proto.h OTA_CTRL_POWER, arg 0/1 */
#define CTRL_SPEED  0x02            /* OTA_CTRL_SPEED, arg 0..4 */
#define CTRL_UV     0x05            /* OTA_CTRL_UV, arg 0/1 */
#define MODE_TRIES  5               /* hiz ve UV icin; guc uygulanana kadar denenir */
#define GD_BOOT_MS  20000U          /* yeni GD32 surumu acilip durumunu bildirsin */
#define OFFLINE_MS  300000U         /* bu kadar cevapsiz kalinca program durur */
#define T_MIN       1700000000U     /* daha eskisi saat degil */

/* ayarli aralik: ON_MODE + ayar (1..MODE_MAX) */
enum { OFF = 0, ON = 1, UNKNOWN = 2, ON_MODE = 2, WANT_MAX = ON_MODE + MODE_MAX };

/* NVS'te oldugu gibi durur; mode sona eklendi, v7 kaydi da okunur */
typedef struct {
    uint32_t v;
    int16_t  off;
    uint8_t  en;
    uint8_t  week[WEEK_LEN];
    uint8_t  pad[3];
    uint8_t  mode[MODE_LEN];
} cfg_t;

/* yazilim resetinde kalir, elektrik kesilince gecersiz olur */
typedef struct {
    uint32_t magic;
    uint32_t applied;               /* cihaza en son uygulanan istek */
    uint32_t gd;                    /* gorulen GD32 surumu */
    uint32_t offline;               /* sunucuya OFFLINE_MS boyunca ulasilamadi */
} rtc_t;

static RTC_NOINIT_ATTR rtc_t s_rtc;

static cfg_t      s_cfg;
static uint32_t   s_t;              /* sunucu saati (UTC), 0 = bilinmiyor */
static int64_t    s_t_us;           /* s_t alindiginda esp_timer, 0 = acilis */
static bool       s_tried;
static TickType_t s_try_t;
static uint32_t   s_target = UNKNOWN;   /* uygulanmakta olan istek */
static uint8_t    s_step, s_tries;  /* 0 guc, 1 hiz, 2 UV */
static bool       s_hold;
static TickType_t s_hold_t;

void schedule_init(void)
{
    nvs_handle h;
    size_t l = sizeof(s_cfg);

    if (nvs_open(NVS_NS, NVS_READWRITE, &h) == ESP_OK) {
        if (nvs_get_blob(h, NVS_KEY, &s_cfg, &l) != ESP_OK || (l != sizeof(s_cfg) && l != CFG_V7_LEN)) {
            memset(&s_cfg, 0, sizeof(s_cfg));
        }
        nvs_close(h);
    }
    if (s_rtc.magic != RTC_MAGIC || s_rtc.applied > WANT_MAX) {
        s_rtc.magic = RTC_MAGIC;
        s_rtc.applied = UNKNOWN;
        s_rtc.gd = 0;
        s_rtc.offline = 0;
    }
}

uint32_t schedule_version(void)
{
    return s_cfg.v;
}

static int nibble(char c)
{
    return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
}

static bool parse(const cJSON *j, cfg_t *c)
{
    const cJSON *v = cJSON_GetObjectItem(j, "v"), *en = cJSON_GetObjectItem(j, "en");
    const cJSON *w = cJSON_GetObjectItem(j, "w"), *off = cJSON_GetObjectItem(j, "off");
    const cJSON *m = cJSON_GetObjectItem(j, "m");
    int i;

    if (!cJSON_IsNumber(v) || v->valuedouble < 1 || v->valuedouble > 4294967295.0 ||
        !cJSON_IsNumber(en) || !cJSON_IsNumber(off) || off->valueint < -1440 || off->valueint > 1440 ||
        !cJSON_IsString(w) || strlen(w->valuestring) != 2 * WEEK_LEN ||
        (m != NULL && (!cJSON_IsString(m) || strlen(m->valuestring) != 2 * MODE_LEN))) {
        return false;
    }
    memset(c, 0, sizeof(*c));
    c->v = (uint32_t)v->valuedouble;
    c->en = en->valueint != 0;
    c->off = (int16_t)off->valueint;
    for (i = 0; i < WEEK_LEN; i++) {
        int a = nibble(w->valuestring[2 * i]), b = nibble(w->valuestring[2 * i + 1]);
        if (a < 0 || b < 0) {
            return false;
        }
        c->week[i] = (uint8_t)(a << 4 | b);
    }
    for (i = 0; m != NULL && i < MODE_LEN; i++) {
        int a = nibble(m->valuestring[2 * i]), b = nibble(m->valuestring[2 * i + 1]);
        if (a < 0 || b < 0 || a > MODE_MAX || b > MODE_MAX) {
            return false;
        }
        c->mode[i] = (uint8_t)(a << 4 | b);
    }
    return true;
}

static void save(void)
{
    nvs_handle h;
    esp_err_t e = nvs_open(NVS_NS, NVS_READWRITE, &h);

    if (e == ESP_OK) {
        e = nvs_set_blob(h, NVS_KEY, &s_cfg, sizeof(s_cfg));
        if (e == ESP_OK) {
            e = nvs_commit(h);
        }
        nvs_close(h);
    }
    if (e != ESP_OK) {
        ESP_LOGE(TAG, "kaydedilemedi (%d)", e);
    }
}

void schedule_on_reply(const cJSON *root)
{
    const cJSON *t = cJSON_GetObjectItem(root, "t"), *j = cJSON_GetObjectItem(root, "cfg");
    cfg_t c;

    if (cJSON_IsNumber(t) && t->valuedouble >= T_MIN && t->valuedouble <= 4294967295.0) {
        s_t = (uint32_t)t->valuedouble;
        s_t_us = esp_timer_get_time();
    }
    if (!cJSON_IsObject(j)) {
        return;
    }
    if (!parse(j, &c)) {
        ESP_LOGW(TAG, "ayar gecersiz");
        return;
    }
    if (c.v == s_cfg.v) {
        return;
    }
    /* yalniz saat farki degistiyse elle yapilan degisiklik korunur */
    if (c.en != s_cfg.en || memcmp(c.week, s_cfg.week, WEEK_LEN) != 0 ||
        memcmp(c.mode, s_cfg.mode, MODE_LEN) != 0) {
        s_rtc.applied = UNKNOWN;
        s_rtc.offline = 0;
        s_target = UNKNOWN;
    }
    s_cfg = c;
    save();
    ESP_LOGI(TAG, "ayar %u: program %s, fark %d dk", c.v, c.en ? "acik" : "kapali", c.off);
}

/* su an istenen durum; program kapali ya da saat bilinmiyorsa UNKNOWN */
static uint32_t wanted(void)
{
    uint32_t t, day, slot, m;

    if (!s_cfg.en || s_t == 0) {
        return UNKNOWN;
    }
    t = s_t + (uint32_t)((esp_timer_get_time() - s_t_us) / 1000000LL) + (uint32_t)(s_cfg.off * 60);
    day = (t / 86400U + 3U) % 7U;               /* 1970-01-01 Persembe */
    slot = (t % 86400U) / 1800U;
    if (((s_cfg.week[day * 6U + slot / 8U] >> (slot % 8U)) & 1U) == 0) {
        return OFF;
    }
    slot += day * 48U;
    m = s_cfg.mode[slot / 2U];
    m = slot % 2U ? m & 0x0FU : m >> 4;
    return m == 0 ? ON : ON_MODE + m;
}

static uint32_t age_ms(TickType_t t)
{
    return (uint32_t)(xTaskGetTickCount() - t) * portTICK_PERIOD_MS;
}

/* guncellenen GD32 calisir durumda acilir: istenen durum yeniden uygulanmali */
static void check_gd(void)
{
    uint32_t gd = fw_store_get_running(FW_TGT_GD);

    if (gd != 0 && gd != s_rtc.gd) {
        if (s_rtc.gd != 0) {
            s_rtc.applied = UNKNOWN;
            s_target = UNKNOWN;
            s_hold = true;
            s_hold_t = xTaskGetTickCount();
        }
        s_rtc.gd = gd;
    }
    if (s_hold && age_ms(s_hold_t) >= GD_BOOT_MS) {
        s_hold = false;
    }
}

/* sirasi gelen adim: gereken komut *cmd, *arg. Durum zaten istenen gibiyse true */
static bool step_done(uint32_t w, const uint8_t *st, uint8_t *cmd, uint8_t *arg)
{
    uint32_t m = w > ON_MODE ? w - ON_MODE - 1U : 0;    /* hiz + 5 * uv */

    if (s_step == 0) {
        *cmd = CTRL_POWER;
        *arg = w == OFF ? 0 : 1;
        return (st[1] != 0) == (*arg != 0);
    }
    if (s_step == 1) {
        *cmd = CTRL_SPEED;
        *arg = (uint8_t)(m % 5U);
        return st[2] == *arg;
    }
    *cmd = CTRL_UV;
    *arg = (uint8_t)(m / 5U);
    /* 0x08: UV omru dolmus, GD32 lambayi acmaz */
    return ((st[3] & 0x04U) != 0) == (*arg != 0) || (*arg != 0 && (st[3] & 0x08U) != 0);
}

void schedule_run(void)
{
    uint8_t st[REMOTE_STATE_LEN], cmd, arg;
    uint32_t w;

    check_gd();
    if (esp_timer_get_time() - s_t_us >= OFFLINE_MS * 1000LL) {
        s_rtc.offline = 1;                      /* cihaz oldugu durumda kalir */
        return;
    }
    w = wanted();
    if (s_rtc.offline && s_t != 0) {            /* kacan sinir uygulanmaz, sonrakinden devam */
        s_rtc.offline = 0;
        s_rtc.applied = w;
    }
    if (s_hold || w == UNKNOWN || w == s_rtc.applied || !remote_state(st)) {
        return;                                 /* hat yoksa gelince uygulanir */
    }
    if (w != s_target) {
        s_target = w;
        s_step = 0;
        s_tries = 0;
        s_tried = false;
    }
    if (s_step != 0 && st[1] == 0) {            /* arada elle kapatildi */
        s_rtc.applied = w;
        s_target = UNKNOWN;
        return;
    }
    while (step_done(w, st, &cmd, &arg) || (s_step != 0 && s_tries >= MODE_TRIES && age_ms(s_try_t) >= RETRY_MS)) {
        s_tried = false;
        s_tries = 0;
        if (++s_step > 2 || w <= ON) {
            s_rtc.applied = w;
            s_target = UNKNOWN;
            return;
        }
    }
    if (s_tried && age_ms(s_try_t) < RETRY_MS) {
        return;
    }
    /* onceki komutun sonucu henuz gelmediyse kabul edilmez: sonraki turda yeniden */
    if (remote_local_cmd(cmd, arg)) {
        s_tried = true;
        s_try_t = xTaskGetTickCount();
        s_tries++;
        ESP_LOGI(TAG, "komut %u: %u", cmd, arg);
    }
}
