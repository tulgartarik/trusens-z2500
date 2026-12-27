#ifndef LED_H
#define LED_H

#include <stdint.h>
#include "board.h"

void led_init(void);                         /* tum LED'ler sonuk */
void led_set(led_id_t id, int on);
void led_all_off(void);

/* Bir LED'i 'count' kez yakip sondurur (yarim periyot ms). Yanip sonme
   suresince led_set() bu LED icin yok sayilir; bitince son istenen
   durum geri gelir. Buzzer melodisiyle birlikte kullanilir. */
void led_flash(led_id_t id, uint8_t count, uint16_t half_ms);
void led_task_1ms(void);                     /* ana donguden her 1 ms */

#endif
