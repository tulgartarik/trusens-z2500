/*
 * sensor.c - SensorPod paketini ayristirir.
 *
 * Bayt  Alan
 * 0-1   AQI          8-9   VOC
 * 2-3   bos          10-11 PM1
 * 4-5   sicaklik C   12-13 PM2.5
 * 6-7   nem %        14-15 PM10
 *                    16-17 bos
 */
#include "sensor.h"

volatile sensor_data_t g_sensor;
static uint32_t age_ms = SENSOR_STALE_MS;

static uint16_t le16(const uint8_t *p)
{
    return (uint16_t)(p[0] | ((uint16_t)p[1] << 8));
}

void sensor_parse(const uint8_t *p)
{
    g_sensor.aqi     = le16(&p[0]);
    g_sensor.temp_c  = (int16_t)le16(&p[4]);
    g_sensor.hum_pct = le16(&p[6]);
    g_sensor.voc     = le16(&p[8]);
    g_sensor.pm1     = le16(&p[10]);
    g_sensor.pm25    = le16(&p[12]);
    g_sensor.pm10    = le16(&p[14]);
    age_ms = 0U;
}

void sensor_task_1ms(void)
{
    if(age_ms < SENSOR_STALE_MS) {
        age_ms++;
    }
}

int sensor_link_ok(void)
{
    return age_ms < SENSOR_LINK_MS;
}

int sensor_valid(void)
{
    return age_ms < SENSOR_STALE_MS;
}

const sensor_data_t *sensor_get(void)
{
    return (const sensor_data_t *)&g_sensor;
}
