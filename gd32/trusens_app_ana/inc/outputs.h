#ifndef OUTPUTS_H
#define OUTPUTS_H

#include <stdint.h>

/* Fan kademesi */
typedef enum {
    FAN_OFF = 0,
    FAN_WHISPER,
    FAN_1,
    FAN_2,
    FAN_TURBO,
    FAN_LEVELS
} fan_level_t;

/* Buzzer melodileri: her tusa ozel */
typedef enum {
    MEL_POWER_ON = 0,
    MEL_POWER_OFF,
    MEL_SPEED,
    MEL_TIMER,
    MEL_NIGHT,
    MEL_UV,
    MEL_RESET,
    MEL_LOCK,
    MEL_UNLOCK,
    MEL_LOCKED,        /* kilitliyken tusa basildi */
    MEL_COUNT
} melody_t;

/* fan PWM orani (yuzde) - pin ve fan surucusu belli olunca ayarlanacak */
extern const uint8_t fan_duty_pct[FAN_LEVELS];

void outputs_init(void);
void fan_set(fan_level_t lvl);
void uv_set(int on);
void ion_set(int on);
void buzzer_play(melody_t m);
void outputs_tick_isr(void);   /* yalniz SysTick_Handler cagirir */

#endif
