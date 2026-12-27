/*
 * disp.h - 3 haneli 7 segment gosterge (KD4031AW-D), surucu SM1628C
 * (TM1628 uyumlu: STB, CLK, DIO).
 */
#ifndef DISP_H
#define DISP_H

#include <stdint.h>

void disp_init(void);                    /* hatlar + bellek temiz, goruntu kapali */
void disp_raw(const uint8_t *ram14);     /* 14 bayt goruntu bellegi, goruntu acik */
void disp_off(void);
/* Sayi goster (0..999, sagdan hizali, bastaki sifirlar bos).
   DISP_BLANK: hanelerde "---"; DISP_OFF: goruntu kapali.
   status: kablosuz durum LED'i. Ayni deger tekrar yazilmaz. */
#define DISP_DASH   0xFFFEU
#define DISP_OFF    0xFFFFU
void disp_show(uint16_t value, uint8_t status);

#endif
