# Nasıl çalışır

## Kim ne yapar

![Sistem](gorseller/sistem.svg)

| Parça | Görevi |
|---|---|
| **SensorPod** | Ayrı duran sensör. Ölçümü nRF24 radyosuyla 18 baytlık paket olarak yollar. |
| **GD32F330R8T6** | Cihazın beyni. Fan, UV, tuşlar, LED'ler, gösterge, ses ve filtre sayaçları buradadır. İnternet olmasa da cihaz tam çalışır. |
| **CC2640R2F** | Bluetooth ve köprü. GD32'yi, ESP8266'yı ve yakındaki telefonu birbirine bağlar, PIN'i denetler. |
| **ESP8266** | WiFi. Ölçümü sunucuya yollar, komutları alır, haftalık programı uygular, güncellemeleri indirip saklar. |
| **Sunucu** | Geçmişi tutar, telefonun komutunu cihaza iletir, imzalı yayınları dağıtır. |
| **Telefon** | Yakında Bluetooth, uzakta HTTPS kullanır. |

## Ölçüm ve komut

![Veri akışı](gorseller/veri_akisi.svg)

- GD32, SensorPod'dan gelen her paketi okur, CC2640'a **saniyede bir** en güncelini verir.
- Cihaz sunucuya kendisi bağlanır; evdeki modemde port açmak gerekmez. Komut, cihazın bir sonraki isteğinin cevabında gelir.
- Her komutun kimliği vardır. Hat kesilip komut yinelense bile bir kez uygulanır. 30 saniyede işlenmeyen komut düşer.
- Durum LED'i SensorPod'u gösterir: son 3 saniyede paket geldiyse yanar.

### SensorPod paketi (18 bayt, küçük uçlu)

| Bayt | Alan | | Bayt | Alan |
|---|---|---|---|---|
| 0-1 | AQI | | 10-11 | PM1 (µg/m³) |
| 2-3 | boş | | 12-13 | PM2.5 |
| 4-5 | sıcaklık (°C, işaretli) | | 14-15 | PM10 |
| 6-7 | nem (%) | | 16-17 | boş |
| 8-9 | VOC | | | |

## Sahiplenme ve PIN

![Sahiplenme](gorseller/sahiplenme.svg)

- Yeni cihaz **sahipsizdir**; ilk bağlanan telefon PIN'i belirler. Sonraki telefonlar aynı PIN'i girer.
- PIN girilmeden ölçüm, durum, WiFi ve komut özelliklerinin hiçbiri okunamaz ya da yazılamaz.
- 5 yanlış denemede 60 saniye kilitlenir. PIN girmeyen bağlantı 120 saniyede kesilir.
- Cihaz Bluetooth'ta adını yayınlamaz; uygulama onu servis numarasından tanır ve `Trusens-XXXXXX` (WiFi MAC adresinin son 6 hanesi) diye gösterir.
- PIN değişince diğer telefonların uzaktan erişimi kapanır, yeni PIN'i girmeleri gerekir.
- Unutulan PIN'in tek çözümü CC2640'ı kabloyla yeniden yüklemektir.

### Bluetooth servisi

Servis: `F000A000-0451-4000-B000-000000000000`

| Özellik | İş | İçerik |
|---|---|---|
| A001 | oku, bildirim | ölçüm (20 bayt) |
| A002 | oku, bildirim | cihaz durumu (16 bayt) |
| A003 | oku | sürümler ve tanılama (24 bayt) |
| A004 | yaz | WiFi adı ve şifresi |
| A005 | yaz | komut + değer (2 bayt) |
| A006 | oku, yaz | PIN işlemleri |

Ayrıntı: [`trusens_gatt.h`](../cc2640/trusens_cc_ble_ana/Trusens/trusens_gatt.h), [`pin.h`](../cc2640/trusens_cc_ble_ana/Trusens/pin.h)

## Yongalar arası hatlar

| Hat | Biçim | Tanım dosyası |
|---|---|---|
| GD32 ↔ CC2640 | SPI, mod 1, yaklaşık 1,3 MHz, DMA. Sabit 80 baytlık çerçeve, CRC32. GD32 başlatır, CC2640 hazır olunca DIO8'i yükseltir. | [`ota_proto.h`](../gd32/trusens_app_ana/inc/ota_proto.h) |
| CC2640 ↔ ESP8266 | UART 115200. `55 AA` ile başlayan çerçeve, CRC32. CC2640 sorar, ESP cevaplar. | [`esp_proto.h`](../esp8266/trusens_esp_ana/main/esp_proto.h) |
| ESP8266 ↔ sunucu | HTTP + JSON. Her istek ve sunucunun POST cevapları cihaz anahtarıyla HMAC-SHA256 imzalı, sayaç eski isteğin ve cevabın tekrarını engeller. | [sunucu README](../sunucu/trusens_sunucu/README.md) |
| Telefon ↔ sunucu | HTTPS + JSON, canlı veri için SSE. | aynı |

`ota_proto.h` içindeki "mod 0, her baytta CS kalkar" açıklaması eski sürümden kalmadır. Bu sürümde mod 1 kullanılır ve CS 80 bayt boyunca LOW kalır.

## İnternetten güncelleme

![Güncelleme](gorseller/guncelleme.svg)

- Sürüm numarası `CC2640.ESP.GD32` biçimindedir. v1.1.1, üç yonganın da 1. sürümde olduğunu söyler.
- ESP, yayın listesinin imzasını (ECDSA P-256) gömülü açık anahtarla doğrular; eski yayın yeniden oynatılamaz.
- Kurulum sırası: ESP kendini günceller, sonra CC2640, sonra GD32.
- Sunucudaki **taban sürüm** yeni cihaza onaysız verilir. Sonraki sürümler telefondan **Onayla ve kur** ister.
- Aynı sürüm 3 kez kurulamazsa ESP önceki sürümü sunar.

## Hafıza yerleşimi

![Hafıza](gorseller/hafiza.svg)
