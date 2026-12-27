/*
 * trusens_gatt.h - Trusens BLE GATT servisi
 *
 * Servis UUID: F000A000-0451-4000-B000-000000000000 (TI taban UUID'si)
 *
 *   A001 SENSOR  okuma + bildirim, 20 bayt (MTU 23'te tek bildirime sigar):
 *        count u16 LE (CC2640'in aldigi SensorPod paketi sayacinin alt 16 biti),
 *        ham nRF paketi 18 bayt = 9 x u16 LE: AQI, bos, sicaklik C (int16),
 *        nem %, VOC, PM1, PM2.5, PM10, bos
 *   A002 STATE   okuma + bildirim, 16 bayt: GD32 cihaz durumu
 *        (ota_proto.h OTA_CMD_STATE data[] ile ayni). GD32 henuz
 *        gondermediyse hepsi 0.
 *   A003 STATUS  okuma, 24 bayt:
 *        [0..3] CC surumu, [4..7] GD32 surumu (0xFFFFFFFF bilinmiyor),
 *        [8..11] ESP surumu, [12] bayrak (TG_ST_*), [13] son WiFi sonucu
 *        (0 tamam, 0xFF yok/bekliyor, diger ESP_ST_*),
 *        [14] son eslesme hatasi (SMP kodu, 0 yok), [15] gorulen en az bos heap / 16,
 *        [16..19] calisma suresi (sn), [20..21] kopru gorevi en cok
 *        kullanilan yigin, [22..23] uygulama gorevi en cok kullanilan yigin (bayt)
 *   A004 WIFI    yazma (uzun yazma destekli), en fazla 98 bayt:
 *        ssid_len u8, ssid, pass_len u8, pass  (esp_proto.h WIFI_SET)
 *   A005 CTRL    yazma, 2 bayt: komut (OTA_CTRL_*), arg
 *   A006 PIN     okuma, 16 bayt (PIN girilmeden okunabilen tek deger):
 *        [0] 1 cihazin sahibi var, [1] 1 bu baglanti yetkili,
 *        [2] son islemin sonucu (pin.h PIN_R_*, 0xFF suruyor), [3] kalan deneme,
 *        [4] kilidin bitmesine kalan sure (sn), [5] telefon anahtarinin ESP'ye
 *        iletimi (0 tamam, 0xFF suruyor, diger ESP_ST_*), [6] 1 kimlik biliniyor,
 *        [7..12] sunucu kimligi (yalniz yetkiliye), [13..15] 0
 *                yazma (uzun yazma destekli), en fazla PIN_MSG_MAX bayt: pin.h PIN_OP_*
 *
 * A001-A005 yalniz PIN'le yetki almis baglantiya aciktir; digerlerine
 * ATT_ERR_INSUFFICIENT_AUTHOR (0x08) doner ve bildirim gitmez.
 */
#ifndef TRUSENS_GATT_H
#define TRUSENS_GATT_H

#include <stdint.h>

#define TG_SERV_UUID        0xA000
#define TG_SENSOR_UUID      0xA001
#define TG_STATE_UUID       0xA002
#define TG_STATUS_UUID      0xA003
#define TG_WIFI_UUID        0xA004
#define TG_CTRL_UUID        0xA005

#define TG_PIN_UUID         0xA006

#define TG_SENSOR_LEN       20
#define TG_STATE_LEN        16
#define TG_STATUS_LEN       24
#define TG_WIFI_MAX         98
#define TG_CTRL_LEN         2
#define TG_PIN_ST_LEN       16

/* parametreler (TrusensGatt_set / uygulama geri cagirmasi) */
#define TG_SENSOR           0
#define TG_STATE            1
#define TG_STATUS           2
#define TG_WIFI             3
#define TG_CTRL             4
#define TG_PIN              5

/* STATUS[12] bayraklari */
#define TG_ST_ESP_ALIVE     0x01
#define TG_ST_GD_SEEN       0x02
#define TG_ST_WIFI_OK       0x04
#define TG_ST_SERVER_OK     0x08
#define TG_ST_ESP_BUSY      0x10
#define TG_ST_LF_XOSC       0x20
#define TG_ST_CTRL_PENDING  0x40

/* Yazilabilir karakteristik degisti: stack gorevinden cagrilir, uygulama
 * kuyruga koyup kendi gorevinde TrusensGatt_get ile okumali. */
typedef void (*tgChange_t)(uint8_t param);

int  TrusensGatt_addService(tgChange_t cb);
/* SENSOR / STATE / STATUS degerini guncelle (bildirim acik ise gonderir) */
int  TrusensGatt_set(uint8_t param, uint8_t len, const void *value);
/* Baglanti kuruldu ya da koptu: yetkiyi kaldir. Rol geri cagirmasindan dogrudan
 * cagrilir ki yeni baglanti eskisinin yetkisini devralmasin. */
void TrusensGatt_linkChanged(void);
uint8_t TrusensGatt_authorized(void);
/* Bekleyen PIN mesaji, yoksa NULL. Sonra TrusensGatt_pinDone cagrilir;
 * auth (0/1, 0xFF degistirme) yalniz mesaji yollayan baglanti hala aciksa uygulanir. */
const uint8_t *TrusensGatt_pinTake(uint8_t *len);
void TrusensGatt_pinDone(uint8_t result, uint8_t auth);
/* WIFI / CTRL son yazilan degeri al; uzunluk doner */
uint8_t TrusensGatt_get(uint8_t param, void *out);

#endif
