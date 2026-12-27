/*
 * Trusens ESP8266 yazilimi
 *
 *  - Sunucudan imzali manifest ile kendini, CC2640'i ve GD32'yi gunceller
 *  - CC2640 ve GD32 imajlarini (yeni + onceki) kendi flash'inda saklar
 *  - CC2640'a UART0 uzerinden imaj sunar (esp_proto.h)
 *  - CC2640'tan gelen SensorPod verisini sunucuya anlik gonderir (sensor.c)
 */
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_ota_ops.h"
#include "nvs_flash.h"
#include "fw_store.h"
#include "cc_uart.h"
#include "wifi.h"
#include "updater.h"
#include "reset_log.h"
#include "sensor.h"
#include "srvlink.h"
#include "remote.h"
#include "pair.h"
#include "schedule.h"

static const char *TAG = "trusens";

void app_main(void)
{
    esp_err_t err = nvs_flash_init();
    const esp_partition_t *run;

    if (err == ESP_ERR_NVS_NO_FREE_PAGES) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    ESP_ERROR_CHECK(err);
    reset_log_init();            /* reset sebebi, acilis sayaci, calisma suresi */

    run = esp_ota_get_running_partition();
    ESP_LOGI(TAG, "Trusens ESP v%u, bolum %s (0x%x)", CONFIG_TRUSENS_FW_VERSION,
             run ? run->label : "?", run ? run->address : 0);

    updater_boot_check();        /* deneme surumu ise geri donus kontrolu */
    ESP_ERROR_CHECK(fw_store_init());
    schedule_init();             /* haftalik program */
    wifi_start();
    srv_init();                  /* sensor ve updater'dan once */
    remote_init();               /* uzaktan komut + GD32 durumu */
    pair_init();                 /* Bluetooth PIN'iyle yetki alan telefonlar */
    sensor_start();              /* cc_uart'tan once: SensorPod verisi -> sunucu */
    cc_uart_start();
    updater_start();
}
