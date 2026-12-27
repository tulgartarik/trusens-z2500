package com.trusens.app.ble

import android.bluetooth.le.ScanRecord
import android.os.ParcelUuid
import com.trusens.app.model.DeviceState
import com.trusens.app.model.DeviceStatus
import com.trusens.app.model.SensorData
import com.trusens.app.model.Speed
import java.util.UUID

enum class PinOp(val code: Int) { CLAIM(1), LOGIN(2), CHANGE(3), RESET(4) }

enum class PinResult(val code: Int) {
    OK(0), WRONG(1), LOCKED(2), CLAIMED(3), UNCLAIMED(4), NO_AUTH(5), FORMAT(6), ESP(7), FLASH(8), PENDING(0xFF);

    companion object { fun of(v: Int) = entries.firstOrNull { it.code == v } ?: FORMAT }
}

/** A006 okuma: cihazin sahibi var mi, bu baglanti PIN'i bildi mi. serverId yalniz yetkiliye verilir. */
data class PinInfo(
    val claimed: Boolean, val authorized: Boolean, val result: PinResult,
    val triesLeft: Int, val lockSec: Int, val serverId: String?,
)

/**
 * CC2640 GATT servisi. Ayrinti: ota/trusens_cc/trusens_cc_ble/Trusens/trusens_gatt.h
 * Tum cok baytli alanlar little-endian.
 */
object TrusensGatt {
    private fun ti(short: Int): UUID =
        UUID.fromString(String.format("F000%04X-0451-4000-B000-000000000000", short))

    val SERVICE: UUID = ti(0xA000)
    val SENSOR: UUID = ti(0xA001)   // oku + bildirim, 20 B
    val STATE: UUID = ti(0xA002)    // oku + bildirim, 16 B
    val STATUS: UUID = ti(0xA003)   // oku, 24 B
    val WIFI: UUID = ti(0xA004)     // yaz (sifreli), <= 98 B
    val CTRL: UUID = ti(0xA005)     // yaz (sifreli), 2 B
    val PIN: UUID = ti(0xA006)      // oku 16 B (her zaman), yaz (sifreli) <= 48 B
    val CCCD: UUID = UUID.fromString("00002902-0000-1000-8000-00805f9b34fb")

    const val NAME_PREFIX = "Trusens-"
    const val WIFI_MAX = 98

    private const val ADV_COMPANY = 0x000D

    /** Yayin Trusens cihazindansa adi: yayindaki kimligin son 3 bayti. */
    fun advertName(r: ScanRecord): String? {
        if (r.serviceUuids?.contains(ParcelUuid(SERVICE)) != true) return null
        val id = r.getManufacturerSpecificData(ADV_COMPANY)?.takeIf { it.size >= 3 } ?: return null
        return NAME_PREFIX + id.take(3).joinToString("") { "%02X".format(it) }
    }

    private fun u16(b: ByteArray, o: Int) = (b[o].toInt() and 0xFF) or ((b[o + 1].toInt() and 0xFF) shl 8)
    private fun s16(b: ByteArray, o: Int) = u16(b, o).toShort().toInt()
    private fun u32(b: ByteArray, o: Int): Long =
        (u16(b, o).toLong()) or (u16(b, o + 2).toLong() shl 16)
    private fun u8(b: ByteArray, o: Int) = b[o].toInt() and 0xFF

    fun parseSensor(b: ByteArray, now: Long = System.currentTimeMillis()): SensorData? {
        if (b.size < 20) return null
        // [0..1] sayac, [2..19] = 9 x u16: AQI, bos, sicaklik(int16), nem, VOC, PM1, PM2.5, PM10, bos
        return SensorData(
            count = u16(b, 0),
            aqi = u16(b, 2),
            tempC = s16(b, 6).toFloat(),
            humidity = u16(b, 8),
            voc = u16(b, 10),
            pm1 = u16(b, 12),
            pm25 = u16(b, 14),
            pm10 = u16(b, 16),
            receivedAtMs = now,
        )
    }

    fun parseState(b: ByteArray): DeviceState? {
        if (b.size < 16) return null
        if (b.all { it.toInt() == 0 }) return DeviceState(valid = false) // GD32 henuz gondermedi
        val f = u8(b, 3)
        return DeviceState(
            valid = true,
            power = u8(b, 1) != 0,
            speed = Speed.of(u8(b, 2)),
            night = f and 0x01 != 0,
            keyLock = f and 0x02 != 0,
            uvOn = f and 0x04 != 0,
            uvExpired = f and 0x08 != 0,
            ion = f and 0x10 != 0,
            timerHours = u8(b, 4),
            timerLeftMin = u16(b, 5),
            carbonPct = u8(b, 7),
            hepaPct = u8(b, 8),
            uvPct = u8(b, 9),
            fanPwmPct = u8(b, 10),
            lastCmdId = u8(b, 15),
        )
    }

    fun parseStatus(b: ByteArray): DeviceStatus? {
        if (b.size < 24) return null
        val f = u8(b, 12)
        return DeviceStatus(
            ccVer = u32(b, 0),
            gdVer = u32(b, 4),
            espVer = u32(b, 8),
            espAlive = f and 0x01 != 0,
            gdSeen = f and 0x02 != 0,
            wifiOk = f and 0x04 != 0,
            serverOk = f and 0x08 != 0,
            espBusy = f and 0x10 != 0,
            lfXosc = f and 0x20 != 0,
            ctrlPending = f and 0x40 != 0,
            lastWifiResult = u8(b, 13),
            lastPairError = u8(b, 14),
            minFreeHeap = u8(b, 15) * 16,
            uptimeSec = u32(b, 16),
            bridgeStack = u16(b, 20),
            appStack = u16(b, 22),
        )
    }

    // ---------------- PIN (pin.h) ----------------

    const val PIN_LEN = 6
    const val KEY_LEN = 16
    private const val NAME_MAX = 24

    fun parsePin(b: ByteArray): PinInfo? {
        if (b.size < 16) return null
        return PinInfo(
            claimed = u8(b, 0) != 0,
            authorized = u8(b, 1) != 0,
            result = PinResult.of(u8(b, 2)),
            triesLeft = u8(b, 3),
            lockSec = u8(b, 4),
            serverId = if (u8(b, 6) == 0) null else (7..12).joinToString("") { "%02x".format(u8(b, it)) },
        )
    }

    /** islem, uzunluk, pin, anahtar, telefon adi (24 bayta sigan kadari). */
    fun encodePin(op: PinOp, pin: String, key: ByteArray?, name: String): ByteArray {
        require(pin.length == PIN_LEN && pin.all { it in '0'..'9' })
        require(key == null || key.size == KEY_LEN)
        var n = name
        while (n.toByteArray(Charsets.UTF_8).size > NAME_MAX) n = n.dropLast(1)
        val data = pin.toByteArray(Charsets.US_ASCII) +
            (if (key == null) ByteArray(0) else key + n.toByteArray(Charsets.UTF_8))
        return byteArrayOf(op.code.toByte(), data.size.toByte()) + data
    }

    fun encodePinReset() = byteArrayOf(PinOp.RESET.code.toByte(), 0)

    /** ssid_len, ssid, pass_len, pass (esp_proto.h WIFI_SET). */
    fun encodeWifi(ssid: String, pass: String): ByteArray {
        val s = ssid.toByteArray(Charsets.UTF_8)
        val p = pass.toByteArray(Charsets.UTF_8)
        require(s.size in 1..32) { "SSID 1-32 bayt olmalı" }
        require(p.size <= 64) { "Şifre en fazla 64 bayt olabilir" }
        return byteArrayOf(s.size.toByte()) + s + byteArrayOf(p.size.toByte()) + p
    }

    fun encodeCtrl(cmd: Int, arg: Int) = byteArrayOf(cmd.toByte(), arg.toByte())

    /** Tek surum numarasi: CC2640.ESP.GD32, ornek v102.4.30. Biri bilinmiyorsa null. */
    fun releaseText(cc: Long?, esp: Long?, gd: Long?): String? {
        val v = listOf(cc, esp, gd)
        return if (v.any { it == null || it == 0L || it == 0xFFFFFFFFL }) null else "v" + v.joinToString(".")
    }

    fun versionText(v: Long): String = when (v) {
        0xFFFFFFFFL -> "bilinmiyor"
        0L -> "yok"
        else -> "v$v"
    }
}
