/*
 * ota_proto.h - Trusens GD32 <-> CC2640 cerceve protokolu (v1)
 *
 * Bu dosya GD32 bootloader'i, GD32 uygulamasi ve CC2640 tarafinda
 * AYNEN kullanilir. Degisirse uc tarafta da guncellenmeli.
 *
 * Fiziksel katman (degismedi):
 *   GD32 SPI1 master, mod 0, MSB once, ~1.3 MHz. Her bayt icin CS
 *   ayri dusurulup kaldirilir (CC2640 SSI slave geregi).
 *   CC2640 DIO8 (GD32 PA8) = SLAVE_READY: CC2640 80 baytlik SPI
 *   alimini kurdugunda HIGH, alim bitince LOW yapar.
 *
 * Cerceve: her zaman OTA_FRAME_LEN (80) bayt.
 *   [0]      sync   0xA5
 *   [1]      cmd
 *   [2..3]   seq    (little-endian, GD32 her istekte arttirir)
 *   [4..7]   arg    (komuta gore: offset / surum / durum)
 *   [8..9]   len    (data[] icindeki gecerli bayt sayisi, <= 64)
 *   [10..11] rsvd   (0)
 *   [12..75] data[64]
 *   [76..79] crc32  (bayt 0..75 uzerinden, zlib CRC-32, little-endian)
 *
 * Islem (GD32 tarafindan baslatilir):
 *   1) DIO8 HIGH bekle, ISTEK cercevesini gonder.
 *      CC2640 alimi bitince DIO8'i LOW yapar, istegi isler, CEVAP
 *      cercevesini TX tamponuna koyar, yeni alimi kurar, DIO8 HIGH.
 *      (DIO8 en az 50 us LOW kalmali.)
 *   2) DIO8 LOW->HIGH bekle, OTA_CMD_POLL cercevesi gonder; ayni anda
 *      CEVAP okunur. Cevapta cmd = istek|0x80 ve seq = istegin seq'i
 *      olmali; degilse GD32 islemi tekrarlar.
 *   Cevap gerektirmeyen komutlarda (NRF_DATA) 2. adim atlanir.
 *
 * CC2640 kurali: cmd == POLL ise hicbir sey yapma, sadece yeniden kur.
 */
#ifndef OTA_PROTO_H
#define OTA_PROTO_H

#include <stdint.h>

#define OTA_PROTO_VERSION      1U
#define OTA_FRAME_LEN          80U
#define OTA_DATA_MAX           64U
#define OTA_SYNC               0xA5U

/* GD32 -> CC2640 */
#define OTA_CMD_POLL           0x00U  /* 2. adim: sadece cevabi oku         */
#define OTA_CMD_QUERY          0x01U  /* arg=calisan surum, data[0]=kim     */
#define OTA_CMD_READ           0x02U  /* arg=offset, len=istenen (<=64)     */
#define OTA_CMD_RESULT         0x03U  /* arg=durum, data[0..3]=yazilan surum*/
#define OTA_CMD_NRF_DATA       0x10U  /* len=18, data=nRF24 paketi (cevapsiz)*/
#define OTA_CMD_STATE          0x11U  /* len=16, data=cihaz durumu; cevapta bekleyen komut */

/*
 * STATE (0x11), GD32 -> CC2640, ~1 sn'de bir (iki asamali, QUERY gibi):
 *   data[0]  surum (1)
 *   data[1]  guc 0/1
 *   data[2]  hiz: 0 AUTO, 1 WHISPER, 2 HIZ1, 3 HIZ2, 4 TURBO
 *   data[3]  bayrak: b0 gece, b1 tus kilidi, b2 UV acik, b3 UV omru doldu, b4 iyon
 *   data[4]  zamanlayici ayari (saat: 0, 2, 4, 8, 12)
 *   data[5..6] zamanlayici kalan dakika (u16)
 *   data[7]  karbon filtre kalan %, data[8] HEPA %, data[9] UV %
 *   data[10] fan PWM %
 *   data[11..14] ayrildi (0)
 *   data[15] GD32'nin son uyguladigi komut id'si
 * Cevap (0x91), len 4: data[0] komut id (1..255, 0 = komut yok),
 *   data[1] OTA_CTRL_*, data[2] arg, data[3] baglanti (OTA_LINK_*).
 *   CC2640 v102 ve oncesi: len 0 = komut yok, len 3 = baglanti baytsiz. CC2640 ayni komutu GD32 STATE'te
 *   data[15] == id gorene kadar tekrar verir; GD32 ayni id'yi iki kez
 *   uygulamamali.
 */
#define OTA_STATE_LEN          16U
#define OTA_LINK_WIFI          0x01U  /* ESP WiFi agina bagli */
#define OTA_LINK_BLE           0x02U  /* telefon BLE ile bagli */
#define OTA_CTRL_POWER         0x01U  /* arg 0/1 */
#define OTA_CTRL_SPEED         0x02U  /* arg 0..4 */
#define OTA_CTRL_NIGHT         0x03U  /* arg 0/1 */
#define OTA_CTRL_TIMER         0x04U  /* arg saat 0/2/4/8/12 */
#define OTA_CTRL_UV            0x05U  /* arg 0/1 */
#define OTA_CTRL_LOCK          0x06U  /* arg 0/1 */
#define OTA_CTRL_FILTER_RESET  0x07U  /* arg bit0 karbon, bit1 HEPA, bit2 UV */
#define OTA_CTRL_ION           0x08U  /* arg 0/1 */

/* CC2640 -> GD32 cevaplari: istek | 0x80 */
#define OTA_RSP(cmd)           ((uint8_t)((cmd) | 0x80U))

/* QUERY data[0] */
#define OTA_WHO_BOOT           0x00U
#define OTA_WHO_APP            0x01U

/*
 * QUERY cevabi (0x81):
 *   arg      = sunucudaki/ESP'deki GD32 imaj surumu (0 = imaj yok)
 *   data[0..3] = imaj boyutu (bayt)
 *   data[4..7] = imaj CRC32 (zlib)
 *   data[8]    = bayraklar (bit0: imaj hazir, bit1: zorla yukle)
 * READ cevabi (0x82):
 *   arg = offset, len = gecerli bayt, data = imaj verisi
 *   len == 0 -> CC2640 henuz hazir degil (ESP'den bekliyor), tekrar dene
 * RESULT cevabi (0x83): sadece onay.
 */
#define OTA_FLAG_READY         0x01U
#define OTA_FLAG_FORCE         0x02U

/* RESULT arg */
#define OTA_RES_OK             0U
#define OTA_RES_ERR_SIZE       1U
#define OTA_RES_ERR_FLASH      2U
#define OTA_RES_ERR_CRC        3U
#define OTA_RES_ERR_COMM       4U

/* ---------- GD32F330R8 flash yerlesimi (64 KB, 1 KB sayfa) ---------- */
#define GD_FLASH_BASE          0x08000000UL
#define GD_PAGE_SIZE           0x400UL
#define GD_BOOT_BASE           0x08000000UL   /*  8 KB bootloader        */
#define GD_APP_BASE            0x08002000UL   /* 55 KB uygulama          */
#define GD_META_BASE           0x0800FC00UL   /*  1 KB meta (son sayfa)  */
#define GD_APP_MAX_SIZE        (GD_META_BASE - GD_APP_BASE)   /* 56320 */
#define GD_RAM_BASE            0x20000000UL
#define GD_RAM_SIZE            0x2000UL       /* GD32F330R8: 8 KB SRAM   */

#define GD_META_MAGIC          0x31414F54UL   /* "TOA1" */

typedef struct {
    uint32_t magic;
    uint32_t version;
    uint32_t size;
    uint32_t crc32;      /* uygulama imajinin CRC32'si */
    uint32_t meta_crc;   /* ilk 16 baytin CRC32'si     */
} gd_meta_t;

/* zlib uyumlu CRC-32 (poly 0xEDB88320). ESP/sunucu tarafinda
   Python: zlib.crc32(data) & 0xFFFFFFFF */
static inline uint32_t ota_crc32_update(uint32_t crc, const uint8_t *p, uint32_t n)
{
    uint32_t i;
    int b;
    crc = ~crc;
    for(i = 0U; i < n; i++) {
        crc ^= p[i];
        for(b = 0; b < 8; b++) {
            crc = (crc >> 1) ^ (0xEDB88320UL & (0UL - (crc & 1UL)));
        }
    }
    return ~crc;
}

static inline void ota_put32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}

static inline uint32_t ota_get32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

/* cerceve olustur: data NULL olabilir */
static inline void ota_frame_build(uint8_t *f, uint8_t cmd, uint16_t seq,
                                   uint32_t arg, const uint8_t *data, uint16_t len)
{
    uint32_t i;
    for(i = 0U; i < OTA_FRAME_LEN; i++) {
        f[i] = 0U;
    }
    f[0] = OTA_SYNC;
    f[1] = cmd;
    f[2] = (uint8_t)seq;
    f[3] = (uint8_t)(seq >> 8);
    ota_put32(&f[4], arg);
    if(len > OTA_DATA_MAX) {
        len = OTA_DATA_MAX;
    }
    f[8] = (uint8_t)len;
    f[9] = (uint8_t)(len >> 8);
    for(i = 0U; (data != 0) && (i < len); i++) {
        f[12U + i] = data[i];
    }
    ota_put32(&f[76], ota_crc32_update(0U, f, 76U));
}

/* 0 = gecerli */
static inline int ota_frame_check(const uint8_t *f)
{
    if(f[0] != OTA_SYNC) {
        return -1;
    }
    if((uint32_t)(f[8] | ((uint32_t)f[9] << 8)) > OTA_DATA_MAX) {
        return -2;
    }
    if(ota_get32(&f[76]) != ota_crc32_update(0U, f, 76U)) {
        return -3;
    }
    return 0;
}

#define OTA_F_CMD(f)   ((f)[1])
#define OTA_F_SEQ(f)   ((uint16_t)((f)[2] | ((uint16_t)(f)[3] << 8)))
#define OTA_F_ARG(f)   ota_get32(&(f)[4])
#define OTA_F_LEN(f)   ((uint16_t)((f)[8] | ((uint16_t)(f)[9] << 8)))
#define OTA_F_DATA(f)  (&(f)[12])

#endif /* OTA_PROTO_H */
