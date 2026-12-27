/*
 * trusens_app - Trusens GD32F330R8T6 uygulamasi (bootloader ile, 0x08002000)
 *   (cc2640_spi projesinden turetildi; CC2640 baglantisi artik
 *    ota_proto.h cercevelerini kullanir, bkz. cc_link.c)
 *
 * OTA: OTA_QUERY_PERIOD_MS'de bir CC2640'a QUERY gonderilir. CC2640 yeni
 * bir GD32 imaji hazir oldugunu soylerse sistem resetlenir; bootloader
 * imaji SPI1 uzerinden ceker, dogrular ve yazar.
 *
 * Eski aciklama:
 *   nRF24L01 (SPI0) -> 18 bayt -> CC2640R2F (SPI1)
 *
 * nRF24 (SPI0, SensorPod alicisi): nrf24.c / nrf24.h.
 *
 * CC2640 baglantisi:
 *   PB12 NSS -> DIO12, PB13 SCK -> DIO10, PB14 MISO <- DIO9,
 *   PB15 MOSI -> DIO11 (AF0), PA8 <- DIO8 (CC2640 SLAVE_READY)
 *
 * CC2640 protokolu (workspace_ccstheia\empty\empty.c):
 *   CC2640 18 baytlik alimi hazirlayinca DIO8'i HIGH yapar. GD32 DIO8
 *   HIGH'i bekler, CS LOW, 18 bayt, CS HIGH. SPI modu 0, MSB once.
 *
 * ST-Link ile izlenebilen global degiskenler:
 *   cc_dma_xfer, cc_dma_err (ANA SURUM, SPI1 DMA; cc_link.h)
 *   cc_tx_count, cc_err_count (nRF24 sayaclari: nrf24.h)
 *   g_rst (reset kaydi, 0x20001FC0, bkz. reset_log.h)
 *   g_dev (cihaz durumu, device.h), g_sensor (son SensorPod verisi),
 *   key_frames_ok/err, key_last_raw (BS818A-2), out_* (outputs.c)
 *
 * Panel (LED, tuslar), mod mantigi ve filtre sayaci: device.c.
 * Pin haritasi: board.h. device_task_1ms() SysTick ms sayacina gore
 * cagrilir; dongudeki gecikmeler (OTA sorgusu vb.) sureleri kaydirmaz.
 */

#include "gd32f3x0.h"
#include "systick.h"
#include "cc_link.h"
#include "reset_log.h"
#include "device.h"
#include "sensor.h"
#include "nrf24.h"

/* 1: nRF24 verisi yerine sabit test paketi 500 ms'de bir CC2640'a gider
      (nRF24 yine okunur, nrf_last/nrf_rx_count guncellenir).
   0: nRF24'ten gelen paketler CC2640'a aktarilir. */
#define TEST_PACKET_MODE       0
#define TEST_PERIOD_MS         500U

#define PAYLOAD_SIZE           NRF24_PAYLOAD_SIZE
#define DIO8_TIMEOUT_MS        100U
#define OTA_QUERY_PERIOD_MS    5000U
#define CC_FWD_PERIOD_MS       1000U   /* sensor paketi CC2640'a (en guncel) */
#define STATE_PERIOD_MS        1000U   /* durum bildirimi */
#define STATE_CHECK_MS         100U    /* degisiklik kontrolu */

/* ---------- CC2640 (SPI1) ---------- */
#define CC_NSS_PORT            GPIOB
#define CC_NSS_PIN             GPIO_PIN_12
#define CC_DIO8_PORT           GPIOA
#define CC_DIO8_PIN            GPIO_PIN_8
#define CC_NSS_LOW()           gpio_bit_reset(CC_NSS_PORT, CC_NSS_PIN)
#define CC_NSS_HIGH()          gpio_bit_set(CC_NSS_PORT, CC_NSS_PIN)

/* ---------- debug ---------- */
volatile uint32_t cc_tx_count  = 0U;
volatile uint32_t cc_err_count = 0U;
volatile uint32_t ota_query_ok = 0U;
volatile uint32_t ota_query_err = 0U;
volatile uint32_t ota_avail_ver = 0U;
volatile uint32_t state_ok = 0U;
volatile uint32_t state_err = 0U;
volatile uint32_t ctrl_count = 0U;
volatile uint8_t  ctrl_last_id = 0U;     /* son uygulanan uzaktan komut id */
/* =========================================================
   CC2640
   ========================================================= */

/* ANA SURUM: CC2640 ile haberlesme asenkron (cc_link.c). Bir anda tek is
   yurur; is bitince sonucu cc_service() isler. Oncelik: durum (STATE),
   OTA sorgusu (QUERY), sensor paketi (NRF_DATA). */
enum { JOB_NONE, JOB_STATE, JOB_QUERY, JOB_NRF };

static uint8_t  cc_job = JOB_NONE;
static uint8_t  state_round = 0U;           /* 0: ilk STATE, 1: komut sonrasi */
static uint8_t  state_req = 0U;             /* durum gonderilecek */
static uint8_t  query_req = 0U;             /* OTA sorgusu yapilacak */
static uint8_t  nrf_req = 0U;               /* sensor paketi gonderilecek */
static uint8_t  nrf_frame[PAYLOAD_SIZE];
static uint8_t  st_buf[OTA_STATE_LEN];
static uint8_t  st_sent[OTA_STATE_LEN];     /* son gonderilen durum */
static uint8_t  query_who = OTA_WHO_APP;

static uint32_t meta_version(void)
{
    const gd_meta_t *m = (const gd_meta_t *)GD_META_BASE;
    return (m->magic == GD_META_MAGIC) ? m->version : 0U;
}

/* QUERY cevabi: yeni GD32 imaji varsa bootloader'a gec */
static void query_done(int rc, const uint8_t *rsp)
{
    uint32_t cur = meta_version();
    uint32_t ver;

    if(rc != CC_OK) {
        ota_query_err++;
        return;
    }
    ota_query_ok++;
    ver = OTA_F_ARG(rsp);
    ota_avail_ver = ver;

    if((OTA_F_DATA(rsp)[8] & OTA_FLAG_READY) && (ver != 0U) &&
       ((ver != cur) || (OTA_F_DATA(rsp)[8] & OTA_FLAG_FORCE))) {
        /* bootloader acilista CC2640'a tekrar soracak ve guncelleyecek */
        delay_1ms(10U);
        reset_log_sw_reset(RST_SW_OTA);
    }
}

/* STATE cevabi: bekleyen komut varsa uygula, yeni durumu hemen tekrar gonder
   (data[15] = id). 1: ikinci tur baslatilmali */
static int state_done(int rc, const uint8_t *rsp)
{
    if(rc != CC_OK) {
        state_err++;
        device_set_link(0U);
        return 0;
    }
    state_ok++;

    /* data[3] (len >= 4): CC2640 baglanti bayraklari
       b0 WiFi/sunucu, b1 telefon BLE. Eski CC len 0/3 gonderir -> 0 */
    device_set_link((OTA_F_LEN(rsp) >= 4U) ? OTA_F_DATA(rsp)[3] : 0U);

    if((OTA_F_LEN(rsp) < 3U) || (OTA_F_DATA(rsp)[0] == 0U) ||
       (OTA_F_DATA(rsp)[0] == ctrl_last_id)) {
        return 0;                           /* komut yok / zaten uygulandi */
    }
    device_apply_ctrl(OTA_F_DATA(rsp)[1], OTA_F_DATA(rsp)[2]);
    ctrl_last_id = OTA_F_DATA(rsp)[0];
    ctrl_count++;
    return (state_round == 0U) ? 1 : 0;
}

/* her turda: biten isi isle, bos ise siradaki isi baslat */
static void cc_service(void)
{
    int rc = cc_task();

    if(rc == CC_PENDING) {
        return;
    }
    if(rc != CC_IDLE) {
        switch(cc_job) {
        case JOB_STATE:
            if(state_done(rc, cc_response())) {
                device_build_state(st_buf, ctrl_last_id);
                state_round = 1U;
                if(CC_OK == cc_start(OTA_CMD_STATE, 0U, st_buf, OTA_STATE_LEN, 1,
                                     DIO8_TIMEOUT_MS)) {
                    return;                 /* ikinci tur suruyor */
                }
            }
            device_build_state(st_sent, ctrl_last_id);
            break;
        case JOB_QUERY:
            query_done(rc, cc_response());
            break;
        case JOB_NRF:
            if(rc == CC_OK) {
                cc_tx_count++;
            } else {
                cc_err_count++;
            }
            break;
        default:
            break;
        }
        cc_job = JOB_NONE;
    }

    /* bos: siradaki is */
    if(state_req) {
        state_req = 0U;
        state_round = 0U;
        if(CC_OK == cc_start(OTA_CMD_STATE, 0U, st_buf, OTA_STATE_LEN, 1,
                             DIO8_TIMEOUT_MS)) {
            cc_job = JOB_STATE;
        }
    } else if(query_req) {
        uint32_t cur = meta_version();
        query_req = 0U;
        if(CC_OK == cc_start(OTA_CMD_QUERY, cur, &query_who, 1U, 1,
                             DIO8_TIMEOUT_MS)) {
            cc_job = JOB_QUERY;
        }
    } else if(nrf_req) {
        nrf_req = 0U;
        if(CC_OK == cc_start(OTA_CMD_NRF_DATA, 0U, nrf_frame, PAYLOAD_SIZE, 0,
                             DIO8_TIMEOUT_MS)) {
            cc_job = JOB_NRF;
        }
    }
}

/* =========================================================
   MAIN
   ========================================================= */

int main(void)
{
    uint8_t buf[PAYLOAD_SIZE];
    uint8_t i;

    reset_log_init();               /* reset sebebi + acilis sayaci */
    systick_config();
    nrf24_io_init();                /* nRF24 pinleri + SPI0 2.6 MHz */
    cc_link_init();                 /* SPI1 ~1.3 MHz mod 1 + DMA (CC2640) + DIO8 */

    device_init();                  /* LED, tuslar, cikislar, kalici sayaclar */

    nrf24_init();

#if TEST_PACKET_MODE
    {
        static const uint8_t test_packet[PAYLOAD_SIZE] = {
            0x32, 0x00, 0x00, 0x00, 0x20, 0x00, 0x20, 0x00, 0x0D,
            0x00, 0x00, 0x00, 0x2F, 0x00, 0x32, 0x00, 0x00, 0x00
        };
        uint32_t tick = 0U;

        while(1) {
            /* nRF24 FIFO'yu bosalt (sadece debug icin) */
            while(nrf24_read_polled(buf)) {
            }

            if(++tick >= TEST_PERIOD_MS) {
                tick = 0U;
                int r = cc_start(OTA_CMD_NRF_DATA, 0U, test_packet, PAYLOAD_SIZE, 0,
                                 DIO8_TIMEOUT_MS);
                while(r == CC_OK) {
                    r = cc_task();
                    if(r != CC_PENDING) {
                        break;
                    }
                }
                if(r == CC_OK) {
                    cc_tx_count++;
                } else {
                    cc_err_count++;
                }
            }
            delay_1ms(1U);
        }
    }
#endif

    uint32_t ota_ms = 0U;
    uint32_t cc_fwd_ms = 0U;
    uint8_t  cc_pend[PAYLOAD_SIZE];
    uint8_t  cc_pend_ok = 0U;
    uint32_t st_ms = 0U, st_chk = 0U;
    uint8_t  st_now[OTA_STATE_LEN];
    uint32_t dev_ms = systick_ms();

    for(i = 0U; i < OTA_STATE_LEN; i++) {
        st_sent[i] = 0xFFU;
    }

    while(1) {
        /* gecen her ms icin cihaz mantigi */
        while(dev_ms != systick_ms()) {
            dev_ms++;
            device_task_1ms();
        }

        /* durum: 1 sn'de bir, ya da degisince hemen */
        ++st_ms;
        if(++st_chk >= STATE_CHECK_MS) {
            uint8_t diff = 0U;
            st_chk = 0U;
            device_build_state(st_now, ctrl_last_id);
            for(i = 0U; i < OTA_STATE_LEN; i++) {
                if(st_now[i] != st_sent[i]) {
                    diff = 1U;
                }
            }
            if((diff || (st_ms >= STATE_PERIOD_MS)) && (cc_job != JOB_STATE)) {
                st_ms = 0U;
                for(i = 0U; i < OTA_STATE_LEN; i++) {
                    st_buf[i] = st_now[i];
                    st_sent[i] = st_now[i];   /* ayni degisiklik tekrar istenmesin */
                }
                state_req = 1U;
            }
        }

        if(++ota_ms >= OTA_QUERY_PERIOD_MS) {
            ota_ms = 0U;
            query_req = 1U;
        }

        if(cc_pend_ok && ((systick_ms() - cc_fwd_ms) >= CC_FWD_PERIOD_MS)) {
            cc_fwd_ms = systick_ms();
            cc_pend_ok = 0U;
            for(i = 0U; i < PAYLOAD_SIZE; i++) {
                nrf_frame[i] = cc_pend[i];
            }
            nrf_req = 1U;
        }

        cc_service();                       /* CC2640 isi (bloklamaz) */

        /* nRF24: yeni SensorPod paketi (DMA ile, bkz. nrf24.c) */
        if(nrf24_poll(buf)) {
            sensor_parse(buf);

            /* CC2640'a her paket degil, saniyede bir en guncel paket gider */
            for(i = 0U; i < PAYLOAD_SIZE; i++) {
                cc_pend[i] = buf[i];
            }
            cc_pend_ok = 1U;
        }

        delay_1ms(1U);
    }
}
