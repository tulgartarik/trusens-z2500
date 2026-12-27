/*
 * board.h - Trusens GD32F330R8T6 pin haritasi (panel, tuslar, cikislar)
 *
 * Kaynak: kart olcumleri, 2026-12-20 (bkz. docs/donanim.md).
 * SPI/nRF24/CC2640 pinleri main.c ve cc_link.c'de tanimli kalir.
 */
#ifndef BOARD_H
#define BOARD_H

#include "gd32f3x0.h"

/* ---------- LED'ler: AKTIF DUSUK (pin LOW = yanar, HIGH = sonuk) ----------
 * AQI LED'leri (PA9 mavi, PA10 turuncu, PA11 kirmizi) istisna: bunlar
 * device.c'deki aqi_show() ile ozel desenle surulur (hepsi LOW = sonuk,
 * secili renk HIGH + digerleri LOW = o renk; yani aktif yuksek).
 * Tablodaki girisler yalnizca pin kurulumu icin. */
typedef enum {
    LED_ON = 0,
    LED_SPEED,
    LED_TIME,
    LED_UV,
    LED_RESET,
    LED_CARBON,
    LED_HEPA,
    LED_NIGHT,
    LED_GUN_W,
    LED_GUN_RED,
    LED_RED,
    LED_ORANGE,
    LED_BLUE,
    LED_AUTO,
    LED_WISHP,
    LED_12H,
    LED_8H,
    LED_TURBO,
    LED_SPEED3,     /* gostergede kapali: pin kurulur, kullanilmaz */
    LED_SPEED2,
    LED_SPEED1,
    LED_2H,
    LED_4H,
    LED_COUNT
} led_id_t;

typedef struct {
    uint32_t port;
    uint32_t pin;
    uint8_t  active_high;   /* 1 = HIGH yanar */
} led_pin_t;

#define BOARD_LED_TABLE                                 \
{                                                       \
    [LED_ON]      = {GPIOA, GPIO_PIN_1},                \
    [LED_SPEED]   = {GPIOC, GPIO_PIN_13},               \
    [LED_TIME]    = {GPIOC, GPIO_PIN_14},               \
    [LED_UV]      = {GPIOC, GPIO_PIN_15},               \
    [LED_RESET]   = {GPIOC, GPIO_PIN_0},                \
    [LED_CARBON]  = {GPIOC, GPIO_PIN_2},                \
    [LED_HEPA]    = {GPIOC, GPIO_PIN_3},                \
    [LED_NIGHT]   = {GPIOA, GPIO_PIN_2},                \
    [LED_GUN_W]   = {GPIOA, GPIO_PIN_0},                \
    [LED_GUN_RED] = {GPIOC, GPIO_PIN_1},                \
    [LED_RED]     = {GPIOA, GPIO_PIN_11, 1},               \
    [LED_ORANGE]  = {GPIOA, GPIO_PIN_10, 1},               \
    [LED_BLUE]    = {GPIOA, GPIO_PIN_9, 1},                 \
    [LED_AUTO]    = {GPIOC, GPIO_PIN_9},                \
    [LED_WISHP]   = {GPIOC, GPIO_PIN_6},                \
    [LED_12H]     = {GPIOB, GPIO_PIN_9},                \
    [LED_8H]      = {GPIOB, GPIO_PIN_8},                \
    [LED_TURBO]   = {GPIOB, GPIO_PIN_7},                \
    [LED_SPEED3]  = {GPIOD, GPIO_PIN_2},                \
    [LED_SPEED2]  = {GPIOC, GPIO_PIN_12},               \
    [LED_SPEED1]  = {GPIOC, GPIO_PIN_11},               \
    [LED_2H]      = {GPIOC, GPIO_PIN_10},               \
    [LED_4H]      = {GPIOA, GPIO_PIN_15}                \
}

/* ---------- BS818A-2 dokunmatik tus entegresi ---------- */
#define KEY_CLK_PORT        GPIOF
#define KEY_CLK_PIN         GPIO_PIN_6
#define KEY_DATA_PORT       GPIOF
#define KEY_DATA_PIN        GPIO_PIN_7
#define KEY_DATA_EXTI_LINE  7U          /* EXTI7: baska portun pin 7'si kesme olamaz */

/* ---------- Henuz pini bilinmeyen cikislar (outputs.c) ----------
 * Arastiriliyor: fan (PWM? takometre?), UV, iyon, buzzer.
 * Pin belli olunca outputs.c'deki TODO'lar doldurulacak. */

#endif /* BOARD_H */
