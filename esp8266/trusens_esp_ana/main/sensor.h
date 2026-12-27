/*
 * sensor.h - SensorPod (nRF24) verisini sunucuya anlik gonderme
 *
 * CC2640 her yeni paketi ESP_CMD_SENSOR ile gonderir (cc_uart.c).
 * sensor_push() yalnizca kopyalar; ayri bir gorev veriyi JSON olarak
 * <sunucu>/sensor adresine POST eder. Gonderimler arasinda en az
 * CONFIG_TRUSENS_SENSOR_MIN_MS beklenir; arada gelen paketlerden yalnizca
 * en sonuncusu gider.
 */
#ifndef SENSOR_H
#define SENSOR_H

#include <stdint.h>

#define SENSOR_DATA_LEN 18

void sensor_start(void);
/* cc_uart gorevinden cagrilir; beklemez */
void sensor_push(uint32_t count, const uint8_t *data);

/* gorevi uyandir: gonderilecek sonuc / durum var (remote.c) */
void sensor_wake(void);

#endif
