/*
 * remote.c - uzaktan komutlar ve cihaz durumu, bkz. remote.h
 *
 * Sunucu cevapsiz komutu 3 sn'de bir yeniden verir; ayni komut kimligi
 * burada bir kez islenir. Islenen komutlarin sonucu bir sure saklanir ve
 * sunucu komutu yeniden verirse sonuc yeniden gonderilir.
 */
#include <string.h>
#include <stdio.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "esp_log.h"
#include "cJSON.h"
#include "esp_proto.h"
#include "remote.h"
#include "srvlink.h"
#include "cc_uart.h"
#include "sensor.h"
#include "updater.h"
#include "wifi.h"
#include "schedule.h"

static const char *TAG = "remote";

#define STATE_LEN       REMOTE_STATE_LEN
#define CMD_CHECK_NOW   0xF0        /* yalniz ESP: guncellemeyi simdi kontrol et */
#define SLOTS           8
#define LOCAL_ID        0U          /* cihazin kendi komutu; sunucununkiler 1'den baslar */
#define CMD_TTL_MS      25000U      /* CC2640'takinden uzun, sunucudaki 30 sn'den kisa */
#define LIVE_MS         15000U      /* CC2640 en gec 5 sn'de bir STATE gonderir */
#define STATE_GAP_MS    2000U       /* durum degisince iki gonderim arasi en az */
#define STATE_EVERY_MS  300000U     /* degismese de */
#define POLL_MS         3000U       /* SensorPod susunca komut sorma araligi */
#define IDLE_POLL_MS    10000U      /* CC2640/GD32 hatti yokken: yalniz onayli yayin sorulur */
#define UPD_RETRY_MS    60000U      /* ayni yayin icin yeniden deneme araligi */
#define RETRY_MS        1000U

enum { C_FREE, C_QUEUED, C_ACTIVE, C_RESULT, C_DONE };

typedef struct {
    uint32_t   id;                  /* sunucudaki komut kimligi, 0 = LOCAL_ID */
    TickType_t t;                   /* gelis zamani */
    uint8_t    st, cmd, arg, rc;    /* rc: 0 tamam, 1 olmadi */
} slot_t;

static SemaphoreHandle_t s_lock;
static slot_t     s_slot[SLOTS];
static uint8_t    s_rid;            /* C_ACTIVE komutun CC2640'a verilen kimligi */
static uint8_t    s_state[STATE_LEN], s_sent[STATE_LEN];
static bool       s_seen, s_live, s_sent_any;
static TickType_t s_state_t, s_sent_t, s_reply_t, s_try_t;
static char       s_id[13];
static uint32_t   s_upd_seq;        /* kontrolu baslatilan son yayin */
static TickType_t s_upd_t;

static uint32_t age_ms(TickType_t t)
{
    return (uint32_t)(xTaskGetTickCount() - t) * portTICK_PERIOD_MS;
}

static bool live_locked(void)
{
    return s_seen && s_live && age_ms(s_state_t) < LIVE_MS;
}

/* [15] son komut kimligi: cihaz durumu degil */
static bool state_due_locked(void)
{
    if (!live_locked()) {
        return false;
    }
    if (!s_sent_any || age_ms(s_sent_t) >= STATE_EVERY_MS) {
        return true;
    }
    return memcmp(s_state, s_sent, STATE_LEN - 1) != 0 && age_ms(s_sent_t) >= STATE_GAP_MS;
}

static slot_t *find_locked(uint8_t st)
{
    slot_t *best = NULL;
    int i;
    for (i = 0; i < SLOTS; i++) {
        if (s_slot[i].st == st && (best == NULL || s_slot[i].id < best->id)) {
            best = &s_slot[i];
        }
    }
    return best;
}

static void finish_locked(slot_t *c, uint8_t rc)
{
    c->st = c->id == LOCAL_ID ? C_FREE : C_RESULT;
    c->rc = rc;
}

/* suresi dolan komut sonradan uygulanmasin */
static void expire_locked(void)
{
    int i;
    for (i = 0; i < SLOTS; i++) {
        slot_t *c = &s_slot[i];
        if ((c->st == C_QUEUED || c->st == C_ACTIVE) && age_ms(c->t) >= CMD_TTL_MS) {
            finish_locked(c, 1);
        } else if (c->st == C_RESULT && age_ms(c->t) >= 2U * CMD_TTL_MS) {
            c->st = C_DONE;              /* sunucu almadi; artik ilgilenmiyor */
        }
    }
}

void remote_init(void)
{
    wifi_device_id(s_id);
    s_lock = xSemaphoreCreateMutex();
}

bool remote_ready(void)
{
    bool r;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    r = live_locked();
    xSemaphoreGive(s_lock);
    return r;
}

void remote_on_state(const uint8_t *req, uint8_t *rsp)
{
    slot_t *c;
    bool wake;

    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_live = (req[0] & ESP_STATE_F_GD_LIVE) != 0;
    memcpy(s_state, &req[4], STATE_LEN);
    s_state_t = xTaskGetTickCount();
    s_seen = true;
    expire_locked();

    c = find_locked(C_ACTIVE);
    if (c != NULL && req[1] == s_rid && req[2] != ESP_RC_WAIT) {
        finish_locked(c, req[2] == ESP_RC_DONE ? 0 : 1);
        c = NULL;
    }
    if (c == NULL && s_live) {
        c = find_locked(C_QUEUED);
    }
    if (c != NULL && c->st == C_QUEUED) {
        c->st = C_ACTIVE;
        s_rid = (uint8_t)(req[1] + 1U);
        if (s_rid == 0) {
            s_rid = 1;
        }
    }
    rsp[0] = ESP_ST_OK;
    rsp[1] = c != NULL ? s_rid : 0;
    rsp[2] = c != NULL ? c->cmd : 0;
    rsp[3] = c != NULL ? c->arg : 0;
    wake = find_locked(C_RESULT) != NULL || state_due_locked();
    xSemaphoreGive(s_lock);
    if (wake) {
        sensor_wake();
    }
}

bool remote_state(uint8_t *st)
{
    bool r;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    r = live_locked();
    memcpy(st, s_state, STATE_LEN);
    xSemaphoreGive(s_lock);
    return r;
}

static void add_cmd(uint32_t id, uint8_t cmd, uint8_t arg, bool *notify)
{
    slot_t *c = NULL;
    int i;

    xSemaphoreTake(s_lock, portMAX_DELAY);
    for (i = 0; i < SLOTS; i++) {
        slot_t *x = &s_slot[i];
        if (x->st != C_FREE && x->id == id) {       /* daha once alindi */
            if (x->st == C_DONE) {
                x->st = C_RESULT;                   /* sunucu sonucu duymamis */
            }
            xSemaphoreGive(s_lock);
            return;
        }
        /* bos yer, yoksa en eski bitmis kayit */
        if (x->st == C_FREE || x->st == C_DONE) {
            if (c == NULL || (c->st == C_DONE && (x->st == C_FREE || x->id < c->id))) {
                c = x;
            }
        }
    }
    if (c != NULL) {                                /* yer yoksa sunucu yeniden verir */
        c->id  = id;
        c->t   = xTaskGetTickCount();
        c->cmd = cmd;
        c->arg = arg;
        c->rc  = 0;
        c->st  = C_QUEUED;
        if (cmd == CMD_CHECK_NOW) {
            c->st = C_RESULT;
        } else {
            *notify = true;
        }
    }
    xSemaphoreGive(s_lock);
    ESP_LOGI(TAG, "komut %u: %u %u", id, cmd, arg);
}

/* sunucudaki onayli yayin ("seq") bizdekinden yeniyse beklemeden kontrol et.
   Cevap imzasizdir: yalniz kontrolu baslatir, kurulum imzali manifeste baglidir */
static void check_release(const cJSON *root)
{
    const cJSON *q = cJSON_GetObjectItem(root, "seq");
    uint32_t seq;

    if (!cJSON_IsNumber(q) || q->valuedouble < 1 || q->valuedouble > 4294967295.0) {
        return;
    }
    seq = (uint32_t)q->valuedouble;
    if (seq <= updater_seq() || (seq == s_upd_seq && age_ms(s_upd_t) < UPD_RETRY_MS)) {
        return;
    }
    s_upd_seq = seq;
    s_upd_t = xTaskGetTickCount();
    ESP_LOGI(TAG, "yeni yayin %u, kontrol ediliyor", seq);
    updater_check_now();
}

bool remote_local_cmd(uint8_t cmd, uint8_t arg)
{
    bool notify = false;

    add_cmd(LOCAL_ID, cmd, arg, &notify);
    if (notify) {
        cc_uart_notify();
    }
    return notify;
}

void remote_on_reply(const char *json)
{
    cJSON *root = cJSON_Parse(json);
    const cJSON *a, *c;
    bool notify = false;

    if (root == NULL) {
        return;
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_reply_t = xTaskGetTickCount();
    xSemaphoreGive(s_lock);
    a = cJSON_GetObjectItem(root, "cmds");
    if (cJSON_IsArray(a)) {
        cJSON_ArrayForEach(c, a) {
            const cJSON *i = cJSON_GetObjectItem(c, "id");
            const cJSON *k = cJSON_GetObjectItem(c, "c");
            const cJSON *v = cJSON_GetObjectItem(c, "a");
            if (cJSON_IsNumber(i) && cJSON_IsNumber(k) && cJSON_IsNumber(v) &&
                i->valuedouble >= 1 && i->valuedouble <= 4294967295.0 &&
                k->valuedouble >= 1 && k->valuedouble <= 255 &&
                v->valuedouble >= 0 && v->valuedouble <= 255) {
                add_cmd((uint32_t)i->valuedouble, (uint8_t)k->valuedouble,
                        (uint8_t)v->valuedouble, &notify);
            }
        }
    }
    check_release(root);
    schedule_on_reply(root);
    cJSON_Delete(root);
    if (notify) {
        cc_uart_notify();                /* CC2640 beklemeden STATE sorsun */
    }
}

bool remote_pending(void)
{
    bool r;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    expire_locked();
    r = find_locked(C_RESULT) != NULL || state_due_locked() ||
        age_ms(s_reply_t) >= (live_locked() ? POLL_MS : IDLE_POLL_MS);
    if (r && s_try_t != 0 && age_ms(s_try_t) < RETRY_MS) {
        r = false;                       /* son gonderim olmadi: biraz bekle */
    }
    xSemaphoreGive(s_lock);
    return r;
}

static void to_hex(char *out, const uint8_t *p)
{
    int i;
    for (i = 0; i < STATE_LEN; i++) {
        snprintf(&out[2 * i], 3, "%02x", p[i]);
    }
}

void remote_run(void)
{
    char body[144], *rsp = srv_reply_buf, hex[2 * STATE_LEN + 1];
    uint8_t st[STATE_LEN];
    slot_t *c, r = { 0 };
    bool live, state;
    esp_err_t err;

    xSemaphoreTake(s_lock, portMAX_DELAY);
    c = find_locked(C_RESULT);
    if (c != NULL) {
        r = *c;
    }
    live = live_locked();
    state = state_due_locked();
    memcpy(st, s_state, STATE_LEN);
    xSemaphoreGive(s_lock);
    to_hex(hex, st);

    if (c != NULL) {
        int n = snprintf(body, sizeof(body), "{\"id\":\"%s\",\"cmd\":%u,\"status\":%u",
                         s_id, r.id, r.rc);
        if (live) {
            n += snprintf(&body[n], sizeof(body) - n, ",\"state\":\"%s\"", hex);
        }
        snprintf(&body[n], sizeof(body) - n, "}");
        err = srv_post("dev/cmd_result", body, 5000);
    } else if (state) {
        snprintf(body, sizeof(body), "{\"id\":\"%s\",\"cap\":1,\"sm\":1,\"sv\":%u,\"state\":\"%s\"}",
                 s_id, schedule_version(), hex);
        err = srv_post_reply("dev/state", body, 5000, rsp, SRV_REPLY_MAX);
    } else {
        snprintf(body, sizeof(body), "{\"id\":\"%s\",\"cap\":%d,\"sm\":1,\"sv\":%u}", s_id, live ? 1 : 0, schedule_version());
        err = srv_post_reply("dev/poll", body, 5000, rsp, SRV_REPLY_MAX);
    }

    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_try_t = (err == ESP_OK) ? 0 : xTaskGetTickCount();
    if (err == ESP_OK) {
        s_reply_t = xTaskGetTickCount();
        if (c != NULL && c->id == r.id && c->st == C_RESULT) {
            c->st = C_DONE;
        }
        if (state || (c != NULL && live)) {          /* durum da gitti */
            memcpy(s_sent, st, STATE_LEN);
            s_sent_t = xTaskGetTickCount();
            s_sent_any = true;
        }
    }
    xSemaphoreGive(s_lock);

    if (err == ESP_OK && c == NULL) {
        remote_on_reply(rsp);
    }
    if (c != NULL && r.cmd == CMD_CHECK_NOW && err == ESP_OK) {
        updater_check_now();
    }
}
