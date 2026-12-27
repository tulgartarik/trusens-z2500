/*
 * reset_log.h - GD32 reset tanilama kaydi (trusens_app)
 *
 * Kayit RAM'in en ustundeki 64 baytta (0x20001FC0, .noinit) durur. Ne
 * bootloader ne de uygulamanin baslangic kodu bu alani sifirlar, bu yuzden
 * yazilim resetinden, NRST pininden ve watchdog'dan sonra korunur.
 * Elektrik tamamen kesilirse kayit kaybolur ve sifirdan baslar (POR).
 *
 * Debugger'da (ST-LINK) okumak icin: Expressions'a g_rst ekleyin ya da
 * 0x20001FC0 adresinden 64 bayt okuyun.
 */
#ifndef RESET_LOG_H
#define RESET_LOG_H

#include <stdint.h>

#define RST_LOG_ADDR        0x20001FC0U
#define RST_LOG_MAGIC       0x54535247U     /* "GRST" */

/* last_cause */
enum {
    RST_CAUSE_UNKNOWN = 0,
    RST_CAUSE_POWER   = 1,   /* elektrik geldi / kesildi (POR/PDR)           */
    RST_CAUSE_PIN     = 2,   /* NRST pini (ST-LINK reset dahil)               */
    RST_CAUSE_SW      = 3,   /* NVIC_SystemReset, sebep sw_reason'da          */
    RST_CAUSE_FWDGT   = 4,   /* bagimsiz watchdog                             */
    RST_CAUSE_WWDGT   = 5,   /* pencere watchdog                              */
    RST_CAUSE_LOWPWR  = 6,   /* dusuk guc modu reseti                         */
    RST_CAUSE_V12     = 7,   /* 1.2 V alani (cekirdek beslemesi) reseti       */
    RST_CAUSE_OBL     = 8,   /* option byte yukleme                           */
    RST_CAUSE_FAULT   = 9    /* HardFault vb. -> yazilim resetine cevrildi    */
};

/* sw_reason: NVIC_SystemReset'ten once yazilir */
enum {
    RST_SW_NONE  = 0,
    RST_SW_OTA   = 1,        /* yeni GD32 imaji: bootloader'a gecis           */
    RST_SW_FAULT = 2         /* hata yakalayici (HardFault/NMI)               */
};

typedef struct {
    uint32_t magic;          /* RST_LOG_MAGIC                                 */
    uint32_t magic_inv;      /* ~RST_LOG_MAGIC                                */
    uint32_t boot_count;     /* kayit gecerli oldugundan beri acilis sayisi   */
    uint32_t last_cause;     /* son acilisin sebebi (RST_CAUSE_*)             */
    uint32_t last_rstsck;    /* son acilistaki ham RCU_RSTSCK                 */
    uint32_t uptime_ms;      /* bu calismanin suresi (SysTick ile artar)      */
    uint32_t prev_uptime_ms; /* bir onceki calisma resetlenmeden once kac ms  */
    uint32_t sw_reason;      /* RST_SW_* (sonraki acilista okunur)            */
    uint32_t cnt_pin;        /* sebep sayaclari (kayit gecerli oldugundan beri) */
    uint32_t cnt_sw;
    uint32_t cnt_wdg;
    uint32_t cnt_fault;
    uint32_t cnt_other;
    uint32_t fault_pc;       /* son hatanin PC / LR degeri                    */
    uint32_t fault_lr;
    uint32_t fault_cfsr;     /* SCB->CFSR (hata turu)                         */
} reset_log_t;               /* 64 bayt */

extern volatile reset_log_t g_rst;

/* main()'in basinda bir kez cagrilir */
void reset_log_init(void);
/* SysTick_Handler'dan her 1 ms */
void reset_log_tick(void);
/* bilerek reset atmadan once */
void reset_log_sw_reset(uint32_t reason);

#endif /* RESET_LOG_H */
