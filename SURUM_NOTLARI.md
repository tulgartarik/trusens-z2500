# Sürüm notları

## v1.2.1 - Güvenlik güncellemesi (2026-12-28)

Yalnız ESP8266 (v1 → v2) ve sunucu değişti. GD32, CC2640 ve Android uygulaması aynı.

### Güvenlik
- Sunucunun cihaza verdiği cevaplar artık imzalı (HMAC-SHA256). ESP imzasız, değiştirilmiş ya da eskiden kaydedilmiş cevapları reddeder; araya giren biri cihaza sahte komut gönderemez.
- Telefonun erişim anahtarı ESP'den sunucuya açık değil, şifreli gider.
- Silinen telefonun bekleyen komutları iptal edilir.
- Telefon silinince cihazın bütün davet kodları geçersiz olur; silinen telefon eski bir davetle geri giremez.
- Silinen telefonun açık canlı veri bağlantısı kapanır.

### Düzeltme
- Sunucu geçersiz ölçümleri kaydetmez: eksi VOC, eksi PM ve 1000 µg/m³ üstü PM.

### Test
- Sunucuya 18 yeni güvenlik testi eklendi (toplam 40).

### Güncelleme sırası
1. Önce sunucuyu güncelleyin. ESP v2, eski sunucunun cevaplarını kabul etmez. ESP v1 yeni sunucuyla çalışır.
2. Sonra ESP v2'yi yükleyin.
3. PIN'i sıfırlayıp cihazı uygulamaya yeniden ekleyin; böylece telefonun eski anahtarı da yenilenir.

## v1.1.1 - Ana sürüm (2026-12-27)

Her şeyin kabloyla sıfırdan yüklendiği ilk sürüm.
