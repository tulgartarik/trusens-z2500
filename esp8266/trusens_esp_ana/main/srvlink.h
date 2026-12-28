/*
 * srvlink.h - Trusens sunucusuyla konusma: adres secimi ve istek imzasi
 *
 * Iki adres var: internet (CONFIG_TRUSENS_SERVER_URL) ve ev agi
 * (CONFIG_TRUSENS_LAN_URL). Cihaz anahtarini kendi uretir ve bir kez kaydeder:
 * once internet, olmazsa ev agi adresinden. Anahtar, sunucunun acik anahtariyla
 * (enroll_pub.h) sifreli gider; duz HTTP'yi dinleyen okuyamaz. Kayit olmadan
 * sunucuya baska istek gitmez (deneme surumu haric: o ev agini imzasiz kullanir).
 * Kayittan sonra her istek HMAC-SHA256 imzalidir ve ust uste 2 hatada diger
 * adrese gecilir. Imzali POST'un cevabi da ayni anahtarla imzali olmali; degilse
 * istek basarisiz sayilir ve cevap islenmez.
 */
#ifndef SRVLINK_H
#define SRVLINK_H

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"
#include "esp_http_client.h"

/* reset_log_init ve wifi_start'tan sonra */
void srv_init(void);
/* yazilim surumu saglam (deneme degil ya da bitti): anahtar kaydina izin ver */
void srv_set_confirmed(void);
/* gerekiyorsa anahtari kaydet. Yalniz guncelleme gorevinden: P-256 yigin ister */
void srv_enroll(void);
bool srv_enrolled(void);
/* POST <sunucu>/<path>; yalniz HTTP 200'de ESP_OK */
esp_err_t srv_post(const char *path, const char *body, int timeout_ms);
/* telefon anahtarini cihaz anahtariyla gizle; n ve ek 33 baytlik, hex (sunucu: pair_key) */
#define SRV_SEAL_LEN 16
bool srv_seal(const uint8_t key[SRV_SEAL_LEN], char *n, char *ek);
/* ayni, cevap govdesini de verir (sonu sifirli; sigmazsa ya da istek imzasizsa bos dizi) */
#define SRV_REPLY_MAX 1024
extern char srv_reply_buf[SRV_REPLY_MAX];    /* yalniz sensor gorevi kullanir */
esp_err_t srv_post_reply(const char *path, const char *body, int timeout_ms, char *out, size_t max);
/* GET <sunucu>/<path>, basliklar okunmus halde; HTTP 200 degilse NULL.
   path tam adres (http://...) ise imzasiz istenir. */
esp_http_client_handle_t srv_get_open(const char *path, int *content_len);
/* manifest alindi ama icerigi gecersiz: bu adresi hatali say */
void srv_report_bad(void);

#endif
