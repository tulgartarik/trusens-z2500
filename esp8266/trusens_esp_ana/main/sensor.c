/*
 * sensor.c - SensorPod verisini sunucuya anlik gonderme (bkz. sensor.h)
 *
 * Paket (18 bayt, 9 x u16 LE):
 *   0 AQI, 1 bos, 2 sicaklik C (int16), 3 nem %, 4 VOC,
 *   5 PM1, 6 PM2.5, 7 PM10, 8 bos   (PM ug/m3)
 *
 * POST <sunucu>/sensor, govde ornegi:
 *   {"id":"a0b1c2d3e4f5","cap":1,"sm":1,"sv":7,"n":123,"aqi":42,"temp":24,"hum":45,"voc":110,
 *    "pm1":5,"pm25":8,"pm10":12,"raw":"2a00...."}
 *   sm = cfg icinde aralik ayari ("m") alinabilir, sv = eldeki ayarin surumu (schedule.h)
 *   cap = 1: uzaktan komut alinabilir; cevap {"ok":1,"cmds":[...]} (remote.c)
 *   n = CC2640'in aldigi paket sayaci (atlanan paketler n'den gorulur).
 */
#include <string.h>
#include <stdio.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "esp_log.h"
#include "sensor.h"
#include "updater.h"
#include "srvlink.h"
#include "wifi.h"
#include "remote.h"
#include "schedule.h"
#include "pair.h"

static const char *TAG = "sensor";

static TaskHandle_t s_task;
static SemaphoreHandle_t s_lock;
static uint8_t  s_data[SENSOR_DATA_LEN];
static uint32_t s_count;
static volatile bool s_new;
static char     s_dev_id[13];

void sensor_push(uint32_t count, const uint8_t *data)
{
    if (s_lock == NULL) {
        return;                          /* sensor_start() cagrilmadi */
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    memcpy(s_data, data, SENSOR_DATA_LEN);
    s_count = count;
    s_new = true;
    xSemaphoreGive(s_lock);
    if (s_task) {
        xTaskNotifyGive(s_task);
    }
}

static uint16_t w16(const uint8_t *d, int i)
{
    return (uint16_t)(d[2 * i] | (d[2 * i + 1] << 8));
}

void sensor_wake(void)
{
    if (s_task) {
        xTaskNotifyGive(s_task);
    }
}

/* en son paketi gonderir */
static void send_sensor(const uint8_t *d, uint32_t n)
{
    static uint32_t sent, fail;
    char body[304], raw[2 * SENSOR_DATA_LEN + 1], *rsp = srv_reply_buf;
    int i;

    for (i = 0; i < SENSOR_DATA_LEN; i++) {
        snprintf(&raw[2 * i], 3, "%02x", d[i]);
    }
    snprintf(body, sizeof(body),
             "{\"id\":\"%s\",\"cap\":%d,\"sm\":1,\"sv\":%u,\"n\":%u,\"aqi\":%u,\"temp\":%d,\"hum\":%u,\"voc\":%u,"
             "\"pm1\":%u,\"pm25\":%u,\"pm10\":%u,\"raw\":\"%s\"}",
             s_dev_id, remote_ready() ? 1 : 0, schedule_version(), n, w16(d, 0), (int)(int16_t)w16(d, 2), w16(d, 3),
             w16(d, 4), w16(d, 5), w16(d, 6), w16(d, 7), raw);
    if (srv_post_reply("sensor", body, 5000, rsp, SRV_REPLY_MAX) == ESP_OK) {
        sent++;
        if (sent == 1 || (sent % 100) == 0) {
            ESP_LOGI(TAG, "%u paket gonderildi, %u hata (son n=%u)", sent, fail, n);
        }
        remote_on_reply(rsp);
    } else {
        fail++;
    }
}

/* sunucuya giden surekli trafik tek gorevde: SensorPod paketi, komut sonucu, durum */
static void sensor_task(void *arg)
{
    uint8_t d[SENSOR_DATA_LEN];
    uint32_t n;
    TickType_t last = 0;
    (void)arg;

    for (;;) {
        TickType_t wait = pdMS_TO_TICKS(500);
        bool have;

        /* paket bekliyorsa CONFIG_TRUSENS_SENSOR_MIN_MS dolunca uyan */
        if (s_new && last != 0) {
            TickType_t gap = xTaskGetTickCount() - last;
            TickType_t min = pdMS_TO_TICKS(CONFIG_TRUSENS_SENSOR_MIN_MS);
            TickType_t left = gap < min ? min - gap : 0;
            wait = left < wait ? left : wait;
        }
        ulTaskNotifyTake(pdTRUE, wait);
        schedule_run();                  /* WiFi kopunca da cagrilmali: kopuklugu izler */

        /* WiFi yoksa ya da guncelleme indiriliyorsa gonderme */
        if (!wifi_is_connected() || updater_is_busy()) {
            s_new = false;
            vTaskDelay(pdMS_TO_TICKS(100));
            continue;
        }
        if (remote_pending()) {
            remote_run();
        }
        if (pair_pending()) {
            pair_run();
        }
        /* iki gonderim arasinda gelen paketlerden en sonuncusu gider */
        if (last != 0 && (xTaskGetTickCount() - last) < pdMS_TO_TICKS(CONFIG_TRUSENS_SENSOR_MIN_MS)) {
            continue;
        }
        xSemaphoreTake(s_lock, portMAX_DELAY);
        have = s_new;
        s_new = false;
        memcpy(d, s_data, sizeof(d));
        n = s_count;
        xSemaphoreGive(s_lock);
        if (have) {
            last = xTaskGetTickCount();
            send_sensor(d, n);
        }
    }
}

void sensor_start(void)
{
    wifi_device_id(s_dev_id);
    s_lock = xSemaphoreCreateMutex();
    xTaskCreate(sensor_task, "sensor", 6144, NULL, 4, &s_task);
}
