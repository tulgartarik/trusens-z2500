/*
 * bridge.h - GD32 (SPI, ota_proto.h) <-> ESP8266 (UART, esp_proto.h) koprusu
 *
 * Donanimdan ve RTOS'tan bagimsizdir; trusens_cc_app.c tarafindan tek bir
 * gorevden (thread) cagrilir. Masaustunde de test edilir (test/).
 *
 * SPI tarafi hic beklemez: GD32 READ'i onbellekte yoksa hemen len = 0
 * doner ve ilgili 512 baytlik blok ESP'den istenir (GD32 20 ms sonra
 * tekrar sorar). Iki bloklu onbellek sirali okumada bir sonraki blogu
 * onceden getirir.
 */
#ifndef BRIDGE_H
#define BRIDGE_H

#include <stdint.h>
#include "ota_proto.h"
#include "esp_proto.h"
#include "esp_link.h"

#define BRIDGE_BLOCK            256U     /* ESP READ parcasi (BLE: RAM icin 512 yerine 256) */
#if (ESP_READ_RSP_HDR + BRIDGE_BLOCK) > ESP_LINK_PAYLOAD_MAX
#error "BRIDGE_BLOCK ESP alim tamponuna sigmiyor (esp_link.h)"
#endif
#define BRIDGE_INFO_PERIOD_MS   30000U   /* esp_proto: en az 60 sn'de bir */
#define BRIDGE_RSP_TIMEOUT_MS   250U
#define BRIDGE_READ_TIMEOUT_MS  150U    /* 538 bayt ~47 ms; GD32 bir parca icin ~450 ms bekler */
#define BRIDGE_GD_ACTIVE_MS     5000U    /* son GD READ'den sonra "aktarim suruyor" */
#define BRIDGE_NRF_LEN          ESP_SENSOR_DATA_LEN   /* 18 */
#define BRIDGE_WIFI_MAX         98U      /* ssid_len + 32 + pass_len + 64 */
#define BRIDGE_PEND_MAX         BRIDGE_WIFI_MAX
#define BRIDGE_STATUS_PERIOD_MS 10000U   /* ESP STATUS sorgusu */
#define BRIDGE_STATE_PERIOD_MS  5000U    /* ESP STATE: en gec bu aralikla (komut da boyle gelir) */
#define BRIDGE_GD_LIVE_MS       10000U   /* GD32 STATE bu sureden eskiyse "canli degil" */
#define BRIDGE_CTRL_TTL_MS      20000U   /* GD32 uygulamazsa komut duser (sunucudaki 30 sn'den once) */

typedef struct {
    uint32_t version;
    uint32_t size;
    uint32_t crc32;
    uint8_t  flags;
} bridge_rec_t;

typedef struct {
    uint8_t  valid;
    uint32_t version;
    uint32_t base;
    uint16_t len;
    uint8_t  data[BRIDGE_BLOCK];
} bridge_blk_t;

/* ctrl_pending degerleri */
#define CTRL_NONE       0U
#define CTRL_NEW        1U      /* GD32'ye henuz hic verilmedi */
#define CTRL_OFFERED    2U      /* en az bir kez verildi */

typedef struct {
    /* kimlik */
    uint32_t cc_ver;            /* calisan CC2640 uygulama surumu (meta) */

    /* ESP'den son INFO */
    uint8_t      info_ok;       /* en az bir INFO cevabi alindi */
    uint32_t     esp_ver;
    bridge_rec_t cc;
    bridge_rec_t gd;
    uint32_t     last_rsp_ms;   /* ESP'den son cevap zamani */
    uint8_t      id_ok;         /* kimlik alindi (ESP v9+) */
    uint8_t      id[ESP_INFO_ID_LEN];   /* sunucu kimligi (ESP MAC adresi) */

    /* GD32 */
    uint8_t  gd_seen;           /* QUERY geldi mi */
    uint32_t gd_cur;            /* GD32'nin son QUERY arg'i */
    uint32_t gd_last_read_ms;
    uint8_t  gd_reading;

    /* ESP istek makinesi: ayni anda tek istek */
    uint8_t  pend_cmd;          /* 0 = bos */
    uint8_t  pend_seq;
    uint8_t  pend_tries;
    uint32_t pend_ms;
    uint16_t pend_len;
    uint8_t  pend_pl[BRIDGE_PEND_MAX];      /* en uzun istek (WIFI_SET) */
    uint8_t  seq;

    uint8_t  info_due;
    uint32_t last_info_ms;

    uint8_t  result_due;        /* GD32 RESULT'u ESP'ye iletilecek */
    uint8_t  result_status;
    uint32_t result_ver;

    uint8_t  cc_note_due;       /* CC durum kodu (gecis) ESP'ye bir kez: RESULT CC, version 0 */
    uint8_t  cc_note;
    uint32_t cc_max_ver;        /* 0 = sinir yok; > ise kendi guncellemesi yapilmaz */
    uint32_t cc_min_ver;        /* 0 = sinir yok; < ise yapilmaz (BLE: 1, boot2 eskisini kurmaz) */

    uint8_t  fetch_due;         /* ESP'den getirilecek blok */
    uint32_t fetch_base;

    bridge_blk_t blk[2];        /* blok k -> blk[k & 1] */

    esp_rx_t rx;

    /* nRF24 (SensorPod) son paket */
    uint8_t  nrf[BRIDGE_NRF_LEN];
    uint32_t nrf_count;
    uint32_t nrf_sent;          /* ESP'ye gonderilen son paketin nrf_count'u */

    /* GD32 cihaz durumu (OTA_CMD_STATE) ve bekleyen komut */
    uint8_t  gd_state[OTA_STATE_LEN];
    uint32_t gd_state_count;
    uint8_t  ctrl_id;           /* son verilen komut id'si (1..255) */
    uint8_t  ctrl_cmd, ctrl_arg;
    uint8_t  ctrl_pending;      /* CTRL_*: GD32 uygulayana kadar 0 disinda */
    uint32_t ctrl_ms;           /* komutun gelis zamani */
    uint32_t gd_state_ms;       /* son GD32 STATE zamani */

    /* uzaktan komut (ESP STATE cevabi) */
    uint8_t  rem_id;            /* alinan son rid */
    uint8_t  rem_st;            /* ESP_RC_* */
    uint8_t  rem_ctrl;          /* rem_id hangi ctrl_id ile GD32'ye veriliyor */
    uint8_t  state_due;         /* ESP'ye STATE hemen gonderilecek */
    uint32_t last_state_ms;

    /* WiFi bilgisi (BLE'den) -> ESP WIFI_SET */
    uint8_t  wifi_due;
    uint8_t  wifi_len;
    uint8_t  wifi_pl[BRIDGE_WIFI_MAX];
    uint8_t  wifi_result;       /* 0xFF bekliyor, aksi ESP status */
    uint8_t  ble_on;            /* telefon bagli (BLE gorevi yazar) */
    uint32_t wifi_count;        /* tamamlanan WIFI_SET sayisi */

    /* telefon anahtari (BLE PIN) -> ESP PAIR */
    uint8_t  pair_due;
    uint8_t  pair_new;          /* gonderim surerken yenisi geldi */
    uint8_t  pair_len;
    uint8_t  pair_pl[ESP_PAIR_REQ_LEN + ESP_PAIR_NAME_MAX];
    uint8_t  pair_result;       /* 0 bekleyen yok/tamam, 0xFF bekliyor, aksi ESP status */

    /* ESP STATUS */
    uint8_t  esp_wifi, esp_server, esp_busy;
    uint8_t  esp_status_ok;
    uint32_t last_status_ms;

    /* istatistik (CCS Expressions) */
    uint32_t st_spi_frames, st_spi_bad, st_esp_tx, st_esp_rsp, st_esp_timeout;
    uint32_t st_read_hit, st_read_miss;
    uint32_t st_nrf_tx, st_nrf_ok;  /* ESP'ye SENSOR gonderimi / cevabi */
} bridge_t;

void bridge_init(bridge_t *b, uint32_t cc_ver, uint32_t now_ms);
/* durum kodunu ESP'ye RESULT (target CC, version 0) ile bir kez bildir */
void bridge_cc_note(bridge_t *b, uint8_t status);

/*
 * GD32'den gelen 80 baytlik cerceveyi isle. tx'e bir sonraki SPI
 * alimi icin cevap (ya da bos cerceve) yazilir.
 */
void bridge_spi_frame(bridge_t *b, const uint8_t *rx, uint8_t *tx, uint32_t now_ms);

/* UART'tan gelen baytlar */
void bridge_esp_bytes(bridge_t *b, const uint8_t *p, uint32_t n, uint32_t now_ms);

/*
 * ESP'ye gonderilecek bir sey varsa out'a yazar ve uzunlugunu dondurur.
 * out en az ESP_PROTO_HDR_LEN + ESP_SENSOR_REQ_LEN + ESP_PROTO_CRC_LEN
 * bayt olmali.
 */
uint16_t bridge_esp_poll(bridge_t *b, uint8_t *out, uint32_t now_ms);

/* ESP'den NOTIFY ya da DIO13 kenari: INFO'yu hemen sor */
void bridge_notify(bridge_t *b);

/* ESP yeni bir CC2640 imaji sunuyor ve GD32 aktarimi yok: bootloader'a gec */
int bridge_cc_update_wanted(const bridge_t *b, uint32_t now_ms);

/* BLE: WiFi bilgisini ESP'ye gonder (esp_proto WIFI_SET payload'u). 0 = kabul */
int bridge_wifi_set(bridge_t *b, const uint8_t *pl, uint8_t len);

/* BLE: telefon anahtarini ESP'ye gonder (esp_proto PAIR payload'u). ESP'ye henuz
 * iletilmemis ONLY/RESET, sonradan gelen ADD yuzunden kaybolmaz: ADD atlanir,
 * telefon sonraki baglantida anahtarini yeniden yollar. */
void bridge_pair_set(bridge_t *b, const uint8_t *pl, uint8_t len);

/* BLE: GD32'ye komut (OTA_CTRL_*). Yeni komut oncekinin yerine gecer.
 * Sunucudan gelen komut ise bekleyen komut bitince alinir. */
void bridge_ctrl(bridge_t *b, uint8_t cmd, uint8_t arg, uint32_t now_ms);

/* ESP son 120 sn icinde cevap verdi mi */
int bridge_esp_alive(const bridge_t *b, uint32_t now_ms);

#endif /* BRIDGE_H */
