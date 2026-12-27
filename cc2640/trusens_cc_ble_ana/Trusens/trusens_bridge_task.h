/* trusens_bridge_task.h - kopru gorevi ve BLE gorevi arayuzu */
#ifndef TRUSENS_BRIDGE_TASK_H
#define TRUSENS_BRIDGE_TASK_H
#include <stdint.h>

typedef struct {
    uint32_t cc_ver, gd_ver, esp_ver, uptime_s;
    uint8_t  esp_alive, gd_seen, esp_wifi, esp_server, esp_busy;
    uint8_t  ctrl_pending, wifi_result, lf_xosc, pair_result;
} tb_status_t;

void     TrusensBridge_createTask(void);

/* son SensorPod paketi (18 bayt); paket sayacini dondurur */
uint32_t tb_get_sensor(uint8_t *out18);
/* GD32 durum blogu (16 bayt); STATE sayacini dondurur */
uint32_t tb_get_state(uint8_t *out16);
void     tb_get_status(tb_status_t *st);
/* sunucu kimligi (6 bayt); ESP henuz bildirmediyse 0 dondurur */
uint8_t  tb_get_id(uint8_t *out6);
/* kopru gorevinin en cok kullandigi yigin (bayt) */
uint16_t tb_stack_used(void);
/* esp_proto WIFI_SET payload'u; 0 = kabul */
int      tb_wifi_set(const uint8_t *pl, uint8_t len);
/* telefon anahtari, esp_proto PAIR payload'u */
void     tb_pair_set(const uint8_t *pl, uint8_t len);
/* telefon BLE ile bagli mi (GD32 baglanti LED'i icin) */
void     tb_ble_connected(uint8_t on);
/* GD32'ye komut (ota_proto.h OTA_CTRL_*) */
void     tb_ctrl(uint8_t cmd, uint8_t arg);
#endif
