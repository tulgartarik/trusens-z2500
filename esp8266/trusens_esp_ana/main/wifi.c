/*
 * wifi.c - STA baglantisi. Bilgiler yalniz NVS'te ("trusens" ssid/pass);
 * yoksa baglanmayi denemeden Bluetooth'tan gelmesini bekler.
 */
#include <string.h>
#include <stdio.h>
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "esp_wifi.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_system.h"
#include "tcpip_adapter.h"
#include "nvs.h"
#include "wifi.h"

static const char *TAG = "wifi";
#define CONNECTED_BIT BIT0
#define NVS_NS "trusens"

static EventGroupHandle_t s_ev;
static volatile bool s_ready;          /* surucuye gecerli ag bilgisi verildi */

/* modemin cihaz listesinde gorunen ad: Trusens-<MAC'in son 6 hanesi>, Bluetooth ve
   sunucudaki adla ayni. SDK arayuzu her acista varsayilana dondurdugu icin
   STA_START'ta, DHCP'den once verilir. */
static void set_hostname(void)
{
    char name[16];
    uint8_t mac[6];

    if (!wifi_device_mac(mac)) {
        return;
    }
    snprintf(name, sizeof(name), "Trusens-%02X%02X%02X", mac[3], mac[4], mac[5]);
    if (tcpip_adapter_set_hostname(TCPIP_ADAPTER_IF_STA, name) != ESP_OK) {
        ESP_LOGW(TAG, "ag adi verilemedi");
    }
}

static void try_connect(void)
{
    if (s_ready) {
        esp_wifi_connect();
    }
}

static void on_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    (void)data;
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        set_hostname();
        try_connect();
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        xEventGroupClearBits(s_ev, CONNECTED_BIT);
        try_connect();
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        ESP_LOGI(TAG, "IP alindi");
        xEventGroupSetBits(s_ev, CONNECTED_BIT);
    }
}

/* kayitli ag yoksa false */
static bool load_config(wifi_config_t *wc)
{
    nvs_handle h;
    size_t l;
    bool ok = false;

    memset(wc, 0, sizeof(*wc));
    if (nvs_open(NVS_NS, NVS_READONLY, &h) == ESP_OK) {
        char ssid[33], pass[65];
        l = sizeof(ssid);
        if (nvs_get_str(h, "ssid", ssid, &l) == ESP_OK && ssid[0]) {
            l = sizeof(pass);
            pass[0] = 0;
            nvs_get_str(h, "pass", pass, &l);
            memcpy(wc->sta.ssid, ssid, strnlen(ssid, 32));
            memcpy(wc->sta.password, pass, strnlen(pass, 64));
            ok = true;
        }
        nvs_close(h);
    }
    return ok;
}

void wifi_start(void)
{
    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    wifi_config_t wc;

    s_ev = xEventGroupCreate();
    tcpip_adapter_init();
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));
    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, &on_event, NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, &on_event, NULL));
    ESP_ERROR_CHECK(esp_wifi_set_storage(WIFI_STORAGE_RAM));
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    if (load_config(&wc)) {
        s_ready = esp_wifi_set_config(ESP_IF_WIFI_STA, &wc) == ESP_OK;
        ESP_LOGI(TAG, "baglaniliyor: %.32s", (char *)wc.sta.ssid);
    } else {
        ESP_LOGW(TAG, "kayitli WiFi yok, Bluetooth'tan bekleniyor");
    }
    ESP_ERROR_CHECK(esp_wifi_start());
}

bool wifi_is_connected(void)
{
    return s_ev && (xEventGroupGetBits(s_ev) & CONNECTED_BIT);
}

bool wifi_wait_connected(uint32_t timeout_ms)
{
    return (xEventGroupWaitBits(s_ev, CONNECTED_BIT, pdFALSE, pdTRUE,
                                pdMS_TO_TICKS(timeout_ms)) & CONNECTED_BIT) != 0;
}

esp_err_t wifi_set_credentials(const char *ssid, const char *pass)
{
    nvs_handle h;
    wifi_config_t wc;
    esp_err_t err = nvs_open(NVS_NS, NVS_READWRITE, &h);
    if (err != ESP_OK) {
        return err;
    }
    err = nvs_set_str(h, "ssid", ssid);
    if (err == ESP_OK) {
        err = nvs_set_str(h, "pass", pass);
    }
    if (err == ESP_OK) {
        err = nvs_commit(h);
    }
    nvs_close(h);
    if (err != ESP_OK) {
        return err;
    }
    if (!load_config(&wc)) {
        return ESP_FAIL;
    }
    s_ready = false;                     /* kopma olayi eski aga yeniden baglanmasin */
    esp_wifi_disconnect();
    err = esp_wifi_set_config(ESP_IF_WIFI_STA, &wc);
    s_ready = err == ESP_OK;
    try_connect();
    ESP_LOGI(TAG, "yeni WiFi bilgisi: %s", ssid);
    return err;
}

bool wifi_device_mac(uint8_t mac[6])
{
    return esp_wifi_get_mac(ESP_IF_WIFI_STA, mac) == ESP_OK;
}

void wifi_device_id(char out[13])
{
    uint8_t mac[6] = { 0 };
    wifi_device_mac(mac);
    sprintf(out, "%02x%02x%02x%02x%02x%02x", mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
}
