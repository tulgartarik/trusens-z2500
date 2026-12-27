/*
 * cc_ota2.h - Trusens CC2640R2F flash yerlesimi (BLE, surum >= 1)
 *
 *   0x00000 112 KB  uygulama (BLE + kopru, TI-RTOS ROM cekirdegi, vektorler 0x0)
 *   0x1C000   4 KB  meta2: "TOC2", surum, boyut, CRC32, meta CRC
 *   0x1D000   4 KB  boot2 (OTA ile hic silinmez)
 *   0x1E000   4 KB  BLE SNV (osal_snv; eski yerlesimde meta1 sayfasiydi)
 *   0x1F000   4 KB  CCFG sayfasi: yalniz CCFG (0x1FFA8, 88 bayt),
 *                   IMAGE_VALID_CONF = 0x1D000 -> ROM acilista boot2'ye atlar
 *
 * Gecis (eski yerlesimden) tamamen OTA ile:
 *   v4 (eski yerlesim, 0x2000) boot2'yi 0x1D000'e yazar, boot2'yi test
 *   modunda calistirir (CC2_TEST), sonra CCFG'yi yeniden yazar.
 *   CCFG degistikten sonra boot2, yeni uygulama gelene kadar eski zinciri
 *   (0x0'daki boot1 -> 0x2000'deki v4) calistirir.
 */
#ifndef CC_OTA2_H
#define CC_OTA2_H

#include <stdint.h>
#include "cc_ota.h"            /* cc_meta_t, eski yerlesim sabitleri */

#define CC2_APP_BASE        0x00000000UL
#define CC2_META_BASE       0x0001C000UL
#define CC2_BOOT_BASE       0x0001D000UL
#define CC2_SNV_BASE        0x0001E000UL
#define CC2_APP_MAX_SIZE    (CC2_META_BASE - CC2_APP_BASE)   /* 114688 */
#define CC2_BOOT_MAX_SIZE   CC_PAGE_SIZE

#define CC2_META_MAGIC      0x32434F54UL    /* "TOC2" */

/* boot2 yalniz bu ve daha yeni CC surumlerini kurar (0 = surum yok) */
#define CC2_MIN_APP_VERSION 1UL

#define CC2_BOOT_VERSION    1UL

/* CCFG */
#define CC2_CCFG_BASE       0x0001FFA8UL
#define CC2_CCFG_SIZE       0x58UL
#define CC2_CCFG_IMAGE_VALID_ADDR 0x0001FFECUL

/*
 * boot2 test modu (v4 -> boot2 -> reset -> boot1 -> v4).
 * Eski uygulamanin RSTLOG alaninda (0x20004B00-0x20004BFF, NOINIT),
 * g_rst'nin (76 bayt) kullanmadigi son 32 bayt. boot1 ve boot2 buraya
 * dokunmaz (RAM'in altini ve 0x20004C00 ustundeki yigini kullanirlar).
 */
#define CC2_TEST_ADDR       0x20004BE0UL
#define CC2_TEST_REQ        0x51543242UL    /* "B2TQ" */
#define CC2_TEST_ACK        0x41543242UL    /* "B2TA" */
#define CC2_TRY_MAGIC       0x59543242UL    /* "B2TY" */

typedef struct {
    uint32_t req;          /* v4 yazar: CC2_TEST_REQ                       */
    uint32_t req_inv;      /* ~CC2_TEST_REQ                                */
    uint32_t ack;          /* boot2 yazar: CC2_TEST_ACK                    */
    uint32_t ack_val;      /* bit0-7 CC2_ACK_ESP_*, bit8-15 CC2_BOOT_VERSION,
                              bit16 eski zincir gecerli, bit17 app2 gecerli */
    uint32_t try_magic;    /* v4: deneme sayaci gecerli mi (CC2_TRY_MAGIC) */
    uint32_t tries;        /* v4: test denemesi sayisi                     */
    uint32_t mig_status;   /* v4: son gecis durumu (ESP'ye RESULT ile)     */
    uint32_t rsvd;
} cc2_test_t;

#define CC2_ACK_ESP_OK      1U     /* boot2 calisti, ESP INFO'ya cevap verdi */
#define CC2_ACK_NO_ESP      2U     /* boot2 calisti, ESP cevap vermedi        */
#define CC2_ACK_OLD_OK      0x10000UL  /* boot2 eski zinciri (boot1 + meta1) gordu */
#define CC2_ACK_APP2_OK     0x20000UL

/* Gecis durum kodlari: RESULT target=CC, version=0 ile ESP'ye (rapor cc_res) */
#define CC2_MIG_DONE        0x40U  /* CCFG boot2'yi gosteriyor               */
#define CC2_MIG_BOOT_WRITE  0x41U  /* boot2 0x1D000'e yazilamadi             */
#define CC2_MIG_TEST_FAIL   0x42U  /* boot2 testten ACK gelmedi              */
#define CC2_MIG_TEST_NOESP  0x43U  /* boot2 calisti ama ESP'yi goremedi      */
#define CC2_MIG_PRECHECK    0x44U  /* CCFG sayfasi beklenen gibi degil       */
#define CC2_MIG_CCFG_FAIL   0x45U  /* CCFG yazimi dogrulanamadi (TEHLIKE)    */
#define CC2_MIG_VDDS_LOW    0x46U  /* besleme dusuk, CCFG'ye dokunulmadi     */
#define CC2_MIG_TEST_OLD    0x47U  /* boot2 eski zinciri goremedi: CCFG'ye dokunulmadi */

#endif /* CC_OTA2_H */
