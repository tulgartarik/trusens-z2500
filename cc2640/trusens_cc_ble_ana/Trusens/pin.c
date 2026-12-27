/*
 * pin.c - Bluetooth PIN ile sahiplenme (bkz. pin.h)
 */
#include <string.h>
#include "pin.h"
#include "esp_proto.h"

#define REC_MAGIC       0xA5U

static uint8_t rec_sum(const uint8_t *rec)
{
    uint8_t s = 0x5AU, i;
    for(i = 0U; i < (PIN_REC_LEN - 1U); i++) {
        s = (uint8_t)((s << 1) | (s >> 7)) ^ rec[i];
    }
    return s;
}

static int digits_ok(const uint8_t *d)
{
    uint8_t i;
    for(i = 0U; i < PIN_LEN; i++) {
        if((d[i] < '0') || (d[i] > '9')) {
            return 0;
        }
    }
    return 1;
}

void pin_init(pin_t *p, const uint8_t *rec)
{
    memset(p, 0, sizeof(*p));
    if((rec != 0) && (rec[0] == REC_MAGIC) && (rec[PIN_REC_LEN - 1U] == rec_sum(rec)) &&
       digits_ok(&rec[1])) {
        memcpy(p->pin, &rec[1], PIN_LEN);
        p->claimed = 1U;
    }
}

/* pin NULL: sahipsiz yap. Kayit yazilamazsa bellekteki durum degismez */
static uint8_t store(pin_t *p, const uint8_t *pin, pin_save_t save)
{
    uint8_t rec[PIN_REC_LEN];

    memset(rec, 0, sizeof(rec));
    if(pin != 0) {
        rec[0] = REC_MAGIC;
        memcpy(&rec[1], pin, PIN_LEN);
        rec[PIN_REC_LEN - 1U] = rec_sum(rec);
    }
    if(save(rec) != 0) {
        return PIN_R_FLASH;
    }
    memcpy(p->pin, &rec[1], PIN_LEN);
    p->claimed = (pin != 0) ? 1U : 0U;
    p->fails = 0U;
    return PIN_R_OK;
}

static void pair(pin_out_t *out, uint8_t op, const uint8_t *key, uint8_t name_len)
{
    out->pair[0] = op;
    memset(&out->pair[1], 0, PIN_KEY_LEN);
    if(key != 0) {
        memcpy(&out->pair[1], key, PIN_KEY_LEN);
        memcpy(&out->pair[2U + PIN_KEY_LEN], &key[PIN_KEY_LEN], name_len);
    }
    out->pair[1U + PIN_KEY_LEN] = name_len;
    out->pair_len = (uint8_t)(2U + PIN_KEY_LEN + name_len);
}

uint8_t pin_lock_s(pin_t *p, uint32_t now_ms)
{
    uint32_t t = now_ms - p->lock_ms;

    if(!p->locked) {
        return 0U;
    }
    if(t >= PIN_LOCK_MS) {
        p->locked = 0U;
        p->fails = 0U;
        return 0U;
    }
    return (uint8_t)((PIN_LOCK_MS - t + 999U) / 1000U);
}

uint8_t pin_tries_left(const pin_t *p)
{
    return (uint8_t)(PIN_TRIES - p->fails);
}

static uint8_t login(pin_t *p, const uint8_t *pin, uint32_t now_ms)
{
    uint8_t i, d = 0U;

    if(!p->claimed) {
        return PIN_R_UNCLAIMED;
    }
    if(pin_lock_s(p, now_ms) != 0U) {
        return PIN_R_LOCKED;
    }
    for(i = 0U; i < PIN_LEN; i++) {
        d |= (uint8_t)(p->pin[i] ^ pin[i]);
    }
    if(d == 0U) {
        p->fails = 0U;
        return PIN_R_OK;
    }
    if(++p->fails >= PIN_TRIES) {
        p->locked = 1U;
        p->lock_ms = now_ms;
    }
    return PIN_R_WRONG;
}

void pin_message(pin_t *p, const uint8_t *msg, uint8_t len, uint8_t auth, uint8_t esp_ok,
                 uint32_t now_ms, pin_save_t save, pin_out_t *out)
{
    const uint8_t *d = &msg[2], *key = &msg[2U + PIN_LEN];
    uint8_t n, op, has_key;

    memset(out, 0, sizeof(*out));
    out->auth = 0xFFU;
    out->result = PIN_R_FORMAT;
    if((len < 2U) || (len > PIN_MSG_MAX) || (msg[1] != (uint8_t)(len - 2U))) {
        return;
    }
    op = msg[0];
    n = msg[1];
    has_key = (n >= (PIN_LEN + PIN_KEY_LEN)) ? 1U : 0U;
    if(op == PIN_OP_RESET) {
        if(n != 0U) {
            return;
        }
    } else if(!(has_key || ((op == PIN_OP_LOGIN) && (n == PIN_LEN))) || !digits_ok(d)) {
        return;
    }

    switch(op) {
    case PIN_OP_CLAIM:
        if(p->claimed) {
            out->result = PIN_R_CLAIMED;
            return;
        }
        break;
    case PIN_OP_LOGIN:
        out->result = login(p, d, now_ms);
        if(out->result == PIN_R_OK) {
            out->auth = 1U;
            if(has_key) {
                pair(out, ESP_PAIR_ADD, key, (uint8_t)(n - PIN_LEN - PIN_KEY_LEN));
            }
        }
        return;
    case PIN_OP_CHANGE:
    case PIN_OP_RESET:
        if(!auth || !p->claimed) {
            out->result = PIN_R_NOAUTH;
            return;
        }
        break;
    default:
        return;
    }

    if(op == PIN_OP_RESET) {
        /* eski telefonlarin uzaktan erisimi kalmasin: ESP'ye ulasilamiyorsa sifirlama */
        out->result = esp_ok ? store(p, 0, save) : PIN_R_ESP;
        if(out->result == PIN_R_OK) {
            out->auth = 0U;
            pair(out, ESP_PAIR_RESET, 0, 0U);
        }
        return;
    }
    /* CLAIM, CHANGE: yalniz bu telefon kalir, digerleri yeni PIN'i girer */
    out->result = store(p, d, save);
    if(out->result == PIN_R_OK) {
        out->auth = 1U;
        pair(out, ESP_PAIR_ONLY, key, (uint8_t)(n - PIN_LEN - PIN_KEY_LEN));
    }
}
