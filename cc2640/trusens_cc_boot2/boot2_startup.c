/*
 * boot2_startup.c - boot2 icin kucuk baslangic kodu (GCC)
 * Yalniz cekirdek istisna vektorleri (kesme kullanilmaz).
 */
#include <stdint.h>
#include <ti/devices/DeviceFamily.h>
#include DeviceFamily_constructPath(driverlib/setup.h)

extern int main(void);
extern uint32_t _ldata, _data, _edata, _bss, _ebss, _estack;

void ResetISR(void);
static void Halt(void);

/* boot2'nin son hatasi: debugger'da 0x20000000 civarinda bakilabilir */
volatile uint32_t boot2_fault = 0U;

__attribute__((section(".vectors"), used))
void (*const g_boot2_vectors[16])(void) = {
    (void (*)(void))((uint32_t)&_estack),
    ResetISR,
    Halt,          /* NMI (watchdog dahil): bekle, WDT 2. zaman asiminda resetler */
    Halt,          /* HardFault */
    Halt, Halt, Halt, 0, 0, 0, 0,
    Halt, Halt, 0, Halt, Halt
};

void ResetISR(void)
{
    uint32_t *s, *d;

    SetupTrimDevice();

    s = &_ldata;
    for(d = &_data; d < &_edata; ) {
        *d++ = *s++;
    }
    for(d = &_bss; d < &_ebss; ) {
        *d++ = 0U;
    }
    main();
    Halt();
}

static void Halt(void)
{
    boot2_fault = 1U;
    while(1) {
    }
}
