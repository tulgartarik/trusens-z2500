/*
 * trusens_bridge_task.c - BLE uygulamasinda (trusens_cc_ble, v100+)
 * GD32 <-> ESP8266 koprusu. trusens_cc_app.c mainThread'in TI-RTOS gorevi
 * hali; BLE gorevi (trusens_ble.c) tb_* fonksiyonlariyla veri alir/verir.
 *
 * Pinler (trusens_cc_app.c ile ayni):
 *   GD32 SPI1 -> SSI0 slave: DIO12 CSN, DIO10 CLK, DIO9 MISO, DIO11 MOSI,
 *   DIO8 SLAVE_READY. ANA SURUM: SPI mod 1 (SPH=1), GD32 CS'yi 80 baytlik
 *   cerceve boyunca LOW tutar (SPH=0'da SSI her baytta CS darbesi ister). ESP UART0 115200: DIO0 RX, DIO1 TX, DIO13 uyandirma.
 *
 * Kendi guncellemesi: ESP yeni CC imaji (>= 1) sunarsa sistem reseti;
 * ROM -> boot2 (0x1D000) imaji indirir.
 */
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include <string.h>

#include <ti/drivers/GPIO.h>
#include <ti/drivers/SPI.h>
#include <ti/drivers/UART.h>
#include <ti/drivers/uart/UARTCC26XX.h>
#include <ti/drivers/dpl/ClockP.h>
#include <ti/drivers/dpl/HwiP.h>
#include <ti/drivers/dpl/SemaphoreP.h>
#include <ti/sysbios/knl/Task.h>
#include <ti/drivers/Power.h>
#include <ti/drivers/power/PowerCC26XX.h>

#include <ti/devices/DeviceFamily.h>
#include DeviceFamily_constructPath(driverlib/sys_ctrl.h)
#include DeviceFamily_constructPath(driverlib/osc.h)
#include DeviceFamily_constructPath(driverlib/ioc.h)

#include "Board.h"
#include "cc_ota.h"
#include "bridge.h"
#include "reset_log.h"
#include "cc_ota2.h"
#include "trusens_bridge_task.h"

/* DIO13: board dosyasinda "Button 0" olarak tanimli GPIO girisi */
#define Board_ESP_WAKE          Board_GPIO_BUTTON0

#define UART_RX_CHUNK           64U
#define UART_RING_SIZE          256U           /* 2'nin kuvveti (BLE ile RAM az) */
#define LOOP_WAIT_MS            5U
#define SPI_FRAME_MAX_US        3000U          /* GD32'nin 80 baytlik cercevesi ~0,5 ms (ANA SURUM, DMA) */
#define SPI_SILENT_MS           10000U         /* GD32 en az 1 sn'de bir STATE gonderir */
#define UART_SILENT_MS          25000U         /* en gec 10 sn'de bir STATUS sorulur */

/* ---------------- durum ---------------- */

bridge_t g_bridge;

static SPI_Handle      spiHandle;
static SPI_Transaction spiTrans;
static uint8_t         spiRx[OTA_FRAME_LEN];
static uint8_t         spiTx[OTA_FRAME_LEN];
static volatile uint8_t spiDone;
static volatile uint8_t spiOk;
static uint32_t        spiGoodMs;              /* son gecerli GD32 cercevesi */

static UART_Handle     uartHandle;
static uint8_t         uartChunk[UART_RX_CHUNK];
static uint8_t         uartRing[UART_RING_SIZE];
static volatile uint16_t uartHead;             /* geri cagirma yazar */
static volatile uint16_t uartTail;             /* ana dongu okur     */
static volatile uint8_t uartStop;              /* 1: geri cagirma alimi yeniden baslatmasin */
static uint32_t        uartOpenMs;
static uint8_t         uartOut[ESP_PROTO_HDR_LEN + BRIDGE_PEND_MAX + ESP_PROTO_CRC_LEN];

static volatile uint8_t espWake;
static uint8_t g_lfXosc;              /* 32 kHz kristal calisiyor mu (BLE icin onemli) */

#define BRIDGE_TASK_PRIORITY    2
#define BRIDGE_TASK_STACK       832   /* olculen en cok 616 */
static Task_Struct bridgeTask;

uint16_t tb_stack_used(void)
{
    Task_Stat s;
    Task_stat(Task_handle(&bridgeTask), &s);
    return (uint16_t)s.used;
}
static uint8_t     bridgeTaskStack[BRIDGE_TASK_STACK];

static SemaphoreP_Handle wakeSem;

/* hata ayiklama */
volatile uint32_t dbgSpiErr = 0U;
volatile uint32_t dbgUartOverflow = 0U;

/* ---------------- zaman ---------------- */

static uint32_t g_ms;
static uint32_t g_lastTicks;
static uint32_t g_usAcc;

static uint32_t now_ms(void)
{
    uint32_t t = ClockP_getSystemTicks();
    g_usAcc += (t - g_lastTicks) * ClockP_getSystemTickPeriod();
    g_lastTicks = t;
    g_ms += g_usAcc / 1000U;
    g_usAcc %= 1000U;
    return g_ms;
}

static uint32_t ms_to_ticks(uint32_t ms)
{
    return (ms * 1000U) / ClockP_getSystemTickPeriod();
}

/* ---------------- meta ---------------- */

static uint32_t running_version(void)
{
    const cc_meta_t *m = (const cc_meta_t *)CC2_META_BASE;
    if((m->magic == CC2_META_MAGIC) &&
       (m->meta_crc == ota_crc32_update(0U, (const uint8_t *)m, 16U))) {
        return m->version;
    }
    return 0U;      /* debugger ile meta'siz yuklendi */
}

/* ---------------- SPI slave ---------------- */

static void spiCallback(SPI_Handle h, SPI_Transaction *t)
{
    (void)h;
    GPIO_write(Board_SPI_SLAVE_READY, 0);          /* GD32 durmali */
    spiOk = ((t->status == SPI_TRANSFER_COMPLETED) && (t->count == OTA_FRAME_LEN)) ? 1U : 0U;
    spiDone = 1U;
    SemaphoreP_post(wakeSem);
}

static bool spiArm(void)
{
    memset(spiRx, 0, sizeof(spiRx));
    spiTrans.count = OTA_FRAME_LEN;
    spiTrans.txBuf = spiTx;
    spiTrans.rxBuf = spiRx;
    spiTrans.arg   = NULL;
    if(SPI_transfer(spiHandle, &spiTrans)) {
        GPIO_write(Board_SPI_SLAVE_READY, 1);      /* ancak kurulduktan sonra */
        return true;
    }
    GPIO_write(Board_SPI_SLAVE_READY, 0);
    return false;
}

static void spiStart(void)
{
    SPI_Params p;

    SPI_Params_init(&p);
    p.mode                = SPI_SLAVE;
    p.transferMode        = SPI_MODE_CALLBACK;
    p.transferCallbackFxn = spiCallback;
    p.frameFormat         = SPI_POL0_PHA1;     /* ANA SURUM: mod 1, CS cerceve boyunca LOW */
    p.dataSize            = 8;
    p.bitRate             = 1312500;            /* saat GD32'den gelir */
    while((spiHandle = SPI_open(Board_SPI0, &p)) == NULL) {
        dbgSpiErr++;
        ClockP_sleep(1);                        /* READY LOW kalir */
    }
    /* GD32 sifirlanirken SCK bosta kalir: sahte bayt sayilmasin
     * (CS'yi surucu zaten yukari cekiyor) */
    IOCIOPortPullSet(IOID_10, IOC_IOPULL_DOWN);
}

/*
 * Cerceve sinirini yeniden bul. READY LOW iken GD32 yeni cerceve
 * baslatmaz; suren cerceve bitince iki FIFO'da kalan baytlar atilir.
 * Atilmazsa sonraki her cerceve ayni kadar kayik gelir ve hat, guc
 * kesilene kadar kopuk kalir. FIFO'lari surucunun iptal yolu bosaltir;
 * bunun icin READY verilmeden bir transfer kurulup hemen iptal edilir.
 */
static void spiResync(void)
{
    ClockP_usleep(SPI_FRAME_MAX_US);
    spiTrans.count = OTA_FRAME_LEN;
    spiTrans.txBuf = spiTx;
    spiTrans.rxBuf = spiRx;
    spiTrans.arg   = NULL;
    if(SPI_transfer(spiHandle, &spiTrans)) {
        SPI_transferCancel(spiHandle);          /* geri cagirma donmeden calisir */
    }
    spiDone = 0U;
}

/* Surucuyu bastan kur (alim takildiysa) */
static void spiReopen(void)
{
    dbgSpiErr++;
    SPI_transferCancel(spiHandle);
    GPIO_write(Board_SPI_SLAVE_READY, 0);
    SPI_close(spiHandle);
    spiStart();
    spiResync();
}

static void spiArmWait(void)
{
    uint32_t i = 0U;

    while(!spiArm()) {
        dbgSpiErr++;
        ClockP_usleep(1000);
        if(++i >= 20U) {
            i = 0U;
            spiReopen();
        }
    }
}

/* ---------------- UART ---------------- */

static void uartReadCallback(UART_Handle h, void *buf, size_t count)
{
    size_t i;
    uint16_t head = uartHead;

    for(i = 0U; i < count; i++) {
        uint16_t next = (uint16_t)((head + 1U) & (UART_RING_SIZE - 1U));
        if(next == uartTail) {
            dbgUartOverflow++;
            break;
        }
        uartRing[head] = ((uint8_t *)buf)[i];
        head = next;
    }
    uartHead = head;
    if(uartStop) {
        return;
    }
    /* hata (ESP ROM'unun 74880 baud copu) olsa bile alimi yeniden baslat */
    (void)UART_read(h, uartChunk, UART_RX_CHUNK);
    if(count != 0U) {
        SemaphoreP_post(wakeSem);
    }
}

static void uartStart(void)
{
    UART_Params p;

    /* geri cagirmali, kismi donus (hat bosalinca callback) */
    UART_Params_init(&p);
    p.baudRate       = ESP_PROTO_BAUD;
    p.readMode       = UART_MODE_CALLBACK;
    p.readCallback   = uartReadCallback;
    p.readDataMode   = UART_DATA_BINARY;
    p.readReturnMode = UART_RETURN_FULL;
    p.readEcho       = UART_ECHO_OFF;
    p.writeMode      = UART_MODE_BLOCKING;
    p.writeDataMode  = UART_DATA_BINARY;
    uartStop = 0U;
    uartHandle = UART_open(Board_UART0, &p);
    if(uartHandle != NULL) {
        UART_control(uartHandle, UARTCC26XX_CMD_RETURN_PARTIAL_ENABLE, NULL);
        (void)UART_read(uartHandle, uartChunk, UART_RX_CHUNK);
    }
}

static void espWakeCallback(uint_least8_t index)
{
    (void)index;
    espWake = 1U;
    SemaphoreP_post(wakeSem);
}

/* ---------------- ana gorev ---------------- */

static void bridge_task(UArg arg0, UArg arg1)
{
    uint32_t    t;
    uint16_t    n;
    uint8_t     tmp[UART_RX_CHUNK];

    (void)arg0;
    (void)arg1;

    /*
     * Cihaz sebekeden besleniyor: standby'a hic girme.
     * Standby'da CPU guc alani kapanir; debugger baglanamaz (-242,
     * OnPreTargetConnect'te takilma) ve SPI slave ilk bayti kacirabilir.
     */
    Power_setConstraint(PowerCC26XX_SB_DISALLOW);
    Power_setConstraint(PowerCC26XX_IDLE_PD_DISALLOW);

    GPIO_init();
    SPI_init();
    UART_init();

    wakeSem = SemaphoreP_createBinary(0);

    GPIO_setConfig(Board_SPI_SLAVE_READY, GPIO_CFG_OUT_STD | GPIO_CFG_OUT_LOW);
    GPIO_write(Board_SPI_SLAVE_READY, 0);

    t = now_ms();
    reset_log_uptime(t);
    bridge_init(&g_bridge, running_version(), t);
    g_bridge.cc_min_ver = CC2_MIN_APP_VERSION;
    g_lfXosc = (OSCClockSourceGet(OSC_SRC_CLK_LF) == OSC_XOSC_LF) ? 1U : 0U;
    memset(spiTx, 0, sizeof(spiTx));

    /* ESP uyandirma hatti (DIO13), bosta LOW */
    GPIO_setConfig(Board_ESP_WAKE, GPIO_CFG_IN_PD | GPIO_CFG_IN_INT_RISING);
    GPIO_setCallback(Board_ESP_WAKE, espWakeCallback);
    GPIO_enableInt(Board_ESP_WAKE);

    uartStart();
    uartOpenMs = t;
    spiStart();
    spiResync();
    spiGoodMs = t;
    spiArmWait();

    for(;;) {
        (void)SemaphoreP_pend(wakeSem, ms_to_ticks(LOOP_WAIT_MS));
        t = now_ms();
        reset_log_uptime(t);

        /* 1) GD32 cercevesi: once SPI, GD32 DIO8'i bekliyor */
        if(spiDone) {
            uint32_t bad = g_bridge.st_spi_bad;
            spiDone = 0U;
            if(spiOk) {
                bridge_spi_frame(&g_bridge, spiRx, spiTx, t);
            } else {
                dbgSpiErr++;
                memset(spiTx, 0, sizeof(spiTx));
            }
            if(spiOk && (bad == g_bridge.st_spi_bad)) {
                spiGoodMs = t;
                ClockP_usleep(60);              /* DIO8 en az 50 us LOW */
            } else {
                spiResync();
            }
            spiArmWait();
        } else if((t - spiGoodMs) >= SPI_SILENT_MS) {
            /* GD32 sustu ya da surucu takildi: SPI'yi bastan kur */
            spiReopen();
            spiGoodMs = t;
            memset(spiTx, 0, sizeof(spiTx));
            spiArmWait();
        }

        /* 2) ESP'den gelen baytlar */
        while(uartTail != uartHead) {
            uint16_t cnt = 0U;
            while((uartTail != uartHead) && (cnt < sizeof(tmp))) {
                tmp[cnt++] = uartRing[uartTail];
                uartTail = (uint16_t)((uartTail + 1U) & (UART_RING_SIZE - 1U));
            }
            bridge_esp_bytes(&g_bridge, tmp, cnt, t);
        }
        if(espWake) {
            espWake = 0U;
            bridge_notify(&g_bridge);
        }

        /* ESP hic cevap vermiyor: alim hata sonrasi durmus olabilir */
        if(((t - g_bridge.last_rsp_ms) >= UART_SILENT_MS) && ((t - uartOpenMs) >= UART_SILENT_MS)) {
            uartOpenMs = t;
            if(uartHandle != NULL) {
                uartStop = 1U;
                UART_readCancel(uartHandle);
                UART_close(uartHandle);
            }
            uartStart();
            bridge_notify(&g_bridge);
        }

        /* 3) ESP'ye istek */
        if(uartHandle != NULL) {
            n = bridge_esp_poll(&g_bridge, uartOut, t);
            if(n != 0U) {
                (void)UART_write(uartHandle, uartOut, n);
            }
        }

        /* 4) kendi guncellemesi: bootloader'a gec */
        if(bridge_cc_update_wanted(&g_bridge, t)) {
            GPIO_write(Board_SPI_SLAVE_READY, 0);
            ClockP_usleep(1000);
            reset_log_sw_reset(RST_SW_OTA);
        }
    }
}

/* ---------------- BLE gorevi icin arayuz ---------------- */

void TrusensBridge_createTask(void)
{
    Task_Params p;
    Task_Params_init(&p);
    p.stack = bridgeTaskStack;
    p.stackSize = BRIDGE_TASK_STACK;
    p.priority = BRIDGE_TASK_PRIORITY;
    Task_construct(&bridgeTask, bridge_task, &p, NULL);
}

/* Kopru gorevi daha yuksek oncelikli; yine de tutarli kopya icin
 * gorev degisimini kisa sure kapat. */
uint32_t tb_get_sensor(uint8_t *out18)
{
    uint32_t c;
    UInt key = Task_disable();
    c = g_bridge.nrf_count;
    memcpy(out18, g_bridge.nrf, BRIDGE_NRF_LEN);
    Task_restore(key);
    return c;
}

uint32_t tb_get_state(uint8_t *out16)
{
    uint32_t c;
    UInt key = Task_disable();
    c = g_bridge.gd_state_count;
    memcpy(out16, g_bridge.gd_state, OTA_STATE_LEN);
    Task_restore(key);
    return c;
}

void tb_get_status(tb_status_t *st)
{
    uint32_t t;
    UInt key = Task_disable();
    t = g_ms;
    st->cc_ver   = g_bridge.cc_ver;
    st->gd_ver   = g_bridge.gd_seen ? g_bridge.gd_cur : ESP_VER_UNKNOWN;
    st->esp_ver  = g_bridge.info_ok ? g_bridge.esp_ver : 0U;
    st->esp_alive = (uint8_t)bridge_esp_alive(&g_bridge, t);
    st->gd_seen  = g_bridge.gd_seen;
    st->esp_wifi = g_bridge.esp_status_ok ? g_bridge.esp_wifi : 0U;
    st->esp_server = g_bridge.esp_server;
    st->esp_busy = g_bridge.esp_busy;
    st->ctrl_pending = g_bridge.ctrl_pending;
    st->wifi_result = g_bridge.wifi_result;
    st->pair_result = g_bridge.pair_result;
    st->lf_xosc  = g_lfXosc;
    st->uptime_s = t / 1000U;
    Task_restore(key);
}

uint8_t tb_get_id(uint8_t *out6)
{
    uint8_t ok;
    UInt key = Task_disable();
    ok = g_bridge.id_ok;
    memcpy(out6, g_bridge.id, ESP_INFO_ID_LEN);
    Task_restore(key);
    return ok;
}

int tb_wifi_set(const uint8_t *pl, uint8_t len)
{
    int r;
    UInt key = Task_disable();
    r = bridge_wifi_set(&g_bridge, pl, len);
    Task_restore(key);
    if((r == 0) && (wakeSem != NULL)) {
        SemaphoreP_post(wakeSem);
    }
    return r;
}

void tb_pair_set(const uint8_t *pl, uint8_t len)
{
    UInt key = Task_disable();
    bridge_pair_set(&g_bridge, pl, len);
    Task_restore(key);
    if(wakeSem != NULL) {
        SemaphoreP_post(wakeSem);
    }
}

void tb_ctrl(uint8_t cmd, uint8_t arg)
{
    UInt key = Task_disable();
    bridge_ctrl(&g_bridge, cmd, arg, g_ms);
    Task_restore(key);
}

void tb_ble_connected(uint8_t on)
{
    g_bridge.ble_on = on;                 /* tek bayt: kilit gerekmez */
}
