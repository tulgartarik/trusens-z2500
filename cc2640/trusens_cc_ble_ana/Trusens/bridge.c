/*
 * bridge.c - GD32 <-> ESP8266 koprusu (bkz. bridge.h)
 */
#include <string.h>
#include "bridge.h"

#define PEND_NONE         0U
#define INFO_TRIES        3U
#define READ_TRIES        3U
#define RESULT_TRIES      20U
#define SENSOR_TRIES      1U          /* tekrar yok: bir sonraki paket gider */
#define STATE_TRIES       2U          /* sonra BRIDGE_STATE_PERIOD_MS'te yeniden */
#define ESP_ALIVE_MS      120000U
#define CC_UPDATE_MIN_UP  20000U      /* acilistan sonra en erken guncelleme resetı */

static uint32_t g_boot_ms;

static void rec_parse(bridge_rec_t *r, const uint8_t *p)
{
    r->version = ota_get32(&p[0]);
    r->size    = ota_get32(&p[4]);
    r->crc32   = ota_get32(&p[8]);
    r->flags   = p[12];
}

static int gd_image_ready(const bridge_t *b)
{
    return b->info_ok && (b->gd.flags & ESP_FLAG_READY) && (b->gd.version != 0U) &&
           (b->gd.size != 0U) && (b->gd.size <= GD_APP_MAX_SIZE);
}

static void cache_flush(bridge_t *b)
{
    b->blk[0].valid = 0U;
    b->blk[1].valid = 0U;
    b->fetch_due = 0U;
}

void bridge_init(bridge_t *b, uint32_t cc_ver, uint32_t now_ms)
{
    memset(b, 0, sizeof(*b));
    b->cc_ver = cc_ver;
    b->gd_cur = ESP_VER_UNKNOWN;
    b->info_due = 1U;
    b->last_info_ms = now_ms;
    b->last_status_ms = now_ms - BRIDGE_STATUS_PERIOD_MS + 3000U;  /* ilk STATUS ~3 sn sonra */
    b->wifi_result = 0xFFU;
    esp_rx_reset(&b->rx);
    g_boot_ms = now_ms;
}

void bridge_notify(bridge_t *b)
{
    b->info_due = 1U;
    b->state_due = 1U;                    /* ESP'de uzaktan komut olabilir */
}

static uint8_t next_id(uint8_t id)
{
    id = (uint8_t)(id + 1U);
    return (id == 0U) ? 1U : id;
}

static int gd_live(const bridge_t *b, uint32_t now_ms)
{
    return (b->gd_state_count != 0U) && ((now_ms - b->gd_state_ms) < BRIDGE_GD_LIVE_MS);
}

/* bekleyen komut bitti; uzaktan geldiyse sonucu ESP'ye bildirilir */
static void ctrl_finish(bridge_t *b, uint8_t rc)
{
    b->ctrl_pending = CTRL_NONE;
    if((b->rem_id != 0U) && (b->rem_st == ESP_RC_WAIT) && (b->rem_ctrl == b->ctrl_id)) {
        b->rem_st = rc;
    }
    b->state_due = 1U;                    /* sonuc + varsa siradaki komut */
}

int bridge_esp_alive(const bridge_t *b, uint32_t now_ms)
{
    return (b->st_esp_rsp != 0U) && ((now_ms - b->last_rsp_ms) < ESP_ALIVE_MS);
}

void bridge_cc_note(bridge_t *b, uint8_t status)
{
    b->cc_note = status;
    b->cc_note_due = 1U;
}

int bridge_cc_update_wanted(const bridge_t *b, uint32_t now_ms)
{
    if(!b->info_ok || !(b->cc.flags & ESP_FLAG_READY) || (b->cc.version == 0U)) {
        return 0;
    }
    if((b->cc.version == b->cc_ver) && !(b->cc.flags & ESP_FLAG_FORCE)) {
        return 0;
    }
    if((b->cc_min_ver != 0U) && (b->cc.version < b->cc_min_ver)) {
        return 0;           /* boot2 eski yerlesim imajini kurmaz: bosuna reset olur */
    }
    if((b->cc_max_ver != 0U) && (b->cc.version > b->cc_max_ver)) {
        return 0;           /* yeni yerlesim imaji: gecis bitmeden boot1'e verilmez */
    }
    if(b->gd_reading && ((now_ms - b->gd_last_read_ms) < BRIDGE_GD_ACTIVE_MS)) {
        return 0;
    }
    if(b->result_due || b->cc_note_due || b->pair_due || (b->pend_cmd != PEND_NONE)) {
        return 0;
    }
    return (now_ms - g_boot_ms) >= CC_UPDATE_MIN_UP;
}

/* ---------------- GD32 (SPI) ---------------- */

static void request_block(bridge_t *b, uint32_t base)
{
    bridge_blk_t *k = &b->blk[(base / BRIDGE_BLOCK) & 1U];

    if(!gd_image_ready(b) || (base >= b->gd.size)) {
        return;
    }
    if(k->valid && (k->version == b->gd.version) && (k->base == base)) {
        return;                                    /* zaten var */
    }
    if(b->fetch_due) {
        /* bekleyen istek GD'nin su an istedigi bloksa birakma */
        return;
    }
    b->fetch_due = 1U;
    b->fetch_base = base;
}

static uint16_t serve_read(bridge_t *b, uint32_t off, uint16_t want, uint8_t *out)
{
    uint32_t base = off - (off % BRIDGE_BLOCK);
    bridge_blk_t *k = &b->blk[(base / BRIDGE_BLOCK) & 1U];
    uint16_t avail;

    if(!gd_image_ready(b) || (want == 0U) || (want > OTA_DATA_MAX) ||
       (off >= b->gd.size)) {
        return 0U;
    }
    if(k->valid && (k->version == b->gd.version) && (k->base == base) &&
       ((off + want) <= (k->base + k->len))) {
        avail = want;
        memcpy(out, &k->data[off - base], avail);
        b->st_read_hit++;
        /* bir sonraki blogu onceden getir */
        if(!b->fetch_due) {
            request_block(b, base + BRIDGE_BLOCK);
        }
        return avail;
    }
    b->st_read_miss++;
    /* GD'nin istedigi blok oncelikli: bekleyen prefetch'i degistir */
    if(b->fetch_due && (b->fetch_base != base) && (b->pend_cmd != ESP_CMD_READ)) {
        b->fetch_due = 0U;
    }
    request_block(b, base);
    return 0U;
}

void bridge_spi_frame(bridge_t *b, const uint8_t *rx, uint8_t *tx, uint32_t now_ms)
{
    uint8_t d[OTA_DATA_MAX];
    uint8_t cmd;
    uint16_t seq;
    uint32_t arg;
    uint16_t n;

    memset(tx, 0, OTA_FRAME_LEN);            /* varsayilan: bos cerceve */
    b->st_spi_frames++;

    if(0 != ota_frame_check(rx)) {
        b->st_spi_bad++;
        return;
    }
    cmd = OTA_F_CMD(rx);
    seq = OTA_F_SEQ(rx);
    arg = OTA_F_ARG(rx);

    switch(cmd) {
    case OTA_CMD_POLL:
        /* cevap okundu; hicbir sey yapma */
        break;

    case OTA_CMD_QUERY:
        if(!b->gd_seen || (b->gd_cur != arg)) {
            b->info_due = 1U;                 /* ESP'ye yeni GD surumunu bildir */
        }
        b->gd_seen = 1U;
        b->gd_cur = arg;
        memset(d, 0, sizeof(d));
        if(gd_image_ready(b)) {
            ota_put32(&d[0], b->gd.size);
            ota_put32(&d[4], b->gd.crc32);
            d[8] = (uint8_t)(b->gd.flags & (OTA_FLAG_READY | OTA_FLAG_FORCE));
            ota_frame_build(tx, OTA_RSP(cmd), seq, b->gd.version, d, 9U);
            /* GD32 muhtemelen okumaya baslayacak: ilk blogu isit */
            if((b->gd.version != arg) || (b->gd.flags & ESP_FLAG_FORCE) || (arg == 0U)) {
                request_block(b, 0U);
            }
        } else {
            ota_frame_build(tx, OTA_RSP(cmd), seq, 0U, d, 9U);
        }
        break;

    case OTA_CMD_READ:
        b->gd_reading = 1U;
        b->gd_last_read_ms = now_ms;
        n = serve_read(b, arg, (uint16_t)OTA_F_DATA(rx)[0], d);
        ota_frame_build(tx, OTA_RSP(cmd), seq, arg, d, n);
        break;

    case OTA_CMD_RESULT:
        b->gd_reading = 0U;
        b->result_due = 1U;
        b->result_status = (uint8_t)arg;
        b->result_ver = ota_get32(OTA_F_DATA(rx));
        ota_frame_build(tx, OTA_RSP(cmd), seq, 0U, 0, 0U);
        break;

    case OTA_CMD_STATE:
        n = OTA_F_LEN(rx);
        if(n > OTA_STATE_LEN) {
            n = OTA_STATE_LEN;
        }
        if((b->gd_state_count == 0U) || (memcmp(b->gd_state, OTA_F_DATA(rx), n) != 0)) {
            b->state_due = 1U;
        }
        memcpy(b->gd_state, OTA_F_DATA(rx), n);
        b->gd_state_count++;
        b->gd_state_ms = now_ms;
        if(b->ctrl_pending && (n == OTA_STATE_LEN) && (b->gd_state[15] == b->ctrl_id)) {
            if(b->ctrl_pending == CTRL_OFFERED) {
                ctrl_finish(b, ESP_RC_DONE);   /* GD32 uyguladi */
            } else {
                /* CC2640 yeniden baslamis: GD32'deki eski kimlik bununla cakisiyor */
                if(b->rem_ctrl == b->ctrl_id) {
                    b->rem_ctrl = next_id(b->ctrl_id);
                }
                b->ctrl_id = next_id(b->ctrl_id);
            }
        }
        memset(d, 0, 4U);
        if(bridge_esp_alive(b, now_ms) && b->esp_status_ok && b->esp_wifi) {
            d[3] |= OTA_LINK_WIFI;
        }
        if(b->ble_on) {
            d[3] |= OTA_LINK_BLE;
        }
        if(b->ctrl_pending) {
            b->ctrl_pending = CTRL_OFFERED;
            d[0] = b->ctrl_id;
            d[1] = b->ctrl_cmd;
            d[2] = b->ctrl_arg;
        }
        ota_frame_build(tx, OTA_RSP(cmd), seq, 0U, d, 4U);
        break;

    case OTA_CMD_NRF_DATA:
        n = OTA_F_LEN(rx);
        if(n > BRIDGE_NRF_LEN) {
            n = BRIDGE_NRF_LEN;
        }
        memcpy(b->nrf, OTA_F_DATA(rx), n);
        b->nrf_count++;
        break;                                /* cevapsiz */

    default:
        break;
    }
}

/* ---------------- ESP (UART) ---------------- */

static void on_esp_frame(bridge_t *b, uint32_t now_ms)
{
    uint8_t cmd = ESP_RX_CMD(&b->rx);
    uint8_t seq = ESP_RX_SEQ(&b->rx);
    uint16_t len = ESP_RX_LEN(&b->rx);
    const uint8_t *p = ESP_RX_PAYLOAD(&b->rx);

    if(cmd == ESP_EVT_NOTIFY) {
        bridge_notify(b);
        return;
    }
    if((b->pend_cmd == PEND_NONE) || (cmd != ESP_PROTO_RSP(b->pend_cmd)) ||
       (seq != b->pend_seq)) {
        return;                               /* beklenmeyen/eski cevap */
    }

    b->st_esp_rsp++;
    b->last_rsp_ms = now_ms;

    switch(b->pend_cmd) {
    case ESP_CMD_INFO:
        if(len >= ESP_INFO_RSP_LEN) {
            bridge_rec_t old_gd = b->gd;
            b->esp_ver = ota_get32(&p[1]);
            rec_parse(&b->cc, &p[5]);
            rec_parse(&b->gd, &p[18]);
            if(!b->info_ok || (old_gd.version != b->gd.version) ||
               (old_gd.crc32 != b->gd.crc32)) {
                cache_flush(b);
            }
            if(len >= (ESP_INFO_RSP_LEN + ESP_INFO_ID_LEN)) {
                memcpy(b->id, &p[ESP_INFO_RSP_LEN], ESP_INFO_ID_LEN);
                b->id_ok = 1U;
            }
            b->info_ok = 1U;
        }
        break;

    case ESP_CMD_READ:
        if((len >= ESP_READ_RSP_HDR) && (p[0] == ESP_ST_NO_IMAGE)) {
            cache_flush(b);
            b->info_due = 1U;
        } else if((len >= ESP_READ_RSP_HDR) && (p[0] == ESP_ST_OK) &&
                  (p[1] == ESP_TGT_GD32)) {
            uint32_t off = ota_get32(&p[2]);
            uint16_t n = esp_get16(&p[6]);
            uint32_t ver = ota_get32(&b->pend_pl[1]);
            if((off == ota_get32(&b->pend_pl[5])) && (n <= BRIDGE_BLOCK) &&
               (len == (uint16_t)(ESP_READ_RSP_HDR + n)) && (ver == b->gd.version)) {
                bridge_blk_t *k = &b->blk[(off / BRIDGE_BLOCK) & 1U];
                memcpy(k->data, &p[ESP_READ_RSP_HDR], n);
                k->version = ver;
                k->base = off;
                k->len = n;
                k->valid = 1U;
            }
        }
        if(b->fetch_due && (b->fetch_base == ota_get32(&b->pend_pl[5]))) {
            b->fetch_due = 0U;
        }
        break;

    case ESP_CMD_SENSOR:
        if((len >= 1U) && (p[0] == ESP_ST_OK)) {
            b->st_nrf_ok++;
        }
        break;

    case ESP_CMD_STATE:
        /* yeni uzaktan komut: ancak GD32 dinliyorsa ve elde komut yoksa alinir;
         * alinmazsa ESP ayni rid'i vermeye devam eder */
        if((len >= ESP_STATE_RSP_LEN) && (p[0] == ESP_ST_OK) && (p[1] != 0U) &&
           (p[1] != b->rem_id) && (b->ctrl_pending == CTRL_NONE) && gd_live(b, now_ms)) {
            bridge_ctrl(b, p[2], p[3], now_ms);
            b->rem_id = p[1];
            b->rem_st = ESP_RC_WAIT;
            b->rem_ctrl = b->ctrl_id;
        }
        break;

    case ESP_CMD_WIFI_SET:
        b->wifi_due = 0U;
        b->wifi_result = (len >= 1U) ? p[0] : ESP_ST_BAD_REQ;
        b->wifi_count++;
        b->info_due = 1U;
        break;

    case ESP_CMD_PAIR:
        if(!b->pair_new) {
            b->pair_due = 0U;
            b->pair_result = (len >= 1U) ? p[0] : ESP_ST_BAD_REQ;
        }
        break;

    case ESP_CMD_STATUS:
        if(len >= 4U) {
            b->esp_wifi = p[0];
            b->esp_server = p[1];
            b->esp_busy = p[2];
            b->esp_status_ok = 1U;
        }
        break;

    case ESP_CMD_RESULT:
        if(b->pend_pl[0] == ESP_TGT_CC2640) {
            b->cc_note_due = 0U;
        } else {
            b->result_due = 0U;
        }
        b->info_due = 1U;                     /* ESP yeni durumu sunabilir */
        break;

    default:
        break;
    }
    b->pend_cmd = PEND_NONE;
}

void bridge_esp_bytes(bridge_t *b, const uint8_t *p, uint32_t n, uint32_t now_ms)
{
    uint32_t i;
    for(i = 0U; i < n; i++) {
        if(esp_rx_feed(&b->rx, p[i])) {
            on_esp_frame(b, now_ms);
        }
    }
}

static uint16_t start_req(bridge_t *b, uint8_t cmd, uint16_t len, uint8_t *out, uint32_t now_ms)
{
    b->pend_cmd = cmd;
    b->pend_seq = ++b->seq;
    b->pend_tries = 1U;
    b->pend_ms = now_ms;
    b->pend_len = len;
    b->st_esp_tx++;
    return esp_frame_build(out, cmd, b->pend_seq, b->pend_pl, len);
}

uint16_t bridge_esp_poll(bridge_t *b, uint8_t *out, uint32_t now_ms)
{
    uint8_t max_tries;
    uint16_t want;

    if(b->ctrl_pending && ((now_ms - b->ctrl_ms) >= BRIDGE_CTRL_TTL_MS)) {
        ctrl_finish(b, ESP_RC_FAIL);          /* eski komut sonradan uygulanmasin */
    }

    /* bekleyen istek: zaman asimi ve tekrar */
    if(b->pend_cmd != PEND_NONE) {
        if((now_ms - b->pend_ms) < ((b->pend_cmd == ESP_CMD_READ) ?
                                    BRIDGE_READ_TIMEOUT_MS : BRIDGE_RSP_TIMEOUT_MS)) {
            return 0U;
        }
        b->st_esp_timeout++;
        max_tries = (b->pend_cmd == ESP_CMD_RESULT) ? RESULT_TRIES :
                    (b->pend_cmd == ESP_CMD_READ) ? READ_TRIES :
                    (b->pend_cmd == ESP_CMD_SENSOR) ? SENSOR_TRIES :
                    (b->pend_cmd == ESP_CMD_STATE) ? STATE_TRIES :
                    (b->pend_cmd == ESP_CMD_STATUS) ? 1U : INFO_TRIES;
        if(b->pend_tries < max_tries) {
            b->pend_tries++;
            b->pend_ms = now_ms;
            b->st_esp_tx++;
            /* ayni seq ile tekrar (READ/INFO idempotent) */
            return esp_frame_build(out, b->pend_cmd, b->pend_seq, b->pend_pl, b->pend_len);
        }
        /* vazgec */
        if(b->pend_cmd == ESP_CMD_READ) {
            b->fetch_due = 0U;                /* GD tekrar sorunca yeniden istenir */
        }
        if(b->pend_cmd == ESP_CMD_INFO) {
            b->last_info_ms = now_ms;         /* bir sonraki periyotta tekrar */
        }
        if(b->pend_cmd == ESP_CMD_WIFI_SET) {
            b->wifi_due = 0U;
            b->wifi_result = ESP_ST_BUSY;     /* ESP cevap vermedi */
        }
        b->pend_cmd = PEND_NONE;
        /* RESULT: result_due 1 kalir, bir sonraki turda yeniden baslar */
        return 0U;
    }

    /* 1) GD32 sonucu */
    if(b->result_due) {
        b->pend_pl[0] = ESP_TGT_GD32;
        b->pend_pl[1] = b->result_status;
        ota_put32(&b->pend_pl[2], b->result_ver);
        return start_req(b, ESP_CMD_RESULT, ESP_RESULT_REQ_LEN, out, now_ms);
    }
    /* 1b) CC durum kodu (gecis): version 0 -> ESP hata sayacini artirmaz */
    if(b->cc_note_due) {
        b->pend_pl[0] = ESP_TGT_CC2640;
        b->pend_pl[1] = b->cc_note;
        ota_put32(&b->pend_pl[2], 0U);
        return start_req(b, ESP_CMD_RESULT, ESP_RESULT_REQ_LEN, out, now_ms);
    }

    /* 1c) WiFi bilgisi (BLE) */
    if(b->wifi_due) {
        memcpy(b->pend_pl, b->wifi_pl, b->wifi_len);
        return start_req(b, ESP_CMD_WIFI_SET, b->wifi_len, out, now_ms);
    }

    /* 1d) telefon anahtari (BLE PIN); ESP susarsa yeniden denenir */
    if(b->pair_due) {
        b->pair_new = 0U;
        memcpy(b->pend_pl, b->pair_pl, b->pair_len);
        return start_req(b, ESP_CMD_PAIR, b->pair_len, out, now_ms);
    }

    /* 2) INFO (acilis, NOTIFY, GD surumu degisti, periyodik) */
    if(b->info_due || ((now_ms - b->last_info_ms) >= BRIDGE_INFO_PERIOD_MS)) {
        b->info_due = 0U;
        b->last_info_ms = now_ms;
        b->pend_pl[0] = OTA_WHO_APP;          /* who = 1: CC uygulamasi */
        ota_put32(&b->pend_pl[1], b->cc_ver);
        ota_put32(&b->pend_pl[5], b->gd_seen ? b->gd_cur : ESP_VER_UNKNOWN);
        return start_req(b, ESP_CMD_INFO, ESP_INFO_REQ_LEN, out, now_ms);
    }

    /* 3) GD32 imaj blogu */
    if(b->fetch_due && gd_image_ready(b) && (b->fetch_base < b->gd.size)) {
        want = (uint16_t)(((b->gd.size - b->fetch_base) > BRIDGE_BLOCK) ?
                          BRIDGE_BLOCK : (b->gd.size - b->fetch_base));
        b->pend_pl[0] = ESP_TGT_GD32;
        ota_put32(&b->pend_pl[1], b->gd.version);
        ota_put32(&b->pend_pl[5], b->fetch_base);
        esp_put16(&b->pend_pl[9], want);
        return start_req(b, ESP_CMD_READ, ESP_READ_REQ_LEN, out, now_ms);
    }
    if(b->fetch_due && !gd_image_ready(b)) {
        b->fetch_due = 0U;
    }

    /* 3b) GD32 durumu; cevapta uzaktan komut gelir */
    if(!b->fetch_due && bridge_esp_alive(b, now_ms) &&
       (b->state_due || ((now_ms - b->last_state_ms) >= BRIDGE_STATE_PERIOD_MS))) {
        b->state_due = 0U;
        b->last_state_ms = now_ms;
        b->pend_pl[0] = gd_live(b, now_ms) ? ESP_STATE_F_GD_LIVE : 0U;
        b->pend_pl[1] = b->rem_id;
        b->pend_pl[2] = b->rem_st;
        b->pend_pl[3] = 0U;
        memcpy(&b->pend_pl[4], b->gd_state, OTA_STATE_LEN);
        return start_req(b, ESP_CMD_STATE, ESP_STATE_REQ_LEN, out, now_ms);
    }

    /* 4) SensorPod verisi: yeni paket varsa (yalnizca en sonuncusu) */
    if(!b->fetch_due && (b->nrf_count != b->nrf_sent) && bridge_esp_alive(b, now_ms)) {
        b->nrf_sent = b->nrf_count;
        ota_put32(&b->pend_pl[0], b->nrf_count);
        memcpy(&b->pend_pl[4], b->nrf, BRIDGE_NRF_LEN);
        b->st_nrf_tx++;
        return start_req(b, ESP_CMD_SENSOR, ESP_SENSOR_REQ_LEN, out, now_ms);
    }

    /* 5) ESP durumu (WiFi bagli mi) */
    if(!b->fetch_due && ((now_ms - b->last_status_ms) >= BRIDGE_STATUS_PERIOD_MS)) {
        b->last_status_ms = now_ms;
        return start_req(b, ESP_CMD_STATUS, 0U, out, now_ms);
    }
    return 0U;
}

int bridge_wifi_set(bridge_t *b, const uint8_t *pl, uint8_t len)
{
    uint8_t sl, pwl;

    if((len < 2U) || (len > BRIDGE_WIFI_MAX)) {
        return -1;
    }
    sl = pl[0];
    if((sl == 0U) || (sl > 32U) || (len < (uint8_t)(sl + 2U))) {
        return -1;
    }
    pwl = pl[1U + sl];
    if((pwl > 64U) || (len != (uint8_t)(sl + 2U + pwl))) {
        return -1;
    }
    memcpy(b->wifi_pl, pl, len);
    b->wifi_len = len;
    b->wifi_result = 0xFFU;
    b->wifi_due = 1U;
    return 0;
}

void bridge_pair_set(bridge_t *b, const uint8_t *pl, uint8_t len)
{
    if((len < ESP_PAIR_REQ_LEN) || (len > sizeof(b->pair_pl)) ||
       (b->pair_due && (b->pair_pl[0] != ESP_PAIR_ADD) && (pl[0] == ESP_PAIR_ADD))) {
        return;
    }
    memcpy(b->pair_pl, pl, len);
    b->pair_len = len;
    b->pair_new = 1U;
    b->pair_result = 0xFFU;
    b->pair_due = 1U;
}

void bridge_ctrl(bridge_t *b, uint8_t cmd, uint8_t arg, uint32_t now_ms)
{
    if(b->ctrl_pending) {
        ctrl_finish(b, ESP_RC_FAIL);          /* yerine yenisi geciyor */
    }
    b->ctrl_id = next_id(b->ctrl_id);
    b->ctrl_cmd = cmd;
    b->ctrl_arg = arg;
    b->ctrl_ms = now_ms;
    b->ctrl_pending = CTRL_NEW;
}
