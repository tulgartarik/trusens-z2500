/*
 * pin.h - Bluetooth PIN ile sahiplenme (bkz. trusens_gatt.h A006)
 *
 * Donanimdan ve RTOS'tan bagimsizdir; uygulama gorevinden cagrilir,
 * masaustunde de test edilir (test/test_pin.c).
 *
 * Sahipsiz cihaza ilk telefon PIN belirler (CLAIM). Sonra her baglantida
 * PIN girilmeden (LOGIN) A006 disindaki hicbir deger okunamaz, yazilamaz.
 * Ust uste PIN_TRIES yanlis denemede PIN_LOCK_MS boyunca hic PIN kabul edilmez;
 * sayac baglanti kopunca sifirlanmaz.
 */
#ifndef PIN_H
#define PIN_H

#include <stdint.h>

#define PIN_LEN             6U
#define PIN_KEY_LEN         16U
#define PIN_NAME_MAX        24U
#define PIN_TRIES           5U
#define PIN_LOCK_MS         60000U

/* A006 yazma: islem u8, uzunluk u8, veri */
#define PIN_OP_CLAIM        1U      /* pin[6] anahtar[16] telefon adi (0..24) */
#define PIN_OP_LOGIN        2U      /* pin[6], istege bagli: anahtar[16] telefon adi */
#define PIN_OP_CHANGE       3U      /* yeni pin[6] anahtar[16] telefon adi */
#define PIN_OP_RESET        4U      /* veri yok */
#define PIN_MSG_MAX         (2U + PIN_LEN + PIN_KEY_LEN + PIN_NAME_MAX)

/* sonuc */
#define PIN_R_OK            0U
#define PIN_R_WRONG         1U
#define PIN_R_LOCKED        2U
#define PIN_R_CLAIMED       3U      /* cihazin zaten sahibi var */
#define PIN_R_UNCLAIMED     4U
#define PIN_R_NOAUTH        5U      /* once LOGIN */
#define PIN_R_FORMAT        6U
#define PIN_R_ESP           7U      /* ESP cevap vermiyor: sifirlama sunucuya iletilemez */
#define PIN_R_FLASH         8U
#define PIN_R_PENDING       0xFFU

/* kalici kayit (BLE SNV) */
#define PIN_REC_LEN         8U

typedef struct {
    uint8_t  claimed;
    uint8_t  pin[PIN_LEN];
    uint8_t  fails;
    uint8_t  locked;
    uint32_t lock_ms;               /* kilidin basladigi an */
} pin_t;

/* yapilacaklar: once kayit, sonra PAIR */
typedef struct {
    uint8_t  result;
    uint8_t  auth;                  /* 1: bu baglanti yetkili, 0: degil, 0xFF: degismedi */
    uint8_t  pair_len;              /* 0: ESP'ye bildirim yok */
    uint8_t  pair[2U + PIN_KEY_LEN + PIN_NAME_MAX];     /* esp_proto.h PAIR payload'u */
} pin_out_t;

/* kaydi yazar; 0 = tamam */
typedef int (*pin_save_t)(const uint8_t *rec);

/* rec NULL ya da gecersizse cihaz sahipsiz */
void    pin_init(pin_t *p, const uint8_t *rec);
/* A006'ya yazilan mesaj. auth: baglanti yetkili mi, esp_ok: ESP cevap veriyor mu */
void    pin_message(pin_t *p, const uint8_t *msg, uint8_t len, uint8_t auth, uint8_t esp_ok,
                    uint32_t now_ms, pin_save_t save, pin_out_t *out);
/* kalan kilit suresi, saniye (0 = kilit yok) */
uint8_t pin_lock_s(pin_t *p, uint32_t now_ms);
uint8_t pin_tries_left(const pin_t *p);

#endif
