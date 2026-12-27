/*
 * updater.h - sunucudan imzali manifest + imaj indirme, ESP'nin kendi OTA'si
 */
#ifndef UPDATER_H
#define UPDATER_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

/* app_main'de, WiFi'dan once: deneme surumu ise acilis sayacini isler,
   3 basarisiz acilistan sonra onceki bolume doner */
void    updater_boot_check(void);
void    updater_start(void);
/* sunucuya durumu hemen bildir (ornegin RESULT geldiginde) */
void    updater_kick(void);
/* guncellemeyi sure dolmadan simdi kontrol et (telefondan onay) */
void    updater_check_now(void);
/* cihazin gordugu en yeni yayin */
uint32_t updater_seq(void);
/* 0 = manifest hic alinmadi, 1 = son deneme basarili, 2 = son deneme hatali */
uint8_t updater_server_state(void);
bool    updater_is_busy(void);

#endif
