#ifndef WIFI_H
#define WIFI_H

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

void      wifi_start(void);
bool      wifi_is_connected(void);
bool      wifi_wait_connected(uint32_t timeout_ms);
/* NVS'e yazar ve yeni bilgilerle yeniden baglanir */
esp_err_t wifi_set_credentials(const char *ssid, const char *pass);
/* cihaz kimligi: STA MAC, 12 hex karakter */
void      wifi_device_id(char out[13]);
bool      wifi_device_mac(uint8_t mac[6]);   /* ayni kimlik, ham */

#endif
