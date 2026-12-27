/*
 * settings.c - kalici sayaclarin flash'ta saklanmasi
 *
 * Iki sayfa, her sayfada 32 baytlik kayitlar (32 kayit/sayfa). Her
 * kayitta artan seq ve CRC var; en yuksek seq'li gecerli kayit kullanilir.
 * Sayfa dolunca DIGER sayfa silinip oraya yazilir, boylece silme sirasinda
 * elektrik kesilse bile son gecerli kayit kaybolmaz.
 */
#include "gd32f3x0.h"
#include "settings.h"
#include "ota_proto.h"      /* ota_crc32_update */

#define SET_MAGIC       0x31455354UL    /* "TSE1" */
#define REC_SIZE        32U
#define REC_PER_PAGE    (SET_PAGE_SIZE / REC_SIZE)

typedef struct {
    uint32_t   magic;
    uint32_t   seq;
    settings_t s;           /* 20 bayt */
    uint32_t   crc;         /* ilk 28 baytin CRC32'si */
} rec_t;                    /* 32 bayt */

typedef char rec_size_check[(sizeof(rec_t) == REC_SIZE) ? 1 : -1];

static uint32_t cur_page = 0U;      /* 0 = yok */
static uint32_t next_slot = 0U;
static uint32_t cur_seq = 0U;
static settings_t last;

static int rec_valid(const rec_t *r)
{
    return (r->magic == SET_MAGIC) &&
           (r->crc == ota_crc32_update(0U, (const uint8_t *)r, REC_SIZE - 4U));
}

static int rec_blank(const rec_t *r)
{
    const uint32_t *w = (const uint32_t *)r;
    uint32_t i;
    for(i = 0U; i < REC_SIZE / 4U; i++) {
        if(w[i] != 0xFFFFFFFFUL) {
            return 0;
        }
    }
    return 1;
}

void settings_load(settings_t *s)
{
    static const uint32_t pages[2] = {SET_PAGE_A, SET_PAGE_B};
    const rec_t *best = 0;
    uint32_t p, i;

    for(p = 0U; p < 2U; p++) {
        for(i = 0U; i < REC_PER_PAGE; i++) {
            const rec_t *r = (const rec_t *)(pages[p] + i * REC_SIZE);
            if(rec_valid(r) && ((0 == best) || (r->seq > best->seq))) {
                best = r;
                cur_page = pages[p];
            }
        }
    }

    if(0 != best) {
        *s = best->s;
        cur_seq = best->seq;
        /* sonraki bos yuva */
        next_slot = REC_PER_PAGE;
        for(i = 0U; i < REC_PER_PAGE; i++) {
            if(rec_blank((const rec_t *)(cur_page + i * REC_SIZE))) {
                next_slot = i;
                break;
            }
        }
    } else {
        uint32_t *w = (uint32_t *)s;
        for(i = 0U; i < sizeof(settings_t) / 4U; i++) {
            w[i] = 0U;
        }
        cur_page = 0U;
        cur_seq = 0U;
        next_slot = REC_PER_PAGE;
    }
    last = *s;
}

static int same(const settings_t *a, const settings_t *b)
{
    const uint32_t *x = (const uint32_t *)a;
    const uint32_t *y = (const uint32_t *)b;
    uint32_t i;
    for(i = 0U; i < sizeof(settings_t) / 4U; i++) {
        if(x[i] != y[i]) {
            return 0;
        }
    }
    return 1;
}

int settings_save(const settings_t *s)
{
    rec_t r;
    const uint32_t *w;
    uint32_t addr, i;
    int err = 0;

    if((0U != cur_page) && same(s, &last)) {
        return 0;
    }

    r.magic = SET_MAGIC;
    r.seq   = cur_seq + 1U;
    r.s     = *s;
    r.crc   = ota_crc32_update(0U, (const uint8_t *)&r, REC_SIZE - 4U);

    fmc_unlock();
    fmc_flag_clear(FMC_FLAG_END | FMC_FLAG_WPERR | FMC_FLAG_PGERR);

    if((0U == cur_page) || (next_slot >= REC_PER_PAGE)) {
        uint32_t np = (cur_page == SET_PAGE_A) ? SET_PAGE_B : SET_PAGE_A;
        if(FMC_READY != fmc_page_erase(np)) {
            err = -1;
        }
        fmc_flag_clear(FMC_FLAG_END | FMC_FLAG_WPERR | FMC_FLAG_PGERR);
        cur_page = np;
        next_slot = 0U;
    }

    addr = cur_page + next_slot * REC_SIZE;
    w = (const uint32_t *)&r;
    for(i = 0U; (0 == err) && (i < REC_SIZE / 4U); i++) {
        if(FMC_READY != fmc_word_program(addr + i * 4U, w[i])) {
            err = -2;
        }
        fmc_flag_clear(FMC_FLAG_END | FMC_FLAG_WPERR | FMC_FLAG_PGERR);
    }
    fmc_lock();

    next_slot++;
    if(0 == err && rec_valid((const rec_t *)addr)) {
        cur_seq = r.seq;
        last = *s;
        return 0;
    }
    return -3;
}
