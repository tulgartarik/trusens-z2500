/*
 * cc_uart.h - ESP8266 tarafinda CC2640 UART sunucusu (esp_proto.h)
 */
#ifndef CC_UART_H
#define CC_UART_H

#include <stdint.h>
#include <stdbool.h>

void cc_uart_start(void);
/* CC2640'i uyandirip EVT_NOTIFY gonder (herhangi bir gorevden cagrilabilir) */
void cc_uart_notify(void);
/* son INFO'dan bu yana gecen sure (ms), hic gelmediyse UINT32_MAX */
uint32_t cc_uart_last_info_age_ms(void);

/* CC2640 son 5 sn icinde imaj okuduysa true (aktarim suruyor) */
bool cc_uart_transfer_active(void);

/* zlib CRC-32 */
uint32_t crc32_update(uint32_t crc, const uint8_t *p, uint32_t n);

#endif
