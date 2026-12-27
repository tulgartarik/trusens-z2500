/*
 * reset_log.h - CC2640R2F reset tanilama kaydi (trusens_cc_app)
 *
 * Kayit SRAM 0x20004B00'da, 256 baytlik ayrilmis alanda durur
 * (trusens_cc_app.cmd: RSTLOG, type = NOINIT). Bootloader RAM'in yalnizca
 * altini (0x20000000-0x654) ve en ustteki 1 KB yigini kullanir, bu alana
 * dokunmaz. Uygulamanin baslangic kodu da bu alani sifirlamaz.
 * Elektrik tamamen kesilirse kayit kaybolur ve sifirdan baslar.
 *
 * Debugger'da: Expressions'a g_rst ekleyin ya da Memory Browser'da
 * 0x20004B00'dan 64 bayt okuyun (kart kopsa bile yeniden baglanip okunur).
 */
#ifndef RESET_LOG_H
#define RESET_LOG_H

#include <stdint.h>

#define RST_LOG_ADDR        0x20004B00U
#define RST_LOG_MAGIC       0x54535243U     /* "CRST" */

/* last_src: SysCtrlResetSourceGet() degeri (driverlib RSTSRC_*)
 *   0 PWR_ON  1 PIN_RESET  2 VDDS_LOSS  3 VDD_LOSS  4 VDDR_LOSS
 *   5 CLK_LOSS  6 SYSRESET (yazilim/debugger)  7 WARMRESET (WDT/lockup)
 *   8 shutdown'dan uyanma  9 TCK gurultusuyle uyanma
 */

/* sw_reason: bilerek reset atmadan once yazilir */
enum {
    RST_SW_NONE  = 0,
    RST_SW_OTA   = 1,      /* kendi guncellemesi: bootloader'a gecis   */
    RST_SW_FAULT = 2       /* islemci hatasi (HardFault vb.)           */
};

typedef struct {
    uint32_t magic;          /* RST_LOG_MAGIC                               */
    uint32_t magic_inv;      /* ~RST_LOG_MAGIC                              */
    uint32_t boot_count;     /* kayit gecerli oldugundan beri acilis sayisi */
    uint32_t last_src;       /* son acilisin sebebi (yukaridaki tablo)      */
    uint32_t last_resetctl;  /* ham AON_SYSCTL:RESETCTL                     */
    uint32_t last_warmreset; /* ham PRCM:WARMRESET (bit0 WDT, bit1 LOCKUP)  */
    uint32_t uptime_ms;      /* bu calismanin suresi (ana donguden)         */
    uint32_t prev_uptime_ms; /* onceki calisma resetlenmeden once kac ms    */
    uint32_t sw_reason;      /* RST_SW_* : son acilistan onceki niyet       */
    uint32_t prev_sw_reason; /* bir onceki calismanin sw_reason'i           */
    uint32_t cnt_pin;        /* sebep sayaclari                             */
    uint32_t cnt_sw;
    uint32_t cnt_warm;
    uint32_t cnt_fault;
    uint32_t cnt_other;
    uint32_t fault_pc;       /* son islemci hatasinin PC / LR / CFSR'i      */
    uint32_t fault_lr;
    uint32_t fault_cfsr;
    uint32_t fault_hfsr;
} cc_reset_log_t;

extern volatile cc_reset_log_t g_rst;

void reset_log_init(void);
void reset_log_uptime(uint32_t ms);
void reset_log_sw_reset(uint32_t reason);

#endif /* RESET_LOG_H */
