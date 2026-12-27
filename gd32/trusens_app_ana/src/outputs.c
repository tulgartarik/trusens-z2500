/*
 * outputs.c - fan, UV, iyon, buzzer
 *
 * Fan motoru (eski trusens/motor.c'den, 2026-12-21):
 *   PF5  motor enable, AKTIF YUKSEK (HIGH = motor aktif; kartta denendi)
 *   PA4  TIMER13_CH0 PWM (AF4), 84 MHz / 4 / 1050 = 20 kHz
 * UV lambasi: PB2 (2026-12-23). UV_ACTIVE_HIGH ile kutup secilir
 *   (varsayim: HIGH = lamba yanar, teyit bekliyor).
 *   Buzzer: PB5 ton, TIMER2_CH1 PWM (AF1), %50 doluluk, nota frekansi
 *           PB1 surucu transistor enable (HIGH = acik, calarken)
 *           (v34'te roller tersti, ses yoktu)
 * TODO: iyon pini henuz belli degil (ST-LINK: out_*).
 */
#include "gd32f3x0.h"
#include "outputs.h"

#define FAN_EN_PORT     GPIOF
#define FAN_EN_PIN      GPIO_PIN_5
#define FAN_PWM_PORT    GPIOA
#define FAN_PWM_PIN     GPIO_PIN_4
#define FAN_TIMER       TIMER13
#define FAN_PERIOD      1050U           /* sayac 0..1049 */

#define UV_PORT         GPIOB
#define UV_PIN          GPIO_PIN_2
#define UV_ACTIVE_HIGH  1               /* 0 yapilirsa LOW = yanar */

static void uv_hw(int on)
{
    if((on != 0) == (UV_ACTIVE_HIGH != 0)) {
        gpio_bit_set(UV_PORT, UV_PIN);
    } else {
        gpio_bit_reset(UV_PORT, UV_PIN);
    }
}

/* PWM orani (2026-12-21): hiz 1 %33, hiz 2 %66, turbo %100.
   WHISPER icin oran verilmedi: %20 (GECICI).
   Debi = 141 m3/h * duty / 100 (bkz. device.c). */
const uint8_t fan_duty_pct[FAN_LEVELS] = {
    [FAN_OFF]     = 0U,
    [FAN_WHISPER] = 20U,
    [FAN_1]       = 33U,
    [FAN_2]       = 66U,
    [FAN_TURBO]   = 100U,
};

static void fan_hw_init(void)
{
    timer_parameter_struct tp;
    timer_oc_parameter_struct oc;

    /* enable: once LOW (motor kapali), sonra cikis */
    rcu_periph_clock_enable(RCU_GPIOF);
    gpio_bit_reset(FAN_EN_PORT, FAN_EN_PIN);
    gpio_mode_set(FAN_EN_PORT, GPIO_MODE_OUTPUT, GPIO_PUPD_NONE, FAN_EN_PIN);
    gpio_output_options_set(FAN_EN_PORT, GPIO_OTYPE_PP, GPIO_OSPEED_50MHZ, FAN_EN_PIN);

    /* PWM pini */
    rcu_periph_clock_enable(RCU_GPIOA);
    rcu_periph_clock_enable(RCU_TIMER13);
    gpio_af_set(FAN_PWM_PORT, GPIO_AF_4, FAN_PWM_PIN);
    gpio_mode_set(FAN_PWM_PORT, GPIO_MODE_AF, GPIO_PUPD_NONE, FAN_PWM_PIN);
    gpio_output_options_set(FAN_PWM_PORT, GPIO_OTYPE_PP, GPIO_OSPEED_50MHZ, FAN_PWM_PIN);

    timer_deinit(FAN_TIMER);
    timer_struct_para_init(&tp);
    tp.prescaler         = 3U;                  /* 84 MHz / 4 = 21 MHz */
    tp.alignedmode       = TIMER_COUNTER_EDGE;
    tp.counterdirection  = TIMER_COUNTER_UP;
    tp.period            = FAN_PERIOD - 1U;     /* 21 MHz / 1050 = 20 kHz */
    tp.clockdivision     = TIMER_CKDIV_DIV1;
    tp.repetitioncounter = 0U;
    timer_init(FAN_TIMER, &tp);

    timer_channel_output_struct_para_init(&oc);
    oc.outputstate  = TIMER_CCX_ENABLE;
    oc.outputnstate = TIMER_CCXN_DISABLE;
    oc.ocpolarity   = TIMER_OC_POLARITY_HIGH;
    oc.ocnpolarity  = TIMER_OCN_POLARITY_HIGH;
    oc.ocidlestate  = TIMER_OC_IDLE_STATE_LOW;
    oc.ocnidlestate = TIMER_OCN_IDLE_STATE_LOW;
    timer_channel_output_config(FAN_TIMER, TIMER_CH_0, &oc);
    timer_channel_output_mode_config(FAN_TIMER, TIMER_CH_0, TIMER_OC_MODE_PWM0);
    timer_channel_output_shadow_config(FAN_TIMER, TIMER_CH_0, TIMER_OC_SHADOW_DISABLE);
    timer_channel_output_pulse_value_config(FAN_TIMER, TIMER_CH_0, 0U);
    timer_enable(FAN_TIMER);
}

volatile uint8_t out_fan   = FAN_OFF;
volatile uint8_t out_uv    = 0U;
volatile uint8_t out_ion   = 0U;
static void buzzer_hw_init(void);
volatile uint8_t out_melody = 0xFFU;
volatile uint32_t out_melody_count = 0U;

void outputs_init(void)
{
    fan_hw_init();

    /* UV: once sonuk seviye, sonra cikis */
    rcu_periph_clock_enable(RCU_GPIOB);
    uv_hw(0);
    gpio_mode_set(UV_PORT, GPIO_MODE_OUTPUT, GPIO_PUPD_NONE, UV_PIN);
    gpio_output_options_set(UV_PORT, GPIO_OTYPE_PP, GPIO_OSPEED_2MHZ, UV_PIN);

    buzzer_hw_init();
    /* TODO: iyon pinini kur */
    fan_set(FAN_OFF);
    uv_set(0);
    ion_set(0);
}

/* Fan yumusak kalkis: artislar SysTick'te 20 ms'de %1 (FAN_RAMP_MS), azalma
   ve kapatma hemen. Duruyorken beklemeden fisilti hizindan baslar, oradan
   hedefe cikar. */
#define FAN_RAMP_MS     20U
#define FAN_RAMP_STEP   (FAN_PERIOD / 100U)

static volatile uint32_t fan_target = 0U;   /* hedef sayac */
static volatile uint32_t fan_cur    = 0U;   /* su anki sayac */
static uint8_t fan_ramp_ms = 0U;

void fan_set(fan_level_t lvl)
{
    if(lvl >= FAN_LEVELS) {
        lvl = FAN_OFF;
    }
    out_fan = (uint8_t)lvl;                 /* hedef hiz (durum/filtre bunu kullanir) */

    __disable_irq();
    /* yuzde -> sayac; %100 = FAN_PERIOD (surekli HIGH) */
    fan_target = (uint32_t)fan_duty_pct[lvl] * FAN_PERIOD / 100U;
    if(lvl == FAN_OFF) {
        fan_cur = 0U;
        timer_channel_output_pulse_value_config(FAN_TIMER, TIMER_CH_0, 0U);
        gpio_bit_reset(FAN_EN_PORT, FAN_EN_PIN);    /* motor kapali */
    } else if(fan_target < fan_cur) {
        fan_cur = fan_target;                       /* yavaslama hemen */
        timer_channel_output_pulse_value_config(FAN_TIMER, TIMER_CH_0, fan_cur);
    }
    __enable_irq();
}

static void fan_ramp_tick(void)
{
    if(fan_cur >= fan_target) {
        return;
    }
    if(0U == fan_cur) {
        /* duruyorken: beklemeden fisilti hizindan basla (2026-12-26) */
        fan_cur = (uint32_t)fan_duty_pct[FAN_WHISPER] * FAN_PERIOD / 100U;
        if(fan_cur > fan_target) {
            fan_cur = fan_target;
        }
        fan_ramp_ms = 0U;
        gpio_bit_set(FAN_EN_PORT, FAN_EN_PIN);      /* motor aktif */
        timer_channel_output_pulse_value_config(FAN_TIMER, TIMER_CH_0, fan_cur);
        return;
    }
    if(++fan_ramp_ms < FAN_RAMP_MS) {
        return;
    }
    fan_ramp_ms = 0U;
    fan_cur += FAN_RAMP_STEP;
    if(fan_cur > fan_target) {
        fan_cur = fan_target;
    }
    timer_channel_output_pulse_value_config(FAN_TIMER, TIMER_CH_0, fan_cur);
}

void uv_set(int on)
{
    out_uv = on ? 1U : 0U;
    uv_hw(on);
}

void ion_set(int on)
{
    out_ion = on ? 1U : 0U;
    /* TODO: iyon pini */
}

/* ---------------- Buzzer ---------------- */
#define BUZ_PORT        GPIOB
#define BUZ_PIN         GPIO_PIN_5      /* ton: TIMER2_CH1, AF1 */
#define BUZ_EN_PORT     GPIOB
#define BUZ_EN_PIN      GPIO_PIN_1      /* transistor enable */
#define BUZ_EN_ACTIVE_HIGH 1
#define BUZ_TIMER       TIMER2
#define BUZ_CH          TIMER_CH_1

/* nota frekanslari (Hz) */
#define N_A4   440U
#define N_C5   523U
#define N_E5   659U
#define N_A5   880U
#define N_C6  1047U
#define N_E6  1319U
#define N_G6  1568U
#define N_C7  2093U
#define N_REST   0U
/* tum notalar bu oranda calar. 160: buzzer'in temiz oldugu ~0,7-3,7 kHz bolgesi
   (v38-v42'de 38 idi: 167-800 Hz, catlak/vizilti yapiyordu) */
#define BUZ_PITCH_PCT  160U
/* nota sureleri bu oranda uzar (200 = 2 kat yavas) */
#define BUZ_TEMPO_PCT  200U
#define BUZ_MS(n)      ((uint16_t)(((uint32_t)(n)->ms * BUZ_TEMPO_PCT) / 100U))

typedef struct { uint16_t hz; uint16_t ms; } note_t;

static const note_t m_power_on[]  = {{N_C6, 140}, {N_E6, 80}, {N_G6, 80}, {0, 0}};  /* kapanisin tam tersi */
static const note_t m_power_off[] = {{N_G6, 80}, {N_E6, 80}, {N_C6, 140}, {0, 0}};
static const note_t m_speed[]     = {{N_E6, 60}, {0, 0}};
static const note_t m_timer[]     = {{N_G6, 60}, {0, 0}};
static const note_t m_night[]     = {{N_A5, 90}, {N_E5, 140}, {0, 0}};
static const note_t m_uv[]        = {{N_C7, 60}, {N_REST, 40}, {N_C7, 60}, {0, 0}};
static const note_t m_reset[]     = {{N_C6, 140}, {N_G6, 140}, {N_C7, 220}, {0, 0}};
static const note_t m_lock[]      = {{N_E6, 70}, {N_C6, 140}, {0, 0}};
static const note_t m_unlock[]    = {{N_C6, 70}, {N_E6, 140}, {0, 0}};
static const note_t m_locked[]    = {{N_A4, 200}, {0, 0}};

static const note_t *const melodies[MEL_COUNT] = {
    [MEL_POWER_ON]  = m_power_on,
    [MEL_POWER_OFF] = m_power_off,
    [MEL_SPEED]     = m_speed,
    [MEL_TIMER]     = m_timer,
    [MEL_NIGHT]     = m_night,
    [MEL_UV]        = m_uv,
    [MEL_RESET]     = m_reset,
    [MEL_LOCK]      = m_lock,
    [MEL_UNLOCK]    = m_unlock,
    [MEL_LOCKED]    = m_locked,
};

static const note_t *volatile buz_note = 0;   /* SysTick kesmesi de kullanir */
static volatile uint16_t buz_left = 0U;

static void buzzer_hw_init(void)
{
    timer_parameter_struct tp;
    timer_oc_parameter_struct oc;

    rcu_periph_clock_enable(RCU_GPIOB);
    rcu_periph_clock_enable(RCU_TIMER2);

    gpio_bit_write(BUZ_EN_PORT, BUZ_EN_PIN, BUZ_EN_ACTIVE_HIGH ? RESET : SET);
    gpio_mode_set(BUZ_EN_PORT, GPIO_MODE_OUTPUT, GPIO_PUPD_NONE, BUZ_EN_PIN);
    gpio_output_options_set(BUZ_EN_PORT, GPIO_OTYPE_PP, GPIO_OSPEED_2MHZ, BUZ_EN_PIN);

    gpio_bit_reset(BUZ_PORT, BUZ_PIN);
    gpio_af_set(BUZ_PORT, GPIO_AF_1, BUZ_PIN);
    gpio_mode_set(BUZ_PORT, GPIO_MODE_AF, GPIO_PUPD_NONE, BUZ_PIN);
    gpio_output_options_set(BUZ_PORT, GPIO_OTYPE_PP, GPIO_OSPEED_2MHZ, BUZ_PIN);

    timer_deinit(BUZ_TIMER);
    timer_struct_para_init(&tp);
    tp.prescaler         = 83U;            /* 84 MHz / 84 = 1 MHz */
    tp.alignedmode       = TIMER_COUNTER_EDGE;
    tp.counterdirection  = TIMER_COUNTER_UP;
    tp.period            = 999U;
    tp.clockdivision     = TIMER_CKDIV_DIV1;
    tp.repetitioncounter = 0U;
    timer_init(BUZ_TIMER, &tp);

    timer_channel_output_struct_para_init(&oc);
    oc.outputstate  = TIMER_CCX_ENABLE;
    oc.ocpolarity   = TIMER_OC_POLARITY_HIGH;
    oc.ocidlestate  = TIMER_OC_IDLE_STATE_LOW;
    timer_channel_output_config(BUZ_TIMER, BUZ_CH, &oc);
    timer_channel_output_mode_config(BUZ_TIMER, BUZ_CH, TIMER_OC_MODE_PWM0);
    timer_channel_output_shadow_config(BUZ_TIMER, BUZ_CH, TIMER_OC_SHADOW_ENABLE);
    timer_channel_output_pulse_value_config(BUZ_TIMER, BUZ_CH, 0U);   /* sessiz */
    timer_auto_reload_shadow_enable(BUZ_TIMER);
    timer_enable(BUZ_TIMER);
}

static void buzzer_tone(uint16_t hz)
{
    uint32_t per;

    if(0U == hz) {
        timer_channel_output_pulse_value_config(BUZ_TIMER, BUZ_CH, 0U);
        timer_event_software_generate(BUZ_TIMER, TIMER_EVENT_SRC_UPG);  /* hemen sus */
        gpio_bit_write(BUZ_EN_PORT, BUZ_EN_PIN, BUZ_EN_ACTIVE_HIGH ? RESET : SET);
        return;
    }
    gpio_bit_write(BUZ_EN_PORT, BUZ_EN_PIN, BUZ_EN_ACTIVE_HIGH ? SET : RESET);
    per = (1000000UL * 100U) / ((uint32_t)hz * BUZ_PITCH_PCT);
    timer_autoreload_value_config(BUZ_TIMER, per - 1U);
    timer_channel_output_pulse_value_config(BUZ_TIMER, BUZ_CH, per / 2U);
    /* periyot ve doluluk ayni anda, sayac sifirdan: notalar arasinda yarim periyot kalmaz */
    timer_event_software_generate(BUZ_TIMER, TIMER_EVENT_SRC_UPG);
}

void buzzer_play(melody_t m)
{
    out_melody = (uint8_t)m;
    out_melody_count++;
    if(m >= MEL_COUNT) {
        return;
    }
    __disable_irq();                    /* SysTick yarisi olmasin */
    buz_note = melodies[m];
    buz_left = BUZ_MS(melodies[m]);
    buzzer_tone(melodies[m]->hz);
    __enable_irq();
}

/* SysTick kesmesinden her 1 ms: nota sureleri ana dongu bloke olsa da
   (CC2640 haberlesmesi, OTA sorgusu) kaymaz. */
void outputs_tick_isr(void)
{
    fan_ramp_tick();
    if((0 == buz_note) || (0U == buz_left)) {
        return;
    }
    if(--buz_left == 0U) {
        buz_note++;
        if(0U == buz_note->ms) {
            buz_note = 0;
            buzzer_tone(0U);
        } else {
            buz_left = BUZ_MS(buz_note);
            buzzer_tone(buz_note->hz);
        }
    }
}
