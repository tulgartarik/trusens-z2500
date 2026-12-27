/*
 * reset_log.c - GD32 reset tanilama kaydi, bkz. reset_log.h
 */
#include "gd32f3x0.h"
#include "reset_log.h"

volatile reset_log_t g_rst __attribute__((section(".noinit")));

void reset_log_init(void)
{
    uint32_t rs = RCU_RSTSCK;
    uint32_t cause;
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

    /* ayni anda birden cok bayrak olabilir (POR'da pin bayragi da kalkar):
       en anlamlisini sec */
    if(rs & RCU_RSTSCK_PORRSTF) {
        cause = RST_CAUSE_POWER;
    } else if(rs & RCU_RSTSCK_FWDGTRSTF) {
        cause = RST_CAUSE_FWDGT;
    } else if(rs & RCU_RSTSCK_WWDGTRSTF) {
        cause = RST_CAUSE_WWDGT;
    } else if(rs & RCU_RSTSCK_LPRSTF) {
        cause = RST_CAUSE_LOWPWR;
    } else if(rs & RCU_RSTSCK_SWRSTF) {
        cause = (g_rst.sw_reason == RST_SW_FAULT) ? RST_CAUSE_FAULT : RST_CAUSE_SW;
    } else if(rs & RCU_RSTSCK_V12RSTF) {
        cause = RST_CAUSE_V12;
    } else if(rs & RCU_RSTSCK_OBLRSTF) {
        cause = RST_CAUSE_OBL;
    } else if(rs & RCU_RSTSCK_EPRSTF) {
        cause = RST_CAUSE_PIN;
    } else {
        cause = RST_CAUSE_UNKNOWN;
    }

    g_rst.boot_count++;
    g_rst.last_cause     = cause;
    g_rst.last_rstsck    = rs;
    g_rst.prev_uptime_ms = valid ? g_rst.uptime_ms : 0U;
    g_rst.uptime_ms      = 0U;

    switch(cause) {
    case RST_CAUSE_PIN:   g_rst.cnt_pin++;   break;
    case RST_CAUSE_SW:    g_rst.cnt_sw++;    break;
    case RST_CAUSE_FWDGT:
    case RST_CAUSE_WWDGT: g_rst.cnt_wdg++;   break;
    case RST_CAUSE_FAULT: g_rst.cnt_fault++; break;
    case RST_CAUSE_POWER: break;            /* kayit zaten yeni basladi */
    default:              g_rst.cnt_other++; break;
    }
    g_rst.sw_reason = RST_SW_NONE;

    /* bir sonraki acilis yalnizca kendi sebebini gorsun */
    RCU_RSTSCK |= RCU_RSTSCK_RSTFC;
}

void reset_log_tick(void)
{
    g_rst.uptime_ms++;
}

void reset_log_sw_reset(uint32_t reason)
{
    g_rst.sw_reason = reason;
    __DSB();
    NVIC_SystemReset();
}
