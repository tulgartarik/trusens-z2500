/*
 * test_bridge.c - bridge.c + esp_link.c masaustu testi
 *
 *   gcc -I../Trusens -o test_bridge test_bridge.c \
 *       ../Trusens/bridge.c ../Trusens/esp_link.c && ./test_bridge
 *
 * Sahte ESP (esp_proto.h kurallari) + GD32 bootloader'in istek/cevap
 * dongusu (cc_link.c / boot_main.c davranisi) benzetilir. SensorPod
 * paketlerinin ESP'ye iletilmesi (ESP_CMD_SENSOR) de denenir.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "bridge.h"

static int fails = 0;
#define CHECK(c) do { if(!(c)) { printf("HATA %s:%d: %s\n", __FILE__, __LINE__, #c); fails++; } } while(0)

/* ---------------- sahte ESP ---------------- */
typedef struct {
    uint32_t cc_ver, cc_size, cc_crc; uint8_t cc_flags;
    uint32_t gd_ver, gd_size, gd_crc; uint8_t gd_flags;
    uint8_t *gd_img;
    esp_rx_t rx;
    uint8_t  out[ESP_PROTO_FRAME_MAX * 2]; uint32_t out_len;  /* CC'ye gidecek */
    uint32_t due_ms;                       /* cevap gecikmesi */
    int drop_next;                          /* sonraki istegi cevaplama */
    int no_image_once;
    uint32_t n_info, n_read, n_result;
    uint8_t last_res_tgt, last_res_st; uint32_t last_res_ver;
    uint32_t last_info_ccver, last_info_gdver;
    uint32_t n_sensor, last_sensor_cnt; uint8_t last_sensor[18];
    uint32_t n_state; uint8_t st_req[ESP_STATE_REQ_LEN];  /* son STATE istegi */
    uint8_t rc_id, rc_cmd, rc_arg; int old_fw;            /* sunulan uzaktan komut */
    uint32_t n_wifi, n_status; char wifi_ssid[33], wifi_pass[65];
} fake_esp_t;

static void esp_reply(fake_esp_t *e, uint8_t cmd, uint8_t seq, const uint8_t *pl, uint16_t len)
{
    e->out_len += esp_frame_build(&e->out[e->out_len], cmd, seq, pl, len);
}

static void rec_put(uint8_t *p, uint32_t v, uint32_t s, uint32_t c, uint8_t f)
{
    ota_put32(p, v); ota_put32(p + 4, s); ota_put32(p + 8, c); p[12] = f;
}

static uint8_t PS[42]; static uint8_t PSL; static int PN;
static void esp_handle(fake_esp_t *e)
{
    uint8_t cmd = ESP_RX_CMD(&e->rx), seq = ESP_RX_SEQ(&e->rx);
    const uint8_t *p = ESP_RX_PAYLOAD(&e->rx);
    uint8_t r[ESP_PROTO_PAYLOAD_MAX];

    if(e->drop_next) { e->drop_next--; return; }
    if(cmd == ESP_CMD_INFO) {
        e->n_info++;
        e->last_info_ccver = ota_get32(&p[1]);
        e->last_info_gdver = ota_get32(&p[5]);
        r[0] = 1; ota_put32(&r[1], 9);
        rec_put(&r[5], e->cc_ver, e->cc_size, e->cc_crc, e->cc_flags);
        rec_put(&r[18], e->gd_ver, e->gd_size, e->gd_crc, e->gd_flags);
        esp_reply(e, ESP_PROTO_RSP(cmd), seq, r, ESP_INFO_RSP_LEN);
    } else if(cmd == ESP_CMD_READ) {
        uint32_t ver = ota_get32(&p[1]), off = ota_get32(&p[5]);
        uint16_t n = esp_get16(&p[9]);
        e->n_read++;
        memset(r, 0, ESP_READ_RSP_HDR);
        r[1] = p[0];
        ota_put32(&r[2], off);
        if(e->no_image_once || p[0] != ESP_TGT_GD32 || ver != e->gd_ver) {
            if(e->no_image_once) e->no_image_once = 0;
            r[0] = ESP_ST_NO_IMAGE;
            esp_reply(e, ESP_PROTO_RSP(cmd), seq, r, ESP_READ_RSP_HDR);
            return;
        }
        if(off + n > e->gd_size) n = (uint16_t)(e->gd_size - off);
        r[0] = ESP_ST_OK; esp_put16(&r[6], n);
        memcpy(&r[8], &e->gd_img[off], n);
        esp_reply(e, ESP_PROTO_RSP(cmd), seq, r, (uint16_t)(ESP_READ_RSP_HDR + n));
    } else if(cmd == ESP_CMD_SENSOR) {
        CHECK(ESP_RX_LEN(&e->rx) == ESP_SENSOR_REQ_LEN);
        e->n_sensor++;
        e->last_sensor_cnt = ota_get32(&p[0]);
        memcpy(e->last_sensor, &p[4], 18);
        r[0] = 0;
        esp_reply(e, ESP_PROTO_RSP(cmd), seq, r, 1);
    } else if(cmd == ESP_CMD_STATE && e->old_fw) {
        e->n_state++;
        r[0] = ESP_ST_BAD_REQ;
        esp_reply(e, ESP_PROTO_RSP(cmd), seq, r, 1);
    } else if(cmd == ESP_CMD_STATE) {
        CHECK(ESP_RX_LEN(&e->rx) == ESP_STATE_REQ_LEN);
        e->n_state++;
        memcpy(e->st_req, p, ESP_STATE_REQ_LEN);
        if(e->rc_id && p[1] == e->rc_id && p[2] != ESP_RC_WAIT) e->rc_id = 0;
        r[0] = 0; r[1] = e->rc_id; r[2] = e->rc_cmd; r[3] = e->rc_arg;
        esp_reply(e, ESP_PROTO_RSP(cmd), seq, r, ESP_STATE_RSP_LEN);
    } else if(cmd == ESP_CMD_WIFI_SET) {
        uint8_t sl = p[0], pl = p[1 + sl];
        e->n_wifi++;
        memcpy(e->wifi_ssid, &p[1], sl); e->wifi_ssid[sl] = 0;
        memcpy(e->wifi_pass, &p[2 + sl], pl); e->wifi_pass[pl] = 0;
        r[0] = 0;
        esp_reply(e, ESP_PROTO_RSP(cmd), seq, r, 1);
    } else if(cmd == ESP_CMD_PAIR) {
        PN++; PSL = (uint8_t)ESP_RX_LEN(&e->rx); memcpy(PS, p, PSL); r[0] = 0;
        esp_reply(e, ESP_PROTO_RSP(cmd), seq, r, 1);
    } else if(cmd == ESP_CMD_STATUS) {
        e->n_status++;
        r[0] = 1; r[1] = 1; r[2] = 0; r[3] = 0;
        esp_reply(e, ESP_PROTO_RSP(cmd), seq, r, 4);
    } else if(cmd == ESP_CMD_RESULT) {
        e->n_result++;
        e->last_res_tgt = p[0]; e->last_res_st = p[1]; e->last_res_ver = ota_get32(&p[2]);
        r[0] = 0;
        esp_reply(e, ESP_PROTO_RSP(cmd), seq, r, 1);
    }
}

/* ---------------- dunya ---------------- */
static bridge_t B;
static fake_esp_t E;
static uint32_t now = 0;
static uint8_t spi_tx[OTA_FRAME_LEN];       /* CC'nin bir sonraki SPI cevabi */
static uint8_t pending_to_esp[ESP_PROTO_FRAME_MAX]; static uint32_t pend_len; static uint32_t pend_at;
static uint8_t pending_to_cc[ESP_PROTO_FRAME_MAX * 2]; static uint32_t pcc_len; static uint32_t pcc_at;

/* 1 ms adim: UART gecikmesi ~ (bayt * 87 us) + E.due_ms */
static void step(uint32_t ms)
{
    while(ms--) {
        uint16_t n;
        now++;
        /* CC -> ESP */
        if(pend_len && now >= pend_at) {
            uint32_t i;
            for(i = 0; i < pend_len; i++)
                if(esp_rx_feed(&E.rx, pending_to_esp[i])) esp_handle(&E);
            pend_len = 0;
            if(E.out_len) {
                memcpy(pending_to_cc, E.out, E.out_len); pcc_len = E.out_len; E.out_len = 0;
                pcc_at = now + E.due_ms + (pcc_len * 87U) / 1000U;
            }
        }
        /* ESP -> CC */
        if(pcc_len && now >= pcc_at) {
            bridge_esp_bytes(&B, pending_to_cc, pcc_len, now);
            pcc_len = 0;
        }
        n = bridge_esp_poll(&B, pending_to_esp, now);
        if(n) { pend_len = n; pend_at = now + (n * 87U) / 1000U + 1U; }
    }
}

/* GD32 cc_request: istek + POLL */
static int gd_request(uint8_t cmd, uint32_t arg, const uint8_t *d, uint16_t len, uint8_t *rsp)
{
    static uint16_t seq = 1;
    uint8_t f[OTA_FRAME_LEN];
    uint16_t s = seq++;
    ota_frame_build(f, cmd, s, arg, d, len);
    bridge_spi_frame(&B, f, spi_tx, now);     /* spi_tx bir sonraki alimda gonderilir */
    step(1);
    memcpy(rsp, spi_tx, OTA_FRAME_LEN);       /* POLL sirasinda okunan */
    ota_frame_build(f, OTA_CMD_POLL, s, 0, 0, 0);
    bridge_spi_frame(&B, f, spi_tx, now);
    if(ota_frame_check(rsp)) return -3;
    if(OTA_F_CMD(rsp) != OTA_RSP(cmd) || OTA_F_SEQ(rsp) != s) return -4;
    return 0;
}

static void test_esp_link(void)
{
    uint8_t f[64], pl[5] = {1, 2, 3, 4, 5};
    esp_rx_t r;
    uint16_t n = esp_frame_build(f, 0x81, 7, pl, 5), i;
    const char *junk = "ets Jan  8 2013,rst cause:2, boot mode:(3,6)\x55\x55\xAA\x01";
    int got = 0;
    esp_rx_reset(&r);
    for(i = 0; junk[i]; i++) got += esp_rx_feed(&r, (uint8_t)junk[i]);
    CHECK(got == 0);
    for(i = 0; i < n; i++) got += esp_rx_feed(&r, f[i]);
    CHECK(got == 1);
    CHECK(ESP_RX_CMD(&r) == 0x81 && ESP_RX_SEQ(&r) == 7 && ESP_RX_LEN(&r) == 5);
    CHECK(memcmp(ESP_RX_PAYLOAD(&r), pl, 5) == 0);
    f[8] ^= 1; got = 0;
    for(i = 0; i < n; i++) got += esp_rx_feed(&r, f[i]);
    CHECK(got == 0 && r.bad_crc >= 1);
    esp_rx_reset(&r);
    f[8] ^= 1; got = 0;
    for(i = 0; i < n; i++) got += esp_rx_feed(&r, f[i]);
    CHECK(got == 1);
    /* python zlib ile ayni CRC: zlib.crc32(b'123456789') = 0xCBF43926 */
    CHECK(ota_crc32_update(0, (const uint8_t *)"123456789", 9) == 0xCBF43926UL);
    printf("esp_link: tamam\n");
}

static void test_gd_update(uint32_t size, int with_faults)
{
    uint8_t rsp[OTA_FRAME_LEN], who = OTA_WHO_BOOT, img_out[GD_APP_MAX_SIZE];
    uint32_t i, off = 0, t0, tries_total = 0;
    int rc;

    memset(&E, 0, sizeof(E)); pend_len = pcc_len = 0;
    E.gd_img = malloc(size);
    for(i = 0; i < size; i++) E.gd_img[i] = (uint8_t)(rand() >> 3);
    E.cc_ver = 3; E.cc_size = 1000; E.cc_crc = 1; E.cc_flags = 0;
    E.gd_ver = 7; E.gd_size = size; E.gd_crc = ota_crc32_update(0, E.gd_img, size); E.gd_flags = ESP_FLAG_READY;
    E.due_ms = 3;
    bridge_init(&B, 3, now);
    memset(spi_tx, 0, sizeof(spi_tx));

    step(50);
    CHECK(B.info_ok && E.n_info == 1 && E.last_info_gdver == ESP_VER_UNKNOWN && E.last_info_ccver == 3);

    rc = gd_request(OTA_CMD_QUERY, 5, &who, 1, rsp);
    CHECK(rc == 0);
    CHECK(OTA_F_ARG(rsp) == 7 && ota_get32(OTA_F_DATA(rsp)) == size &&
          ota_get32(OTA_F_DATA(rsp) + 4) == E.gd_crc && (OTA_F_DATA(rsp)[8] & OTA_FLAG_READY));
    step(20);
    CHECK(E.last_info_gdver == 5);           /* GD surumu ESP'ye iletildi */

    if(with_faults) { E.drop_next = 2; E.no_image_once = 0; }
    t0 = now;
    while(off < size) {
        uint8_t rl[2];
        uint16_t want = (uint16_t)((size - off) > 64 ? 64 : (size - off));
        uint32_t tries = 0;
        rl[0] = (uint8_t)want; rl[1] = 0;
        for(;;) {
            rc = gd_request(OTA_CMD_READ, off, rl, 2, rsp);
            if(rc == 0 && OTA_F_ARG(rsp) == off && OTA_F_LEN(rsp) == want) break;
            CHECK(++tries < 20);              /* GD bootloader READ_RETRIES */
            if(tries >= 20) goto out;
            step(20);
            tries_total++;
        }
        memcpy(&img_out[off], OTA_F_DATA(rsp), want);
        off += want;
        step(1);
        if(with_faults && off == 8192) E.no_image_once = 1;   /* ESP yuvayi degistirdi */
    }
out:
    CHECK(off == size);
    CHECK(ota_crc32_update(0, img_out, size) == E.gd_crc);
    printf("GD aktarimi %u bayt: %u ms (benzetim), %u bekleme, hit %u miss %u, ESP READ %u%s\n",
           (unsigned)size, (unsigned)(now - t0), (unsigned)tries_total, (unsigned)B.st_read_hit,
           (unsigned)B.st_read_miss, (unsigned)E.n_read, with_faults ? " (hatali senaryo)" : "");

    { uint8_t d[4]; ota_put32(d, 7);
      rc = gd_request(OTA_CMD_RESULT, OTA_RES_OK, d, 4, rsp); CHECK(rc == 0); }
    step(100);
    CHECK(E.n_result == 1 && E.last_res_tgt == ESP_TGT_GD32 && E.last_res_st == 0 && E.last_res_ver == 7);
    free(E.gd_img);
}

static void test_cc_update_and_notify(void)
{
    uint8_t f[16];
    memset(&E, 0, sizeof(E)); pend_len = pcc_len = 0;
    E.cc_ver = 3; E.gd_ver = 0; E.due_ms = 2;
    bridge_init(&B, 3, now);
    step(50);
    CHECK(!bridge_cc_update_wanted(&B, now));
    /* sunucu yeni CC surumu yayinladi; ESP NOTIFY gonderir (oncesinde ROM copu) */
    E.cc_ver = 4; E.cc_flags = ESP_FLAG_READY; E.cc_size = 30000;
    {
        const char *junk = "\x00\xff garbage \x55";
        uint16_t n = esp_frame_build(f, ESP_EVT_NOTIFY, 0, 0, 0);
        bridge_esp_bytes(&B, (const uint8_t *)junk, (uint32_t)strlen(junk), now);
        bridge_esp_bytes(&B, f, n, now);
    }
    step(30);
    CHECK(E.n_info == 2);
    CHECK(B.cc.version == 4 && (B.cc.flags & ESP_FLAG_READY));
    CHECK(!bridge_cc_update_wanted(&B, now));          /* 20 sn dolmadi */
    step(20000);
    CHECK(bridge_cc_update_wanted(&B, now));
    /* periyodik INFO */
    CHECK(E.n_info >= 2);
    printf("CC guncelleme tetigi + NOTIFY: tamam (INFO sayisi %u)\n", (unsigned)E.n_info);
}

/* BLE gecisi: durum kodu bir kez gider (version 0), >= 100 imaj gecis bitmeden istenmez */
static void test_migrate_note(void)
{
    memset(&E, 0, sizeof(E)); pend_len = pcc_len = 0;
    E.cc_ver = 4; E.gd_ver = 0; E.due_ms = 2;
    bridge_init(&B, 4, now);
    B.cc_max_ver = 99;
    bridge_cc_note(&B, 0x40);
    step(100);
    CHECK(E.n_result == 1);
    CHECK(E.last_res_tgt == ESP_TGT_CC2640 && E.last_res_st == 0x40 && E.last_res_ver == 0);
    CHECK(!B.cc_note_due);
    step(1000);
    CHECK(E.n_result == 1);                             /* tekrar yok */
    E.cc_ver = 100; E.cc_flags = ESP_FLAG_READY; E.cc_size = 0x1C000;
    B.info_due = 1;
    step(21000);
    CHECK(B.cc.version == 100);
    CHECK(!bridge_cc_update_wanted(&B, now));          /* gecis bitmedi */
    B.cc_max_ver = 0;                                   /* gecis bitti */
    CHECK(bridge_cc_update_wanted(&B, now));
    /* not beklerken guncelleme resetine izin verilmez */
    bridge_cc_note(&B, 0x43);
    CHECK(!bridge_cc_update_wanted(&B, now));
    step(100);
    CHECK(E.n_result == 2 && E.last_res_st == 0x43);
    CHECK(bridge_cc_update_wanted(&B, now));
    printf("Gecis durum kodu + yeni yerlesim siniri: tamam\n");
}

/* BLE eklentileri: WiFi bilgisi, ESP STATUS, GD32 STATE + komut */
static void test_ble_paths(void)
{
    uint8_t st[OTA_STATE_LEN], rsp[OTA_FRAME_LEN];
    uint8_t w[64]; uint8_t n = 0;
    const char *ssid = "TestAgi", *pass = "ornek-parola";
    memset(&E, 0, sizeof(E)); pend_len = pcc_len = 0;
    E.cc_ver = 100; E.due_ms = 2;
    bridge_init(&B, 100, now);
    w[n++] = (uint8_t)strlen(ssid); memcpy(&w[n], ssid, strlen(ssid)); n += (uint8_t)strlen(ssid);
    w[n++] = (uint8_t)strlen(pass); memcpy(&w[n], pass, strlen(pass)); n += (uint8_t)strlen(pass);
    CHECK(bridge_wifi_set(&B, w, (uint8_t)(n - 1)) != 0);   /* eksik */
    CHECK(bridge_wifi_set(&B, w, n) == 0);
    CHECK(B.wifi_result == 0xFF);
    step(100);
    CHECK(E.n_wifi == 1 && !strcmp(E.wifi_ssid, ssid) && !strcmp(E.wifi_pass, pass));
    CHECK(B.wifi_result == 0 && B.wifi_count == 1);
    step(4000);
    CHECK(E.n_status >= 1 && B.esp_status_ok && B.esp_wifi == 1);
    /* GD32 STATE: komut yok */
    memset(st, 0, sizeof(st)); st[0] = 1; st[1] = 1; st[2] = 3;
    CHECK(gd_request(OTA_CMD_STATE, 0, st, OTA_STATE_LEN, rsp) == 0);
    CHECK(OTA_F_LEN(rsp) == 4 && OTA_F_DATA(rsp)[0] == 0 && B.gd_state[2] == 3 && B.gd_state_count == 1);
    /* baglanti baytlari: WiFi, BLE, ikisi, hicbiri */
    CHECK(OTA_F_DATA(rsp)[3] == OTA_LINK_WIFI);
    B.ble_on = 1; CHECK(gd_request(OTA_CMD_STATE, 0, st, OTA_STATE_LEN, rsp) == 0);
    CHECK(OTA_F_DATA(rsp)[3] == (OTA_LINK_WIFI | OTA_LINK_BLE));
    B.esp_wifi = 0; CHECK(gd_request(OTA_CMD_STATE, 0, st, OTA_STATE_LEN, rsp) == 0);
    CHECK(OTA_F_DATA(rsp)[3] == OTA_LINK_BLE);
    B.ble_on = 0; CHECK(gd_request(OTA_CMD_STATE, 0, st, OTA_STATE_LEN, rsp) == 0);
    CHECK(OTA_F_DATA(rsp)[3] == 0);
    /* BLE'den komut: GD32 uygulayana kadar tekrar verilir */
    bridge_ctrl(&B, OTA_CTRL_SPEED, 4, now);
    CHECK(gd_request(OTA_CMD_STATE, 0, st, OTA_STATE_LEN, rsp) == 0);
    CHECK(OTA_F_LEN(rsp) == 4 && OTA_F_DATA(rsp)[0] == 1 && OTA_F_DATA(rsp)[1] == OTA_CTRL_SPEED && OTA_F_DATA(rsp)[2] == 4);
    CHECK(gd_request(OTA_CMD_STATE, 0, st, OTA_STATE_LEN, rsp) == 0);
    CHECK(OTA_F_LEN(rsp) == 4 && OTA_F_DATA(rsp)[0] == 1);                        /* GD32 henuz uygulamadi */
    st[2] = 4; st[15] = 1;                               /* uyguladi */
    CHECK(gd_request(OTA_CMD_STATE, 0, st, OTA_STATE_LEN, rsp) == 0);
    CHECK(OTA_F_DATA(rsp)[0] == 0 && !B.ctrl_pending);
    /* BLE uygulamasi surumsuz (0) kayda reset atmamali */
    B.cc_min_ver = 1;
    E.cc_ver = 0; E.cc_flags = ESP_FLAG_READY; E.cc_size = 30000;
    B.info_due = 1; step(25000);
    CHECK(B.cc.version == 0 && !bridge_cc_update_wanted(&B, now));
    E.cc_ver = 1; B.info_due = 1; step(100);
    CHECK(bridge_cc_update_wanted(&B, now));
    printf("BLE yollari (WiFi, STATUS, STATE/komut, surum alt siniri): tamam\n");
}

/* GD32 uygulamasinin davranisi: 1 sn'de bir STATE, komutu bir kez uygular */
static struct { uint8_t st[OTA_STATE_LEN]; uint32_t applied; int deaf; } G;

static void gd_state_poll(void)
{
    uint8_t rsp[OTA_FRAME_LEN];
    int i;
    for(i = 0; i < 2; i++) {
        const uint8_t *d = OTA_F_DATA(rsp);
        CHECK(gd_request(OTA_CMD_STATE, 0, G.st, OTA_STATE_LEN, rsp) == 0);
        if(OTA_F_LEN(rsp) < 3 || d[0] == 0 || d[0] == G.st[15] || G.deaf) return;
        if(d[1] == OTA_CTRL_POWER) G.st[1] = d[2];
        if(d[1] == OTA_CTRL_SPEED) G.st[2] = d[2];
        G.st[15] = d[0];
        G.applied++;
    }
}

static void run_s(int s) { while(s--) { gd_state_poll(); step(998); } }

static void esp_offer(uint8_t id, uint8_t cmd, uint8_t arg)
{
    uint8_t f[16];
    uint16_t n = esp_frame_build(f, ESP_EVT_NOTIFY, 0, 0, 0);
    E.rc_id = id; E.rc_cmd = cmd; E.rc_arg = arg;
    bridge_esp_bytes(&B, f, n, now);
}

static void test_remote(void)
{
    uint32_t n0;
    memset(&E, 0, sizeof(E)); memset(&G, 0, sizeof(G)); pend_len = pcc_len = 0;
    E.cc_ver = 103; E.due_ms = 2;
    G.st[0] = 1; G.st[1] = 1; G.st[15] = 1;      /* CC yeniden baslamis, GD32 son id = 1 */
    bridge_init(&B, 103, now);
    /* GD32 susarken: canli bayragi yok, komut alinmaz */
    step(6000);
    CHECK(E.n_state >= 1 && !(E.st_req[0] & ESP_STATE_F_GD_LIVE));
    esp_offer(1, OTA_CTRL_POWER, 0); step(6000);
    CHECK(!B.ctrl_pending && B.rem_id == 0 && E.rc_id == 1);
    /* GD32 konusmaya basladi: komut alinir, id cakismasina ragmen bir kez uygulanir */
    run_s(8);
    CHECK((E.st_req[0] & ESP_STATE_F_GD_LIVE) && G.applied == 1 && G.st[1] == 0 && G.st[15] == 2);
    CHECK(E.rc_id == 0 && E.st_req[1] == 1 && E.st_req[2] == ESP_RC_DONE && E.st_req[5] == 0);
    CHECK(memcmp(&E.st_req[4], G.st, OTA_STATE_LEN) == 0);
    /* NOTIFY ile hizli: 2 sn icinde uygulanir ve bildirilir */
    esp_offer(2, OTA_CTRL_SPEED, 4); run_s(2);
    CHECK(G.applied == 2 && G.st[2] == 4 && E.rc_id == 0 && E.st_req[6] == 4);
    /* cevap / istek kaybinda da bir kez */
    esp_offer(3, OTA_CTRL_SPEED, 1); E.drop_next = 3; run_s(8);
    CHECK(G.applied == 3 && G.st[2] == 1 && E.rc_id == 0);
    /* degisiklik yokken en az 5 sn'de bir, daha sik degil */
    n0 = E.n_state; run_s(20);
    CHECK(E.n_state - n0 >= 3 && E.n_state - n0 <= 5);
    /* GD32 uygulamiyor: 20 sn sonra basarisiz, sonradan uygulanmaz */
    G.deaf = 1; esp_offer(4, OTA_CTRL_POWER, 1); run_s(19);
    CHECK(E.rc_id == 4 && B.ctrl_pending);
    run_s(3);
    CHECK(E.rc_id == 0 && E.st_req[1] == 4 && E.st_req[2] == ESP_RC_FAIL && !B.ctrl_pending);
    G.deaf = 0; run_s(3); CHECK(G.applied == 3);
    /* BLE komutu beklerken uzaktan komut siraya girer, ikisi de uygulanir */
    G.deaf = 1; bridge_ctrl(&B, OTA_CTRL_SPEED, 2, now); esp_offer(5, OTA_CTRL_POWER, 1); run_s(2);
    CHECK(B.rem_id == 4); G.deaf = 0; run_s(4);
    CHECK(G.applied == 5 && G.st[2] == 2 && G.st[1] == 1 && E.rc_id == 0);
    /* uzaktan komut beklerken BLE komutu: uzaktaki basarisiz sayilir */
    G.deaf = 1; esp_offer(6, OTA_CTRL_POWER, 0); run_s(2); CHECK(B.rem_id == 6);
    bridge_ctrl(&B, OTA_CTRL_SPEED, 3, now); G.deaf = 0; run_s(3);
    CHECK(E.rc_id == 0 && E.st_req[2] == ESP_RC_FAIL && G.st[1] == 1 && G.st[2] == 3);
    /* rid 255 -> 1 */
    esp_offer(255, OTA_CTRL_SPEED, 0); run_s(2); esp_offer(1, OTA_CTRL_SPEED, 4); run_s(2);
    CHECK(G.st[2] == 4 && E.rc_id == 0);
    /* eski ESP (v4): BAD_REQ zararsiz */
    E.old_fw = 1; n0 = E.n_state; run_s(10);
    CHECK(E.n_state > n0 && !B.ctrl_pending && bridge_esp_alive(&B, now));
    printf("Uzaktan komut (STATE 0x21): tamam (uygulanan %u)\n", (unsigned)G.applied);
}

static void test_esp_absent(void)
{
    uint8_t rsp[OTA_FRAME_LEN], who = OTA_WHO_APP, nrf[18];
    int rc, i;
    memset(&E, 0, sizeof(E)); pend_len = pcc_len = 0;
    E.drop_next = 1000000;                   /* ESP yok */
    bridge_init(&B, 3, now);
    step(2000);
    rc = gd_request(OTA_CMD_QUERY, 5, &who, 1, rsp);
    CHECK(rc == 0 && OTA_F_ARG(rsp) == 0 && !(OTA_F_DATA(rsp)[8] & OTA_FLAG_READY));
    for(i = 0; i < 18; i++) nrf[i] = (uint8_t)i;
    { uint8_t fr[OTA_FRAME_LEN]; ota_frame_build(fr, OTA_CMD_NRF_DATA, 0, 0, nrf, 18);
      bridge_spi_frame(&B, fr, spi_tx, now); }
    CHECK(B.nrf_count == 1 && memcmp(B.nrf, nrf, 18) == 0);
    CHECK(!bridge_esp_alive(&B, now));
    /* bozuk SPI cercevesi */
    { uint8_t fr[OTA_FRAME_LEN]; ota_frame_build(fr, OTA_CMD_QUERY, 1, 0, 0, 0); fr[40] ^= 0x10;
      bridge_spi_frame(&B, fr, spi_tx, now); CHECK(spi_tx[0] == 0 && B.st_spi_bad == 1); }
    printf("ESP yokken: tamam (ESP istekleri %u, zaman asimi %u)\n", (unsigned)B.st_esp_tx, (unsigned)B.st_esp_timeout);
}

static void nrf_send(uint8_t base)
{
    uint8_t d[18], fr[OTA_FRAME_LEN];
    int i;
    for(i = 0; i < 18; i++) d[i] = (uint8_t)(base + i);
    ota_frame_build(fr, OTA_CMD_NRF_DATA, 0, 0, d, 18);
    bridge_spi_frame(&B, fr, spi_tx, now);
}

static void test_sensor_forward(void)
{
    int i;
    memset(&E, 0, sizeof(E)); pend_len = pcc_len = 0;
    bridge_init(&B, 3, now);
    /* ESP henuz cevap vermedi: SENSOR gonderilmez, ilk INFO gider */
    nrf_send(0);
    step(1);
    CHECK(E.n_sensor == 0);
    step(300);
    CHECK(E.n_info >= 1 && E.n_sensor == 1 && E.last_sensor_cnt == 1 && E.last_sensor[17] == 17);
    /* her yeni paket bir kez */
    for(i = 1; i <= 10; i++) { nrf_send((uint8_t)(i * 20)); step(1000); }
    CHECK(E.n_sensor == 11 && E.last_sensor_cnt == 11 && E.last_sensor[0] == 200);
    step(5000);
    CHECK(E.n_sensor == 11);                 /* yeni paket yok: gonderim yok */
    /* ard arda iki paket: yalnizca en sonuncusu gider */
    nrf_send(1); nrf_send(2); step(200);
    CHECK(E.last_sensor_cnt == 13 && E.last_sensor[0] == 2);
    /* ESP SENSOR'a cevap vermezse tekrar yok, sonraki paket yine gider */
    E.drop_next = 1; nrf_send(3); step(600);
    CHECK(B.st_esp_timeout >= 1 && B.pend_cmd == 0);
    nrf_send(4); step(100);
    CHECK(E.last_sensor_cnt == 15 && E.last_sensor[0] == 4);
    CHECK(B.st_nrf_ok == E.n_sensor);
    printf("SensorPod -> ESP: tamam (gonderilen %u, ESP alan %u)\n", (unsigned)B.st_nrf_tx, (unsigned)E.n_sensor);
}

static void test_pair(void)
{
    uint8_t a[42] = { ESP_PAIR_ONLY }, c[42] = { ESP_PAIR_ADD };
    a[17] = 3; memcpy(&a[18], "Pix", 3); a[1] = 0x11; c[1] = 0x22;
    memset(&E, 0, sizeof(E)); pend_len = pcc_len = 0; PN = 0;
    bridge_init(&B, 1, now);
    step(300);
    CHECK(B.pair_result == 0);
    bridge_pair_set(&B, a, 21); CHECK(B.pair_result == 0xFF);
    CHECK(!bridge_cc_update_wanted(&B, now + 100000));
    bridge_pair_set(&B, c, 18);              /* bekleyen ONLY ezilmez */
    CHECK(B.pair_pl[0] == ESP_PAIR_ONLY);
    E.drop_next = 1; step(1500);             /* kayip istek yinelenir */
    CHECK(PN >= 1 && PSL == 21 && !memcmp(PS, a, 21) && B.pair_result == 0 && !B.pair_due);
    PN = 0; bridge_pair_set(&B, c, 18); step(300);
    CHECK(PN == 1 && PSL == 18 && PS[0] == ESP_PAIR_ADD && B.pair_result == 0);
    PN = 0; step(3000); CHECK(PN == 0);
    /* gonderim surerken yenisi: eskisinin cevabi yeniyi silmez */
    bridge_pair_set(&B, c, 18); { uint8_t o[128]; bridge_esp_poll(&B, o, now); }
    a[0] = ESP_PAIR_RESET; bridge_pair_set(&B, a, 18); step(2000);
    CHECK(PS[0] == ESP_PAIR_RESET && B.pair_result == 0);
    printf("PAIR -> ESP: tamam\n");
}

int main(void)
{
    srand(1);
    test_esp_link();
    test_gd_update(56320, 0);
    test_gd_update(30001, 1);
    test_gd_update(100, 0);
    test_cc_update_and_notify();
    test_migrate_note();
    test_ble_paths();
    test_remote();
    test_esp_absent();
    test_sensor_forward();
    test_pair();
    printf(fails ? "\n%d HATA\n" : "\nTUM TESTLER GECTI\n", fails);
    return fails != 0;
}
