/*
 * trusens_gatt.c - Trusens BLE GATT servisi (bkz. trusens_gatt.h)
 *
 * simple_gatt_profile.c yapisinda. WIFI ve CTRL yazmak sifreli baglanti
 * ister (GATT_PERMIT_ENCRYPT_WRITE): telefon ilk yazmada eslesme
 * penceresi acar (Just Works).
 */
#include <string.h>
#include <icall.h>
#include "util.h"
#include "icall_ble_api.h"

#include <ti/sysbios/knl/Task.h>
#include "trusens_gatt.h"
#include "pin.h"

#define TG_NUM_ATTRS        21

/* UUID'ler (128 bit, TI tabani) */
static CONST uint8 tgServUUID[ATT_UUID_SIZE]   = { TI_BASE_UUID_128(TG_SERV_UUID) };
static CONST uint8 tgSensorUUID[ATT_UUID_SIZE] = { TI_BASE_UUID_128(TG_SENSOR_UUID) };
static CONST uint8 tgStateUUID[ATT_UUID_SIZE]  = { TI_BASE_UUID_128(TG_STATE_UUID) };
static CONST uint8 tgStatusUUID[ATT_UUID_SIZE] = { TI_BASE_UUID_128(TG_STATUS_UUID) };
static CONST uint8 tgWifiUUID[ATT_UUID_SIZE]   = { TI_BASE_UUID_128(TG_WIFI_UUID) };
static CONST uint8 tgCtrlUUID[ATT_UUID_SIZE]   = { TI_BASE_UUID_128(TG_CTRL_UUID) };
static CONST uint8 tgPinUUID[ATT_UUID_SIZE]    = { TI_BASE_UUID_128(TG_PIN_UUID) };

static CONST gattAttrType_t tgService = { ATT_UUID_SIZE, tgServUUID };

static tgChange_t tgAppCb = NULL;

/* degerler */
static uint8 sensorProps = GATT_PROP_READ | GATT_PROP_NOTIFY;
static uint8 sensorVal[TG_SENSOR_LEN];
static gattCharCfg_t *sensorCfg;
static uint8 sensorDesc[] = "Sensor";

static uint8 stateProps = GATT_PROP_READ | GATT_PROP_NOTIFY;
static uint8 stateVal[TG_STATE_LEN];
static gattCharCfg_t *stateCfg;
static uint8 stateDesc[] = "Cihaz durumu";

static uint8 statusProps = GATT_PROP_READ;
static uint8 statusVal[TG_STATUS_LEN];
static uint8 statusDesc[] = "Surumler/baglanti";

static uint8 wifiProps = GATT_PROP_WRITE;
static uint8 wifiVal[TG_WIFI_MAX];
static uint8 wifiLen = 0;
static uint8 wifiDesc[] = "WiFi (ssid/parola)";

static uint8 ctrlProps = GATT_PROP_WRITE | GATT_PROP_WRITE_NO_RSP;
static uint8 ctrlVal[TG_CTRL_LEN];
static uint8 ctrlDesc[] = "Komut";

static uint8 pinProps = GATT_PROP_READ | GATT_PROP_WRITE;
static uint8 pinStat[TG_PIN_ST_LEN];            /* okunan */
static uint8 pinMsg[PIN_MSG_MAX];               /* yazilan */
static uint8 pinLen = 0;
static volatile uint8 pinReady = 0;             /* mesaj tamam, uygulama gorevini bekliyor */
static uint8 pinLink;                           /* mesaji yollayan baglanti */
static uint8 pinDesc[] = "PIN";

static volatile uint8 tgAuth = 0;               /* bu baglanti PIN'i bildi */
static volatile uint8 tgLink = 0;               /* baglanti sayaci */

static gattAttribute_t tgAttrTbl[TG_NUM_ATTRS] =
{
  { { ATT_BT_UUID_SIZE, primaryServiceUUID }, GATT_PERMIT_READ, 0, (uint8 *)&tgService },

  { { ATT_BT_UUID_SIZE, characterUUID }, GATT_PERMIT_READ, 0, &sensorProps },
  { { ATT_UUID_SIZE, tgSensorUUID }, GATT_PERMIT_READ, 0, sensorVal },
  { { ATT_BT_UUID_SIZE, clientCharCfgUUID }, GATT_PERMIT_READ | GATT_PERMIT_WRITE, 0, (uint8 *)&sensorCfg },
  { { ATT_BT_UUID_SIZE, charUserDescUUID }, GATT_PERMIT_READ, 0, sensorDesc },

  { { ATT_BT_UUID_SIZE, characterUUID }, GATT_PERMIT_READ, 0, &stateProps },
  { { ATT_UUID_SIZE, tgStateUUID }, GATT_PERMIT_READ, 0, stateVal },
  { { ATT_BT_UUID_SIZE, clientCharCfgUUID }, GATT_PERMIT_READ | GATT_PERMIT_WRITE, 0, (uint8 *)&stateCfg },
  { { ATT_BT_UUID_SIZE, charUserDescUUID }, GATT_PERMIT_READ, 0, stateDesc },

  { { ATT_BT_UUID_SIZE, characterUUID }, GATT_PERMIT_READ, 0, &statusProps },
  { { ATT_UUID_SIZE, tgStatusUUID }, GATT_PERMIT_READ, 0, statusVal },
  { { ATT_BT_UUID_SIZE, charUserDescUUID }, GATT_PERMIT_READ, 0, statusDesc },

  { { ATT_BT_UUID_SIZE, characterUUID }, GATT_PERMIT_READ, 0, &wifiProps },
  { { ATT_UUID_SIZE, tgWifiUUID }, GATT_PERMIT_ENCRYPT_WRITE, 0, wifiVal },
  { { ATT_BT_UUID_SIZE, charUserDescUUID }, GATT_PERMIT_READ, 0, wifiDesc },

  { { ATT_BT_UUID_SIZE, characterUUID }, GATT_PERMIT_READ, 0, &ctrlProps },
  { { ATT_UUID_SIZE, tgCtrlUUID }, GATT_PERMIT_ENCRYPT_WRITE, 0, ctrlVal },
  { { ATT_BT_UUID_SIZE, charUserDescUUID }, GATT_PERMIT_READ, 0, ctrlDesc },

  { { ATT_BT_UUID_SIZE, characterUUID }, GATT_PERMIT_READ, 0, &pinProps },
  { { ATT_UUID_SIZE, tgPinUUID }, GATT_PERMIT_READ | GATT_PERMIT_ENCRYPT_WRITE, 0, pinStat },
  { { ATT_BT_UUID_SIZE, charUserDescUUID }, GATT_PERMIT_READ, 0, pinDesc },
};

static bStatus_t tg_read(uint16_t connHandle, gattAttribute_t *pAttr,
                         uint8_t *pValue, uint16_t *pLen, uint16_t offset,
                         uint16_t maxLen, uint8_t method);
static bStatus_t tg_write(uint16_t connHandle, gattAttribute_t *pAttr,
                          uint8_t *pValue, uint16_t len, uint16_t offset,
                          uint8_t method);

static CONST gattServiceCBs_t tgCBs = { tg_read, tg_write, NULL };

static uint16_t val_len(const uint8 *p)
{
    if(p == sensorVal) return TG_SENSOR_LEN;
    if(p == stateVal)  return TG_STATE_LEN;
    if(p == statusVal) return TG_STATUS_LEN;
    if(p == pinStat)   return TG_PIN_ST_LEN;
    return 0;
}

static bStatus_t tg_read(uint16_t connHandle, gattAttribute_t *pAttr,
                         uint8_t *pValue, uint16_t *pLen, uint16_t offset,
                         uint16_t maxLen, uint8_t method)
{
    uint16_t n = val_len(pAttr->pValue);
    (void)connHandle; (void)method;

    if(n == 0) {
        *pLen = 0;
        return ATT_ERR_ATTR_NOT_FOUND;
    }
    if(!tgAuth && (pAttr->pValue != pinStat)) {
        *pLen = 0;
        return ATT_ERR_INSUFFICIENT_AUTHOR;
    }
    if(offset > n) {
        *pLen = 0;
        return ATT_ERR_INVALID_OFFSET;
    }
    n -= offset;
    if(n > maxLen) {
        n = maxLen;
    }
    memcpy(pValue, pAttr->pValue + offset, n);
    *pLen = n;
    return SUCCESS;
}

static int wifi_complete(void)
{
    uint8 sl, pl;
    if(wifiLen < 2) return 0;
    sl = wifiVal[0];
    if((sl == 0) || (sl > 32) || (wifiLen < (uint8)(sl + 2))) return 0;
    pl = wifiVal[1 + sl];
    return (pl <= 64) && (wifiLen == (uint8)(sl + 2 + pl));
}

/* PIN mesaji; uzun yazmada parcalar sirayla offset ile gelir */
static bStatus_t pin_write(const uint8_t *pValue, uint16_t len, uint16_t offset)
{
    if(pinReady) {
        return ATT_ERR_INSUFFICIENT_RESOURCES;      /* onceki islem suruyor */
    }
    if(offset == 0) {
        pinLen = 0;
    }
    if(offset != pinLen) {
        return ATT_ERR_INVALID_OFFSET;
    }
    if(((uint32_t)offset + len) > PIN_MSG_MAX) {
        return ATT_ERR_INVALID_VALUE_SIZE;
    }
    memcpy(&pinMsg[offset], pValue, len);
    pinLen = (uint8)(offset + len);
    if(pinLen < 2) {
        return ATT_ERR_INVALID_VALUE_SIZE;
    }
    if(pinLen > (uint8)(pinMsg[1] + 2)) {
        return ATT_ERR_INVALID_VALUE_SIZE;
    }
    if(pinLen == (uint8)(pinMsg[1] + 2)) {
        pinStat[2] = PIN_R_PENDING;
        pinLink = tgLink;
        pinReady = 1;
        if(tgAppCb) {
            tgAppCb(TG_PIN);
        }
    }
    return SUCCESS;
}

static bStatus_t tg_write(uint16_t connHandle, gattAttribute_t *pAttr,
                          uint8_t *pValue, uint16_t len, uint16_t offset,
                          uint8_t method)
{
    (void)method;

    if(pAttr->pValue == pinStat) {
        return pin_write(pValue, len, offset);
    }
    if(!tgAuth) {
        return ATT_ERR_INSUFFICIENT_AUTHOR;
    }

    if((pAttr->type.len == ATT_BT_UUID_SIZE) &&
       (BUILD_UINT16(pAttr->type.uuid[0], pAttr->type.uuid[1]) == GATT_CLIENT_CHAR_CFG_UUID)) {
        return GATTServApp_ProcessCCCWriteReq(connHandle, pAttr, pValue, len,
                                              offset, GATT_CLIENT_CFG_NOTIFY);
    }

    if(pAttr->pValue == wifiVal) {
        /* uzun yazma: parcalar sirayla offset ile gelir */
        if(((uint32_t)offset + len) > TG_WIFI_MAX) {
            return ATT_ERR_INVALID_VALUE_SIZE;
        }
        memcpy(&wifiVal[offset], pValue, len);
        wifiLen = (uint8)(offset + len);
        if(wifi_complete() && tgAppCb) {
            tgAppCb(TG_WIFI);
        }
        return SUCCESS;
    }

    if(pAttr->pValue == ctrlVal) {
        if(offset != 0) {
            return ATT_ERR_ATTR_NOT_LONG;
        }
        if(len != TG_CTRL_LEN) {
            return ATT_ERR_INVALID_VALUE_SIZE;
        }
        memcpy(ctrlVal, pValue, TG_CTRL_LEN);
        if(tgAppCb) {
            tgAppCb(TG_CTRL);
        }
        return SUCCESS;
    }
    return ATT_ERR_ATTR_NOT_FOUND;
}

int TrusensGatt_addService(tgChange_t cb)
{
    sensorCfg = (gattCharCfg_t *)ICall_malloc(sizeof(gattCharCfg_t) * linkDBNumConns);
    stateCfg  = (gattCharCfg_t *)ICall_malloc(sizeof(gattCharCfg_t) * linkDBNumConns);
    if((sensorCfg == NULL) || (stateCfg == NULL)) {
        return bleMemAllocError;
    }
    GATTServApp_InitCharCfg(INVALID_CONNHANDLE, sensorCfg);
    GATTServApp_InitCharCfg(INVALID_CONNHANDLE, stateCfg);
    tgAppCb = cb;
    return GATTServApp_RegisterService(tgAttrTbl, GATT_NUM_ATTRS(tgAttrTbl),
                                       GATT_MAX_ENCRYPT_KEY_SIZE, &tgCBs);
}

int TrusensGatt_set(uint8_t param, uint8_t len, const void *value)
{
    switch(param) {
    case TG_SENSOR:
        if(len != TG_SENSOR_LEN) return bleInvalidRange;
        memcpy(sensorVal, value, len);
        /* eslesmis telefonun kayitli bildirim ayari baglaninca geri gelir: yetki sart */
        if(!tgAuth) return SUCCESS;
        GATTServApp_ProcessCharCfg(sensorCfg, sensorVal, FALSE, tgAttrTbl,
                                   GATT_NUM_ATTRS(tgAttrTbl), INVALID_TASK_ID, tg_read);
        return SUCCESS;
    case TG_STATE:
        if(len != TG_STATE_LEN) return bleInvalidRange;
        memcpy(stateVal, value, len);
        if(!tgAuth) return SUCCESS;
        GATTServApp_ProcessCharCfg(stateCfg, stateVal, FALSE, tgAttrTbl,
                                   GATT_NUM_ATTRS(tgAttrTbl), INVALID_TASK_ID, tg_read);
        return SUCCESS;
    case TG_STATUS:
        if(len != TG_STATUS_LEN) return bleInvalidRange;
        memcpy(statusVal, value, len);
        return SUCCESS;
    case TG_PIN:                        /* [1] yetki ve [2] sonuc burada tutulur */
        if(len != TG_PIN_ST_LEN) return bleInvalidRange;
        pinStat[0] = ((const uint8 *)value)[0];
        memcpy(&pinStat[3], &((const uint8 *)value)[3], TG_PIN_ST_LEN - 3);
        return SUCCESS;
    default:
        return INVALIDPARAMETER;
    }
}

void TrusensGatt_linkChanged(void)
{
    UInt key = Task_disable();
    tgLink++;
    tgAuth = 0;
    pinStat[1] = 0;
    memset(&pinStat[6], 0, TG_PIN_ST_LEN - 6);      /* kimlik */
    Task_restore(key);
}

uint8_t TrusensGatt_authorized(void)
{
    return tgAuth;
}

const uint8_t *TrusensGatt_pinTake(uint8_t *len)
{
    *len = pinLen;
    return pinReady ? pinMsg : NULL;
}

void TrusensGatt_pinDone(uint8_t result, uint8_t auth)
{
    UInt key = Task_disable();
    memset(pinMsg, 0, sizeof(pinMsg));              /* PIN bellekte kalmasin */
    if((pinLink == tgLink) && (auth != 0xFF)) {
        tgAuth = auth;
        pinStat[1] = auth;
    }
    pinStat[2] = result;
    pinReady = 0;
    Task_restore(key);
}

uint8_t TrusensGatt_get(uint8_t param, void *out)
{
    if(param == TG_WIFI) {
        memcpy(out, wifiVal, wifiLen);
        return wifiLen;
    }
    if(param == TG_CTRL) {
        memcpy(out, ctrlVal, TG_CTRL_LEN);
        return TG_CTRL_LEN;
    }
    return 0;
}
