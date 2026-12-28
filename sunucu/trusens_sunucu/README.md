# Trusens sunucusu

FastAPI + SQLite (Docker), önünde nginx. Sunucu: Ubuntu 26.04 (iot-server), kurulum yeri `/opt/trusens`.

- Kurulum / güncelleme: `sudo bash kurulum.sh` (tekrar çalıştırılabilir, `/opt/trusens/data` korunur).
- `http://<sunucu>:8080/trusens/*`: ESP ve yayın yükleme, yalnız ev ağı. Bu portu dışarı yönlendirmeyin.
- `https://trusens.<ad>.keenetic.link/api/*`: telefon uygulaması. Keenetic (KeenDNS web uygulaması, HTTPS sertifikası onda) -> sunucu 8091 (`nginx/trusens-genel.conf`, yalnız /api/). KeenDNS'i asla 8080'e yönlendirmeyin: yayın yükleme internete açılır.
- `http://tulgar.keenetic.pro:8092/trusens/*`: başka ağdaki cihazlar (`nginx/trusens-cihaz.conf`, Keenetic'te TCP 8092 -> sunucu 8092). Yalnız cihaz uçları ve yalnız imzalı istek. Tek imzasız uç ilk kayıttır (`dev/enroll`, yalnız şifreli biçim). Yayın yükleme buradan yapılamaz.
- Yeni cihaz kaydı: ESP v9 anahtarını `data/enroll_priv.pem`'in açık yarısıyla şifreleyip her ağdan kaydeder (`app/enroll.py`; açık yarı `GET /api/kayit-anahtari`, ESP'de `enroll_pub.h`). Kayıtlı anahtar dışarıdan değişmez (409), sıfırlamak için `clear-key`. Kaydolan cihazı telefon bağlanana kadar (`invite`) kimse yönetemez. Yeni cihaz taban yayını alır; `baseline <seq>` ile daha yenisi taban yapılır. Sınırlar: IP başına günde 20 yeni cihaz, telefonsuz en çok 500; telefonsuz cihaz hiç istek göndermezse 1 saat, susarsa 30 gün sonra silinir.
- Canlı ekran: `/trusens/canli`
- Yönetim: `cd /opt/trusens && sudo docker compose exec api python -m app.admin` (`devices`, `invite <id>`, `baseline <seq>`, `clear-key <id>`, `serial <id> <seri no>`, `bozuk`, `kalibrasyon <id> <sıcaklık farkı> [nem farkı]`, `nem-formul <id> <a> <b> <c>`: nem = a*x² + b*x + c, sabit nem farkının yerine geçer, tepe noktasından sonra sabit kalır)
- Yayın yükleme (PC'den): `yayinla.bat` (`tools/yayinla.py`). Değişen işlemcileri bulur, imzalı tek paketi (`trusens_v<CC2640>.<ESP>.<GD32>.bin`: manifest + imza + 3 yazılım + not, zip) `POST /trusens/paket` ile yükler. Eski `sunucuya_yukle.py` + `/trusens/publish` da çalışır. İlk yüklenen yayın taban sürümdür (onaysız verilir), sonrakiler telefondan onay bekler.
- Yedek: `/opt/trusens/data` klasörü.
- Test: `pip install -r requirements.txt httpx pytest && PYTHONPATH=. pytest tests` (yayın aracı testi ota kaynaklarını ister: `TRUSENS_OTA=...`)

## ESP'nin (yeni sürümde) yapacakları
- `/sensor`, `/dev/poll`, `/dev/state` gövdesine `"cap":1` koyar; cevap `{"ok":1,"cmds":[{"id":7,"c":2,"a":4}]}`. `c` = OTA_CTRL_*, `c`=0xF0 "şimdi güncelleme kontrol et". `cap` göndermeyen ESP'ye komut verilmez, uygulama 409 alır. Yayın varsa cevapta cihaza verilen yayının `"seq"` değeri de bulunur; ESP v6 bu sayı büyüyünce manifesti hemen kontrol eder (GD32 bağlantısı kopukken de).
- `POST /dev/cmd_result {"id","cmd","status":0,"state":"<16 bayt hex>"}`; `POST /dev/state {"id","state"}`.
- Komut 30 sn içinde işlenmezse düşer; cevapsız komut 3 sn'de bir yeniden verilir, ESP aynı `id`'yi bir kez uygular. GD32'ye giden kimlik 1 bayt: `id & 0xFF`.
- `POST /dev/enroll {"id","key":"<32 bayt hex>"}` (v8 ve öncesi, yalnız ev ağı) ya da `{"id","epk","ct","mac"}` (v9, `app/enroll.py`) bir kez. Sonra her POST: `X-Trusens-Ctr` (hep artan, reset sonrası da), `X-Trusens-Sig` = hex HMAC-SHA256(anahtar, `POST\n<yol>\n<ctr>\n<gövde>`). GET isteklerinde ayrıca `X-Trusens-Id`, gövde boş, yol sorgusuz. İstekler sırayla gönderilmeli.
- Cevap imzası: imzalı her POST'un cevabında `X-Trusens-RSig` = hex HMAC-SHA256(anahtar, `R\n<yol>\n<isteğin ctr'si>\n<durum>\n<gövde>`). ESP v2 imzasız ya da yanlış imzalı cevabı yok sayar.
- `POST /dev/pair {"id","n":"<16 bayt hex>","ek","name","only"}` (ESP v2; `ek` = telefon anahtarı XOR HMAC(cihaz anahtarı, `trusens-pair-key` n) ilk 16 bayt) ya da eski biçim `{"id","key":"<16 bayt hex>","name","only"}`, ve `POST /dev/reset {"id"}` yalnız imzalı kabul edilir.
  Telefon Bluetooth PIN'iyle yetki alınca cihaz `pair` yollar; `key`, telefonun Bearer anahtarıdır. `only: true`
  (PIN belirlendi ya da değişti) diğer telefonları ve davetleri siler. `reset` (PIN sıfırlandı) hepsini siler.

## Telefon API'si
`Authorization: Bearer <anahtar>`. Uçlar: `/api/share/redeem`, `/api/phones/me[/push]`, `/api/devices/{id}/` altında `state`, `telemetry?from&to&step` (nokta: ortalamalar + `aqi/temp/hum` `Min`/`Max`; `step` ≥ 3600 ya da 90 günden eski aralık 400 gün saklanan saatlik özetten), `live` (SSE: sensor, state, command, update), `commands`, `updates[/{seq}/approve|postpone]`, `share`, `phones`, `name`, sunucunun verdiği sıcaklık ve nem kalibrasyonludur (`state.calib`: `tempOffset`, `humOffset`, `humPoly` [a,b,c] ya da null, varsa `humOffset` yerine kullanılır; ham değer `tempRaw`/`humRaw`), `schedule` (GET/PUT: `enabled`, `week` 84 hex, `modes` 336 hex (yarım saat başına 0 ya da 1 + hız + 5*uv), `tz`, `utcOffsetMin`; `applied` = cihaz aldı). Zamanlar saniye, yalnız `sensor.t` milisaniye.

Henüz yok: FCM ile bildirim gönderme (belirteç ve eşik yalnız kaydedilir).
