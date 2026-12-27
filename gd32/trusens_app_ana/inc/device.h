#ifndef DEVICE_H
#define DEVICE_H

#include <stdint.h>
#include "outputs.h"
#include "settings.h"

typedef enum {
    SPD_AUTO = 0,
    SPD_WHISPER,
    SPD_1,
    SPD_2,
    SPD_TURBO,
    SPD_COUNT
} speed_mode_t;

typedef struct {
    uint8_t  power;         /* 1 = calisiyor                         */
    uint8_t  speed;         /* speed_mode_t                          */
    uint8_t  fan;           /* fan_level_t (gercekte surulen)        */
    uint8_t  timer_idx;     /* 0 kapali, 1..4 = 2/4/8/12 saat        */
    uint32_t timer_left_ms;
    uint8_t  night;
    uint8_t  locked;
    uint8_t  uv;
    uint8_t  hepa_full;
    uint8_t  carbon_full;
    uint8_t  uv_full;       /* UV lamba omru doldu: UV acilmaz     */
    settings_t st;          /* kalici sayaclar                       */
} device_t;

extern volatile device_t g_dev;     /* ST-LINK ile izlenebilir */

void device_init(void);
void device_task_1ms(void);         /* ana donguden her 1 ms */

/* Uzaktan kontrol (ota_proto.h OTA_CMD_STATE) */
void device_build_state(uint8_t *d, uint8_t last_cmd_id);   /* 16 bayt */
void device_apply_ctrl(uint8_t ctrl, uint8_t arg);
void device_set_link(uint8_t flags);   /* b0 WiFi/sunucu, b1 BLE */

#endif
