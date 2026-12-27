#ifndef SETTINGS_H
#define SETTINGS_H

#include <stdint.h>

/* Kalici ayarlar: uygulama alaninin son iki sayfasi (ping-pong kayit).
 *   0x0800F400 ve 0x0800F800 (1 KB'lik sayfalar), meta 0x0800FC00.
 * Bu yuzden uygulama 53 KB ile sinirli (ldscript). Bootloader yalnizca
 * imaj boyu kadar sayfa siler, bu sayfalara dokunmaz. */
#define SET_PAGE_A      0x0800F400UL
#define SET_PAGE_B      0x0800F800UL
#define SET_PAGE_SIZE   0x400UL

typedef struct {
    uint32_t hepa_ug;       /* HEPA'nin tuttugu toplam toz (ug)   */
    uint32_t carbon_ug;     /* karbon filtrenin tuttugu toz (ug)  */
    uint32_t run_min;       /* toplam fan calisma suresi (dakika) */
    uint32_t uv_min;        /* UV lambanin toplam yanma suresi (dk) */
    uint32_t reserved[1];
} settings_t;

void settings_load(settings_t *s);          /* yoksa sifirlar */
int  settings_save(const settings_t *s);    /* 0 = tamam; degismediyse yazmaz */

#endif
