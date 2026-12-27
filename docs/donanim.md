# Donanım

Cihaz: TruSens Z-2500. Pinler kart üzerinde ölçülerek çıkarıldı.

![Bağlantılar](gorseller/baglantilar.svg)

## GD32F330R8T6 çıkışları

| İşlev | Pin | Not |
|---|---|---|
| Fan açma | PF5 | aktif yüksek |
| Fan hızı | PA4 | TIMER13_CH0, 20 kHz PWM |
| UV lamba | PB2 | aktif yüksek |
| Buzzer sesi | PB5 | TIMER2_CH1 PWM |
| Buzzer açma | PB1 | aktif yüksek |
| Gösterge (SM1628C, TM1628 uyumlu) | PB6 STB, PB3 CLK, PB4 DIO | 3 hane + durum LED'i |

Fan PWM oranı: fısıltı %20, hız 1 %33, hız 2 %66, turbo %100. Fan fısıltı hızından başlar ve 20 ms'de %1 hızlanır.

## Tuşlar

Holtek BS818A-2 dokunmatik entegre: **PF6** CLK, **PF7** DATA. Tuş durumu değişince DATA düşer, GD32 16 biti saatle okur (0-7 tuşlar, 8-11 sağlama, 12-15 sabit `1010`).

| Kanal | Tuş | İşi |
|---|---|---|
| Key1, Key2 | - | kullanılmıyor |
| Key3 | Filtre reset | 3 saniye basılı tutunca dolan filtrenin sayacını sıfırlar |
| Key4 | UV | lambayı açar, kapatır |
| Key5 | Zamanlayıcı | kapalı → 2 → 4 → 8 → 12 saat → kapalı |
| Key6 | Gece | fan fısıltıya iner, ışık ve sesler kapanır |
| Key7 | Hız | AUTO → fısıltı → 1 → 2 → turbo |
| Key8 | Açma/kapama | |

Tuş kilidi yalnız uygulamadadır, elektrik kesilince kalkar.

## LED'ler

Pin LOW iken yanar. Yalnız hava kalitesi LED'leri (PA9, PA10, PA11) HIGH iken yanar.

| LED | Pin | | LED | Pin | | LED | Pin |
|---|---|---|---|---|---|---|---|
| Açık | PA1 | | HEPA | PC3 | | Hız 1 | PC11 |
| Hız tuşu | PC13 | | Karbon | PC2 | | Hız 2 | PC12 |
| Zamanlayıcı tuşu | PC14 | | UV yanıyor | PA0 | | Hız 3 (kullanılmıyor) | PD2 |
| UV tuşu | PC15 | | UV ömrü doldu | PC1 | | Turbo | PB7 |
| Reset tuşu | PC0 | | AQI mavi | PA9 | | 2 saat | PC10 |
| Gece tuşu | PA2 | | AQI turuncu | PA10 | | 4 saat | PA15 |
| AUTO | PC9 | | AQI kırmızı | PA11 | | 8 saat | PB8 |
| Fısıltı | PC6 | | | | | 12 saat | PB9 |

AQI rengi: 0-50 mavi, 51-99 turuncu, 100 ve üstü kırmızı.

## nRF24 ayarları

Kanal 0x45, 2 Mbps, 18 baytlık paket, otomatik onay açık. Kayıt değerleri [`nrf24.c`](../gd32/trusens_app_ana/src/nrf24.c) içindedir. GD32 yalnız alıcıdır.

## Filtre ve UV ömrü

Fanın bastığı hava (turboda 141 m³/saat, diğer hızlarda PWM oranıyla) ile PM10 çarpılarak tutulan toz hesaplanır. Sınırlar şimdilik geçicidir: HEPA 10 g, karbon 5 g. UV lamba 8760 saat yanınca ömrü dolmuş sayılır ve açılmaz. Değerler [`device.c`](../gd32/trusens_app_ana/src/device.c) başındadır.

## ESP8266

Harici 2 MB flash. UART0, CC2640'a ayrılmıştır; ESP günlükleri GPIO2'den (UART1) 74880 baud ile çıkar.
