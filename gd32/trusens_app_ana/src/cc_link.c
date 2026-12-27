/*
 * cc_link.c - GD32 SPI1 <-> CC2640 cerceve katmani
 *
 *   PB12 NSS -> DIO12, PB13 SCK -> DIO10, PB14 MISO <- DIO9,
 *   PB15 MOSI -> DIO11 (AF0), PA8 <- DIO8 (SLAVE_READY)
 *
 * ANA SURUM (kabloyla yuklenir; CC2640 ve GD32 bootloader ile birlikte):
 *   SPI mod 1 (CPOL 0, CPHA 1), CS 80 baytlik cerceve boyunca LOW.
 *   Aktarim DMA ile: SPI1_RX = DMA CH3, SPI1_TX = DMA CH4 (CH1/CH2 nRF24'te).
 *   Istek/cevap bir durum makinesi; ana dongu DIO8 beklerken ve aktarim
 *   sirasinda durmaz. Cerceve bicimi, CRC ve komutlar degismedi.
 */
#include "gd32f3x0.h"
#include "cc_link.h"

#define CC_NSS_PORT     GPIOB
#define CC_NSS_PIN      GPIO_PIN_12
#define CC_RDY_PORT     GPIOA
#define CC_RDY_PIN      GPIO_PIN_8
#define CC_RDY()        (SET == gpio_input_bit_get(CC_RDY_PORT, CC_RDY_PIN))

#define SPI_WAIT        20000U

#define CC_DMA_RX_CH    3U
#define CC_DMA_TX_CH    4U
#define CC_XFER_MS      5U      /* 80 bayt @1.3 MHz ~0,5 ms */
#define CC_LOW_WAIT_MS  2U      /* cerceve sonrasi DIO8 LOW beklemesi */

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
    p.clock_polarity_phase = SPI_CK_PL_LOW_PH_2EDGE;   /* mod 1 */
    p.nss                  = SPI_NSS_SOFT;
    p.prescale             = SPI_PSC_32;               /* ~1.3 MHz */
    p.endian               = SPI_ENDIAN_MSB;
    spi_init(SPI1, &p);
    spi_enable(SPI1);

    /* DMA kanallari (yazmac duzeyinde, nrf24.c ile ayni yol) */
    rcu_periph_clock_enable(RCU_DMA);
    DMA_CHCTL(CC_DMA_RX_CH) = 0U;
    DMA_CHCTL(CC_DMA_TX_CH) = 0U;
    DMA_CHPADDR(CC_DMA_RX_CH) = (uint32_t)&SPI_DATA(SPI1);
    DMA_CHPADDR(CC_DMA_TX_CH) = (uint32_t)&SPI_DATA(SPI1);
}


/* ------------------------------------------------------------------ */
/* DMA aktarimi                                                        */
/* ------------------------------------------------------------------ */

static uint8_t g_txf[OTA_FRAME_LEN];
static uint8_t g_rxf[OTA_FRAME_LEN];

static void dma_stop(void)
{
    DMA_CHCTL(CC_DMA_RX_CH) &= ~DMA_CHXCTL_CHEN;
    DMA_CHCTL(CC_DMA_TX_CH) &= ~DMA_CHXCTL_CHEN;
    SPI_CTL1(SPI1) &= ~(SPI_CTL1_DMAREN | SPI_CTL1_DMATEN);
    DMA_INTC = DMA_FLAG_ADD(DMA_INTC_GIFC, CC_DMA_RX_CH) |
               DMA_FLAG_ADD(DMA_INTC_GIFC, CC_DMA_TX_CH);
    while(RESET != spi_i2s_flag_get(SPI1, SPI_FLAG_RBNE)) {
        (void)spi_i2s_data_receive(SPI1);
    }
}

static void dma_start(void)
{
    DMA_INTC = DMA_FLAG_ADD(DMA_INTC_GIFC, CC_DMA_RX_CH) |
               DMA_FLAG_ADD(DMA_INTC_GIFC, CC_DMA_TX_CH);
    DMA_CHMADDR(CC_DMA_RX_CH) = (uint32_t)g_rxf;
    DMA_CHCNT(CC_DMA_RX_CH)   = OTA_FRAME_LEN;
    DMA_CHCTL(CC_DMA_RX_CH)   = DMA_CHXCTL_MNAGA | (2U << 12);     /* yuksek oncelik */
    DMA_CHMADDR(CC_DMA_TX_CH) = (uint32_t)g_txf;
    DMA_CHCNT(CC_DMA_TX_CH)   = OTA_FRAME_LEN;
    DMA_CHCTL(CC_DMA_TX_CH)   = DMA_CHXCTL_MNAGA | DMA_CHXCTL_DIR;

    gpio_bit_reset(CC_NSS_PORT, CC_NSS_PIN);   /* CS cerceve boyunca LOW */
    cc_delay_us(2U);
    SPI_CTL1(SPI1) |= SPI_CTL1_DMAREN;         /* once RX, bayt kacmasin */
    DMA_CHCTL(CC_DMA_RX_CH) |= DMA_CHXCTL_CHEN;
    DMA_CHCTL(CC_DMA_TX_CH) |= DMA_CHXCTL_CHEN;
    SPI_CTL1(SPI1) |= SPI_CTL1_DMATEN;         /* aktarim baslar */
}

static int dma_done(void)
{
    return (RESET != (DMA_INTF & DMA_FLAG_ADD(DMA_INTF_FTFIF, CC_DMA_RX_CH))) ? 1 : 0;
}

/* ------------------------------------------------------------------ */
/* Istek / cevap durum makinesi                                        */
/* ------------------------------------------------------------------ */

enum { S_IDLE, S_WAIT_RDY, S_XFER, S_WAIT_LOW, S_DONE };

static uint8_t  g_state = S_IDLE;
static uint8_t  g_phase;            /* 1: istek, 2: POLL (cevap) */
static uint8_t  g_want_rsp;
static uint8_t  g_cmd;
static uint16_t g_req_seq;
static uint32_t g_timeout;
static uint32_t g_t0;
static int      g_rc;
static uint8_t  g_rsp[OTA_FRAME_LEN];

volatile uint32_t cc_dma_xfer = 0U;     /* debug: biten DMA cerceveleri */
volatile uint32_t cc_dma_err  = 0U;     /* debug: DMA zaman asimi */

int cc_start(uint8_t cmd, uint32_t arg, const uint8_t *data, uint16_t len,
             int want_rsp, uint32_t timeout_ms)
{
    if(g_state != S_IDLE) {
        return CC_ERR_BUSY;
    }
    g_cmd      = cmd;
    g_req_seq  = want_rsp ? g_seq++ : 0U;
    g_want_rsp = want_rsp ? 1U : 0U;
    g_timeout  = timeout_ms;
    g_phase    = 1U;
    ota_frame_build(g_txf, cmd, g_req_seq, arg, data, len);
    g_t0    = cc_millis();
    g_state = S_WAIT_RDY;
    return CC_OK;
}

static void finish(int rc)
{
    g_rc = rc;
    g_state = S_DONE;
}

int cc_task(void)
{
    uint32_t now = cc_millis();

    switch(g_state) {
    case S_IDLE:
        return CC_IDLE;

    case S_WAIT_RDY:
        if(CC_RDY()) {
            dma_start();
            g_t0 = now;
            g_state = S_XFER;
        } else if((now - g_t0) >= g_timeout) {
            finish(CC_ERR_TIMEOUT);
        }
        return CC_PENDING;

    case S_XFER:
        if(dma_done()) {
            uint32_t t = SPI_WAIT;
            while((SET == spi_i2s_flag_get(SPI1, SPI_FLAG_TRANS)) && --t) {
            }
            cc_delay_us(2U);
            gpio_bit_set(CC_NSS_PORT, CC_NSS_PIN);
            dma_stop();
            cc_dma_xfer++;
            g_t0 = now;
            g_state = S_WAIT_LOW;
        } else if((now - g_t0) >= CC_XFER_MS) {
            gpio_bit_set(CC_NSS_PORT, CC_NSS_PIN);
            dma_stop();
            cc_dma_err++;
            finish(CC_ERR_SPI);
        }
        return CC_PENDING;

    case S_WAIT_LOW:
        /* CC2640 cerceveyi alinca DIO8'i LOW yapar; sonraki cerceve hala
           HIGH olan DIO8'i gorup erken baslamasin (en cok 2 ms bekle,
           kacirilirsa seq kontrolu yakalar) */
        if(CC_RDY() && ((now - g_t0) < CC_LOW_WAIT_MS)) {
            return CC_PENDING;
        }
        if((g_phase == 1U) && g_want_rsp) {
            ota_frame_build(g_txf, OTA_CMD_POLL, g_req_seq, 0U, 0, 0U);
            g_phase = 2U;
            g_t0 = now;
            g_state = S_WAIT_RDY;
            return CC_PENDING;
        }
        if(g_phase == 2U) {
            uint32_t i;
            for(i = 0U; i < OTA_FRAME_LEN; i++) {
                g_rsp[i] = g_rxf[i];
            }
            if(0 != ota_frame_check(g_rsp)) {
                finish(CC_ERR_FRAME);
            } else if((OTA_F_CMD(g_rsp) != OTA_RSP(g_cmd)) || (OTA_F_SEQ(g_rsp) != g_req_seq)) {
                finish(CC_ERR_SEQ);
            } else {
                finish(CC_OK);
            }
        } else {
            finish(CC_OK);
        }
        return CC_PENDING;

    case S_DONE:
    default:
        g_state = S_IDLE;
        return g_rc;                /* sonuc bir kez doner */
    }
}

const uint8_t *cc_response(void)
{
    return g_rsp;
}
