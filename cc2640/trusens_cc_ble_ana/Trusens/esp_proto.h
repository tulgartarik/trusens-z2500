/*
 * esp_proto.h - Trusens ESP8266 <-> CC2640 UART protokolu (v1)
 *
 * Bu dosya ESP8266 ve CC2640 tarafinda AYNEN kullanilir.
 * Degisirse iki tarafta da guncellenmeli.
 *
 * Fiziksel katman:
 *   ESP8266 UART0 GPIO1 (TX)  -> CC2640 DIO0 (RX)
 *   ESP8266 UART0 GPIO3 (RX)  <- CC2640 DIO1 (TX)
 *   ESP8266 GPIO16 (XPD_DCDC) -> CC2640 DIO13 (uyandirma, bosta LOW)
 *   115200 8N1, akis kontrolu yok (ESP_PROTO_BAUD).
 *   ESP loglari UART1'e (GPIO2, sadece TX) yonlendirilir. Ancak ESP
 *   ROM'u resetten sonra UART0'a 74880 baud ile kisa bir metin basar;
 *   CC2640 bu copu sync + CRC ile ayiklamalidir.
 *
 * Cerceve:
 *   [0]      0x55  sync0
 *   [1]      0xAA  sync1
 *   [2]      cmd
 *   [3]      seq   (istegi gonderen arttirir; cevap ayni seq'i tasir)
 *   [4..5]   len   payload uzunlugu, little-endian, <= ESP_PROTO_PAYLOAD_MAX
 *   [6..]    payload
 *   [6+len]  crc32 (4 bayt LE) - bayt 2 .. 6+len-1 uzerinden, zlib CRC-32
 *            (ota_proto.h'deki ota_crc32_update ile ayni)
 *   Cok baytli tum alanlar little-endian.
 *
 * Kim baslatir:
 *   Istekleri (0x01..0x3F) her zaman CC2640 gonderir, ESP cevaplar
 *   (cmd | 0x80, ayni seq). ESP 200 ms icinde cevap verir; gelmezse
 *   CC2640 ayni istegi tekrarlar (READ tekrarlanabilir/idempotent).
 *   ESP'nin kendiliginden gonderdigi tek cerceve EVT_NOTIFY (0x40):
 *   ESP once GPIO16'yi HIGH yapar, 5 ms bekler, cerceveyi gonderir,
 *   sonra GPIO16'yi LOW yapar. CC2640 DIO13 yukselen kenarinda uyanir
 *   ve UART alimini acar. NOTIFY'a cevap verilmez; CC2640 INFO gonderir.
 *   CC2640 NOTIFY'i kacirsa bile en az 60 sn'de bir INFO gondermelidir.
 */
#ifndef ESP_PROTO_H
#define ESP_PROTO_H

#include <stdint.h>

#define ESP_PROTO_VERSION       1U
#define ESP_PROTO_BAUD          115200U
#define ESP_PROTO_SYNC0         0x55U
#define ESP_PROTO_SYNC1         0xAAU
#define ESP_PROTO_HDR_LEN       6U
#define ESP_PROTO_CRC_LEN       4U
#define ESP_PROTO_PAYLOAD_MAX   528U          /* READ cevabi: 8 + 512 veri */
#define ESP_PROTO_READ_MAX      512U          /* READ basina en fazla veri */
#define ESP_PROTO_FRAME_MAX     (ESP_PROTO_HDR_LEN + ESP_PROTO_PAYLOAD_MAX + ESP_PROTO_CRC_LEN)
#define ESP_PROTO_RSP(cmd)      ((uint8_t)((cmd) | 0x80U))

/* Hedefler */
#define ESP_TGT_CC2640          1U
#define ESP_TGT_GD32            2U

/* ---------------- CC2640 -> ESP istekleri ---------------- */

/*
 * INFO (0x01): durum bildir, sunulan imajlari ogren.
 *   istek  payload (9): who u8 (0=CC boot, 1=CC app),
 *                       cc_ver u32 (calisan CC2640 surumu, 0=yok/bozuk),
 *                       gd_ver u32 (GD32'nin son QUERY arg'i: 0 = GD32 uygulamasi
 *                               bozuk, 0xFFFFFFFF = GD32'den henuz QUERY gelmedi)
 *   cevap  payload (31): proto u8, esp_ver u32,
 *                        cc kaydi (13), gd kaydi (13)
 *                        ESP v9+: ardindan ESP'nin WiFi MAC adresi (6), yani
 *                        sunucudaki cihaz kimligi. CC2640 Bluetooth adini bunun
 *                        son 3 baytindan uretir. Eski CC2640 fazlasini okumaz.
 *   kayit (13): version u32, size u32, crc32 u32, flags u8
 *     flags bit0 READY: bu imaj yuklenmeli (version calisandan farkli
 *                       ya da FORCE)
 *     flags bit1 FORCE: ayni surum olsa da yukle
 *   GD kaydi dogrudan GD32 QUERY cevabina (ota_proto.h 0x81) konabilir.
 *   ESP, CC2640 guncellemesi bekliyorken GD kaydinda READY vermez:
 *   once CC2640 guncellenir, sonra GD32.
 */
#define ESP_CMD_INFO            0x01U

/*
 * READ (0x02): imaj parcasi oku.
 *   istek  payload (11): target u8, version u32, offset u32, len u16 (<=512)
 *   cevap  payload (8+n): status u8, target u8, offset u32, len u16, data[n]
 *   version, INFO'da alinan surum olmali. ESP o surumu artik sunmuyorsa
 *   status = ESP_ST_NO_IMAGE doner; CC2640 INFO'yu yeniden sormali.
 */
#define ESP_CMD_READ            0x02U

/*
 * RESULT (0x03): guncelleme sonucu.
 *   istek  payload (6): target u8, status u8 (ota_proto.h OTA_RES_*),
 *                       version u32 (yazilmaya calisilan surum)
 *   cevap  payload (1): status u8 (ESP_ST_OK)
 *   ESP ayni surum icin 3 hatadan sonra onceki surumu sunar.
 */
#define ESP_CMD_RESULT          0x03U

/*
 * WIFI_SET (0x04): WiFi bilgisi (ornegin telefondan BLE ile gelen).
 *   istek  payload: ssid_len u8, ssid[ssid_len] (<=32),
 *                   pass_len u8, pass[pass_len] (<=64)
 *   cevap  payload (1): status u8. ESP NVS'e yazar ve yeniden baglanir.
 */
#define ESP_CMD_WIFI_SET        0x04U

/*
 * STATUS (0x05): ESP durumunu sor.
 *   istek  payload (0)
 *   cevap  payload (4): wifi u8 (0 yok, 1 bagli), server u8 (son manifest
 *                       0 hic, 1 ok, 2 hata), busy u8 (1 indiriyor),
 *                       rsvd u8
 */
#define ESP_CMD_STATUS          0x05U

/* 0x20..0x3F uygulama verisi icin ayrildi (sunucu <-> cihaz komutlari) */

/*
 * SENSOR (0x20): SensorPod (nRF24) paketi, CC2640 -> ESP.
 *   istek  payload (22): count u32 (CC2640'in aldigi paket sayaci),
 *                        data[18] (GD32'den gelen ham nRF24 paketi:
 *                        9 x u16 LE: AQI, bos, sicaklik C (int16), nem %,
 *                        VOC, PM1, PM2.5, PM10, bos)
 *   cevap  payload (1): status u8 (ESP_ST_OK)
 *   CC2640 her yeni paketi bir kez gonderir, tekrarlamaz (cevap gelmezse
 *   bir sonraki paket gider). ESP veriyi <sunucu>/sensor adresine POST
 *   eder. Eski ESP yazilimi bu komuta ESP_ST_BAD_REQ doner (zararsiz).
 */
#define ESP_CMD_SENSOR          0x20U

/*
 * STATE (0x21): GD32 cihaz durumu ve uzaktan komut, CC2640 -> ESP.
 *   istek  payload (20): flags u8 (bit0: GD32 son 10 sn icinde STATE gonderdi),
 *                        rid u8   (alinan son uzaktan komutun kimligi, 0 = yok),
 *                        rst u8   (rid'in sonucu, ESP_RC_*),
 *                        rsvd u8,
 *                        state[16] (ota_proto.h OTA_CMD_STATE data[] aynen)
 *   cevap  payload (4): status u8, rid u8 (0 = bekleyen komut yok),
 *                       cmd u8 (OTA_CTRL_*), arg u8
 *   CC2640 durum degisince, NOTIFY gelince, komut sonuclaninca ve en az 5 sn'de
 *   bir gonderir. ESP, sonucu gelene kadar ayni komutu ayni rid ile verir;
 *   CC2640 ayni rid'i bir kez uygular. Yeni rid = istekteki rid + 1 (0 atlanir),
 *   boylece iki taraftan biri yeniden baslasa da kimlik cakismaz.
 *   Eski ESP yazilimi ESP_ST_BAD_REQ doner (zararsiz).
 */
#define ESP_CMD_STATE           0x21U
#define ESP_STATE_F_GD_LIVE     0x01U
#define ESP_RC_WAIT             0U      /* GD32 henuz uygulamadi */
#define ESP_RC_DONE             1U
#define ESP_RC_FAIL             2U      /* zaman asimi ya da yerine baska komut geldi */

/*
 * PAIR (0x22): Bluetooth PIN'iyle yetki alan telefonun uzaktan erisimi, CC2640 -> ESP.
 *   istek  payload (18+n): op u8 (ESP_PAIR_*), key[16] (telefonun urettigi anahtar),
 *                          name_len u8 (<=24), name[n] (telefon adi)
 *   cevap  payload (1): status u8. ESP istegi NVS'e yazinca OK doner; sunucuya WiFi ve
 *   cihaz kaydi olunca bildirir (dev/pair, dev/reset). Ayni istek yinelenebilir.
 */
#define ESP_CMD_PAIR            0x22U
#define ESP_PAIR_ADD            1U      /* bu telefonu ekle */
#define ESP_PAIR_ONLY           2U      /* yalniz bu telefon kalsin */
#define ESP_PAIR_RESET          3U      /* butun telefonlari sil (key ve name bos) */
#define ESP_PAIR_KEY_LEN        16U
#define ESP_PAIR_NAME_MAX       24U
#define ESP_PAIR_REQ_LEN        18U     /* ad haric */

/* ---------------- ESP -> CC2640 olaylari ---------------- */
#define ESP_EVT_NOTIFY          0x40U   /* payload (0): INFO gonder */

/* Cevap status kodlari */
#define ESP_ST_OK               0U
#define ESP_ST_NO_IMAGE         1U
#define ESP_ST_RANGE            2U
#define ESP_ST_BAD_REQ          3U
#define ESP_ST_BUSY             4U

#define ESP_FLAG_READY          0x01U
#define ESP_FLAG_FORCE          0x02U

#define ESP_VER_UNKNOWN         0xFFFFFFFFUL
#define ESP_INFO_REQ_LEN        9U
#define ESP_INFO_RSP_LEN        31U          /* en az; ESP v9+ sonuna kimlik ekler */
#define ESP_INFO_ID_LEN         6U
#define ESP_READ_REQ_LEN        11U
#define ESP_READ_RSP_HDR        8U
#define ESP_RESULT_REQ_LEN      6U
#define ESP_SENSOR_REQ_LEN      22U
#define ESP_SENSOR_DATA_LEN     18U
#define ESP_STATE_REQ_LEN       20U
#define ESP_STATE_RSP_LEN       4U

#endif /* ESP_PROTO_H */
