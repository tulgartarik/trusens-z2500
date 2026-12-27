/*
 * cc_ota.h - Trusens CC2640R2F flash yerlesimi ve meta kaydi
 *
 * Bootloader (trusens_cc_boot) ve uygulama (trusens_cc_app) AYNEN kullanir.
 *
 * CC2640R2F: 128 KB flash, 4 KB sayfa, 20 KB SRAM.
 *
 *   0x00000   8 KB  bootloader (hic silinmez)
 *   0x02000  96 KB  uygulama (en fazla CC_APP_MAX_SIZE bayt)
 *   0x1A000  16 KB  NVS (board dosyasindaki NVSCC26XX bolgesi, OTA'da korunur)
 *   0x1E000   4 KB  meta: "TOC1", surum, boyut, CRC32, meta CRC
 *   0x1F000   4 KB  CCFG sayfasi (bootloader imajina ait, hic silinmez)
 *
 * ROM acilista her zaman 0x0'daki vektor tablosuna atlar; bu yuzden
 * bootloader 0x0'da, uygulamanin TI-RTOS reset vektorleri 0x2000'dedir
 * (tirtos_builds_trusens_cc/release.cfg: m3Hwi.resetVectorAddress = 0x2000).
 */
#ifndef CC_OTA_H
#define CC_OTA_H

#include <stdint.h>

#define CC_PAGE_SIZE        0x1000UL
#define CC_BOOT_BASE        0x00000000UL
#define CC_APP_BASE         0x00002000UL
#define CC_NVS_BASE         0x0001A000UL
#define CC_META_BASE        0x0001E000UL
#define CC_CCFG_PAGE        0x0001F000UL
#define CC_APP_MAX_SIZE     (CC_NVS_BASE - CC_APP_BASE)     /* 98304 */

#define CC_RAM_BASE         0x20000000UL
#define CC_RAM_SIZE         0x5000UL

#define CC_META_MAGIC       0x31434F54UL    /* "TOC1" */

/* Bellekte gd_meta_t (ota_proto.h) ile ayni duzen */
typedef struct {
    uint32_t magic;
    uint32_t version;
    uint32_t size;
    uint32_t crc32;      /* uygulama imajinin CRC32'si (zlib) */
    uint32_t meta_crc;   /* ilk 16 baytin CRC32'si           */
} cc_meta_t;

#endif /* CC_OTA_H */
