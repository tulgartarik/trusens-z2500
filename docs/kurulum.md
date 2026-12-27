# Derleme ve kabloyla yükleme

Windows için yazıldı. Örneklerde `<kullanici>` yerine kendi Windows kullanıcı adınızı yazın.

## Gereken kablolar ve programlar

| Yonga | Kablo | Derleme programı | Yükleme programı |
|---|---|---|---|
| ESP8266 | 3,3 V USB-seri çevirici (CP2102 gibi) | MSYS2 (mingw32), xtensa-lx106 GCC 8.4, [ESP8266 RTOS SDK v3.4](https://github.com/espressif/ESP8266_RTOS_SDK) | [Flash Download Tool](https://www.espressif.com/en/support/download/other-tools) |
| CC2640R2F | XDS110 | [Code Composer Studio](https://www.ti.com/tool/CCSTUDIO), [SimpleLink CC2640R2 SDK 5.30.00.03](https://www.ti.com/tool/SIMPLELINK-CC2640R2-SDK) | [SmartRF Flash Programmer 2](https://www.ti.com/tool/FLASH-PROGRAMMER) |
| GD32F330 | ST-LINK/V2 | [GD32 Embedded Builder](https://www.gd32mcu.com/en/download) (1.5.12 ile denendi) | [ST-LINK Utility](https://www.st.com/en/development-tools/stsw-link004.html) |

Ayrıca: CC2640 bootloader'ı için `arm-none-eabi-gcc`, betikler için Python 3 ve `pip install cryptography`, uygulama için [Android Studio](https://developer.android.com/studio).

## 1. Derleme

### GD32
1. `gd32/trusens_boot_ana` ve `gd32/trusens_app_ana` klasörlerini GD32 Embedded Builder workspace'ine kopyala.
2. **File > Import > Existing Projects into Workspace** ile ikisini ekle, ikisini de **Build** et.

Çıktılar: `GD ARM MCU Debug\trusens_boot_ana.bin` ve `trusens_app_ana.bin`.

### CC2640
1. SDK'yı `C:\ti\simplelink_cc2640r2_sdk_5_30_00_03` klasörüne kur.
2. Lisansı nedeniyle depoya konmayan üç dosyayı SDK'dan kopyala (PowerShell, `trusens_cc_ble_ana` klasöründe):

   ```powershell
   $s = "C:\ti\simplelink_cc2640r2_sdk_5_30_00_03\source\ti\blestack"
   Copy-Item "$s\host\gatt_uuid.c", "$s\inc\gatt_uuid.h", "$s\host\gattservapp_util.c" PROFILES\
   ```
3. CCS'de **File > Import Projects** ile SDK'nın `examples\rtos\CC2640R2_LAUNCHXL\blestack\simple_peripheral` örneğini ekle. Buradan `simple_peripheral_cc2640r2lp_stack_library` projesi gerekir.
4. `trusens_cc_ble_ana` projesini ekle, `FlashROM_StackLibrary` ayarıyla **Build** et. Ortak bir `.h` dosyası değiştiyse önce **Clean** yap.
5. Bootloader'ı derle: `cc2640/trusens_cc_boot2` içinde `SDK=<sdk yolu> ./build_boot2.sh`. Çıkan `boot2.bin` dosyasını `araclar` klasörüne kopyala.

### ESP8266
MSYS2 mingw32 penceresinde, SDK v3.4 ve araç zinciri kuruluyken:

```sh
export IDF_PATH=~/esp/ESP8266_RTOS_SDK
cd trusens_esp_ana
make defconfig
make all
```

`-j` kullanma, sessizce eksik derleyebiliyor. SDK'nın Python paketlerinde `pyelftools` hatası çıkarsa `pip install pyelftools==0.27`.

Sunucu adresi `sdkconfig.defaults`, açık anahtarlar `main/ota_pub.pem` ve `main/enroll_pub.h` içindedir. WiFi bilgisi koda yazılmaz, telefondan girilir.

### Android
`android/TrusensApp` klasörünü Android Studio ile aç, **Run**. Ya da `gradlew.bat assembleDebug`.
Orijinal uygulamadan gelen ekran görselleri depoda yoktur, yerleri boş görünür, bkz. [liste](../android/TrusensApp/app/src/main/assets/img/README.md).

## 2. Kablo dosyalarını hazırlama

`araclar` klasöründe (yolları kendine göre düzelt):

```bat
py -3 esp_pack.py  --build C:\msys32\home\<kullanici>\trusens_esp_ana\build --out 1_ESP_v1.bin

py -3 cc_pack.py   --app C:\Users\<kullanici>\workspace_ccstheia\trusens_cc_ble_ana\FlashROM_StackLibrary\trusens_cc_ble_ana.out ^
                   --boot2 boot2.bin --version 1 --out cc

py -3 gd32_pack.py --app "<workspace>\trusens_app_ana\GD ARM MCU Debug\trusens_app_ana.bin" ^
                   --boot "<workspace>\trusens_boot_ana\GD ARM MCU Debug\trusens_boot_ana.bin" --version 1 --out gd
```

Yüklenecek dosyalar: `1_ESP_v1.bin`, `cc\cc_full_v1.hex`, `gd\gd32_full_v1.hex`.

Bunlar imza anahtarı istemez. `kablo_hazirla.bat` aynı işi tek tıkla yapar ama sunucu paketini de imzaladığı için özel anahtar ister; [kendi sunucunu](kendi-sunucum.md) kuranlar içindir.

## 3. Yükleme

**Fişi çek. Sıra önemli: ESP8266, CC2640, GD32.** Üçü de yüklenmeden cihaz kullanılmaz. Bu işlem orijinal yazılımı geri dönüşsüz siler. Hatlarda ölçmeden besleme verme.

### ESP8266
1. USB-seri çeviriciyi ESP'nin RX/TX uçlarına, GPIO0'ı GND'ye bağla. Karta güç ver.
2. Flash Download Tool: ESP8266, `1_ESP_v1.bin`, adres `0x0`, 40 MHz, DIO, DoNotChgBin, 115200.
3. **ERASE**, bitince **START**. Yaklaşık 3-4 dakika sürer.
4. GPIO0'ı ve çeviriciyi **sök**. Takılı kalırsa ESP, CC2640'ı duyamaz.

Bağlanamazsa CC2640 aynı hatta konuşuyor olabilir: önce CC2640'ı sil, sonra yeniden dene.

### CC2640
1. XDS110'u bağla, CCS'yi kapat, SmartRF Flash Programmer 2'yi aç. UniFlash bu dosyayı düzgün yazmadı.
2. `cc_full_v1.hex`; Erase: **All Unprotected Pages**, Program: **Entire Source File**, Verify: **Readback**.
3. Başlat, **Verify OK** gör.

### GD32
ST-LINK Utility penceresi kapalıyken:

```bat
ST-LINK_CLI.exe -c SWD -ME -P gd32_full_v1.hex -V -Rst
```

`-ME` hafızayı tamamen siler.

## 4. İlk açılış

1. Gücü kesip ver. Açılış melodisi çalar, SensorPod açıksa göstergede AQI çıkar (`---` veri yok demektir).
2. Uygulamada **Cihaz ekle**, `Trusens-XXXXXX` cihazını seç, 6 haneli PIN'i belirle ve **not et**.
3. 2,4 GHz WiFi ağını ve şifresini gir.
4. 1-2 dakika içinde Ayarlar'da **Uzaktan erişim açık** yazar.

Cihaz telefonun kendi Bluetooth listesinde görünmez, yalnız uygulama bulur.

## Sorun giderme

| Belirti | Bakılacak yer |
|---|---|
| Göstergede `---` | SensorPod kapalı ya da uzak |
| WiFi'ye bağlanmıyor | Ağ 2,4 GHz mi (5 GHz desteklenmez) |
| Uygulama cihazı bulmuyor | Bluetooth izni; telefonda eski eşleşme kaydı varsa "unut" |
| ESP cevap vermiyor | USB-seri çevirici hâlâ takılı olabilir |
| Yazılımımı değiştirdim, cihaz eskiye döndü | Sunucunun taban sürümü farklı sürüm numarasının üzerine yazılır. Sürümü 1 bırak ya da [kendi sunucunu](kendi-sunucum.md) kur |

## Bilgisayarda testler

```sh
cd cc2640/trusens_cc_ble_ana/test
gcc -I../Trusens -o test_bridge test_bridge.c ../Trusens/bridge.c ../Trusens/esp_link.c && ./test_bridge
gcc -I../Trusens -o test_pin test_pin.c ../Trusens/pin.c && ./test_pin

cd sunucu/trusens_sunucu
pip install -r requirements.txt httpx pytest
PYTHONPATH=. pytest tests

cd araclar
SUNUCU=../sunucu/trusens_sunucu python -m pytest test/test_ana.py
```
