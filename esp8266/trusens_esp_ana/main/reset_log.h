/*
 * reset_log.h - ESP8266 reset tanilama kaydi
 *
 * Iki katman:
 *  - RTC bellegi (RTC_NOINIT_ATTR, 0x60001200 bolgesi): yazilim reseti,
 *    panic, watchdog ve EXT_RSTB'den sonra korunur. Calisma suresi burada
 *    her saniye guncellenir.
 *  - NVS ("trusens" alani): elektrik kesilse de kalir. Toplam acilis sayisi,
 *    son 8 reset sebebi ve 10 dakikada bir kaydedilen calisma suresi.
 *
 * Sebepler esp_reset_reason() degerleridir (esp_system.h):
 *   1 POWERON 2 EXT 3 SW 4 PANIC 5 INT_WDT 6 TASK_WDT 7 WDT
 *   8 DEEPSLEEP 9 BROWNOUT 10 SDIO 11 FAST_SW
 *
 * Acilista loga (UART1/GPIO2, 74880) bir satir yazilir ve her raporla
 * sunucuya gonderilir (updater.c report()).
 */
#pragma once
#include <stdint.h>

typedef struct {
    uint32_t magic;
    uint32_t boot_count;     /* RTC kaydi gecerli oldugundan beri         */
    uint32_t last_reason;    /* esp_reset_reason()                        */
    uint32_t uptime_s;       /* bu calisma (her saniye)                   */
    uint32_t prev_uptime_s;  /* onceki calisma resetlenmeden once kac sn  */
    uint32_t cnt_panic;      /* PANIC + tum watchdog'lar                  */
    uint32_t cnt_sw;
    uint32_t cnt_other;
} esp_rst_rtc_t;

/* app_main'de nvs_flash_init()'ten hemen sonra */
void reset_log_init(void);

uint32_t reset_log_reason(void);        /* bu acilisin sebebi              */
uint32_t reset_log_boots(void);         /* toplam acilis (NVS, kalici)     */
uint32_t reset_log_hist(void);          /* son 8 sebep, her biri 4 bit, en yeni en altta */
uint32_t reset_log_prev_uptime_s(void); /* onceki calismanin suresi (RTC, yoksa NVS'teki son kayit) */
uint32_t reset_log_uptime_s(void);
