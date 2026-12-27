/*
 * fw_store.h - CC2640 ve GD32 imajlarinin ESP flash'indaki deposu
 *
 * Her hedef icin iki yuva (A/B) vardir: biri yeni, biri onceki surum.
 * Yuva bilgisi (surum, boyut, CRC32, SHA-256) NVS'te tutulur. Bir yuva
 * yazilmadan once bilgisi silinir, dogrulandiktan sonra yazilir; boylece
 * elektrik kesilirse yarim imaj asla "gecerli" gorunmez.
 */
#ifndef FW_STORE_H
#define FW_STORE_H

#include <stdint.h>
#include <stdbool.h>
#include "esp_err.h"

#define FW_TGT_CC   0
#define FW_TGT_GD   1
#define FW_TGT_NUM  2

#define FW_MAX_FAILS 3

typedef struct {
    uint32_t magic;
    uint32_t version;
    uint32_t size;
    uint32_t crc32;
    uint8_t  sha256[32];
} fw_slot_t;

typedef struct {
    uint32_t version;   /* 0 = sunulacak imaj yok */
    uint32_t size;
    uint32_t crc32;
    uint8_t  flags;     /* ESP_FLAG_READY / ESP_FLAG_FORCE */
    int      slot;      /* -1 = yok */
} fw_offer_t;

esp_err_t fw_store_init(void);

/* hedefin yuva bolumu kapasitesi (bayt) */
uint32_t  fw_store_capacity(int tgt);

/* bu surum ve SHA-256 ile gecerli bir yuva var mi */
bool      fw_store_has(int tgt, uint32_t version, const uint8_t sha256[32]);

/* --- yazma (yalnizca guncelleme gorevi) --- */
/* uzerine yazilacak yuvayi secer, bilgisini siler, bolumu siler */
esp_err_t fw_store_begin(int tgt, uint32_t size, int *slot_out);
esp_err_t fw_store_write(int tgt, int slot, uint32_t offset, const void *data, uint32_t len);
/* SHA-256 ve CRC32 disarida hesaplanir; yuva bilgisini yazar */
esp_err_t fw_store_commit(int tgt, int slot, uint32_t version, uint32_t size,
                          uint32_t crc32, const uint8_t sha256[32]);

/* --- manifest bilgisi --- */
/* sunucunun istedigi surum; degisirse hata sayaci sifirlanir */
void      fw_store_set_wanted(int tgt, uint32_t version, bool force);

/* --- CC2640 tarafindan bildirilenler --- */
void      fw_store_set_running(int tgt, uint32_t version);
uint32_t  fw_store_get_running(int tgt);
void      fw_store_result(int tgt, uint32_t version, uint8_t status);

/* CC2640'a sunulacak imaj */
void      fw_store_get_offer(int tgt, fw_offer_t *o);

/* sunulan imajdan okuma. *len: istenen -> okunan.
   ESP_ERR_NOT_FOUND: bu surum yok, ESP_ERR_INVALID_SIZE: offset disarida */
esp_err_t fw_store_read(int tgt, uint32_t version, uint32_t offset, void *buf, uint32_t *len);

/* son sonuc (sunucuya rapor icin) */
uint8_t   fw_store_last_result(int tgt);

/* rapor icin: "yuvaA,yuvaB,istenen,sunulan,bayrak,hata,deneme" */
void     fw_store_diag(int tgt, char *out, size_t n);

#endif
