/*
 * pair.h - Bluetooth PIN'iyle yetki alan telefonlari sunucuya bildirme
 *
 * CC2640'in PAIR istegi (esp_proto.h 0x22) NVS'teki siraya yazilir; WiFi ve
 * cihaz kaydi olunca sensor gorevi sunucuya yollar (dev/pair, dev/reset).
 * Boylece PIN, WiFi girilmeden once belirlense de telefon kaybolmaz.
 */
#ifndef PAIR_H
#define PAIR_H

#include <stdint.h>
#include <stdbool.h>

/* nvs_flash_init'ten sonra, cc_uart_start'tan once */
void pair_init(void);
/* cc_uart: PAIR istegi -> cevap durumu (ESP_ST_*). OK: istek NVS'te */
uint8_t pair_push(const uint8_t *pl, uint16_t len);
/* gonderilecek istek var ve denemenin zamani geldi */
bool pair_pending(void);
/* siradaki istegi sunucuya gonderir (sensor gorevinden) */
void pair_run(void);

#endif
