/*
 * nrf24.c - nRF24L01 alicisi (SPI0), SensorPod paketleri (main.c'den tasindi,
 * davranis ayni).
 *
 * Baglanti: PA5 SPI0_SCK, PA6 SPI0_MISO, PA7 SPI0_MOSI (AF0),
 *           PC5 CSN, PC4 CE, PB0 IRQ (aktif LOW)
 *
 * Yapilandirma (kullanicinin verdigi siraya birebir uygun):
 *   TX_ADDR=00 01 02 03, EN_AA=01, EN_RXADDR=01, SETUP_AW=02 (4 bayt),
 *   SETUP_RETR=1A, RF_CH=45 (2469 MHz), RX_PW_P0=12 (18 bayt),
 *   RX_ADDR_P0=B0 01 EB B3, RF_SETUP=0E, CONFIG=0F (PWR_UP, CRC 2B, RX),
 *   STATUS=70.
 *   Not: RF_SETUP=0x0E -> 2 Mbps, PA seviyesi 0 dBm (en yuksek; v42'ye kadar
 *   0x0A = -12 dBm idi). Alici modda PA seviyesi sadece ACK gonderimini etkiler.
 *
 * Payload okuma DMA ile (SPI0_RX = DMA CH1, SPI0_TX = CH2), bkz. nrf24_poll().
 * ST-Link ile izlenebilen: nrf_rx_count, nrf_last[18], nrf_regs[9],
 *   nrf_dma_ok, nrf_dma_err
 */
#include "nrf24.h"
#include "gd32f3x0.h"
#include "systick.h"

#define SPI_TIMEOUT            20000U

/* ---------- pinler ---------- */
#define NRF_CE_PORT            GPIOC
#define NRF_CE_PIN             GPIO_PIN_4
#define NRF_CSN_PORT           GPIOC
#define NRF_CSN_PIN            GPIO_PIN_5
#define NRF_IRQ_PORT           GPIOB
#define NRF_IRQ_PIN            GPIO_PIN_0
#define NRF_CSN_LOW()          gpio_bit_reset(NRF_CSN_PORT, NRF_CSN_PIN)
#define NRF_CSN_HIGH()         gpio_bit_set(NRF_CSN_PORT, NRF_CSN_PIN)
#define NRF_CE_LOW()           gpio_bit_reset(NRF_CE_PORT, NRF_CE_PIN)
#define NRF_CE_HIGH()          gpio_bit_set(NRF_CE_PORT, NRF_CE_PIN)

/* nRF24 komut ve registerlari */
#define NRF_W_REGISTER         0x20U
#define NRF_R_RX_PAYLOAD       0x61U
#define NRF_FLUSH_TX           0xE1U
#define NRF_FLUSH_RX           0xE2U
#define NRF_NOP                0xFFU

#define NRF_REG_CONFIG         0x00U
#define NRF_REG_EN_AA          0x01U
#define NRF_REG_EN_RXADDR      0x02U
#define NRF_REG_SETUP_AW       0x03U
#define NRF_REG_SETUP_RETR     0x04U
#define NRF_REG_RF_CH          0x05U
#define NRF_REG_RF_SETUP       0x06U
#define NRF_REG_STATUS         0x07U
#define NRF_REG_RX_ADDR_P0     0x0AU
#define NRF_REG_TX_ADDR        0x10U
#define NRF_REG_RX_PW_P0       0x11U
#define NRF_REG_FIFO_STATUS    0x17U

#define NRF_STATUS_RX_DR       0x40U
#define NRF_FIFO_RX_EMPTY      0x01U

/* ---------- debug (ST-Link) ---------- */
volatile uint32_t nrf_rx_count = 0U;
volatile uint8_t  nrf_last[NRF24_PAYLOAD_SIZE];
/* geri okunan: CONFIG, EN_AA, EN_RXADDR, SETUP_AW, SETUP_RETR, RF_CH,
   RF_SETUP, RX_PW_P0, STATUS */
volatile uint8_t  nrf_regs[9];

volatile uint32_t nrf_dma_ok  = 0U;
volatile uint32_t nrf_dma_err = 0U;

/* kaba mikro saniye gecikmesi (84 MHz, -O0) */
static void delay_us(uint32_t us)
{
    volatile uint32_t n = us * (SystemCoreClock / 1000000U) / 6U;
    while(n--) {
    }
}

/* =========================================================
   GPIO / SPI0
   ========================================================= */

static void nrf_gpio_setup(void)
{
    rcu_periph_clock_enable(RCU_GPIOA);
    rcu_periph_clock_enable(RCU_GPIOB);
    rcu_periph_clock_enable(RCU_GPIOC);

    /* SPI0: PA5 SCK, PA6 MISO, PA7 MOSI -> AF0 */
    gpio_af_set(GPIOA, GPIO_AF_0, GPIO_PIN_5 | GPIO_PIN_6 | GPIO_PIN_7);
    gpio_mode_set(GPIOA, GPIO_MODE_AF, GPIO_PUPD_NONE, GPIO_PIN_5 | GPIO_PIN_7);
    gpio_mode_set(GPIOA, GPIO_MODE_AF, GPIO_PUPD_PULLUP, GPIO_PIN_6);
    gpio_output_options_set(GPIOA, GPIO_OTYPE_PP, GPIO_OSPEED_50MHZ,
                            GPIO_PIN_5 | GPIO_PIN_7);

    /* nRF24 CSN (HIGH), CE (LOW) */
    gpio_bit_set(NRF_CSN_PORT, NRF_CSN_PIN);
    gpio_bit_reset(NRF_CE_PORT, NRF_CE_PIN);
    gpio_mode_set(GPIOC, GPIO_MODE_OUTPUT, GPIO_PUPD_NONE, NRF_CE_PIN | NRF_CSN_PIN);
    gpio_output_options_set(GPIOC, GPIO_OTYPE_PP, GPIO_OSPEED_50MHZ,
                            NRF_CE_PIN | NRF_CSN_PIN);

    /* nRF24 IRQ: giris, pull-up (aktif LOW) */
    gpio_mode_set(NRF_IRQ_PORT, GPIO_MODE_INPUT, GPIO_PUPD_PULLUP, NRF_IRQ_PIN);

}

static void spi_setup(uint32_t spi, uint32_t psc)
{
    spi_parameter_struct p;

    spi_i2s_deinit(spi);
    spi_struct_para_init(&p);
    p.trans_mode           = SPI_TRANSMODE_FULLDUPLEX;
    p.device_mode          = SPI_MASTER;
    p.frame_size           = SPI_FRAMESIZE_8BIT;
    p.clock_polarity_phase = SPI_CK_PL_LOW_PH_1EDGE;   /* mod 0 */
    p.nss                  = SPI_NSS_SOFT;
    p.prescale             = psc;
    p.endian               = SPI_ENDIAN_MSB;
    spi_init(spi, &p);
    spi_enable(spi);
}

/* bir bayt gonder/al; hata -1 */
static int spi_xfer(uint32_t spi, uint8_t tx, uint8_t *rx)
{
    uint32_t t = SPI_TIMEOUT;

    while(RESET == spi_i2s_flag_get(spi, SPI_FLAG_TBE)) {
        if(0U == --t) {
            return -1;
        }
    }
    spi_i2s_data_transmit(spi, tx);

    t = SPI_TIMEOUT;
    while(RESET == spi_i2s_flag_get(spi, SPI_FLAG_RBNE)) {
        if(0U == --t) {
            return -1;
        }
    }
    *rx = (uint8_t)spi_i2s_data_receive(spi);

    t = SPI_TIMEOUT;
    while(SET == spi_i2s_flag_get(spi, SPI_FLAG_TRANS)) {
        if(0U == --t) {
            return -1;
        }
    }
    return 0;
}

static uint8_t spi0_rw(uint8_t tx)
{
    uint8_t rx = 0xFFU;
    (void)spi_xfer(SPI0, tx, &rx);
    return rx;
}

/* =========================================================
   nRF24L01
   ========================================================= */

static uint8_t nrf_cmd(uint8_t cmd)
{
    uint8_t st;
    NRF_CSN_LOW();
    st = spi0_rw(cmd);
    NRF_CSN_HIGH();
    return st;
}

static uint8_t nrf_read_reg(uint8_t reg)
{
    uint8_t v;
    NRF_CSN_LOW();
    (void)spi0_rw(reg & 0x1FU);
    v = spi0_rw(NRF_NOP);
    NRF_CSN_HIGH();
    return v;
}

static void nrf_write_reg(uint8_t reg, uint8_t val)
{
    NRF_CSN_LOW();
    (void)spi0_rw(NRF_W_REGISTER | (reg & 0x1FU));
    (void)spi0_rw(val);
    NRF_CSN_HIGH();
}

static void nrf_write_buf(uint8_t reg, const uint8_t *buf, uint8_t len)
{
    uint8_t i;
    NRF_CSN_LOW();
    (void)spi0_rw(NRF_W_REGISTER | (reg & 0x1FU));
    for(i = 0U; i < len; i++) {
        (void)spi0_rw(buf[i]);
    }
    NRF_CSN_HIGH();
}

static void nrf_read_payload(uint8_t *buf, uint8_t len)  /* yalniz nrf24_read_polled */
{
    uint8_t i;
    NRF_CSN_LOW();
    (void)spi0_rw(NRF_R_RX_PAYLOAD);
    for(i = 0U; i < len; i++) {
        buf[i] = spi0_rw(NRF_NOP);
    }
    NRF_CSN_HIGH();
}

/* ---------- nRF24 payload okuma: DMA (SPI0_RX = DMA CH1, SPI0_TX = CH2) ----------
   Komut bayti (R_RX_PAYLOAD) yoklamayla gider, 18 bayt DMA ile alinir; CPU
   bu sirada ana donguye devam eder. Bitis nrf_dma_done() ile yoklanir. */
#define NRF_DMA_RX_CH          1U
#define NRF_DMA_TX_CH          2U
#define NRF_DMA_TIMEOUT_MS     5U
#define NRF_POLL_MS            20U     /* IRQ yedegi: FIFO yoklama */


static uint8_t  nrf_dma_buf[NRF24_PAYLOAD_SIZE];
static uint8_t  nrf_dma_busy = 0U;
static uint32_t nrf_dma_t0 = 0U;

static void nrf_dma_init(void)
{
    rcu_periph_clock_enable(RCU_DMA);
    DMA_CHCTL(NRF_DMA_RX_CH) = 0U;
    DMA_CHCTL(NRF_DMA_TX_CH) = 0U;
    DMA_CHPADDR(NRF_DMA_RX_CH) = (uint32_t)&SPI_DATA(SPI0);
    DMA_CHPADDR(NRF_DMA_TX_CH) = (uint32_t)&SPI_DATA(SPI0);
}

static void nrf_dma_stop(void)
{
    DMA_CHCTL(NRF_DMA_RX_CH) &= ~DMA_CHXCTL_CHEN;
    DMA_CHCTL(NRF_DMA_TX_CH) &= ~DMA_CHXCTL_CHEN;
    SPI_CTL1(SPI0) &= ~(SPI_CTL1_DMAREN | SPI_CTL1_DMATEN);
    DMA_INTC = DMA_FLAG_ADD(DMA_INTC_GIFC, NRF_DMA_RX_CH) |
               DMA_FLAG_ADD(DMA_INTC_GIFC, NRF_DMA_TX_CH);
    while(RESET != spi_i2s_flag_get(SPI0, SPI_FLAG_RBNE)) {
        (void)spi_i2s_data_receive(SPI0);       /* artik bayt kalmasin */
    }
    nrf_dma_busy = 0U;
}

/* okumayi baslat; 0 = basladi */
static int nrf_dma_start(void)
{
    static uint8_t nop = NRF_NOP;              /* RAM'de; DMA kaynagi */

    if(nrf_dma_busy) {
        return -1;
    }
    NRF_CSN_LOW();
    (void)spi0_rw(NRF_R_RX_PAYLOAD);

    DMA_INTC = DMA_FLAG_ADD(DMA_INTC_GIFC, NRF_DMA_RX_CH) |
               DMA_FLAG_ADD(DMA_INTC_GIFC, NRF_DMA_TX_CH);
    /* RX: cevre -> bellek, bellek adresi artar, yuksek oncelik */
    DMA_CHMADDR(NRF_DMA_RX_CH) = (uint32_t)nrf_dma_buf;
    DMA_CHCNT(NRF_DMA_RX_CH)   = NRF24_PAYLOAD_SIZE;
    DMA_CHCTL(NRF_DMA_RX_CH)   = DMA_CHXCTL_MNAGA | (2U << 12);
    /* TX: bellek -> cevre, sabit NOP bayti */
    DMA_CHMADDR(NRF_DMA_TX_CH) = (uint32_t)&nop;
    DMA_CHCNT(NRF_DMA_TX_CH)   = NRF24_PAYLOAD_SIZE;
    DMA_CHCTL(NRF_DMA_TX_CH)   = DMA_CHXCTL_DIR;

    SPI_CTL1(SPI0) |= SPI_CTL1_DMAREN;          /* once RX, bayt kacmasin */
    DMA_CHCTL(NRF_DMA_RX_CH) |= DMA_CHXCTL_CHEN;
    DMA_CHCTL(NRF_DMA_TX_CH) |= DMA_CHXCTL_CHEN;
    SPI_CTL1(SPI0) |= SPI_CTL1_DMATEN;          /* aktarim baslar */

    nrf_dma_busy = 1U;
    nrf_dma_t0 = systick_ms();
    return 0;
}

/* 1: paket hazir (buf'a kopyalandi), 0: suruyor, -1: zaman asimi */
static int nrf_dma_done(uint8_t *buf)
{
    uint8_t i;
    uint32_t t = SPI_TIMEOUT;

    if(!nrf_dma_busy) {
        return -1;
    }
    if(RESET == (DMA_INTF & DMA_FLAG_ADD(DMA_INTF_FTFIF, NRF_DMA_RX_CH))) {
        if((systick_ms() - nrf_dma_t0) > NRF_DMA_TIMEOUT_MS) {
            nrf_dma_stop();
            NRF_CSN_HIGH();
            nrf_dma_err++;
            return -1;
        }
        return 0;
    }
    while((SET == spi_i2s_flag_get(SPI0, SPI_FLAG_TRANS)) && --t) {
    }
    nrf_dma_stop();
    NRF_CSN_HIGH();
    for(i = 0U; i < NRF24_PAYLOAD_SIZE; i++) {
        buf[i] = nrf_dma_buf[i];
    }
    nrf_dma_ok++;
    return 1;
}

static void nrf_init(void)
{
    static const uint8_t tx_addr[4]    = {0x00, 0x01, 0x02, 0x03};
    static const uint8_t rx_addr_p0[4] = {0xB0, 0x01, 0xEB, 0xB3};

    NRF_CE_LOW();
    delay_1ms(100U);                                     /* guc acilis */

    nrf_write_buf(NRF_REG_TX_ADDR, tx_addr, 4U);         /* 1  */
    nrf_write_reg(NRF_REG_EN_AA, 0x01U);                 /* 2  */
    nrf_write_reg(NRF_REG_EN_RXADDR, 0x01U);             /* 3  */
    nrf_write_reg(NRF_REG_SETUP_AW, 0x02U);              /* 4  */
    nrf_write_reg(NRF_REG_SETUP_RETR, 0x1AU);            /* 5  */
    nrf_write_reg(NRF_REG_RF_CH, 0x45U);                 /* 6  */
    nrf_write_reg(NRF_REG_RX_PW_P0, 0x12U);              /* 7  */
    nrf_write_buf(NRF_REG_RX_ADDR_P0, rx_addr_p0, 4U);   /* 8  */
    nrf_write_reg(NRF_REG_RF_SETUP, 0x0EU);              /* 9: 2 Mbps, 0 dBm */
    nrf_write_reg(NRF_REG_CONFIG, 0x0FU);                /* 10 */
    nrf_write_reg(NRF_REG_STATUS, 0x70U);                /* 11 */

    delay_1ms(2U);                                       /* PWR_UP -> standby */
    (void)nrf_cmd(NRF_FLUSH_RX);
    (void)nrf_cmd(NRF_FLUSH_TX);
    nrf_write_reg(NRF_REG_STATUS, 0x70U);

    /* dogrulama icin geri oku */
    nrf_regs[0] = nrf_read_reg(NRF_REG_CONFIG);
    nrf_regs[1] = nrf_read_reg(NRF_REG_EN_AA);
    nrf_regs[2] = nrf_read_reg(NRF_REG_EN_RXADDR);
    nrf_regs[3] = nrf_read_reg(NRF_REG_SETUP_AW);
    nrf_regs[4] = nrf_read_reg(NRF_REG_SETUP_RETR);
    nrf_regs[5] = nrf_read_reg(NRF_REG_RF_CH);
    nrf_regs[6] = nrf_read_reg(NRF_REG_RF_SETUP);
    nrf_regs[7] = nrf_read_reg(NRF_REG_RX_PW_P0);
    nrf_regs[8] = nrf_read_reg(NRF_REG_STATUS);

    NRF_CE_HIGH();                                       /* RX dinlemeye basla */
    delay_us(150U);
}

/* =========================================================
   Disariya acik
   ========================================================= */

/* pinler + SPI0 (main'de gpio_setup/spi_setup'un yerinde, ayni sirada) */
void nrf24_io_init(void)
{
    nrf_gpio_setup();
    rcu_periph_clock_enable(RCU_SPI0);
    spi_setup(SPI0, SPI_PSC_16);    /* APB2 42 MHz / 16 = 2.6 MHz (nRF24) */
}

/* register ayarlari + DMA (main'de nrf_init/nrf_dma_init'in yerinde) */
void nrf24_init(void)
{
    nrf_init();
    nrf_dma_init();
}

/* Ana donguden her turda cagrilir. IRQ (aktif LOW) gelince ya da 20 ms'de
   bir FIFO'yu DMA ile bosaltir; okuma bitmeden SPI0'a baska islem yapilmaz.
   1: buf'a yeni paket kondu (nrf_rx_count, nrf_last guncel), 0: yok. */
int nrf24_poll(uint8_t *buf)
{
    static uint32_t nrf_poll_ms = 0U;
    int got = 0;
    uint8_t i;

    if(nrf_dma_busy) {
        int r = nrf_dma_done(buf);
        if(r == 1) {
            nrf_rx_count++;
            for(i = 0U; i < NRF24_PAYLOAD_SIZE; i++) {
                nrf_last[i] = buf[i];
            }
            got = 1;
        }
        if(r != 0) {
            /* sonraki paket var mi? yoksa bayraklari temizle */
            if(0U == (nrf_read_reg(NRF_REG_FIFO_STATUS) & NRF_FIFO_RX_EMPTY)) {
                (void)nrf_dma_start();
            } else {
                nrf_write_reg(NRF_REG_STATUS, 0x70U);
            }
        }
    } else if((RESET == gpio_input_bit_get(NRF_IRQ_PORT, NRF_IRQ_PIN)) ||
              ((systick_ms() - nrf_poll_ms) >= NRF_POLL_MS)) {
        /* IRQ hatti calismazsa ya da kacarsa: 20 ms'de bir FIFO yoklanir */
        nrf_poll_ms = systick_ms();
        if(0U == (nrf_read_reg(NRF_REG_FIFO_STATUS) & NRF_FIFO_RX_EMPTY)) {
            (void)nrf_dma_start();
        } else {
            nrf_write_reg(NRF_REG_STATUS, 0x70U);   /* bos FIFO, IRQ'yu birak */
        }
    }
    return got;
}

/* Yalniz TEST_PACKET_MODE (main.c) icin: FIFO'dan bir paketi yoklamayla
   okur. 1: paket okundu, 0: FIFO bos (bayraklar temizlendi). */
int nrf24_read_polled(uint8_t *buf)
{
    uint8_t i;

    if(0U != (nrf_read_reg(NRF_REG_FIFO_STATUS) & NRF_FIFO_RX_EMPTY)) {
        nrf_write_reg(NRF_REG_STATUS, 0x70U);
        return 0;
    }
    nrf_read_payload(buf, NRF24_PAYLOAD_SIZE);
    nrf_rx_count++;
    for(i = 0U; i < NRF24_PAYLOAD_SIZE; i++) {
        nrf_last[i] = buf[i];
    }
    return 1;
}
