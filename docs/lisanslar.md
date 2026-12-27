# Lisanslar, üçüncü taraf kodlar ve depoda olmayanlar

Bu proje için yazılan kod ve belgeler [MIT lisansı](../LICENSE) altındadır. Aşağıdaki üretici dosyaları MIT kapsamında değildir, kendi lisanslarında kalır. Üretici dosyalarında bu proje için yapılan değişiklikler de o dosyanın lisansına tabidir.

## Depodaki üretici kodları

Dosya başlarındaki telif ve lisans metinleri korunmuştur.

| Nerede | Sahibi | Lisans |
|---|---|---|
| `gd32/*/Firmware/GD32F3x0_standard_peripheral`, `CMSIS/GD` ve şablon dosyaları | GigaDevice | BSD 3-Clause |
| `gd32/*/Firmware/CMSIS/core_*.h` | Arm | BSD 3-Clause |
| `gd32/*/gcc_startup`, `ldscripts` | Arm, GigaDevice | Apache 2.0 |
| `cc2640/trusens_cc_ble_ana`: `Application`, `Startup`, `PROFILES`, `Include`, `TOOLS` ve `Trusens/Board.h`, `CC2640R2_LAUNCHXL*` (bir kısmı değiştirildi) | Texas Instruments | BSD 3-Clause |
| `android/TrusensApp/gradlew*`, `gradle/wrapper` | Gradle | Apache 2.0 |

## Depoda olmayanlar

| Ne | Neden | Nereden |
|---|---|---|
| `gatt_uuid.c`, `gatt_uuid.h`, `gattservapp_util.c` | TI lisansı yeniden dağıtıma izin vermiyor | [CC2640R2 SDK 5.30.00.03](https://www.ti.com/tool/SIMPLELINK-CC2640R2-SDK), kopyalama komutu [kurulumda](kurulum.md#cc2640) |
| TI Bluetooth yığını, TI-RTOS, sürücüler | SDK ile gelir | aynı SDK |
| ESP8266 RTOS SDK | Kendi deposu var | [Espressif](https://github.com/espressif/ESP8266_RTOS_SDK) |
| Orijinal uygulamanın logo ve görselleri | Telif hakkı ACCO Brands'e ait görünüyor | [Dosya listesi](../android/TrusensApp/app/src/main/assets/img/README.md) |
| Özel anahtarlar, şifreler | Gizli | [Kendiniz üretin](kendi-sunucum.md) |
| `hex`, `bin`, `apk` | Derlenmiş çıktı | [Derleyin](kurulum.md) |
