/*
 * test_pin.c - pin.c masaustu testi
 *
 *   gcc -I../Trusens -o test_pin test_pin.c ../Trusens/pin.c && ./test_pin
 */
#include <stdio.h>
#include <string.h>
#include "pin.h"
#include "esp_proto.h"

static int fails = 0;
#define CHECK(c) do { if(!(c)) { printf("HATA %s:%d: %s\n", __FILE__, __LINE__, #c); fails++; } } while(0)

static uint8_t snv[PIN_REC_LEN];
static int save_err, saves;
static int save(const uint8_t *r) { if(save_err) return -1; saves++; memcpy(snv, r, PIN_REC_LEN); return 0; }

static pin_t P;
static pin_out_t O;
static uint32_t now = 0xFFFFF000U;      /* sayac tasmasi da denensin */

static uint8_t send(uint8_t op, const char *pin, int key, const char *name, uint8_t auth)
{
    uint8_t m[PIN_MSG_MAX], n = 0;
    if(pin) { memcpy(&m[2], pin, 6); n = 6; }
    if(key) { memset(&m[2 + n], key, 16); n += 16; }
    if(name) { memcpy(&m[2 + n], name, strlen(name)); n += (uint8_t)strlen(name); }
    m[0] = op; m[1] = n;
    pin_message(&P, m, (uint8_t)(n + 2), auth, 1, now, save, &O);
    return O.result;
}

int main(void)
{
    uint8_t m[PIN_MSG_MAX + 1] = { 0 }, i;

    memset(snv, 0xFF, sizeof(snv));
    pin_init(&P, 0);    CHECK(!P.claimed);
    pin_init(&P, snv);  CHECK(!P.claimed);
    memset(m, 0, 8); pin_init(&P, m); CHECK(!P.claimed);

    /* sahipsiz */
    CHECK(send(PIN_OP_LOGIN, "000000", 0, 0, 0) == PIN_R_UNCLAIMED && O.auth == 0xFF && !O.pair_len);
    CHECK(send(PIN_OP_CHANGE, "123456", 1, 0, 0) == PIN_R_NOAUTH);
    CHECK(send(PIN_OP_RESET, 0, 0, 0, 0) == PIN_R_NOAUTH);
    /* bicim */
    CHECK(send(PIN_OP_CLAIM, "12a456", 1, 0, 0) == PIN_R_FORMAT);
    CHECK(send(PIN_OP_CLAIM, "123456", 0, 0, 0) == PIN_R_FORMAT);
    CHECK(send(9, "123456", 1, 0, 1) == PIN_R_FORMAT);
    m[0] = PIN_OP_CLAIM; m[1] = 22;
    pin_message(&P, m, 10, 0, 1, now, save, &O); CHECK(O.result == PIN_R_FORMAT);
    pin_message(&P, m, 1, 0, 1, now, save, &O);  CHECK(O.result == PIN_R_FORMAT);
    CHECK(!P.claimed && saves == 0);
    /* flash hatasi: sahiplenme olmaz */
    save_err = 1; CHECK(send(PIN_OP_CLAIM, "123456", 1, "Pixel", 0) == PIN_R_FLASH && !P.claimed && O.auth == 0xFF && !O.pair_len);
    save_err = 0;
    /* sahiplenme */
    CHECK(send(PIN_OP_CLAIM, "123456", 0x31, "Pixel", 0) == PIN_R_OK && O.auth == 1 && P.claimed);
    CHECK(O.pair_len == 23 && O.pair[0] == ESP_PAIR_ONLY && O.pair[1] == 0x31 && O.pair[16] == 0x31 && O.pair[17] == 5 && !memcmp(&O.pair[18], "Pixel", 5));
    CHECK(send(PIN_OP_CLAIM, "999999", 0x32, 0, 0) == PIN_R_CLAIMED && !O.pair_len);
    /* yeniden baslama: kayit kalir */
    pin_init(&P, snv); CHECK(P.claimed && !memcmp(P.pin, "123456", 6));
    snv[3] ^= 1; { pin_t q; pin_init(&q, snv); CHECK(!q.claimed); } snv[3] ^= 1;
    /* giris */
    CHECK(send(PIN_OP_LOGIN, "123456", 0, 0, 0) == PIN_R_OK && O.auth == 1 && !O.pair_len);
    CHECK(send(PIN_OP_LOGIN, "123456", 0x33, "123456789012345678901234", 0) == PIN_R_OK && O.pair[0] == ESP_PAIR_ADD && O.pair_len == 42);
    /* deneme siniri */
    for(i = 0; i < 4; i++) CHECK(send(PIN_OP_LOGIN, "000000", 0, 0, 0) == PIN_R_WRONG && pin_tries_left(&P) == 4 - i && O.auth == 0xFF);
    CHECK(send(PIN_OP_LOGIN, "123456", 0, 0, 0) == PIN_R_OK && pin_tries_left(&P) == 5);
    for(i = 0; i < 5; i++) CHECK(send(PIN_OP_LOGIN, "000000", 0, 0, 0) == PIN_R_WRONG);
    CHECK(pin_lock_s(&P, now) == 60 && pin_tries_left(&P) == 0);
    CHECK(send(PIN_OP_LOGIN, "123456", 0, 0, 0) == PIN_R_LOCKED && O.auth == 0xFF);
    now += 59500; CHECK(pin_lock_s(&P, now) == 1 && send(PIN_OP_LOGIN, "123456", 0, 0, 0) == PIN_R_LOCKED);
    now += 500; CHECK(pin_lock_s(&P, now) == 0 && pin_tries_left(&P) == 5);
    CHECK(send(PIN_OP_LOGIN, "123456", 0, 0, 0) == PIN_R_OK);
    /* degistirme */
    CHECK(send(PIN_OP_CHANGE, "654321", 0x31, 0, 0) == PIN_R_NOAUTH);
    CHECK(send(PIN_OP_CHANGE, "654321", 0x31, 0, 1) == PIN_R_OK && O.pair[0] == ESP_PAIR_ONLY);
    CHECK(send(PIN_OP_LOGIN, "123456", 0, 0, 0) == PIN_R_WRONG);
    CHECK(send(PIN_OP_LOGIN, "654321", 0, 0, 0) == PIN_R_OK);
    /* sifirlama */
    CHECK(send(PIN_OP_RESET, 0, 0, 0, 0) == PIN_R_NOAUTH && P.claimed);
    m[0] = PIN_OP_RESET; m[1] = 0;
    pin_message(&P, m, 2, 1, 0, now, save, &O); CHECK(O.result == PIN_R_ESP && P.claimed);
    CHECK(send(PIN_OP_RESET, 0, 0, 0, 1) == PIN_R_OK && !P.claimed && O.auth == 0 && O.pair[0] == ESP_PAIR_RESET && O.pair_len == 18);
    pin_init(&P, snv); CHECK(!P.claimed);
    CHECK(send(PIN_OP_CLAIM, "111111", 1, 0, 0) == PIN_R_OK);

    printf(fails ? "%d HATA\n" : "pin: hepsi tamam\n", fails);
    return fails != 0;
}
