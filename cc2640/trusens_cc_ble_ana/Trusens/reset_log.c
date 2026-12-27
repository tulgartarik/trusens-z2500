/*
 * reset_log.c - CC2640R2F reset tanilama kaydi, bkz. reset_log.h
 *
 * Islemci hatasinda TI-RTOS (release.cfg: m3Hwi.excHandlerFunc)
 * trusens_exc_handler()'i cagirir. Eskiden bu durumda cihaz sonsuz
 * donguye giriyordu; artik PC/LR kaydedilip yazilim reseti atiliyor.
 */
#include <stdint.h>

#include <ti/devices/DeviceFamily.h>
#include DeviceFamily_constructPath(inc/hw_types.h)
#include DeviceFamily_constructPath(inc/hw_memmap.h)
#include DeviceFamily_constructPath(inc/hw_aon_sysctl.h)
#include DeviceFamily_constructPath(inc/hw_prcm.h)
#include DeviceFamily_constructPath(driverlib/sys_ctrl.h)

#include "reset_log.h"

#pragma DATA_SECTION(g_rst, ".trusens_noinit")
volatile cc_reset_log_t g_rst;

#define SCB_CFSR    (*(volatile uint32_t *)0xE000ED28U)
#define SCB_HFSR    (*(volatile uint32_t *)0xE000ED2CU)

void reset_log_init(void)
{
    uint32_t src = SysCtrlResetSourceGet();
    int valid = (g_rst.magic == RST_LOG_MAGIC) && (g_rst.magic_inv == ~RST_LOG_MAGIC);

    if(!valid) {
        uint32_t i;
        volatile uint32_t *p = (volatile uint32_t *)&g_rst;
        for(i = 0U; i < sizeof(g_rst) / 4U; i++) {
            p[i] = 0U;
        }
        g_rst.magic     = RST_LOG_MAGIC;
        g_rst.magic_inv = ~RST_LOG_MAGIC;
    }

    g_rst.boot_count++;
    g_rst.last_src       = src;
    g_rst.last_resetctl  = HWREG(AON_SYSCTL_BASE + AON_SYSCTL_O_RESETCTL);
    g_rst.last_warmreset = HWREG(PRCM_BASE + PRCM_O_WARMRESET);
    g_rst.prev_uptime_ms = valid ? g_rst.uptime_ms : 0U;
    g_rst.uptime_ms      = 0U;
    g_rst.prev_sw_reason = g_rst.sw_reason;

    if(g_rst.sw_reason == RST_SW_FAULT) {
        g_rst.cnt_fault++;
    } else if(src == RSTSRC_PIN_RESET) {
        g_rst.cnt_pin++;
    } else if(src == RSTSRC_SYSRESET) {
        g_rst.cnt_sw++;
    } else if(src == RSTSRC_WARMRESET) {
        g_rst.cnt_warm++;
    } else if(src != RSTSRC_PWR_ON) {
        g_rst.cnt_other++;
    }
    g_rst.sw_reason = RST_SW_NONE;
}

void reset_log_uptime(uint32_t ms)
{
    g_rst.uptime_ms = ms;
}

void reset_log_sw_reset(uint32_t reason)
{
    g_rst.sw_reason = reason;
    SysCtrlSystemReset();
}

/* TI-RTOS m3 Hwi istisna yakalayicisi: excStack[0..7] = r4-r11,
   excStack[8..15] = donanim cercevesi (r0-r3, r12, lr, pc, xpsr) */
void trusens_exc_handler(unsigned int *excStack, unsigned int lr)
{
    (void)lr;
    g_rst.fault_pc   = excStack[14];
    g_rst.fault_lr   = excStack[13];
    g_rst.fault_cfsr = SCB_CFSR;
    g_rst.fault_hfsr = SCB_HFSR;
    reset_log_sw_reset(RST_SW_FAULT);
}
