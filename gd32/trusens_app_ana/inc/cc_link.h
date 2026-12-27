/*
 * cc_link.h - GD32 SPI1 <-> CC2640 cerceve katmani (ota_proto.h v1)
 * ANA SURUM: uygulamadaki surum asenkron (DMA); bootloader kendi kopyasini
 * (bloklayan, mod 1) kullanir.
 */
#ifndef CC_LINK_H
#define CC_LINK_H

#include <stdint.h>
#include "ota_proto.h"

/* hata kodlari */
#define CC_OK            0
#define CC_ERR_TIMEOUT  -1
#define CC_ERR_SPI      -2
#define CC_ERR_FRAME    -3
#define CC_ERR_SEQ      -4
#define CC_ERR_BUSY     -5
#define CC_IDLE          1     /* cc_task: is yok */
#define CC_PENDING       2     /* cc_task: suruyor */

void     cc_link_init(void);            /* GPIO + SPI1 + DWT sayaci   */
void     cc_delay_us(uint32_t us);      /* DWT tabanli, -O seviyesinden bagimsiz */
uint32_t cc_millis(void);               /* DWT tabanli kaba ms sayaci (cagrildikca guncellenir) */

/* ANA SURUM: asenkron istek (DMA, mod 1, CS cerceve boyunca LOW).
   cc_start: istegi baslatir (want_rsp: POLL ile cevap alinir).
   cc_task : ana donguden her turda; mesgulken CC_PENDING, bitince sonucu
             (CC_OK ya da hata) bir kez dondurur, sonra CC_IDLE.
   cc_response: CC_OK ile biten istegin cevap cercevesi (cmd/seq kontrollu). */
int cc_start(uint8_t cmd, uint32_t arg, const uint8_t *data, uint16_t len,
             int want_rsp, uint32_t timeout_ms);
int cc_task(void);
const uint8_t *cc_response(void);

extern volatile uint32_t cc_dma_xfer;
extern volatile uint32_t cc_dma_err;

#endif
