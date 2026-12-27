#ifndef SENSOR_H
#define SENSOR_H

#include <stdint.h>

/* SensorPod nRF24 paketi: 18 bayt = 9 x 16 bit, little-endian */
typedef struct {
    uint16_t aqi;
    int16_t  temp_c;        /* isaretli okunur (eksi olabilir) */
    uint16_t hum_pct;
    uint16_t voc;
    uint16_t pm1;           /* ug/m3 */
    uint16_t pm25;          /* ug/m3 */
    uint16_t pm10;          /* ug/m3 */
} sensor_data_t;

#define SENSOR_STALE_MS     60000U   /* bu kadar paket gelmezse veri yok */
#define SENSOR_LINK_MS      3000U    /* bu kadar paket gelmezse SensorPod baglantisi yok (durum LED'i) */

void sensor_parse(const uint8_t *p18);       /* nRF paketinden */
void sensor_task_1ms(void);
int  sensor_valid(void);                     /* taze veri var mi */
int  sensor_link_ok(void);                   /* son SENSOR_LINK_MS icinde paket geldi mi */
const sensor_data_t *sensor_get(void);

extern volatile sensor_data_t g_sensor;      /* debug */

#endif
