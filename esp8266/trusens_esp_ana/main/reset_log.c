/*
 * reset_log.c - ESP8266 reset tanilama kaydi, bkz. reset_log.h
 */
#include <stdbool.h>
#include "freertos/FreeRTOS.h"
#include "freertos/timers.h"
#include "esp_attr.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "nvs.h"
#include "reset_log.h"

#define RTC_MAGIC        0x54535245U   /* "ERST" */
#define NVS_NS           "trusens"
#define UP_SAVE_S        600U           /* NVS'e calisma suresi kayit araligi */

static const char *TAG = "reset";

RTC_NOINIT_ATTR esp_rst_rtc_t g_rst;

static uint32_t s_boots;
static uint32_t s_hist;
static uint32_t s_prev_up;
static TimerHandle_t s_tmr;

static uint32_t nvs_u32(nvs_handle h, const char *k)
{
    uint32_t v = 0;
    if (nvs_get_u32(h, k, &v) != ESP_OK) {
        v = 0;
    }
    return v;
}

static void save_uptime(uint32_t up)
{
    nvs_handle h;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_u32(h, "r_up", up);
        nvs_commit(h);
        nvs_close(h);
    }
}

static void tick_cb(TimerHandle_t t)
{
    (void)t;
    g_rst.uptime_s = (uint32_t)(esp_timer_get_time() / 1000000LL);
    if (g_rst.uptime_s != 0 && (g_rst.uptime_s % UP_SAVE_S) == 0) {
        save_uptime(g_rst.uptime_s);
    }
}

void reset_log_init(void)
{
    uint32_t r = (uint32_t)esp_reset_reason();
    bool valid = (g_rst.magic == RTC_MAGIC);
    uint32_t nvs_up = 0;
    nvs_handle h;

    if (!valid) {
        uint32_t i;
        volatile uint32_t *p = (volatile uint32_t *)&g_rst;
        for (i = 0; i < sizeof(g_rst) / 4; i++) {
            p[i] = 0;              /* RTC bellegine yalnizca 32 bit erisim */
        }
        g_rst.magic = RTC_MAGIC;
    }
    g_rst.boot_count++;
    g_rst.last_reason   = r;
    g_rst.prev_uptime_s = valid ? g_rst.uptime_s : 0;
    g_rst.uptime_s      = 0;
    switch (r) {
    case ESP_RST_PANIC:
    case ESP_RST_INT_WDT:
    case ESP_RST_TASK_WDT:
    case ESP_RST_WDT:
        g_rst.cnt_panic++;
        break;
    case ESP_RST_SW:
    case ESP_RST_FAST_SW:
        g_rst.cnt_sw++;
        break;
    case ESP_RST_POWERON:
        break;
    default:
        g_rst.cnt_other++;
        break;
    }

    if (nvs_open(NVS_NS, NVS_READWRITE, &h) == ESP_OK) {
        s_boots = nvs_u32(h, "r_boots") + 1;
        s_hist  = (nvs_u32(h, "r_hist") << 4) | (r & 0xF);
        nvs_up  = nvs_u32(h, "r_up");
        nvs_set_u32(h, "r_boots", s_boots);
        nvs_set_u32(h, "r_hist", s_hist);
        nvs_set_u32(h, "r_up", 0);
        nvs_commit(h);
        nvs_close(h);
    }
    /* RTC gecerliyse kesin sure, degilse (elektrik kesildi) NVS'teki son kayit */
    s_prev_up = valid ? g_rst.prev_uptime_s : nvs_up;

    ESP_LOGW(TAG, "reset sebebi %u, acilis %u (RTC %u), onceki calisma %u sn, gecmis %08x",
             r, s_boots, g_rst.boot_count, s_prev_up, s_hist);

    s_tmr = xTimerCreate("rstlog", pdMS_TO_TICKS(1000), pdTRUE, NULL, tick_cb);
    if (s_tmr) {
        xTimerStart(s_tmr, 0);
    }
}

uint32_t reset_log_reason(void)       { return g_rst.last_reason; }
uint32_t reset_log_boots(void)        { return s_boots; }
uint32_t reset_log_hist(void)         { return s_hist; }
uint32_t reset_log_prev_uptime_s(void){ return s_prev_up; }
uint32_t reset_log_uptime_s(void)     { return g_rst.uptime_s; }
