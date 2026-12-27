/*
 * nrf24.h - nRF24L01 alicisi (SPI0), SensorPod paketleri
 */
#ifndef NRF24_H
#define NRF24_H

#include <stdint.h>

#define NRF24_PAYLOAD_SIZE     18U

void nrf24_io_init(void);              /* pinler + SPI0, acilista erken */
void nrf24_init(void);                 /* register ayarlari + DMA */
int  nrf24_poll(uint8_t *buf);         /* her turda; 1: yeni paket buf'ta */
int  nrf24_read_polled(uint8_t *buf);  /* yalniz TEST_PACKET_MODE */

/* debug (ST-Link) */
extern volatile uint32_t nrf_rx_count;
extern volatile uint8_t  nrf_last[NRF24_PAYLOAD_SIZE];
extern volatile uint8_t  nrf_regs[9];
extern volatile uint32_t nrf_dma_ok;
extern volatile uint32_t nrf_dma_err;

#endif
