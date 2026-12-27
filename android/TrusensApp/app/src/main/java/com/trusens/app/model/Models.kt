package com.trusens.app.model

/** SensorPod paketi (A001 / ESP /sensor). */
data class SensorData(
    val count: Int = 0,
    val aqi: Int = 0,
    val tempC: Float = 0f,          // BLE: ham + kalibrasyon farki; sunucu: zaten duzeltilmis
    val humidity: Int = 0,
    val voc: Int = 0,
    val pm1: Int = 0,
    val pm25: Int = 0,
    val pm10: Int = 0,
    val receivedAtMs: Long = 0L,
)

enum class Speed(val code: Int, val label: String) {
    AUTO(0, "Otomatik"),
    WHISPER(1, "Fısıltı"),
    S1(2, "1"),
    S2(3, "2"),
    TURBO(4, "Turbo");

    companion object {
        fun of(code: Int) = entries.firstOrNull { it.code == code } ?: AUTO
    }
}

/** GD32 cihaz durumu (A002, ota_proto.h OTA_CMD_STATE data[]). */
data class DeviceState(
    val valid: Boolean = false,
    val power: Boolean = false,
    val speed: Speed = Speed.AUTO,
    val night: Boolean = false,
    val keyLock: Boolean = false,
    val uvOn: Boolean = false,
    val uvExpired: Boolean = false,
    val ion: Boolean = false,
    val timerHours: Int = 0,
    val timerLeftMin: Int = 0,
    val carbonPct: Int = 100,
    val hepaPct: Int = 100,
    val uvPct: Int = 100,
    val fanPwmPct: Int = 0,
    val lastCmdId: Int = 0,
)

/** A003 STATUS. */
data class DeviceStatus(
    val ccVer: Long = 0,
    val gdVer: Long = 0,
    val espVer: Long = 0,
    val espAlive: Boolean = false,
    val gdSeen: Boolean = false,
    val wifiOk: Boolean = false,
    val serverOk: Boolean = false,
    val espBusy: Boolean = false,
    val lfXosc: Boolean = false,
    val ctrlPending: Boolean = false,
    val lastWifiResult: Int = 0xFF,
    val lastPairError: Int = 0,
    val minFreeHeap: Int = 0,
    val uptimeSec: Long = 0,
    val bridgeStack: Int = 0,
    val appStack: Int = 0,
)

/** Cihazdaki kontrol komutlari (ota_proto.h OTA_CTRL_*). */
enum class Ctrl(val code: Int) {
    POWER(0x01), SPEED(0x02), NIGHT(0x03), TIMER(0x04), UV(0x05),
    LOCK(0x06), FILTER_RESET(0x07), ION(0x08)
}

/** Urun bilgisi (etiketteki yazilis). Seri numarasi cihaza ozeldir, cihazdan/sunucudan gelir. */
object Product {
    const val MODEL = "Z-2500"
    const val KIND = "TRUSENS AIR PURIFIER"
}

enum class Link { NEAR_BLE, REMOTE, OFFLINE, DEMO }

data class Device(
    val id: String,               // yerel anahtar: BLE adresi, "srv:<sunucu kimligi>" ya da demo
    val name: String,
    val link: Link,
    val rssi: Int = 0,
    val bleAddress: String? = null,   // yakindan (Bluetooth) erisim
    val serverId: String? = null,     // uzaktan erisim: ESP MAC, 12 hex
)

enum class UpdateStage { NONE, WAITING_APPROVAL, APPROVED, DOWNLOADING, INSTALLING_CC, INSTALLING_GD, DONE, FAILED, ROLLED_BACK }

data class PendingUpdate(
    val seq: Int,
    val esp: Long?, val cc: Long?, val gd: Long?,
    val notes: String,
    val stage: UpdateStage,
)

/**
 * Gecmis noktasi. temp, hum ve Lo/Hi alanlari sunucuda yoksa null (en dusuk/en yuksek
 * yoksa ortalama kullanilir).
 */
data class HistoryPoint(
    val timeMs: Long, val aqi: Int, val pm25: Int,
    val temp: Float? = null, val hum: Float? = null,
    val aqiLo: Float? = null, val aqiHi: Float? = null,
    val tempLo: Float? = null, val tempHi: Float? = null,
    val humLo: Float? = null, val humHi: Float? = null,
)

enum class Metric(val title: String, val unit: String) {
    AQI("Hava kalitesi (AQI)", ""), TEMP("Sıcaklık (°C)", "°C"), HUM("Nem (%)", "%");

    fun avg(p: HistoryPoint): Float? = when (this) { AQI -> p.aqi.toFloat(); TEMP -> p.temp; HUM -> p.hum }
    fun lo(p: HistoryPoint): Float? = when (this) { AQI -> p.aqiLo; TEMP -> p.tempLo; HUM -> p.humLo } ?: avg(p)
    fun hi(p: HistoryPoint): Float? = when (this) { AQI -> p.aqiHi; TEMP -> p.tempHi; HUM -> p.humHi } ?: avg(p)
    fun fmt(v: Float): String = if (this == TEMP) "%.1f".format(v) else "%.0f".format(v)
}

/** Gecmis ekrani araligi: Gun = son 24 saat, Ay = son 30 gun, Yil = son 12 ay. */
enum class HistRange(val label: String, val spanSec: Long, val stepSec: Int) {
    DAY("Gün", 86_400, 300), MONTH("Ay", 30 * 86_400L, 3600), YEAR("Yıl", 365 * 86_400L, 21_600)
}
