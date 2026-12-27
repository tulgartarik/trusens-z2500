/*
 * trusens_cc_boot2 - CC2640R2F ikinci bootloader (0x1D000, 4 KB)
 *
 * Flash yerlesimi: cc_ota2.h. CCFG IMAGE_VALID_CONF = 0x1D000 oldugunda
 * ROM acilista buraya atlar.
 *
 * Akis:
 *   0. Test istegi (CC2_TEST.req) varsa: yalniz INFO dene, ACK yaz,
 *      sistem reseti at. Flash'a HIC dokunma. (v4 boot2'yi boyle dener.)
 *   1. app2: meta2 (0x1C000, "TOC2", surum >= 1) + CRC gecerli mi.
 *      old : eski zincir (meta1 0x1E000 "TOC1" + 0x0'da boot1) duruyor mu.
 *   2. ESP'ye INFO (who = 0, cur = app2 / eski surum). Pencere boot1 ile ayni.
 *   3. CC kaydi READY, surum >= 1 ve (farkli || FORCE || app2 yok)
 *      -> meta2 sil, eski meta1 sayfasini sil (TOC1 ise), uygulama
 *      sayfalarini 0x0'dan sil, 512 baytlik READ'lerle yaz, CRC dogrula,
 *      meta2 yaz, RESULT gonder.
 *   4. app2 ya da eski zincir gecerliyse 0x0'a atla (ikisinde de vektorler
 *      0x0'da). Hicbiri yoksa ESP'ye saniyede bir sorarak bekle.
 *
 * Silinebilen/yazilabilen alan: 0x0 - 0x1CFFF (uygulama + meta2) ve
 * yalniz eski meta1 icerirken 0x1E000. boot2 (0x1D000) ve CCFG (0x1F000)
 * sayfalari hic silinmez.
 */
#include <stdint.h>
#include <stdbool.h>

#include <ti/devices/DeviceFamily.h>
#include DeviceFamily_constructPath(inc/hw_types.h)
#include DeviceFamily_constructPath(inc/hw_memmap.h)
#include DeviceFamily_constructPath(inc/hw_nvic.h)
#include DeviceFamily_constructPath(inc/hw_uart.h)
#include DeviceFamily_constructPath(driverlib/prcm.h)
#include DeviceFamily_constructPath(driverlib/ioc.h)
#include DeviceFamily_constructPath(driverlib/gpio.h)
#include DeviceFamily_constructPath(driverlib/uart.h)
#include DeviceFamily_constructPath(driverlib/flash.h)
#include DeviceFamily_constructPath(driverlib/vims.h)
#include DeviceFamily_constructPath(driverlib/sys_ctrl.h)

#include "ota_proto.h"
#include "esp_proto.h"
#include "esp_link.h"
#include "cc_ota2.h"

/* ---------------- ayarlar (boot1 ile ayni) ---------------- */
#define CPU_HZ              48000000UL
#define PIN_UART_RX         IOID_0
#define PIN_UART_TX         IOID_1
#define PIN_SLAVE_READY     IOID_8

#define RSP_TIMEOUT_MS      200U
#define BOOT_WIN_POR_MS     1500U
#define BOOT_WIN_SW_MS      6000U
#define BOOT_WIN_TEST_MS    2000U
#define WAIT_BETWEEN_MS     1000U
#define READ_TRIES          10U
#define READ_CHUNK          ESP_PROTO_READ_MAX

volatile uint32_t boot2_state    = 0U;  /* 1 kontrol, 2 sorgu, 3 yazma, 4 atlama, 7 test, 9 bekleme */
volatile int32_t  boot2_err      = 0;
volatile uint32_t boot2_progress = 0U;

static const cc_meta_t *const META2 = (const cc_meta_t *)CC2_META_BASE;
static const cc_meta_t *const META1 = (const cc_meta_t *)CC_META_BASE;   /* 0x1E000 */
static volatile cc2_test_t *const TEST = (volatile cc2_test_t *)CC2_TEST_ADDR;

static esp_rx_t g_rx;
static uint8_t  g_tx[ESP_PROTO_HDR_LEN + 16U + ESP_PROTO_CRC_LEN];
static uint8_t  g_seq = 0U;

/* ---------------- zaman ---------------- */

static uint32_t g_ms = 0U;

static void tick_init(void)
{
    HWREG(NVIC_ST_CTRL)    = 0U;
    HWREG(NVIC_ST_RELOAD)  = (CPU_HZ / 1000U) - 1U;
    HWREG(NVIC_ST_CURRENT) = 0U;
    HWREG(NVIC_ST_CTRL)    = NVIC_ST_CTRL_CLK_SRC | NVIC_ST_CTRL_ENABLE;
}

static uint32_t millis(void)
{
    if(HWREG(NVIC_ST_CTRL) & NVIC_ST_CTRL_COUNT) {
        g_ms++;
    }
    return g_ms;
}

static void delay_ms(uint32_t ms)
{
    uint32_t t0 = millis();
    while((millis() - t0) < ms) {
    }
}

/* ---------------- donanim ---------------- */

static void hw_init(void)
{
    PRCMPowerDomainOn(PRCM_DOMAIN_SERIAL | PRCM_DOMAIN_PERIPH);
    while(PRCMPowerDomainStatus(PRCM_DOMAIN_SERIAL | PRCM_DOMAIN_PERIPH)
          != PRCM_DOMAIN_POWER_ON) {
    }
    PRCMPeripheralRunEnable(PRCM_PERIPH_UART0);
    PRCMPeripheralRunEnable(PRCM_PERIPH_GPIO);
    PRCMLoadSet();
    while(!PRCMLoadGet()) {
    }

    IOCPinTypeGpioOutput(PIN_SLAVE_READY);
    GPIO_clearDio(PIN_SLAVE_READY);

    UARTDisable(UART0_BASE);    /* test modunda v4'ten acik gelebilir */
    IOCPinTypeUart(UART0_BASE, PIN_UART_RX, PIN_UART_TX, IOID_UNUSED, IOID_UNUSED);
    UARTConfigSetExpClk(UART0_BASE, CPU_HZ, ESP_PROTO_BAUD,
                        UART_CONFIG_WLEN_8 | UART_CONFIG_STOP_ONE | UART_CONFIG_PAR_NONE);
    UARTFIFOEnable(UART0_BASE);
    UARTEnable(UART0_BASE);

    tick_init();
}

static void hw_deinit(void)
{
    UARTDisable(UART0_BASE);
    HWREG(NVIC_ST_CTRL) = 0U;
    PRCMPeripheralRunDisable(PRCM_PERIPH_UART0);
    PRCMPeripheralRunDisable(PRCM_PERIPH_GPIO);
    PRCMLoadSet();
    while(!PRCMLoadGet()) {
    }
}

static void uart_send(const uint8_t *p, uint16_t n)
{
    uint16_t i;
    for(i = 0U; i < n; i++) {
        UARTCharPut(UART0_BASE, p[i]);
    }
}

static void uart_flush_rx(void)
{
    while(UARTCharsAvail(UART0_BASE)) {
        (void)UARTCharGetNonBlocking(UART0_BASE);
    }
    HWREG(UART0_BASE + UART_O_ECR) = 0U;
    esp_rx_reset(&g_rx);
}

static int esp_request(uint8_t cmd, const uint8_t *pl, uint16_t len, uint32_t timeout_ms)
{
    uint16_t n;
    uint32_t t0;
    uint8_t seq = ++g_seq;

    uart_flush_rx();
    n = esp_frame_build(g_tx, cmd, seq, pl, len);
    uart_send(g_tx, n);

    t0 = millis();
    while((millis() - t0) < timeout_ms) {
        if(HWREG(UART0_BASE + UART_O_RSR) & UART_RSR_OE) {
            HWREG(UART0_BASE + UART_O_ECR) = 0U;
        }
        while(UARTCharsAvail(UART0_BASE)) {
            uint8_t b = (uint8_t)UARTCharGetNonBlocking(UART0_BASE);
            if(esp_rx_feed(&g_rx, b)) {
                if((ESP_RX_CMD(&g_rx) == ESP_PROTO_RSP(cmd)) && (ESP_RX_SEQ(&g_rx) == seq)) {
                    return 0;
                }
            }
        }
    }
    return -1;
}

/* ---------------- flash ---------------- */

static uint32_t vims_off(void)
{
    uint32_t mode = VIMSModeGet(VIMS_BASE);
    VIMSModeSafeSet(VIMS_BASE, VIMS_MODE_DISABLED, true);
    return mode;
}

static void vims_restore(uint32_t mode)
{
    if(mode != VIMS_MODE_DISABLED) {
        VIMSModeSafeSet(VIMS_BASE, VIMS_MODE_ENABLED, true);
    }
}

/* silinebilir mi: uygulama + meta2 sayfalari ya da (yalniz eski meta1) 0x1E000 */
static int page_erasable(uint32_t a)
{
    if(a <= CC2_META_BASE) {
        return 1;
    }
    if((a == CC2_SNV_BASE) && (META1->magic == CC_META_MAGIC)) {
        return 1;
    }
    return 0;
}

static int flash_erase(uint32_t addr, uint32_t len)
{
    uint32_t a;
    uint32_t mode;
    int rc = 0;

    mode = vims_off();
    for(a = addr; a < addr + len; a += CC_PAGE_SIZE) {
        if(!page_erasable(a)) {
            rc = -2;
            break;
        }
        if(FAPI_STATUS_SUCCESS != FlashSectorErase(a)) {
            rc = -1;
            break;
        }
    }
    vims_restore(mode);
    return rc;
}

/* src RAM'de olmali; yalniz 0x0 - 0x1CFFF */
static int flash_write(uint32_t addr, uint8_t *src, uint32_t len)
{
    uint32_t mode;
    uint32_t i;
    int rc = 0;

    if((addr + len) > CC2_BOOT_BASE) {
        return -2;
    }
    mode = vims_off();
    if(FAPI_STATUS_SUCCESS != FlashProgram(src, addr, len)) {
        rc = -1;
    }
    vims_restore(mode);
    if(rc == 0) {
        for(i = 0U; i < len; i++) {
            if(((volatile const uint8_t *)addr)[i] != src[i]) {
                rc = -3;
                break;
            }
        }
    }
    return rc;
}

static int meta_ok(const cc_meta_t *m, uint32_t magic, uint32_t max)
{
    if(m->magic != magic) {
        return 0;
    }
    if(m->meta_crc != ota_crc32_update(0U, (const uint8_t *)m, 16U)) {
        return 0;
    }
    if((m->size < 8U) || (m->size > max)) {
        return 0;
    }
    return 1;
}

static int vec_ok(uint32_t base, uint32_t lo, uint32_t hi)
{
    /* volatile: 0x0 adresi gecerli flash (GCC null sanmasin) */
    uint32_t sp = *(volatile const uint32_t *)base;
    uint32_t pc = *(volatile const uint32_t *)(base + 4U);
    if((sp <= CC_RAM_BASE) || (sp > (CC_RAM_BASE + CC_RAM_SIZE))) {
        return 0;
    }
    if((pc < lo) || (pc >= hi)) {
        return 0;
    }
    return 1;
}

static int app2_valid(void)
{
    if(!meta_ok(META2, CC2_META_MAGIC, CC2_APP_MAX_SIZE)) {
        return 0;
    }
    if(META2->version < CC2_MIN_APP_VERSION) {
        return 0;
    }
    if(META2->crc32 != ota_crc32_update(0U, (const uint8_t *)CC2_APP_BASE, META2->size)) {
        return 0;
    }
    return vec_ok(CC2_APP_BASE, CC2_APP_BASE + 8U, CC2_APP_BASE + META2->size);
}

/*
 * Eski zincir: 0x0'da boot1 (reset vektoru boot1 icinde) ve 0x1E000'de
 * gecerli meta1. Uygulamanin CRC'sini boot1 kendisi kontrol eder; bozuksa
 * boot1 ESP'den eski yerlesim imaji bekler.
 */
static int old_valid(void)
{
    if(!meta_ok(META1, CC_META_MAGIC, CC_APP_MAX_SIZE)) {
        return 0;
    }
    return vec_ok(CC_BOOT_BASE, CC_BOOT_BASE + 8U, CC_APP_BASE);
}

static int meta2_write(uint32_t version, uint32_t size, uint32_t crc)
{
    cc_meta_t m;

    m.magic    = CC2_META_MAGIC;
    m.version  = version;
    m.size     = size;
    m.crc32    = crc;
    m.meta_crc = ota_crc32_update(0U, (const uint8_t *)&m, 16U);
    if(0 != flash_erase(CC2_META_BASE, CC_PAGE_SIZE)) {
        return -1;
    }
    return flash_write(CC2_META_BASE, (uint8_t *)&m, sizeof(m));
}

/* ---------------- guncelleme ---------------- */

static void send_result(uint32_t status, uint32_t version)
{
    uint8_t p[ESP_RESULT_REQ_LEN];
    uint32_t i;

    p[0] = ESP_TGT_CC2640;
    p[1] = (uint8_t)status;
    ota_put32(&p[2], version);
    for(i = 0U; i < 5U; i++) {
        if(0 == esp_request(ESP_CMD_RESULT, p, ESP_RESULT_REQ_LEN, RSP_TIMEOUT_MS)) {
            return;
        }
    }
}

static uint32_t do_update(uint32_t version, uint32_t size, uint32_t crc)
{
    uint8_t req[ESP_READ_REQ_LEN];
    uint32_t off = 0U;
    uint32_t tries;
    uint16_t want;
    const uint8_t *pl;
    int rc;

    if((size < 8U) || (size > CC2_APP_MAX_SIZE)) {
        return OTA_RES_ERR_SIZE;
    }

    boot2_state = 3U;
    boot2_progress = 0U;

    /* 1) meta2, sonra eski meta1: yarida kalirsa hicbiri gecerli sayilmaz */
    if(0 != flash_erase(CC2_META_BASE, CC_PAGE_SIZE)) {
        return OTA_RES_ERR_FLASH;
    }
    if(META1->magic == CC_META_MAGIC) {
        if(0 != flash_erase(CC2_SNV_BASE, CC_PAGE_SIZE)) {
            return OTA_RES_ERR_FLASH;
        }
    }
    /* 2) uygulama sayfalari (0x0'dan; eski boot1 + v4 de silinir) */
    if(0 != flash_erase(CC2_APP_BASE, (size + CC_PAGE_SIZE - 1U) & ~(CC_PAGE_SIZE - 1U))) {
        return OTA_RES_ERR_FLASH;
    }

    /* 3) 512 baytlik parcalar */
    while(off < size) {
        want = (uint16_t)(((size - off) > READ_CHUNK) ? READ_CHUNK : (size - off));
        req[0] = ESP_TGT_CC2640;
        ota_put32(&req[1], version);
        ota_put32(&req[5], off);
        esp_put16(&req[9], want);

        for(tries = 0U; ; tries++) {
            if(tries >= READ_TRIES) {
                boot2_err = -10;
                return OTA_RES_ERR_COMM;
            }
            rc = esp_request(ESP_CMD_READ, req, ESP_READ_REQ_LEN, RSP_TIMEOUT_MS);
            if(rc != 0) {
                continue;
            }
            pl = ESP_RX_PAYLOAD(&g_rx);
            if(pl[0] == ESP_ST_NO_IMAGE) {
                boot2_err = -11;
                return OTA_RES_ERR_COMM;
            }
            if((pl[0] == ESP_ST_OK) && (pl[1] == ESP_TGT_CC2640) &&
               (ota_get32(&pl[2]) == off) && (esp_get16(&pl[6]) == want) &&
               (ESP_RX_LEN(&g_rx) == (uint16_t)(ESP_READ_RSP_HDR + want))) {
                break;
            }
            delay_ms(20U);
        }

        if(0 != flash_write(CC2_APP_BASE + off, (uint8_t *)&pl[ESP_READ_RSP_HDR], want)) {
            return OTA_RES_ERR_FLASH;
        }
        off += want;
        boot2_progress = off;
    }

    /* 4) dogrula */
    if(crc != ota_crc32_update(0U, (const uint8_t *)CC2_APP_BASE, size)) {
        return OTA_RES_ERR_CRC;
    }
    if(!vec_ok(CC2_APP_BASE, CC2_APP_BASE + 8U, CC2_APP_BASE + size)) {
        return OTA_RES_ERR_CRC;
    }
    /* 5) meta2 yaz -> artik gecerli */
    if(0 != meta2_write(version, size, crc)) {
        return OTA_RES_ERR_FLASH;
    }
    return OTA_RES_OK;
}

/* INFO gonder; 0 = cevap g_rx'te, -1 = ESP yok */
static int info_query(uint32_t cur, uint32_t window_ms)
{
    uint8_t p[ESP_INFO_REQ_LEN];
    uint32_t t0 = millis();

    p[0] = 0U;                       /* who = CC boot */
    ota_put32(&p[1], cur);
    ota_put32(&p[5], ESP_VER_UNKNOWN);

    boot2_state = 2U;
    do {
        if((0 == esp_request(ESP_CMD_INFO, p, ESP_INFO_REQ_LEN, RSP_TIMEOUT_MS)) &&
           (ESP_RX_LEN(&g_rx) >= ESP_INFO_RSP_LEN)) {
            return 0;
        }
    } while((millis() - t0) < window_ms);
    boot2_err = -1;
    return -1;
}

/* 1 = guncelleme denendi, 0 = gerek yok, -1 = ESP cevap vermedi */
static int check_and_update(int app_ok, uint32_t cur, uint32_t window_ms)
{
    uint32_t ver, size, crc, res;
    uint8_t flags;
    const uint8_t *rec;

    if(0 != info_query(cur, window_ms)) {
        return -1;
    }

    rec   = ESP_RX_PAYLOAD(&g_rx) + 5;     /* proto(1) + esp_ver(4) */
    ver   = ota_get32(&rec[0]);
    size  = ota_get32(&rec[4]);
    crc   = ota_get32(&rec[8]);
    flags = rec[12];

    if(!(flags & ESP_FLAG_READY) || (ver < CC2_MIN_APP_VERSION)) {
        return 0;          /* kurulacak surum yok */
    }
    if(app_ok && (ver == cur) && !(flags & ESP_FLAG_FORCE)) {
        return 0;
    }

    res = do_update(ver, size, crc);
    if(res != OTA_RES_OK) {
        boot2_err = -(int32_t)(100U + res);
    }
    send_result(res, ver);
    return 1;
}

/* ---------------- 0x0'a atla ---------------- */

__attribute__((naked, noinline)) static void start_vtable(uint32_t vtable)
{
    (void)vtable;
    __asm volatile(" LDR SP, [R0, #0x0] \n"
                   " LDR R0, [R0, #0x4] \n"
                   " BX R0 \n");
}

static void jump_to_app(void)
{
    boot2_state = 4U;

    hw_deinit();
    HWREG(NVIC_DIS0) = 0xFFFFFFFFUL;
    HWREG(NVIC_DIS0 + 4U) = 0xFFFFFFFFUL;
    HWREG(NVIC_UNPEND0) = 0xFFFFFFFFUL;
    HWREG(NVIC_UNPEND0 + 4U) = 0xFFFFFFFFUL;
    HWREG(NVIC_VTABLE) = CC2_APP_BASE;
    start_vtable(CC2_APP_BASE);

    while(1) {
    }
}

/* ---------------- test modu ---------------- */

static void test_mode(void)
{
    uint32_t cur;

    boot2_state = 7U;
    TEST->req = 0U;
    TEST->req_inv = 0U;

    cur = meta_ok(META1, CC_META_MAGIC, CC_APP_MAX_SIZE) ? META1->version : 0U;
    TEST->ack_val = (CC2_BOOT_VERSION << 8) |
                    (old_valid() ? CC2_ACK_OLD_OK : 0U) |
                    (app2_valid() ? CC2_ACK_APP2_OK : 0U) |
                    ((0 == info_query(cur, BOOT_WIN_TEST_MS)) ? CC2_ACK_ESP_OK : CC2_ACK_NO_ESP);
    TEST->ack = CC2_TEST_ACK;

    hw_deinit();
    SysCtrlSystemReset();
    while(1) {
    }
}

int main(void)
{
    uint32_t src, window, cur;
    int app_ok, old_ok;

    HWREG(NVIC_VTABLE) = CC2_BOOT_BASE;

    hw_init();
    esp_rx_reset(&g_rx);

    if((TEST->req == CC2_TEST_REQ) && (TEST->req_inv == ~CC2_TEST_REQ)) {
        test_mode();
    }

    boot2_state = 1U;
    app_ok = app2_valid();
    old_ok = !app_ok && old_valid();
    cur = app_ok ? META2->version : (old_ok ? META1->version : 0U);

    src = SysCtrlResetSourceGet();
    window = ((src == RSTSRC_SYSRESET) || (src == RSTSRC_WARMRESET)) ?
             BOOT_WIN_SW_MS : BOOT_WIN_POR_MS;

    if(1 == check_and_update(app_ok, cur, window)) {
        app_ok = app2_valid();
        old_ok = !app_ok && old_valid();
    }

    while(!app_ok && !old_ok) {
        boot2_state = 9U;
        delay_ms(WAIT_BETWEEN_MS);
        (void)check_and_update(0, 0U, RSP_TIMEOUT_MS * 3U);
        app_ok = app2_valid();
    }

    jump_to_app();
    return 0;
}
