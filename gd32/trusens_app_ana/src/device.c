/*
 * device.c - Trusens calisma mantigi (tuslar, modlar, LED'ler, filtre)
 *
 * Kurallar (2026-12-20):
 *  - Acilinca AUTO. Hiz tusu: AUTO -> WHISPER -> 1 -> 2 -> TURBO -> AUTO.
 *  - Zamanlayici: kapali -> 2 -> 4 -> 8 -> 12 saat -> kapali.
 *    Sure dolunca cihaz kapanir.
 *  - Reset tusu 3 sn basili: filtre sayaci sifirlanir.
 *  - Gece tusu: kisa basma gece modu (fan WHISPER, tum LED'ler ve gosterge sonuk).
 *    Gece modunda diger tuslar isini yapar ama LED'lere yansimaz.
 *  - Tus kilidi yalniz uygulamadan (OTA_CTRL_LOCK); cihazda kilit tusu yok.
 *    Kilit kayitli degil: elektrik kesilince kalkar.
 *  - Hava kalitesi LED'i AQI'ye gore: 0-50 mavi, 51-100 turuncu, ustu kirmizi.
 *  - Filtre omru: fan debisi x PM10 ile tutulan toz miktari (ug) birikir.
 *    Karbon ve HEPA ayri sayilir.
 *
 * VARSAYIMLAR (teyit edilecek, bkz. docs/donanim.md):
 *  - Cihaz elektrik gelince calisir durumda baslar (POWER_ON_AT_BOOT).
 *  - Kapaliyken yalnizca acma tusu calisir.
 *  - AUTO (2026-12-21): AQI 0-50 -> hiz 1 (%33), 51-99 -> hiz 2 (%66),
 *    100 ve ustu -> TURBO (%100); veri yoksa hiz 1.
 *  - Reset: dolmus filtre(ler)i sifirlar; hicbiri dolmamissa ikisini birden.
 *  - Kapaliyken tus isiklarindan yalnizca LED_ON yanar; AQI LED'leri (aqi_show) ve gosterge kapaliyken de calisir (gece modunda sonuk), veri gelene kadar sonuk / "---".
 *  - Calisirken tus isiklari hep yanar: ON, NIGHT, RESET, SPEED, TIME, UV.
 *    Hiz LED'lerinden yalnizca secili olan yanar (acilista AUTO).
 *  - UV tusu UV lambasini acar/kapar; LED_GUN_W lamba yanarken yanar.
 *    LED_UV tus isigidir, hep yanar.
 *  - UV lamba omru dolunca LED_GUN_RED yanar ve UV acilamaz.
 *    Omur: TruSens Z2500 kilavuzu 'UV bulb every 1-3 years' diyor, saat
 *    vermiyor. UV_LIFE_MIN = 8760 saat (1 yil surekli yanma) alindi.
 *  - Reset 3 sn: dolmus olanlari (HEPA, karbon, UV) sifirlar; hicbiri
 *    dolmamissa yalniz HEPA ve karbonu sifirlar.
 *  - Filtre sinirlari (HEPA_LIMIT_UG, CARBON_LIMIT_UG) gecici degerler.
 */
#include "device.h"
#include "keys.h"
#include "led.h"
#include "sensor.h"
#include "outputs.h"
#include "settings.h"
#include "ota_proto.h"
#include "disp.h"

#define POWER_ON_AT_BOOT    1


#define RESET_HOLD_MS       3000U   /* 2026-12-26: 5 sn -> 3 sn */
#define AUTO_EVAL_MS        5000U
#define RENDER_MS           20U
#define SAVE_EVERY_MIN      60U

#define TURBO_FLOW_X10      1410U       /* 141.0 m3/h */
#define HEPA_LIMIT_UG       10000000UL  /* 10 g  - GECICI */
#define CARBON_LIMIT_UG     5000000UL   /*  5 g  - GECICI */
#define UV_LIFE_MIN         (8760UL * 60UL)  /* 8760 saat */

#define AQI_BLUE_MAX        50U
#define AQI_ORANGE_MAX      99U         /* 100 ve ustu kirmizi + turbo */
#define AUTO_TURBO_AQI      100U        /* AUTO: bu ve ustu tam hiz */

static const uint8_t timer_hours[5] = {0U, 2U, 4U, 8U, 12U};

volatile device_t g_dev;
#define D   (*(device_t *)&g_dev)

static uint8_t  prev_keys = 0U;
static uint8_t  link_flags = 0U;     /* CC2640'tan: b0 WiFi/sunucu, b1 BLE */
static uint32_t reset_hold = 0U;
static uint8_t  reset_fired = 0U;
static uint32_t auto_ms = 0U, render_ms = 0U, sec_ms = 0U;
static uint32_t acc_hepa = 0U, acc_carbon = 0U;   /* 0.1 m3/h * ug/m3 * s */
static uint32_t run_sec = 0U, unsaved_min = 0U, uv_sec = 0U;
static uint8_t  auto_fan = FAN_1;

/* ------------------------------------------------------------------ */

static void apply_fan(void)
{
    fan_level_t f;

    if(!D.power) {
        f = FAN_OFF;
    } else {
        /* gece modunda da secili hiz (geceye girerken WHISPER yapilir) */
        switch(D.speed) {
        case SPD_WHISPER: f = FAN_WHISPER; break;
        case SPD_1:       f = FAN_1;       break;
        case SPD_2:       f = FAN_2;       break;
        case SPD_TURBO:   f = FAN_TURBO;   break;
        default:          f = (fan_level_t)auto_fan; break;
        }
    }
    D.fan = (uint8_t)f;
    fan_set(f);
}

static void eval_auto(void)
{
    const sensor_data_t *s = sensor_get();
    uint8_t f = FAN_1;

    if(sensor_valid()) {
        if(s->aqi <= AQI_BLUE_MAX) {
            f = FAN_1;
        } else if(s->aqi < AUTO_TURBO_AQI) {
            f = FAN_2;
        } else {
            f = FAN_TURBO;
        }
    }
    auto_fan = f;
}

static void save_now(void)
{
    (void)settings_save(&D.st);
    unsaved_min = 0U;
}

static void update_filter_flags(void)
{
    D.hepa_full   = (D.st.hepa_ug   >= HEPA_LIMIT_UG)   ? 1U : 0U;
    D.carbon_full = (D.st.carbon_ug >= CARBON_LIMIT_UG) ? 1U : 0U;
    D.uv_full     = (D.st.uv_min    >= UV_LIFE_MIN)     ? 1U : 0U;
    if(D.uv_full && D.uv) {
        D.uv = 0U;              /* omur doldu: lambayi kapat */
        uv_set(0);
    }
}

/* Gece modu: girerken hiz saklanir ve WHISPER olur; gecede hiz degistirilebilir.
   Cikarken gecede hiz degistirilmediyse eski hiz geri gelir. 1: durum degisti */
static uint8_t night_saved_speed = SPD_AUTO;
static uint8_t night_speed_changed = 0U;

static int set_night(uint8_t on)
{
    on = on ? 1U : 0U;
    if(on == D.night) {
        return 0;                       /* ayni durum: saklanan hiz ezilmez */
    }
    if(on) {
        night_saved_speed = D.speed;
        night_speed_changed = 0U;
        D.speed = SPD_WHISPER;
        D.night = 1U;
    } else {
        D.night = 0U;
        if(!night_speed_changed) {
            D.speed = night_saved_speed;
            if(D.speed == SPD_AUTO) {
                eval_auto();
                auto_ms = 0U;
            }
        }
    }
    apply_fan();
    return 1;
}

static void speed_changed(void)
{
    if(D.night) {
        night_speed_changed = 1U;
    }
}

static void power_on(void)
{
    D.power = 1U;
    D.speed = SPD_AUTO;
    D.timer_idx = 0U;
    D.timer_left_ms = 0U;
    D.night = 0U;
    D.uv = 0U;
    uv_set(0);
    ion_set(1);         /* TODO: iyon davranisi teyit edilecek */
    eval_auto();
    apply_fan();
}

static void power_off(void)
{
    D.power = 0U;
    D.night = 0U;
    D.timer_idx = 0U;
    D.timer_left_ms = 0U;
    D.uv = 0U;
    uv_set(0);
    ion_set(0);
    apply_fan();
    save_now();
}

/* Ses kurali: gece modunda hic ses yok (tus ve uzaktan komut). Geceye
   girerken ses yok, cikarken gece melodisi calar. (Ninni 2026-12-26'da
   Istek uzerine kaldirildi.) */
static void beep(melody_t m)
{
    if(!D.night) {
        buzzer_play(m);
    }
}

/* kapatma: power_off geceyi sildigi icin once bakilir */
static void power_off_sound(void)
{
    uint8_t was_night = D.night;
    power_off();
    if(!was_night) {
        buzzer_play(MEL_POWER_OFF);
    }
}

static void locked_feedback(void)
{
    beep(MEL_LOCKED);
    led_flash(LED_NIGHT, 2U, 150U);
}

static void reset_filters(void)
{
    if(!D.hepa_full && !D.carbon_full && !D.uv_full) {
        D.st.hepa_ug = 0U;
        D.st.carbon_ug = 0U;
    } else {
        if(D.uv_full) {
            D.st.uv_min = 0U;
            uv_sec = 0U;
        }
        if(D.hepa_full) {
            D.st.hepa_ug = 0U;
        }
        if(D.carbon_full) {
            D.st.carbon_ug = 0U;
        }
    }
    acc_hepa = 0U;
    acc_carbon = 0U;
    update_filter_flags();
    save_now();
    beep(MEL_RESET);
}

/* ------------------------------------------------------------------ */

static void on_press(uint8_t k)
{
    if((k == KEY_NIGHT) || (k == KEY_RESET)) {
        return;                         /* bu ikisi basili tutma/birakmada */
    }
    if(D.locked) {
        locked_feedback();
        return;
    }
    if(!D.power) {
        if(k == KEY_POWER) {
            power_on();
            beep(MEL_POWER_ON);
        }
        return;
    }

    switch(k) {
    case KEY_POWER:
        power_off_sound();
        break;
    case KEY_SPEED:
        D.speed = (uint8_t)((D.speed + 1U) % SPD_COUNT);
        speed_changed();
        if(D.speed == SPD_AUTO) {
            eval_auto();
            auto_ms = 0U;
        }
        apply_fan();
        beep(MEL_SPEED);
        break;
    case KEY_TIMER:
        D.timer_idx = (uint8_t)((D.timer_idx + 1U) % 5U);
        D.timer_left_ms = (uint32_t)timer_hours[D.timer_idx] * 3600000UL;
        beep(MEL_TIMER);
        break;
    case KEY_UV:
        if(D.uv_full) {
            D.uv = 0U;          /* omur doldu: acilmaz */
        } else {
            D.uv = D.uv ? 0U : 1U;
        }
        uv_set(D.uv);
        beep(MEL_UV);
        break;
    default:
        break;                          /* Key1, Key2 bos */
    }
}

static void on_release(uint8_t k)
{
    if(k == KEY_NIGHT) {
        if(D.locked) {
            locked_feedback();
        } else if(D.power) {
            (void)set_night(D.night ? 0U : 1U);
            if(!D.night) {
                beep(MEL_NIGHT);        /* cikis; giriste ses yok */
            }
        }
    } else if(k == KEY_RESET) {
        if(!reset_fired && D.locked) {
            locked_feedback();
        }
    }
}

static void handle_keys(void)
{
    uint8_t now = keys_get();
    uint8_t pressed  = (uint8_t)(now & ~prev_keys);
    uint8_t released = (uint8_t)(prev_keys & ~now);
    uint8_t b;

    for(b = 0U; b < 8U; b++) {
        uint8_t k = (uint8_t)(1U << b);
        if(pressed & k) {
            if(k == KEY_RESET) { reset_hold = 0U; reset_fired = 0U; }
            on_press(k);
        }
        if(released & k) {
            on_release(k);
        }
    }
    prev_keys = now;

    /* basili tutma */
    /* tus kilidi cihazdan kaldirildi (2026-12-26): yalniz uygulamadan */
    if((now & KEY_RESET) && !reset_fired && (++reset_hold >= RESET_HOLD_MS)) {
        reset_fired = 1U;
        if(D.locked) {
            locked_feedback();
        } else if(D.power) {
            reset_filters();
        }
    }
}

/* ------------------------------------------------------------------ */

static int is_aqi_led(uint32_t i)
{
    return (i == LED_BLUE) || (i == LED_ORANGE) || (i == LED_RED);
}

/* AQI renk LED'leri (2026-12-21, pin testine gore):
 *   sonuk   : PA9 L, PA10 L, PA11 L
 *   mavi    : PA9 H, PA10 L, PA11 L
 *   turuncu : PA9 L, PA10 H, PA11 L
 *   kirmizi : PA9 L, PA10 L, PA11 H
 * Normal LED tablosundan ayri, pinler dogrudan yazilir. */
enum { AQI_NONE = 0, AQI_BLUE, AQI_ORANGE, AQI_RED };

static void aqi_show(uint8_t c)
{
    FlagStatus p9  = (c == AQI_BLUE)   ? SET : RESET;
    FlagStatus p10 = (c == AQI_ORANGE) ? SET : RESET;
    FlagStatus p11 = (c == AQI_RED)    ? SET : RESET;

    gpio_bit_write(GPIOA, GPIO_PIN_9,  p9);
    gpio_bit_write(GPIOA, GPIO_PIN_10, p10);
    gpio_bit_write(GPIOA, GPIO_PIN_11, p11);
}


/* Hava kalitesi LED'leri ve gosterge: acikken ve kapaliyken ayni, gece
   modunda sonuk (2026-12-26). Veri yoksa "---" ve LED sonuk. Durum LED'i: SensorPod
   (nRF24) baglantisi, son SENSOR_LINK_MS icinde paket geldiyse yanar. */
static void render_aqi(const sensor_data_t *s, uint8_t aqi_ok)
{
    disp_show(aqi_ok ? s->aqi : DISP_DASH, (uint8_t)(sensor_link_ok() ? 1U : 0U));

    if(!aqi_ok) {
        aqi_show(AQI_NONE);
    } else if(s->aqi <= AQI_BLUE_MAX) {
        aqi_show(AQI_BLUE);
    } else if(s->aqi <= AQI_ORANGE_MAX) {
        aqi_show(AQI_ORANGE);
    } else {
        aqi_show(AQI_RED);
    }
}

static void render(void)
{
    const sensor_data_t *s = sensor_get();
    uint8_t aqi_ok = (uint8_t)sensor_valid();
    uint32_t i;

    if(!D.power) {
        for(i = 0U; i < LED_COUNT; i++) {
            if(is_aqi_led(i)) {
                continue;
            }
            led_set((led_id_t)i, i == LED_ON);
        }
        render_aqi(s, aqi_ok);          /* kapaliyken de hava kalitesi */
        return;
    }

    if(D.night) {
        for(i = 0U; i < LED_COUNT; i++) {
            if(is_aqi_led(i)) {
                continue;
            }
            led_set((led_id_t)i, 0);
        }
        aqi_show(AQI_NONE);             /* gece modunda hepsi sonuk */
        disp_show(DISP_OFF, 0U);
        return;
    }

    /* tus isiklari */
    led_set(LED_ON,     1);
    led_set(LED_NIGHT,  1);
    led_set(LED_RESET,  1);
    led_set(LED_SPEED,  1);
    led_set(LED_TIME,   1);
    led_set(LED_UV,     1);

    /* secili hiz */
    led_set(LED_AUTO,    D.speed == SPD_AUTO);
    led_set(LED_WISHP,   D.speed == SPD_WHISPER);
    led_set(LED_SPEED1,  D.speed == SPD_1);
    led_set(LED_SPEED2,  D.speed == SPD_2);
    led_set(LED_TURBO,   D.speed == SPD_TURBO);
    led_set(LED_SPEED3,  0);

    /* zamanlayici */
    led_set(LED_2H,      D.timer_idx == 1U);
    led_set(LED_4H,      D.timer_idx == 2U);
    led_set(LED_8H,      D.timer_idx == 3U);
    led_set(LED_12H,     D.timer_idx == 4U);

    led_set(LED_HEPA,    D.hepa_full);
    led_set(LED_CARBON,  D.carbon_full);

    render_aqi(s, aqi_ok);

    led_set(LED_GUN_W,   D.uv);
    led_set(LED_GUN_RED, D.uv_full);
}

/* her saniye: filtre birikimi ve calisma suresi */
static void second_tick(void)
{
    uint32_t flow_x10, add;

    if(!D.power) {
        return;
    }

    /* UV lamba yanma suresi */
    if(D.uv && (++uv_sec >= 60U)) {
        uv_sec = 0U;
        D.st.uv_min++;
        update_filter_flags();
    }

    if(D.fan == FAN_OFF) {
        return;
    }

    if(++run_sec >= 60U) {
        run_sec = 0U;
        D.st.run_min++;
        if(++unsaved_min >= SAVE_EVERY_MIN) {
            save_now();
        }
    }

    if(!sensor_valid()) {
        return;
    }
    flow_x10 = TURBO_FLOW_X10 * fan_duty_pct[D.fan] / 100U;
    add = flow_x10 * sensor_get()->pm10;      /* en fazla ~1410*65535 */

    /* ug = (0.1 m3/h * ug/m3 * s) / 36000 */
    acc_hepa += add;
    acc_carbon += add;
    while(acc_hepa >= 36000U) {
        acc_hepa -= 36000U;
        if(D.st.hepa_ug != 0xFFFFFFFFUL) {
            D.st.hepa_ug++;
        }
    }
    while(acc_carbon >= 36000U) {
        acc_carbon -= 36000U;
        if(D.st.carbon_ug != 0xFFFFFFFFUL) {
            D.st.carbon_ug++;
        }
    }
    update_filter_flags();
}

/* ------------------------------------------------------------------ */

void device_init(void)
{
    settings_t s;

    led_init();
    outputs_init();
    keys_init();
    disp_init();

    settings_load(&s);
    D.st = s;
    update_filter_flags();
    D.locked = 0U;

    if(POWER_ON_AT_BOOT) {
        power_on();
    } else {
        D.power = 0U;
        apply_fan();
    }
    render();
}

void device_task_1ms(void)
{
    keys_task_1ms();
    sensor_task_1ms();
    handle_keys();

    if(D.power) {
        if(D.timer_idx && D.timer_left_ms) {
            if(0U == --D.timer_left_ms) {
                power_off_sound();
            }
        }
        if((D.speed == SPD_AUTO) && (++auto_ms >= AUTO_EVAL_MS)) {
            auto_ms = 0U;
            eval_auto();
            apply_fan();
        }
    }

    if(++sec_ms >= 1000U) {
        sec_ms = 0U;
        second_tick();
    }

    if(++render_ms >= RENDER_MS) {
        render_ms = 0U;
        render();
    }

    led_task_1ms();
    /* buzzer notalari SysTick kesmesinde (outputs_tick_isr) */
}

/* ------------------------------------------------------------------ */
/* Uzaktan kontrol                                                    */
/* ------------------------------------------------------------------ */

static uint8_t left_pct(uint32_t used, uint32_t limit)
{
    if(used >= limit) {
        return 0U;
    }
    return (uint8_t)(100U - (used * 100U) / limit);   /* limit <= 1e7: tasmaz */
}

void device_build_state(uint8_t *d, uint8_t last_cmd_id)
{
    extern volatile uint8_t out_ion;
    uint32_t i, min_left;
    uint8_t f = 0U;

    for(i = 0U; i < OTA_STATE_LEN; i++) {
        d[i] = 0U;
    }
    if(D.night)  { f |= 0x01U; }
    if(D.locked) { f |= 0x02U; }
    if(D.uv)     { f |= 0x04U; }
    if(D.uv_full){ f |= 0x08U; }
    if(out_ion)  { f |= 0x10U; }

    min_left = (D.timer_left_ms + 59999U) / 60000U;
    if(min_left > 0xFFFFU) {
        min_left = 0xFFFFU;
    }

    d[0]  = 1U;
    d[1]  = D.power;
    d[2]  = D.speed;                    /* speed_mode_t ile ayni sira */
    d[3]  = f;
    d[4]  = timer_hours[D.timer_idx];
    d[5]  = (uint8_t)min_left;
    d[6]  = (uint8_t)(min_left >> 8);
    d[7]  = left_pct(D.st.carbon_ug, CARBON_LIMIT_UG);
    d[8]  = left_pct(D.st.hepa_ug,   HEPA_LIMIT_UG);
    d[9]  = left_pct(D.st.uv_min,    UV_LIFE_MIN);
    d[10] = fan_duty_pct[D.fan];
    d[15] = last_cmd_id;
}

/* Tus kilidi uzaktan komutu engellemez. Gecersiz/desteklenmeyen komut
   sessizce yok sayilir; durum alanlari gercegi gosterir. */
void device_apply_ctrl(uint8_t ctrl, uint8_t arg)
{
    uint8_t i;

    switch(ctrl) {
    case OTA_CTRL_POWER:
        if(arg && !D.power) {
            power_on();
            beep(MEL_POWER_ON);
        } else if(!arg && D.power) {
            power_off_sound();
        }
        break;
    case OTA_CTRL_SPEED:
        if(D.power && (arg < SPD_COUNT)) {
            D.speed = arg;
            speed_changed();
            if(D.speed == SPD_AUTO) {
                eval_auto();
                auto_ms = 0U;
            }
            apply_fan();
            beep(MEL_SPEED);
        }
        break;
    case OTA_CTRL_NIGHT:
        if(D.power && set_night(arg)) {
            beep(MEL_NIGHT);            /* gecede zaten sessiz; cikista calar */
        }
        break;
    case OTA_CTRL_TIMER:
        if(D.power) {
            for(i = 0U; i < 5U; i++) {
                if(timer_hours[i] == arg) {
                    D.timer_idx = i;
                    D.timer_left_ms = (uint32_t)arg * 3600000UL;
                    beep(MEL_TIMER);
                    break;
                }
            }
        }
        break;
    case OTA_CTRL_UV:
        if(D.power) {
            D.uv = (arg && !D.uv_full) ? 1U : 0U;
            uv_set(D.uv);
            beep(MEL_UV);
        }
        break;
    case OTA_CTRL_LOCK:
        D.locked = arg ? 1U : 0U;
        beep(D.locked ? MEL_LOCK : MEL_UNLOCK);
        break;
    case OTA_CTRL_FILTER_RESET:
        if(arg & 0x01U) { D.st.carbon_ug = 0U; acc_carbon = 0U; }
        if(arg & 0x02U) { D.st.hepa_ug = 0U;   acc_hepa = 0U; }
        if(arg & 0x04U) { D.st.uv_min = 0U;    uv_sec = 0U; }
        if(arg & 0x07U) {
            update_filter_flags();
            save_now();
            beep(MEL_RESET);
        }
        break;
    case OTA_CTRL_ION:
        if(D.power) {
            ion_set(arg ? 1 : 0);
        }
        break;
    default:
        break;
    }
    render();
}

void device_set_link(uint8_t flags)
{
    flags &= 0x03U;
    if(flags != link_flags) {
        link_flags = flags;
        render();
    }
}
