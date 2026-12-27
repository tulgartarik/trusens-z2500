/*
 * cc_link.h - GD32 SPI1 <-> CC2640 cerceve katmani (ota_proto.h v1)
 * Bootloader ve uygulamada ayni dosya kullanilir.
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

void     cc_link_init(void);            /* GPIO + SPI1 + DWT sayaci   */
void     cc_delay_us(uint32_t us);      /* DWT tabanli, -O seviyesinden bagimsiz */
uint32_t cc_millis(void);               /* DWT tabanli kaba ms sayaci (cagrildikca guncellenir) */

/* tek cerceve gonder (cevap beklemez), ok: CC_OK */
int cc_send_frame(const uint8_t *tx, uint8_t *rx, uint32_t ready_timeout_ms);

/* istek + cevap (iki asama). rsp cmd/seq kontrol edilir. */
int cc_request(uint8_t cmd, uint32_t arg, const uint8_t *data, uint16_t len,
               uint8_t *rsp, uint32_t timeout_ms);

#endif
