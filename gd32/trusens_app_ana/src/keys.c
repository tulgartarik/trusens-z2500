/*
 * keys.c - BS818A-2 (Holtek) dokunmatik tus entegresi, 2 telli seri mod
 *
 * PF6 = CLK (GD32 surer), PF7 = DATA (entegre, acik drain + pull-up).
 * Bu pinlerde donanim I2C yok: kesme + bit-bang.
 *
 * Protokol (BS81xA datasheet):
 *  - Bosta CLK ve DATA HIGH. Bir tusun durumu degisince entegre DATA'yi
 *    LOW yapar -> PF7 dusen kenar kesmesi (EXTI7).
 *  - GD32 16 clock uretir. CLK LOW iken entegre biti hazirlar, CLK HIGH
 *    iken GD32 okur. LSB once.
 *  - bit 0-7  : Key1..Key8, 0 = basili
 *    bit 8-11 : checksum = bit 0-7 icindeki 0 sayisi
 *    bit 12-15: sabit 1010b
 *  - CLK LOW >= 20 us, HIGH >= 20 us. Hatali okumadan sonra >= 6 ms bekle.
 *
 * Kesme yalnizca bayrak kaldirir; okuma ana dongude yapilir (~1 ms surer).
 * Kesme kacsa bile DATA LOW kaldigi icin ana dongu seviyeyi de kontrol eder.
 */
#include "gd32f3x0.h"
#include "board.h"
#include "keys.h"

#define CLK_HALF_US         25U
#define ERR_WAIT_MS         7U
#define HELD_POLL_MS        200U    /* basili tus varken guvenlik okumasi */

volatile uint32_t key_frames_ok  = 0U;
volatile uint32_t key_frames_err = 0U;
volatile uint16_t key_last_raw   = 0xFFFFU;

static volatile uint8_t irq_flag = 0U;
static uint8_t  state = 0U;         /* 1 = basili */
static uint16_t err_wait = 0U;
static uint16_t poll_cnt = 0U;

/* ---- mikro saniye gecikmesi: DWT cevrim sayaci ---- */
static void dwt_init(void)
{
    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
    DWT->CYCCNT = 0U;
    DWT->CTRL  |= DWT_CTRL_CYCCNTENA_Msk;
}

static void delay_us_dwt(uint32_t us)
{
    uint32_t start = DWT->CYCCNT;
    uint32_t ticks = us * (SystemCoreClock / 1000000U);
    while((DWT->CYCCNT - start) < ticks) {
    }
}

#define EXTI_BIT    (1UL << KEY_DATA_EXTI_LINE)

void keys_init(void)
{
    uint32_t r;

    dwt_init();

    rcu_periph_clock_enable(RCU_GPIOF);
    rcu_periph_clock_enable(RCU_CFGCMP);

    /* CLK: cikis, bosta HIGH */
    gpio_bit_set(KEY_CLK_PORT, KEY_CLK_PIN);
    gpio_mode_set(KEY_CLK_PORT, GPIO_MODE_OUTPUT, GPIO_PUPD_NONE, KEY_CLK_PIN);
    gpio_output_options_set(KEY_CLK_PORT, GPIO_OTYPE_PP, GPIO_OSPEED_2MHZ, KEY_CLK_PIN);

    /* DATA: giris, pull-up */
    gpio_mode_set(KEY_DATA_PORT, GPIO_MODE_INPUT, GPIO_PUPD_PULLUP, KEY_DATA_PIN);

    /* EXTI7 kaynagi = GPIOF (SYSCFG_EXTISS1 bit 15:12) */
    r  = SYSCFG_EXTISS1;
    r &= ~(0xFUL << 12);
    r |= ((uint32_t)EXTI_SOURCE_GPIOF << 12);
    SYSCFG_EXTISS1 = r;

    EXTI_FTEN  |= EXTI_BIT;         /* dusen kenar */
    EXTI_PD     = EXTI_BIT;         /* bekleyeni temizle (1 yazarak) */
    EXTI_INTEN |= EXTI_BIT;

    NVIC_SetPriority(EXTI4_15_IRQn, 3U);
    NVIC_EnableIRQ(EXTI4_15_IRQn);
}

void EXTI4_15_IRQHandler(void)
{
    if(EXTI_PD & EXTI_BIT) {
        EXTI_PD = EXTI_BIT;
        EXTI_INTEN &= ~EXTI_BIT;    /* okuma bitene kadar kapali */
        irq_flag = 1U;
    }
}

static uint16_t read_frame(void)
{
    uint16_t v = 0U;
    uint32_t i;

    for(i = 0U; i < 16U; i++) {
        gpio_bit_reset(KEY_CLK_PORT, KEY_CLK_PIN);
        delay_us_dwt(CLK_HALF_US);
        gpio_bit_set(KEY_CLK_PORT, KEY_CLK_PIN);
        delay_us_dwt(CLK_HALF_US - 5U);
        if(SET == gpio_input_bit_get(KEY_DATA_PORT, KEY_DATA_PIN)) {
            v |= (uint16_t)(1U << i);
        }
        delay_us_dwt(5U);
    }
    return v;
}

static int frame_ok(uint16_t f)
{
    uint8_t keys = (uint8_t)(f & 0xFFU);
    uint8_t zeros = 0U;
    uint32_t i;

    for(i = 0U; i < 8U; i++) {
        if(0U == (keys & (1U << i))) {
            zeros++;
        }
    }
    return (((f >> 12) & 0xFU) == 0xAU) && (((f >> 8) & 0xFU) == zeros);
}

void keys_task_1ms(void)
{
    int need = 0;
    uint16_t f;

    if(err_wait) {
        err_wait--;
        return;
    }

    if(irq_flag) {
        need = 1;
    } else if(RESET == gpio_input_bit_get(KEY_DATA_PORT, KEY_DATA_PIN)) {
        need = 1;                   /* kesme kacmis olabilir */
    } else if(state && (++poll_cnt >= HELD_POLL_MS)) {
        need = 1;                   /* basili tus varken birakmayi kacirma */
    }
    if(!need) {
        return;
    }
    poll_cnt = 0U;

    f = read_frame();
    key_last_raw = f;

    if(frame_ok(f)) {
        key_frames_ok++;
        state = (uint8_t)~(f & 0xFFU);
        irq_flag = 0U;
    } else {
        key_frames_err++;
        err_wait = ERR_WAIT_MS;     /* irq_flag kalir -> tekrar okunur */
    }

    EXTI_PD = EXTI_BIT;             /* okuma sirasindaki kenarlari at */
    EXTI_INTEN |= EXTI_BIT;
}

uint8_t keys_get(void)
{
    return state;
}
