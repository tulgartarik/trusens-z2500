/*
 * cc_uart.c - CC2640 <-> ESP8266 UART sunucusu (esp_proto.h v1)
 *
 * UART0 (GPIO1 TX / GPIO3 RX) CC2640'a ayrilmistir; konsol UART1'dedir
 * (sdkconfig.defaults). Istekleri CC2640 gonderir, bu gorev cevaplar.
 */
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/event_groups.h"
#include "driver/uart.h"
#include "driver/gpio.h"
#include "esp_log.h"
#include "esp_proto.h"
#include "cc_uart.h"
#include "fw_store.h"
#include "wifi.h"
#include "updater.h"
#include "sensor.h"
#include "remote.h"
#include "pair.h"

static const char *TAG = "cc_uart";

#define CC_UART         UART_NUM_0
#define WAKE_GPIO       GPIO_NUM_16
#define RX_BUF          2048
#define NOTIFY_BIT      BIT0

static EventGroupHandle_t s_ev;
static uint8_t  s_rx[ESP_PROTO_FRAME_MAX];
static uint8_t  s_tx[ESP_PROTO_FRAME_MAX];
static uint8_t  s_evt_seq;
static TickType_t s_last_info;
static bool     s_info_seen;
static TickType_t s_last_read;
static bool     s_read_seen;

uint32_t crc32_update(uint32_t crc, const uint8_t *p, uint32_t n)
{
    uint32_t i;
    int b;
    crc = ~crc;
    for (i = 0; i < n; i++) {
        crc ^= p[i];
        for (b = 0; b < 8; b++) {
            crc = (crc >> 1) ^ (0xEDB88320UL & (0UL - (crc & 1UL)));
        }
    }
    return ~crc;
}

static void put16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void put32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}
static uint16_t get16(const uint8_t *p) { return (uint16_t)(p[0] | (p[1] << 8)); }
static uint32_t get32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

/* s_tx[6..] icine payload yazilmis olmali */
static void send_frame(uint8_t cmd, uint8_t seq, uint16_t len)
{
    uint32_t crc;
    s_tx[0] = ESP_PROTO_SYNC0;
    s_tx[1] = ESP_PROTO_SYNC1;
    s_tx[2] = cmd;
    s_tx[3] = seq;
    put16(&s_tx[4], len);
    crc = crc32_update(0, &s_tx[2], 4U + len);
    put32(&s_tx[ESP_PROTO_HDR_LEN + len], crc);
    uart_write_bytes(CC_UART, (const char *)s_tx, ESP_PROTO_HDR_LEN + len + ESP_PROTO_CRC_LEN);
}

static void put_offer(uint8_t *p, int tgt)
{
    fw_offer_t o;
    fw_store_get_offer(tgt, &o);
    put32(&p[0], o.version);
    put32(&p[4], o.size);
    put32(&p[8], o.crc32);
    p[12] = o.flags;
}

static int tgt_from_wire(uint8_t w)
{
    if (w == ESP_TGT_CC2640) {
        return FW_TGT_CC;
    }
    if (w == ESP_TGT_GD32) {
        return FW_TGT_GD;
    }
    return -1;
}

static void handle(uint8_t cmd, uint8_t seq, const uint8_t *pl, uint16_t len)
{
    uint8_t *out = &s_tx[ESP_PROTO_HDR_LEN];

    switch (cmd) {
    case ESP_CMD_INFO: {
        uint32_t cc_old, gd_old;
        if (len < ESP_INFO_REQ_LEN) {
            break;
        }
        cc_old = fw_store_get_running(FW_TGT_CC);
        gd_old = fw_store_get_running(FW_TGT_GD);
        fw_store_set_running(FW_TGT_CC, get32(&pl[1]));
        if (get32(&pl[5]) != ESP_VER_UNKNOWN) {
            fw_store_set_running(FW_TGT_GD, get32(&pl[5]));
        }
        s_last_info = xTaskGetTickCount();
        s_info_seen = true;
        out[0] = ESP_PROTO_VERSION;
        put32(&out[1], CONFIG_TRUSENS_FW_VERSION);
        put_offer(&out[5], FW_TGT_CC);
        put_offer(&out[18], FW_TGT_GD);
        /* sunucudaki kimlik (wifi_device_id ile ayni adres): Bluetooth adi icin */
        send_frame(ESP_PROTO_RSP(cmd), seq,
                   wifi_device_mac(&out[ESP_INFO_RSP_LEN]) ?
                   ESP_INFO_RSP_LEN + ESP_INFO_ID_LEN : ESP_INFO_RSP_LEN);
        if (cc_old != fw_store_get_running(FW_TGT_CC) ||
            gd_old != fw_store_get_running(FW_TGT_GD)) {
            updater_kick();        /* kurulum bitti: yeni surumu sunucuya bildir */
        }
        return;
    }

    case ESP_CMD_READ: {
        int t;
        uint32_t ver, off, n;
        esp_err_t err;
        if (len < ESP_READ_REQ_LEN) {
            break;
        }
        t   = tgt_from_wire(pl[0]);
        ver = get32(&pl[1]);
        off = get32(&pl[5]);
        n   = get16(&pl[9]);
        out[1] = pl[0];
        put32(&out[2], off);
        if (t < 0 || n == 0 || n > ESP_PROTO_READ_MAX) {
            out[0] = ESP_ST_BAD_REQ;
            n = 0;
        } else {
            err = fw_store_read(t, ver, off, &out[ESP_READ_RSP_HDR], &n);
            out[0] = (err == ESP_OK) ? ESP_ST_OK :
                     (err == ESP_ERR_INVALID_SIZE) ? ESP_ST_RANGE : ESP_ST_NO_IMAGE;
        }
        s_last_read = xTaskGetTickCount();
        s_read_seen = true;
        put16(&out[6], (uint16_t)n);
        send_frame(ESP_PROTO_RSP(cmd), seq, (uint16_t)(ESP_READ_RSP_HDR + n));
        return;
    }

    case ESP_CMD_RESULT: {
        int t;
        if (len < ESP_RESULT_REQ_LEN) {
            break;
        }
        t = tgt_from_wire(pl[0]);
        if (t < 0) {
            break;
        }
        fw_store_result(t, get32(&pl[2]), pl[1]);
        out[0] = ESP_ST_OK;
        send_frame(ESP_PROTO_RSP(cmd), seq, 1);
        updater_kick();            /* sonucu sunucuya hemen bildir */
        return;
    }

    case ESP_CMD_WIFI_SET: {
        uint8_t sl, pwl;
        char ssid[33], pass[65];
        if (len < 2) {
            break;
        }
        sl = pl[0];
        if (sl == 0 || sl > 32 || len < (uint16_t)(sl + 2U)) {
            break;
        }
        pwl = pl[1U + sl];
        if (pwl > 64 || len < (uint16_t)(sl + 2U + pwl)) {
            break;
        }
        memcpy(ssid, &pl[1], sl);
        ssid[sl] = 0;
        memcpy(pass, &pl[2U + sl], pwl);
        pass[pwl] = 0;
        out[0] = (wifi_set_credentials(ssid, pass) == ESP_OK) ? ESP_ST_OK : ESP_ST_BUSY;
        send_frame(ESP_PROTO_RSP(cmd), seq, 1);
        return;
    }

    case ESP_CMD_SENSOR:
        if (len < ESP_SENSOR_REQ_LEN) {
            break;
        }
        sensor_push(get32(&pl[0]), &pl[4]);
        out[0] = ESP_ST_OK;
        send_frame(ESP_PROTO_RSP(cmd), seq, 1);
        return;

    case ESP_CMD_STATE:
        if (len < ESP_STATE_REQ_LEN) {
            break;
        }
        remote_on_state(pl, out);
        send_frame(ESP_PROTO_RSP(cmd), seq, ESP_STATE_RSP_LEN);
        return;

    case ESP_CMD_PAIR:
        out[0] = pair_push(pl, len);
        send_frame(ESP_PROTO_RSP(cmd), seq, 1);
        return;

    case ESP_CMD_STATUS:
        out[0] = wifi_is_connected() ? 1 : 0;
        out[1] = updater_server_state();
        out[2] = updater_is_busy() ? 1 : 0;
        out[3] = 0;
        send_frame(ESP_PROTO_RSP(cmd), seq, 4);
        return;

    default:
        break;
    }
    /* taninmayan / hatali istek */
    out[0] = ESP_ST_BAD_REQ;
    send_frame(ESP_PROTO_RSP(cmd & 0x7FU), seq, 1);
}

static void send_notify(void)
{
    gpio_set_level(WAKE_GPIO, 1);
    vTaskDelay(pdMS_TO_TICKS(5));
    send_frame(ESP_EVT_NOTIFY, s_evt_seq++, 0);
    uart_wait_tx_done(CC_UART, pdMS_TO_TICKS(50));
    vTaskDelay(pdMS_TO_TICKS(2));
    gpio_set_level(WAKE_GPIO, 0);
    ESP_LOGI(TAG, "NOTIFY gonderildi");
}

/* bayt bayt cerceve ayristirici */
static void rx_task(void *arg)
{
    uint8_t buf[128];
    uint32_t pos = 0, need = 0;
    TickType_t last_byte = 0;
    (void)arg;

    for (;;) {
        int n = uart_read_bytes(CC_UART, buf, sizeof(buf), pdMS_TO_TICKS(20));
        int i;

        if (xEventGroupGetBits(s_ev) & NOTIFY_BIT) {
            xEventGroupClearBits(s_ev, NOTIFY_BIT);
            send_notify();
        }
        if (n <= 0) {
            continue;
        }
        /* yarim kalan cerceve 100 ms'den eskiyse at */
        if (pos && (xTaskGetTickCount() - last_byte) > pdMS_TO_TICKS(100)) {
            pos = 0;
        }
        last_byte = xTaskGetTickCount();

        for (i = 0; i < n; i++) {
            uint8_t c = buf[i];
            if (pos == 0) {
                if (c == ESP_PROTO_SYNC0) {
                    s_rx[pos++] = c;
                }
                continue;
            }
            if (pos == 1) {
                if (c == ESP_PROTO_SYNC1) {
                    s_rx[pos++] = c;
                } else if (c != ESP_PROTO_SYNC0) {
                    pos = 0;
                }
                continue;
            }
            s_rx[pos++] = c;
            if (pos == ESP_PROTO_HDR_LEN) {
                uint16_t l = get16(&s_rx[4]);
                if (l > ESP_PROTO_PAYLOAD_MAX) {
                    pos = 0;
                    continue;
                }
                need = ESP_PROTO_HDR_LEN + l + ESP_PROTO_CRC_LEN;
            }
            if (pos >= ESP_PROTO_HDR_LEN && pos == need) {
                uint16_t l = get16(&s_rx[4]);
                uint32_t crc = crc32_update(0, &s_rx[2], 4U + l);
                if (crc == get32(&s_rx[ESP_PROTO_HDR_LEN + l]) && s_rx[2] < 0x80U) {
                    handle(s_rx[2], s_rx[3], &s_rx[ESP_PROTO_HDR_LEN], l);
                } else {
                    ESP_LOGW(TAG, "bozuk cerceve (cmd %02x len %u)", s_rx[2], l);
                }
                pos = 0;
                need = 0;
            }
        }
    }
}

void cc_uart_notify(void)
{
    if (s_ev) {
        xEventGroupSetBits(s_ev, NOTIFY_BIT);
    }
}

uint32_t cc_uart_last_info_age_ms(void)
{
    if (!s_info_seen) {
        return UINT32_MAX;
    }
    return (uint32_t)(xTaskGetTickCount() - s_last_info) * portTICK_PERIOD_MS;
}

bool cc_uart_transfer_active(void)
{
    return s_read_seen && (xTaskGetTickCount() - s_last_read) < pdMS_TO_TICKS(5000);
}

void cc_uart_start(void)
{
    uart_config_t cfg = {
        .baud_rate = CONFIG_TRUSENS_CC_BAUD,
        .data_bits = UART_DATA_8_BITS,
        .parity    = UART_PARITY_DISABLE,
        .stop_bits = UART_STOP_BITS_1,
        .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
    };
    gpio_config_t io = {
        .pin_bit_mask = 1ULL << WAKE_GPIO,
        .mode         = GPIO_MODE_OUTPUT,
        .pull_up_en   = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type    = GPIO_INTR_DISABLE,
    };

    gpio_config(&io);
    gpio_set_level(WAKE_GPIO, 0);

    s_ev = xEventGroupCreate();
    ESP_ERROR_CHECK(uart_param_config(CC_UART, &cfg));
    ESP_ERROR_CHECK(uart_driver_install(CC_UART, RX_BUF, 0, 0, NULL, 0));
    uart_flush_input(CC_UART);
    xTaskCreate(rx_task, "cc_uart", 3072, NULL, 6, NULL);
    /* acilista CC2640'a haber ver (ESP yeniden basladi) */
    cc_uart_notify();
}
