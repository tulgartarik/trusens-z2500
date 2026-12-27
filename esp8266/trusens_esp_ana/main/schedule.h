/*
 * schedule.h - haftalik calisma programi ve saat
 *
 * Sunucu cevabi: "t" unix saniye; "cfg" {"v","en","w","off"} yalniz
 * istekteki "sv" (schedule_version) sunucudakinden farkliysa gelir.
 *   v   ayarin surumu, sifir olmaz         en  program acik mi (0/1)
 *   w   84 hex: 7 gun (Pazartesi = 0) x 48 yarim saat, gun basina 6 bayt, LSB once;
 *       1 = cihaz calisir                  off yerel saat - UTC, dakika (yaz saati dahil)
 *
 *   m   aralik ayarlari, hic yoksa gelmez: 336 hex, her yarim saat bir hane;
 *       0 = hiz ve UV'ye dokunma, yoksa 1 + hiz (0..4, OTA_CTRL_SPEED) + 5 * uv (0/1)
 * "m" ancak istekte "sm":1 varsa gonderilir (SRV_REPLY_MAX'i kucuk eski surumler icin).
 *
 * Aralik basinda once guc, sonra hiz, sonra UV; her biri uygulandigi GD32 durumunda
 * gorulunce sonrakine gecilir. Komut yalniz istenen durum degisince verilir: elle yapilan degisiklik bir
 * sonraki sinira kadar gecerlidir. Sunucuya 5 dakika ulasilamazsa program durur ve
 * cihaz oldugu durumda kalir; baglanti gelince bir sonraki sinirdan devam eder.
 */
#ifndef SCHEDULE_H
#define SCHEDULE_H

#include <stdint.h>
#include "cJSON.h"

/* nvs_flash_init'ten sonra */
void schedule_init(void);
/* eldeki ayarin surumu, 0 = hic yok */
uint32_t schedule_version(void);
/* sunucu cevabi (sensor gorevi) */
void schedule_on_reply(const cJSON *root);
/* sinir gecildiyse ac/kapat komutunu ver (sensor gorevi, sik cagrilir) */
void schedule_run(void);

#endif
