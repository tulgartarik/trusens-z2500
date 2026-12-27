/*
 * remote.h - sunucudan gelen uzaktan komutlar ve GD32 cihaz durumu
 *
 * Komut yolu: sunucu cevabi ("cmds") -> sira -> CC2640'in STATE istegine cevap
 * (esp_proto.h 0x21) -> GD32. Sonuc ve durum ayni yoldan geri gelir.
 */
#ifndef REMOTE_H
#define REMOTE_H

#include <stdint.h>
#include <stdbool.h>

/* sensor_start ve cc_uart_start'tan once */
void remote_init(void);
/* GD32 durumu geliyor mu: ancak o zaman sunucudan komut istenir ("cap") */
bool remote_ready(void);
/* cc_uart: STATE istegi (ESP_STATE_REQ_LEN) -> cevap (ESP_STATE_RSP_LEN) */
void remote_on_state(const uint8_t *req, uint8_t *rsp);
#define REMOTE_STATE_LEN 16
/* GD32 durumu (ota_proto.h STATE) taze ise true */
bool remote_state(uint8_t *st);
/* cihazin kendi verdigi komut (haftalik program); sonucu sunucuya gitmez.
   Onceki henuz bitmediyse false */
bool remote_local_cmd(uint8_t cmd, uint8_t arg);
/* sunucunun /sensor, /dev/state, /dev/poll cevabi: komutlar ("cmds"),
   onayli yayin ("seq"), saat ve ayar (schedule.h) */
void remote_on_reply(const char *json);
/* bekleyen sonuc / durum / sorgu varsa sunucuya gonderir (sensor gorevinden) */
void remote_run(void);
/* gonderilecek sonuc ya da durum var */
bool remote_pending(void);

#endif
