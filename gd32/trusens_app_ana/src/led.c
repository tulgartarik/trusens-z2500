/*
 * led.c - panel LED surucusu. LED'ler AKTIF DUSUK: pin LOW = yanar.
 */
#include "led.h"

static const led_pin_t led_tab[LED_COUNT] = BOARD_LED_TABLE;

static uint8_t  want[LED_COUNT];        /* istenen durum             */
static uint8_t  fl_left[LED_COUNT];     /* kalan yanip sonme yarisi  */
static uint16_t fl_half[LED_COUNT];
static uint16_t fl_cnt[LED_COUNT];

static void hw(led_id_t id, int on)
{
    if(on) {
        gpio_bit_reset(led_tab[id].port, led_tab[id].pin);
    } else {
        gpio_bit_set(led_tab[id].port, led_tab[id].pin);
    }
}

void led_init(void)
{
    uint32_t i;

    rcu_periph_clock_enable(RCU_GPIOA);
    rcu_periph_clock_enable(RCU_GPIOB);
    rcu_periph_clock_enable(RCU_GPIOC);
    rcu_periph_clock_enable(RCU_GPIOD);

    for(i = 0U; i < LED_COUNT; i++) {
        want[i] = 0U;
        fl_left[i] = 0U;
        /* once HIGH (sonuk), sonra cikis yap: acilista yanip sonme olmasin */
        gpio_bit_set(led_tab[i].port, led_tab[i].pin);
        gpio_mode_set(led_tab[i].port, GPIO_MODE_OUTPUT, GPIO_PUPD_NONE, led_tab[i].pin);
        /* PC13-15 dusuk akimli pinler: 2 MHz yeterli */
        gpio_output_options_set(led_tab[i].port, GPIO_OTYPE_PP, GPIO_OSPEED_2MHZ,
                                led_tab[i].pin);
    }
}

#define OFF_PINS    (GPIO_PIN_9 | GPIO_PIN_10 | GPIO_PIN_11)   /* AQI: mavi, turuncu, kirmizi */
static uint8_t pins_off = 0U;

void led_off_pins(int off)
{
    if(off) {
        if(!pins_off) {
            gpio_mode_set(GPIOA, GPIO_MODE_INPUT, GPIO_PUPD_PULLUP, OFF_PINS);
            pins_off = 1U;
        }
    } else if(pins_off) {
        gpio_bit_set(GPIOA, OFF_PINS);
        gpio_mode_set(GPIOA, GPIO_MODE_OUTPUT, GPIO_PUPD_NONE, OFF_PINS);
        pins_off = 0U;
        /* istenen durumu geri yukle */
        if(want[LED_BLUE])   { hw(LED_BLUE, 1); }
        if(want[LED_ORANGE]) { hw(LED_ORANGE, 1); }
        if(want[LED_RED])    { hw(LED_RED, 1); }
    }
}

void led_set(led_id_t id, int on)
{
    if(id >= LED_COUNT) {
        return;
    }
    want[id] = on ? 1U : 0U;
    if(0U == fl_left[id]) {
        hw(id, on);
    }
}

void led_all_off(void)
{
    uint32_t i;
    for(i = 0U; i < LED_COUNT; i++) {
        led_set((led_id_t)i, 0);
    }
}

void led_flash(led_id_t id, uint8_t count, uint16_t half_ms)
{
    if((id >= LED_COUNT) || (0U == count) || (0U == half_ms)) {
        return;
    }
    fl_half[id] = half_ms;
    fl_cnt[id]  = 0U;
    fl_left[id] = (uint8_t)(count * 2U);
    hw(id, 1);
}

void led_task_1ms(void)
{
    uint32_t i;

    for(i = 0U; i < LED_COUNT; i++) {
        if(0U == fl_left[i]) {
            continue;
        }
        if(++fl_cnt[i] < fl_half[i]) {
            continue;
        }
        fl_cnt[i] = 0U;
        fl_left[i]--;
        if(0U == fl_left[i]) {
            hw((led_id_t)i, want[i]);          /* bitti: istenen duruma don */
        } else {
            hw((led_id_t)i, (fl_left[i] & 1U) ? 0 : 1);
        }
    }
}
