/*
 * esp_link.c - esp_proto.h cerceve katmani
 */
#include "esp_link.h"
#include "ota_proto.h"      /* ota_crc32_update, ota_put32, ota_get32 */

enum { ST_SYNC0 = 0, ST_SYNC1, ST_HDR, ST_BODY };

void esp_rx_reset(esp_rx_t *r)
{
    r->state = ST_SYNC0;
    r->idx = 0U;
    r->need = 0U;
}

/* 0 = devam, 1 = cerceve hazir, -1 = hata (baytlar buf[0..idx) icinde kalir) */
static int feed_one(esp_rx_t *r, uint8_t b)
{
    uint16_t len;

    switch(r->state) {
    case ST_SYNC0:
        if(b == ESP_PROTO_SYNC0) {
            r->buf[0] = b;
            r->idx = 1U;
            r->state = ST_SYNC1;
        }
        return 0;

    case ST_SYNC1:
        if(b == ESP_PROTO_SYNC1) {
            r->buf[1] = b;
            r->idx = 2U;
            r->state = ST_HDR;
        } else if(b != ESP_PROTO_SYNC0) {
            r->state = ST_SYNC0;
            r->idx = 0U;
        }
        return 0;

    case ST_HDR:
        r->buf[r->idx++] = b;
        if(r->idx == ESP_PROTO_HDR_LEN) {
            len = esp_get16(&r->buf[4]);
            if(len > ESP_PROTO_PAYLOAD_MAX) {
                return -1;
            }
            r->need = (uint16_t)(ESP_PROTO_HDR_LEN + len + ESP_PROTO_CRC_LEN);
            r->state = ST_BODY;
        }
        return 0;

    case ST_BODY:
    default:
        r->buf[r->idx++] = b;
        if(r->idx < r->need) {
            return 0;
        }
        {
            uint16_t n = (uint16_t)(r->need - ESP_PROTO_CRC_LEN);
            uint32_t c = ota_crc32_update(0U, &r->buf[2], (uint32_t)(n - 2U));
            if(c != ota_get32(&r->buf[n])) {
                r->bad_crc++;
                return -1;
            }
        }
        r->state = ST_SYNC0;
        r->idx = 0U;
        return 1;
    }
}

/*
 * Sahte bir "55 AA" (ornegin ESP ROM copu icinde) gercek cerceveyi
 * yutmasin: hata olunca tampondaki baytlar arasinda bir sonraki sync
 * aranir ve oradan yeniden islenir. Ozyineleme yok; yerinde calisir
 * (k. bayt her zaman buf[<= k]'ya yazilir).
 */
int esp_rx_feed(esp_rx_t *r, uint8_t b)
{
    int rc = feed_one(r, b);
    uint16_t m, i, k, t, j;

    if(rc >= 0) {
        return rc;
    }
    m = r->idx;
    for(;;) {
        for(i = 1U; (i < m) && (r->buf[i] != ESP_PROTO_SYNC0); i++) {
        }
        m = (uint16_t)(m - i);
        for(j = 0U; j < m; j++) {
            r->buf[j] = r->buf[i + j];
        }
        esp_rx_reset(r);
        rc = 0;
        for(k = 0U; k < m; k++) {
            rc = feed_one(r, r->buf[k]);
            if(rc != 0) {
                break;
            }
        }
        if(rc >= 0) {
            return rc;          /* 1 ise varsa kalan (nadir) baytlar atilir */
        }
        /* k'da yine hata: buf[0..idx) + islenmemis kuyruk buf[k+1..m) */
        t = (uint16_t)(m - (k + 1U));
        for(j = 0U; j < t; j++) {
            r->buf[r->idx + j] = r->buf[k + 1U + j];
        }
        m = (uint16_t)(r->idx + t);
    }
}

uint16_t esp_frame_build(uint8_t *out, uint8_t cmd, uint8_t seq,
                         const uint8_t *payload, uint16_t len)
{
    uint16_t i;
    uint16_t n;

    if(len > ESP_PROTO_PAYLOAD_MAX) {
        len = ESP_PROTO_PAYLOAD_MAX;
    }
    out[0] = ESP_PROTO_SYNC0;
    out[1] = ESP_PROTO_SYNC1;
    out[2] = cmd;
    out[3] = seq;
    esp_put16(&out[4], len);
    for(i = 0U; i < len; i++) {
        out[ESP_PROTO_HDR_LEN + i] = payload[i];
    }
    n = (uint16_t)(ESP_PROTO_HDR_LEN + len);
    ota_put32(&out[n], ota_crc32_update(0U, &out[2], (uint32_t)(n - 2U)));
    return (uint16_t)(n + ESP_PROTO_CRC_LEN);
}
