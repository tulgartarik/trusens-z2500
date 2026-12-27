/*
 * disp.c - SM1628C (TM1628 uyumlu) surucu, bit-bang.
 * Protokol: STB LOW iken bayt gonderilir, LSB once; CLK bostayken HIGH,
 * veri CLK yukselen kenarinda okunur. Komutlar:
 *   0x03       goruntu modu 7 grid x 10 seg
 *   0x40       veri yazma, adres otomatik artar
 *   0xC0 + 14B bellek
 *   0x88 | p   goruntu acik, parlaklik p (0..7);  0x80 kapali
 *
 * Pinler kartta olculdu (2026-12-23): PB6 STB, PB3 CLK, PB4 DIO.
 */
#include "gd32f3x0.h"
#include "disp.h"
#include "cc_link.h"

#define DISP_PORT    GPIOB
#define DISP_STB     GPIO_PIN_6     /* cip bacak 4 */
#define DISP_CLK     GPIO_PIN_3     /* cip bacak 3 */
#define DISP_DIO     GPIO_PIN_4     /* cip bacak 2 */
#define DISP_BRIGHT  4U

static void pin(uint32_t p, int v)
{
    gpio_bit_write(DISP_PORT, p, v ? SET : RESET);
}

static void tx_byte(uint8_t b)
{
    uint8_t i;
    for(i = 0U; i < 8U; i++) {
        pin(DISP_CLK, 0);
        pin(DISP_DIO, b & 1U);
        cc_delay_us(5U);
        pin(DISP_CLK, 1);
        cc_delay_us(5U);
        b >>= 1;
    }
}

static void cmd(uint8_t c)
{
    pin(DISP_STB, 0);
    cc_delay_us(5U);
    tx_byte(c);
    pin(DISP_STB, 1);
    cc_delay_us(5U);
}

void disp_raw(const uint8_t *ram14)
{
    uint8_t i;
    cmd(0x03U);
    cmd(0x40U);
    pin(DISP_STB, 0);
    cc_delay_us(5U);
    tx_byte(0xC0U);
    for(i = 0U; i < 14U; i++) {
        tx_byte(ram14[i]);
    }
    pin(DISP_STB, 1);
    cc_delay_us(5U);
    cmd((uint8_t)(0x88U | DISP_BRIGHT));
}

void disp_off(void)
{
    cmd(0x80U);
}

void disp_init(void)
{
    static const uint8_t blank[14] = {0};
    const uint32_t all = DISP_STB | DISP_CLK | DISP_DIO;

    rcu_periph_clock_enable(RCU_GPIOB);
    gpio_bit_set(DISP_PORT, all);
    gpio_mode_set(DISP_PORT, GPIO_MODE_OUTPUT, GPIO_PUPD_NONE, all);
    gpio_output_options_set(DISP_PORT, GPIO_OTYPE_PP, GPIO_OSPEED_2MHZ, all);

    disp_raw(blank);
    disp_off();
}


/* Esleme (kart testi, 2026-12-23): GRID1..3 = soldan haneler,
   SEG1..7 = a..g (varsayim: standart sira), SEG8 = nokta,
   durum LED'i GRID4 + SEG8. */
#define DIGITS       3U
#define STATUS_ADDR  6U              /* GRID4 */
#define STATUS_BIT   0x80U           /* SEG8  */

/*                 a=b0 b=b1 c=b2 d=b3 e=b4 f=b5 g=b6 */
static const uint8_t font[10] = {
    0x3F, 0x06, 0x5B, 0x4F, 0x66, 0x6D, 0x7D, 0x07, 0x7F, 0x6F };
#define SEG_DASH 0x40U

void disp_show(uint16_t value, uint8_t status)
{
    static uint16_t last_v = 0xAAAAU;
    static uint8_t  last_s = 0xAAU;
    uint8_t ram[14] = {0};
    uint8_t d;

    if((value == last_v) && (status == last_s)) {
        return;
    }
    last_v = value;
    last_s = status;

    if(value == DISP_OFF) {
        disp_raw(ram);
        disp_off();
        return;
    }
    if(value == DISP_DASH) {
        for(d = 0U; d < DIGITS; d++) {
            ram[d * 2U] = SEG_DASH;
        }
    } else {
        if(value > 999U) {
            value = 999U;
        }
        ram[4] = font[value % 10U];
        if(value >= 10U) {
            ram[2] = font[(value / 10U) % 10U];
        }
        if(value >= 100U) {
            ram[0] = font[value / 100U];
        }
    }
    if(status) {
        ram[STATUS_ADDR] |= STATUS_BIT;
    }
    disp_raw(ram);
}
