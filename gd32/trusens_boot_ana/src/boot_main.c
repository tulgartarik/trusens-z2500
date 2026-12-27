/*
 * trusens_boot - GD32F330R8T6 bootloader (8 KB, 0x08000000)
 *
 * Flash yerlesimi (ota_proto.h):
 *   0x08000000  8 KB  bootloader (bu proje, hic silinmez)
 *   0x08002000 55 KB  uygulama
 *   0x0800FC00  1 KB  meta (surum, boyut, CRC32)
 *
 * Akis:
 *   1. Meta + uygulama CRC'sini kontrol et (app_ok).
 *   2. CC2640'a QUERY gonder (birkac deneme).
 *      - Hazir imaj var ve (surum farkli || app bozuk || FORCE) -> guncelle.
 *   3. app_ok ise uygulamaya atla. Degilse CC2640'tan imaj beklemeye devam
 *      et (cihaz brick olmaz; ESP/CC2640 tekrar dener).
 *
 * Guncelleme sirasinda once meta sayfasi silinir. Boylece yarida kalan
 * bir yazma, bir sonraki acilista "uygulama bozuk" olarak gorulur.
 *
 * ST-Link ile izlenebilen: boot_state, boot_err, boot_progress
 */
#include "gd32f3x0.h"
#include "ota_proto.h"
#include "cc_link.h"

#define QUERY_TRIES          3U
#define QUERY_TIMEOUT_MS     150U
#define READ_TIMEOUT_MS      500U
#define READ_RETRIES         20U
#define WAIT_BETWEEN_MS      1000U

volatile uint32_t boot_state    = 0U;  /* 1 kontrol, 2 sorgu, 3 yazma, 4 atlama, 9 imaj bekleniyor */
volatile int32_t  boot_err      = 0;
volatile uint32_t boot_progress = 0U;  /* yazilan bayt */

static const gd_meta_t *const META = (const gd_meta_t *)GD_META_BASE;

static void delay_ms(uint32_t ms)
{
    uint32_t t0 = cc_millis();
    while((cc_millis() - t0) < ms) {
    }
}

static int meta_valid(void)
{
    if(META->magic != GD_META_MAGIC) {
        return 0;
    }
    if(META->meta_crc != ota_crc32_update(0U, (const uint8_t *)META, 16U)) {
        return 0;
    }
    if((META->size == 0U) || (META->size > GD_APP_MAX_SIZE)) {
        return 0;
    }
    return 1;
}

static int app_valid(void)
{
    uint32_t sp, pc;

    if(!meta_valid()) {
        return 0;
    }
    if(META->crc32 != ota_crc32_update(0U, (const uint8_t *)GD_APP_BASE, META->size)) {
        return 0;
    }
    sp = *(const uint32_t *)GD_APP_BASE;
    pc = *(const uint32_t *)(GD_APP_BASE + 4U);
    if((sp < GD_RAM_BASE) || (sp > (GD_RAM_BASE + GD_RAM_SIZE))) {
        return 0;
    }
    if((pc < GD_APP_BASE) || (pc >= GD_META_BASE)) {
        return 0;
    }
    return 1;
}

/* ---------------- flash ---------------- */

static int flash_erase(uint32_t addr, uint32_t len)
{
    uint32_t a;
    int rc = 0;

    fmc_unlock();
    for(a = addr; a < addr + len; a += GD_PAGE_SIZE) {
        fmc_flag_clear(FMC_FLAG_END | FMC_FLAG_WPERR | FMC_FLAG_PGERR);
        if(FMC_READY != fmc_page_erase(a)) {
            rc = -1;
            break;
        }
    }
    fmc_lock();
    return rc;
}

/* addr 4'e hizali, len herhangi (son kelime 0xFF ile doldurulur) */
static int flash_write(uint32_t addr, const uint8_t *src, uint32_t len)
{
    uint32_t i, w;
    int rc = 0;

    fmc_unlock();
    for(i = 0U; i < len; i += 4U) {
        w = 0xFFFFFFFFUL;
        w &= ~(0xFFUL);        w |= (uint32_t)src[i];
        if(i + 1U < len) { w &= ~(0xFFUL << 8);  w |= (uint32_t)src[i + 1U] << 8; }
        if(i + 2U < len) { w &= ~(0xFFUL << 16); w |= (uint32_t)src[i + 2U] << 16; }
        if(i + 3U < len) { w &= ~(0xFFUL << 24); w |= (uint32_t)src[i + 3U] << 24; }
        fmc_flag_clear(FMC_FLAG_END | FMC_FLAG_WPERR | FMC_FLAG_PGERR);
        if(FMC_READY != fmc_word_program(addr + i, w)) {
            rc = -1;
            break;
        }
        if(*(volatile uint32_t *)(addr + i) != w) {
            rc = -2;
            break;
        }
    }
    fmc_lock();
    return rc;
}

static int meta_write(uint32_t version, uint32_t size, uint32_t crc)
{
    gd_meta_t m;

    m.magic    = GD_META_MAGIC;
    m.version  = version;
    m.size     = size;
    m.crc32    = crc;
    m.meta_crc = ota_crc32_update(0U, (const uint8_t *)&m, 16U);
    if(0 != flash_erase(GD_META_BASE, GD_PAGE_SIZE)) {
        return -1;
    }
    return flash_write(GD_META_BASE, (const uint8_t *)&m, sizeof(m));
}

/* ---------------- guncelleme ---------------- */

static void send_result(uint32_t status, uint32_t version)
{
    uint8_t rsp[OTA_FRAME_LEN];
    uint8_t d[4];
    uint32_t i;

    ota_put32(d, version);
    for(i = 0U; i < 3U; i++) {
        if(CC_OK == cc_request(OTA_CMD_RESULT, status, d, 4U, rsp, QUERY_TIMEOUT_MS)) {
            return;
        }
    }
}

static uint32_t do_update(uint32_t version, uint32_t size, uint32_t crc)
{
    uint8_t rsp[OTA_FRAME_LEN];
    uint32_t off = 0U;
    uint32_t tries;
    uint16_t want, got;
    int rc;

    if((size == 0U) || (size > GD_APP_MAX_SIZE)) {
        return OTA_RES_ERR_SIZE;
    }

    boot_state = 3U;
    boot_progress = 0U;

    /* 1) once meta'yi sil: yarida kalirsa uygulama gecersiz sayilir */
    if(0 != flash_erase(GD_META_BASE, GD_PAGE_SIZE)) {
        return OTA_RES_ERR_FLASH;
    }
    /* 2) uygulama alanini sil */
    if(0 != flash_erase(GD_APP_BASE, (size + GD_PAGE_SIZE - 1U) & ~(GD_PAGE_SIZE - 1U))) {
        return OTA_RES_ERR_FLASH;
    }

    /* 3) parca parca oku ve yaz */
    while(off < size) {
        want = (uint16_t)(((size - off) > OTA_DATA_MAX) ? OTA_DATA_MAX : (size - off));
        tries = 0U;
        for(;;) {
            uint8_t req_len[2];
            req_len[0] = (uint8_t)want;
            req_len[1] = 0U;
            rc = cc_request(OTA_CMD_READ, off, req_len, 2U, rsp, READ_TIMEOUT_MS);
            if((rc == CC_OK) && (OTA_F_ARG(rsp) == off) && (OTA_F_LEN(rsp) == want)) {
                break;
            }
            /* len==0: CC2640 veriyi henuz ESP'den almadi, bekle */
            if(++tries >= READ_RETRIES) {
                boot_err = rc;
                return OTA_RES_ERR_COMM;
            }
            delay_ms(20U);
        }
        got = OTA_F_LEN(rsp);
        if(0 != flash_write(GD_APP_BASE + off, OTA_F_DATA(rsp), got)) {
            return OTA_RES_ERR_FLASH;
        }
        off += got;
        boot_progress = off;
    }

    /* 4) dogrula */
    if(crc != ota_crc32_update(0U, (const uint8_t *)GD_APP_BASE, size)) {
        return OTA_RES_ERR_CRC;
    }
    /* 5) meta yaz -> artik gecerli */
    if(0 != meta_write(version, size, crc)) {
        return OTA_RES_ERR_FLASH;
    }
    return OTA_RES_OK;
}

/* 1: guncelleme yapildi/denendi, 0: guncelleme yok, -1: CC2640 cevapsiz */
static int check_and_update(int app_ok)
{
    uint8_t rsp[OTA_FRAME_LEN];
    uint8_t who = OTA_WHO_BOOT;
    /* 0 = uygulama yok/bozuk (ESP INFO gd_ver ile ayni anlam) */
    uint32_t cur = (app_ok && meta_valid()) ? META->version : 0U;
    uint32_t i, ver, size, crc, flags, res;
    int rc = CC_ERR_TIMEOUT;

    boot_state = 2U;
    for(i = 0U; i < QUERY_TRIES; i++) {
        rc = cc_request(OTA_CMD_QUERY, cur, &who, 1U, rsp, QUERY_TIMEOUT_MS);
        if(rc == CC_OK) {
            break;
        }
    }
    if(rc != CC_OK) {
        boot_err = rc;
        return -1;
    }

    ver   = OTA_F_ARG(rsp);
    size  = ota_get32(OTA_F_DATA(rsp));
    crc   = ota_get32(OTA_F_DATA(rsp) + 4);
    flags = OTA_F_DATA(rsp)[8];

    if(!(flags & OTA_FLAG_READY) || (ver == 0U)) {
        return 0;
    }
    if(app_ok && (ver == cur) && !(flags & OTA_FLAG_FORCE)) {
        return 0;
    }

    res = do_update(ver, size, crc);
    send_result(res, ver);
    return 1;
}

/* ---------------- uygulamaya atla ---------------- */

typedef void (*app_entry_t)(void);

static void jump_to_app(void)
{
    uint32_t sp = *(const uint32_t *)GD_APP_BASE;
    app_entry_t entry = (app_entry_t)(*(const uint32_t *)(GD_APP_BASE + 4U));
    uint32_t i;

    boot_state = 4U;

    __disable_irq();
    SysTick->CTRL = 0U;
    SysTick->LOAD = 0U;
    SysTick->VAL  = 0U;
    for(i = 0U; i < 8U; i++) {
        NVIC->ICER[i] = 0xFFFFFFFFUL;
        NVIC->ICPR[i] = 0xFFFFFFFFUL;
    }

    spi_disable(SPI1);
    spi_i2s_deinit(SPI1);
    gpio_deinit(GPIOA);
    gpio_deinit(GPIOB);
    rcu_deinit();                       /* IRC8M'e don; uygulama saati kendisi kurar */

    SCB->VTOR = GD_APP_BASE;
    __DSB();
    __ISB();
    __set_MSP(sp);
    __enable_irq();
    entry();

    while(1) {
    }
}

int main(void)
{
    int app_ok;
    int r;

    cc_link_init();

    /* CC2640 acilisini bekle (ayni anda guc aliyorlar) */
    delay_ms(50U);

    boot_state = 1U;
    app_ok = app_valid();

    r = check_and_update(app_ok);
    if(r == 1) {
        app_ok = app_valid();
    }

    /* uygulama yoksa/bozuksa: CC2640'tan imaj gelene kadar bekle */
    while(!app_ok) {
        boot_state = 9U;
        delay_ms(WAIT_BETWEEN_MS);
        (void)check_and_update(0);
        app_ok = app_valid();
    }

    jump_to_app();
    return 0;
}
