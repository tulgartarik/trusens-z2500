/*
 * cc_link.c - GD32 SPI1 <-> CC2640 cerceve katmani
 *
 *   PB12 NSS -> DIO12, PB13 SCK -> DIO10, PB14 MISO <- DIO9,
 *   PB15 MOSI -> DIO11 (AF0), PA8 <- DIO8 (SLAVE_READY)
 */
#include "gd32f3x0.h"
#include "cc_link.h"

#define CC_NSS_PORT     GPIOB
#define CC_NSS_PIN      GPIO_PIN_12
#define CC_RDY_PORT     GPIOA
#define CC_RDY_PIN      GPIO_PIN_8
#define CC_RDY()        (SET == gpio_input_bit_get(CC_RDY_PORT, CC_RDY_PIN))

#define SPI_WAIT        20000U

static uint16_t g_seq = 1U;
static uint32_t g_ms = 0U;
static uint32_t g_last_cyc = 0U;
static uint32_t g_cyc_acc = 0U;

uint32_t cc_millis(void)
{
    uint32_t now = DWT->CYCCNT;
    uint32_t per_ms = SystemCoreClock / 1000U;
    g_cyc_acc += now - g_last_cyc;
    g_last_cyc = now;
    while(g_cyc_acc >= per_ms) {
        g_cyc_acc -= per_ms;
        g_ms++;
    }
    return g_ms;
}

void cc_delay_us(uint32_t us)
{
    uint32_t start = DWT->CYCCNT;
    uint32_t n = us * (SystemCoreClock / 1000000U);
    while((DWT->CYCCNT - start) < n) {
    }
}

void cc_link_init(void)
{
    spi_parameter_struct p;

    /* DWT cevrim sayaci */
    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
    DWT->CYCCNT = 0U;
    DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
    g_last_cyc = 0U;

    rcu_periph_clock_enable(RCU_GPIOA);
    rcu_periph_clock_enable(RCU_GPIOB);
    rcu_periph_clock_enable(RCU_SPI1);

    gpio_af_set(GPIOB, GPIO_AF_0, GPIO_PIN_13 | GPIO_PIN_14 | GPIO_PIN_15);
    gpio_mode_set(GPIOB, GPIO_MODE_AF, GPIO_PUPD_NONE, GPIO_PIN_13 | GPIO_PIN_15);
    gpio_mode_set(GPIOB, GPIO_MODE_AF, GPIO_PUPD_PULLUP, GPIO_PIN_14);
    gpio_output_options_set(GPIOB, GPIO_OTYPE_PP, GPIO_OSPEED_50MHZ,
                            GPIO_PIN_13 | GPIO_PIN_15);

    gpio_bit_set(CC_NSS_PORT, CC_NSS_PIN);
    gpio_mode_set(CC_NSS_PORT, GPIO_MODE_OUTPUT, GPIO_PUPD_NONE, CC_NSS_PIN);
    gpio_output_options_set(CC_NSS_PORT, GPIO_OTYPE_PP, GPIO_OSPEED_50MHZ, CC_NSS_PIN);

    gpio_mode_set(CC_RDY_PORT, GPIO_MODE_INPUT, GPIO_PUPD_PULLDOWN, CC_RDY_PIN);

    spi_i2s_deinit(SPI1);
    spi_struct_para_init(&p);
    p.trans_mode           = SPI_TRANSMODE_FULLDUPLEX;
    p.device_mode          = SPI_MASTER;
    p.frame_size           = SPI_FRAMESIZE_8BIT;
    p.clock_polarity_phase = SPI_CK_PL_LOW_PH_2EDGE;   /* ANA SURUM: mod 1 */
    p.nss                  = SPI_NSS_SOFT;
    p.prescale             = SPI_PSC_32;               /* ~1.3 MHz */
    p.endian               = SPI_ENDIAN_MSB;
    spi_init(SPI1, &p);
    spi_enable(SPI1);
}

static int spi1_byte(uint8_t tx, uint8_t *rx)
{
    uint32_t t = SPI_WAIT;
    while(RESET == spi_i2s_flag_get(SPI1, SPI_FLAG_TBE)) {
        if(0U == --t) return -1;
    }
    spi_i2s_data_transmit(SPI1, tx);
    t = SPI_WAIT;
    while(RESET == spi_i2s_flag_get(SPI1, SPI_FLAG_RBNE)) {
        if(0U == --t) return -1;
    }
    *rx = (uint8_t)spi_i2s_data_receive(SPI1);
    t = SPI_WAIT;
    while(SET == spi_i2s_flag_get(SPI1, SPI_FLAG_TRANS)) {
        if(0U == --t) return -1;
    }
    return 0;
}

static int wait_ready(uint32_t timeout_ms)
{
    uint32_t t0 = cc_millis();
    while(!CC_RDY()) {
        if((cc_millis() - t0) >= timeout_ms) {
            return CC_ERR_TIMEOUT;
        }
    }
    return CC_OK;
}

int cc_send_frame(const uint8_t *tx, uint8_t *rx, uint32_t ready_timeout_ms)
{
    uint32_t i;
    uint8_t dummy;

    if(CC_OK != wait_ready(ready_timeout_ms)) {
        return CC_ERR_TIMEOUT;
    }
    /* ANA SURUM: SPI mod 1 (CPHA=1). CC2640 SSI slave SPH=1'de CS tum
       cerceve boyunca LOW kalabilir; baytlar arka arkaya gider. */
    gpio_bit_reset(CC_NSS_PORT, CC_NSS_PIN);
    cc_delay_us(2U);
    for(i = 0U; i < OTA_FRAME_LEN; i++) {
        if(0 != spi1_byte(tx[i], (rx != 0) ? &rx[i] : &dummy)) {
            gpio_bit_set(CC_NSS_PORT, CC_NSS_PIN);
            return CC_ERR_SPI;
        }
    }
    cc_delay_us(2U);
    gpio_bit_set(CC_NSS_PORT, CC_NSS_PIN);

    /* CC2640 cerceveyi alinca DIO8'i LOW yapar; sonraki cerceve hala HIGH
       olan DIO8'i gorup erken baslamasin diye LOW'u bekle (en cok 2 ms). */
    {
        uint32_t t0 = cc_millis();
        while(CC_RDY()) {
            if((cc_millis() - t0) >= 2U) {
                break;
            }
        }
    }
    return CC_OK;
}

int cc_request(uint8_t cmd, uint32_t arg, const uint8_t *data, uint16_t len,
               uint8_t *rsp, uint32_t timeout_ms)
{
    uint8_t req[OTA_FRAME_LEN];
    uint16_t seq = g_seq++;
    uint32_t t0;
    int rc;

    ota_frame_build(req, cmd, seq, arg, data, len);
    rc = cc_send_frame(req, 0, timeout_ms);
    if(rc != CC_OK) {
        return rc;
    }

    /* CC2640 alimi bitirince DIO8'i LOW yapar; once LOW'u gor */
    t0 = cc_millis();
    while(CC_RDY()) {
        if((cc_millis() - t0) >= 2U) {
            break;          /* LOW'u kacirmis olabiliriz; seq kontrolu yakalar */
        }
    }

    ota_frame_build(req, OTA_CMD_POLL, seq, 0U, 0, 0U);
    rc = cc_send_frame(req, rsp, timeout_ms);
    if(rc != CC_OK) {
        return rc;
    }
    if(0 != ota_frame_check(rsp)) {
        return CC_ERR_FRAME;
    }
    if((OTA_F_CMD(rsp) != OTA_RSP(cmd)) || (OTA_F_SEQ(rsp) != seq)) {
        return CC_ERR_SEQ;
    }
    return CC_OK;
}
