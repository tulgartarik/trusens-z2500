# TruSens Z-2500 Custom Firmware

Hava temizleyici için sıfırdan yazılmış, açık kaynaklı yazılım: GD32, CC2640, ESP8266, sunucu ve Android uygulaması. Resmî TruSens/ACCO yazılımı değildir.

Bu depo, TruSens Z-2500 hava temizleyicinin kartındaki **üç yonganın yazılımını**, bunların bağlandığı **sunucuyu** ve cihazı yöneten **Android uygulamasını** içerir. Cihaz hem Bluetooth ile yakından hem de internet üzerinden uzaktan yönetilir ve kendini internetten günceller.

Buradaki sürüm **v1.2.1**'dir: kabloyla sıfırdan yüklenen ana sürüm v1.1.1 üzerine güvenlik güncellemesi ([sürüm notları](SURUM_NOTLARI.md)). Derlenmiş dosya yoktur, kaynak kodun tamamı buradadır.

> Bağımsız bir projedir. TruSens markası ACCO Brands'e aittir, bu projenin ACCO Brands ile bağlantısı yoktur.
> Cihazın içini açmak ve yazılımını değiştirmek garantiyi bitirebilir. **Kartta şebeke gerilimi olabilir: kablo bağlamadan önce fişi çekin.** Kendi sorumluluğunuzda kullanın.

![Sistem şeması](docs/gorseller/sistem.svg)

## Neler yapar

- **Hava ölçümü:** SensorPod'dan AQI, sıcaklık, nem, VOC, PM1, PM2.5 ve PM10 alır, göstergede AQI'yi yazar.
- **Otomatik fan:** AQI 0-50 iken hız 1, 51-99 iken hız 2, 100 ve üstünde turbo.
- **Elle kullanım:** fısıltı, 1, 2, turbo, gece modu, 2/4/8/12 saat zamanlayıcı, UV lamba.
- **Filtre takibi:** ömrü yalnız saatle değil, geçen hava ve havadaki toz miktarıyla hesaplar.
- **Telefon:** canlı değerler, günlük/aylık/yıllık geçmiş, haftalık program, uzaktan komut, güncelleme onayı, cihaz paylaşma.
- **PIN ile sahiplenme:** ilk telefon 6 haneli PIN belirler, PIN'i bilmeyen cihaza erişemez.
- **Güvenli güncelleme:** yayınlar imzalıdır, telefondan onay ister, yarıda kalırsa cihaz bozulmaz.

## Depoda ne var

| Klasör | İçerik | Araç |
|---|---|---|
| [`gd32/trusens_app_ana`](gd32/trusens_app_ana) | GD32 uygulaması: fan, tuşlar, LED, gösterge, ses, filtre, nRF24 alıcısı | GD32 Embedded Builder |
| [`gd32/trusens_boot_ana`](gd32/trusens_boot_ana) | GD32 bootloader | GD32 Embedded Builder |
| [`cc2640/trusens_cc_ble_ana`](cc2640/trusens_cc_ble_ana) | CC2640: Bluetooth, PIN, GD32 ile ESP arasındaki köprü | Code Composer Studio |
| [`cc2640/trusens_cc_boot2`](cc2640/trusens_cc_boot2) | CC2640 bootloader | arm-none-eabi-gcc |
| [`esp8266/trusens_esp_ana`](esp8266/trusens_esp_ana) | ESP8266: WiFi, sunucu bağlantısı, güncelleme, haftalık program | ESP8266 RTOS SDK v3.4 |
| [`sunucu/trusens_sunucu`](sunucu/trusens_sunucu) | Sunucu: FastAPI, SQLite, Docker, nginx | Docker |
| [`android/TrusensApp`](android/TrusensApp) | Telefon uygulaması "Havalandırma Cihazı": Kotlin, Jetpack Compose | Android Studio |
| [`araclar`](araclar) | Kablo dosyası hazırlama, imzalama ve yayınlama betikleri | Python 3 |

## Belgeler

1. [Nasıl çalışır](docs/nasil-calisir.md): veri, komut, sahiplenme ve güncelleme akışları
2. [Donanım](docs/donanim.md): pinler, tuşlar, LED'ler, bağlantılar
3. [Derleme ve kabloyla yükleme](docs/kurulum.md): baştan sona adımlar ve kullanılan araçlar
4. [Kendi sunucum ve anahtarlarım](docs/kendi-sunucum.md): isteğe bağlı
5. [Lisanslar, üçüncü taraf kodlar ve depoda olmayanlar](docs/lisanslar.md)

## Kısaca kurulum

1. Araçları kur, projeleri derle.
2. Üç kablo dosyasını hazırla.
3. Fişi çek, sırayla yükle: **önce ESP8266, sonra CC2640, en son GD32.**
4. Uygulamada **Cihaz ekle**, 6 haneli PIN belirle, WiFi'yi gir.

Kod hazır haliyle projenin sunucusuna bağlanır. Güncelleme imzalarının özel anahtarı depoda yoktur, cihazı kullanmak için gerekmez.

## Durum

- v1.2.1 sunucusu gerçek sunucuda çalışıyor. ESP v2 derlendi ve bilgisayarda gerçek sunucu koduna karşı denendi, gerçek cihazdaki sonucu henüz yazılmadı.
- v1.1.1 kabloyla gerçek cihaza yüklendi. Üç yonganın internetten güncellenmesi önceki sürümlerde gerçek cihazda çalıştı, bu ana sürümde henüz denenmedi.
- Filtre dolma sınırları (HEPA 10 g, karbon 5 g) ve fısıltı hızı geçici değerlerdir.
- İyonlaştırıcı pini bilinmiyor, kodda çıkışı boştur. Telefona bildirim gönderme henüz yazılmadı.

## Lisans

Bu proje için yazılan kod ve belgeler [MIT lisansı](LICENSE) altındadır: serbestçe kullanabilir, değiştirebilir ve paylaşabilirsiniz, telif ve lisans metnini korumanız yeterlidir.

MIT lisansı üretici dosyalarını kapsamaz. Texas Instruments, GigaDevice, Arm ve Gradle dosyaları kendi lisanslarında kalır, bu dosyaların başındaki metinler geçerlidir. Espressif'in SDK'sı depoda yoktur, derlerken kendi lisansıyla ayrıca indirilir. Ayrıntılar: [Lisanslar](docs/lisanslar.md).
