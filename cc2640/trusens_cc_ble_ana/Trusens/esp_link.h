/*
 * esp_link.h - esp_proto.h cerceve katmani (donanimdan bagimsiz)
 *
 * Bootloader ve uygulama ayni dosyayi kullanir. UART'tan gelen her
 * bayt esp_rx_feed()'e verilir; gecerli (sync + uzunluk + CRC) bir
 * cerceve tamamlaninca 1 doner. ESP ROM'unun 74880 baud copu ve yarim
 * cerceveler bu sayede ayiklanir.
 */
#ifndef ESP_LINK_H
#define ESP_LINK_H

#include <stdint.h>
#include "esp_proto.h"

/* CC2640 uygulamasi ESP'den en fazla 256 baytlik parca ister (BRIDGE_BLOCK);
   alim tamponu ona gore. Daha uzun cerceve reddedilir. */
#define ESP_LINK_PAYLOAD_MAX  (ESP_READ_RSP_HDR + 256U)
#define ESP_LINK_FRAME_MAX    (ESP_PROTO_HDR_LEN + ESP_LINK_PAYLOAD_MAX + ESP_PROTO_CRC_LEN)

typedef struct {
    uint8_t  state;
    uint16_t idx;
    uint16_t need;                       /* toplam cerceve uzunlugu */
    uint8_t  buf[ESP_LINK_FRAME_MAX];
    uint32_t bad_crc;                    /* istatistik */
} esp_rx_t;

#define ESP_RX_CMD(r)      ((r)->buf[2])
#define ESP_RX_SEQ(r)      ((r)->buf[3])
#define ESP_RX_LEN(r)      ((uint16_t)((r)->buf[4] | ((uint16_t)(r)->buf[5] << 8)))
#define ESP_RX_PAYLOAD(r)  (&(r)->buf[ESP_PROTO_HDR_LEN])

void     esp_rx_reset(esp_rx_t *r);
int      esp_rx_feed(esp_rx_t *r, uint8_t b);    /* 1 = cerceve hazir */

/* out en az ESP_PROTO_HDR_LEN + len + 4 bayt olmali; toplam uzunlugu dondurur */
uint16_t esp_frame_build(uint8_t *out, uint8_t cmd, uint8_t seq,
                         const uint8_t *payload, uint16_t len);

static inline void esp_put16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8);
}
static inline uint16_t esp_get16(const uint8_t *p)
{
    return (uint16_t)(p[0] | ((uint16_t)p[1] << 8));
}

#endif /* ESP_LINK_H */
