#ifndef KEYS_H
#define KEYS_H

#include <stdint.h>

/* BS818A-2 kanallari (bit n = Key(n+1)) */
#define KEY_BIT(n)      ((uint8_t)(1U << ((n) - 1U)))   /* n = 1..8 */
#define KEY_RESET       KEY_BIT(3)
#define KEY_UV          KEY_BIT(4)
#define KEY_TIMER       KEY_BIT(5)
#define KEY_NIGHT       KEY_BIT(6)
#define KEY_SPEED       KEY_BIT(7)
#define KEY_POWER       KEY_BIT(8)

void    keys_init(void);
void    keys_task_1ms(void);     /* ana donguden her 1 ms */
uint8_t keys_get(void);          /* 1 = basili, bit0 = Key1 */

/* debug (ST-LINK ile izlenebilir) */
extern volatile uint32_t key_frames_ok;
extern volatile uint32_t key_frames_err;
extern volatile uint16_t key_last_raw;

#endif
