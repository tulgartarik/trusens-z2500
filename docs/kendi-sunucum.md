# Kendi sunucum ve anahtarlarım (isteğe bağlı)

Kod hazır haliyle projenin sunucusuna bağlanır. Kendi sunucunuzu kurarsanız kendi imza anahtarınız olur ve yayınları siz yaparsınız.

## Hangi anahtar nerede

| Anahtar | Ne işe yarar | Açık yarısı | Gizli yarısı |
|---|---|---|---|
| İmza | güncellemelerin sizden geldiğini kanıtlar | ESP `main/ota_pub.pem` ve sunucu `data/ota_pub.pem` | yalnız sizin bilgisayarınızda, `ota_priv.pem` |
| Kayıt | yeni cihazın anahtarını şifreler | ESP `main/enroll_pub.h` | sunucu kendisi üretir, `data/enroll_priv.pem` |

Gizli dosyaları depoya koymayın ve yedekleyin. `ota_priv.pem` kaybolursa cihazlara internetten güncelleme gönderilemez.

## Adımlar

1. **İmza anahtarını üret** (`araclar` klasöründe):
   ```
   py -3 trusens_release.py keygen --priv <gizli klasör>\ota_priv.pem --pub ota_pub.pem
   ```
   `ota_pub.pem` dosyasını ESP projesinin `main` klasörüne ve `sunucu/trusens_sunucu` klasörüne koy.
2. **Sunucuyu kur:** Docker olan bir Ubuntu makinede `sudo bash kurulum.sh`.
3. **Portlar:**

   | Port | Kim için | İnternete açılır mı |
   |---|---|---|
   | 8080 | ev ağı ve yayın yükleme | **Asla** |
   | 8091 | telefonlar, önünde HTTPS sağlayan bir vekil gerekir | yalnız HTTPS üzerinden |
   | 8092 | cihazlar, imzalı istekler | evet |

   `nginx/trusens-genel.conf` ve `kurulum.sh`, HTTPS vekilinin `192.168.1.1` olduğunu varsayar; farklıysa değiştir.
4. **Kayıt anahtarını koda yaz:** `https://<sunucu>/api/kayit-anahtari` cevabındaki `pub` değerini `enroll_pub.h` içine koy.
5. **Adresleri değiştir:**
   - ESP: `sdkconfig.defaults` içinde `CONFIG_TRUSENS_SERVER_URL` (ya da `make menuconfig` > Trusens). Ev ağı adresi `CONFIG_TRUSENS_LAN_URL`.
   - Uygulama: `RemoteApi.kt` içinde `RemoteConfig.BASE`.
   - Yayın betiği: `araclar/yayinla.py` başındaki klasör ve sunucu satırları.
6. **Derle ve paketle:** ilk kurulumda üç yonganın sürümü de 1 olmalı, bunun için ESP'de `make menuconfig` > Trusens sürümünü 1 yap. `kablo_hazirla.bat` kablo dosyalarını ve aynı sürümün sunucu paketini üretir. `ilk_yayin.bat` paketi sunucuya taban sürüm olarak yükler.
7. Üç yongayı [kabloyla yükle](kurulum.md#3-yükleme).

## Yeni sürüm yayınlama

1. Değişen projeyi derle. ESP değiştiyse `menuconfig`'te sürümünü artır.
2. `yayinla.bat`. Değişen yongaları kendisi bulur, imzalar, yükler.
3. Uygulamadan **Onayla ve kur**.

Sunucunun uçları, yönetim komutları ve sınırları: [sunucu README](../sunucu/trusens_sunucu/README.md)
