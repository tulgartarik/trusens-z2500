package com.trusens.app.data

import com.trusens.app.model.DeviceState
import com.trusens.app.model.DeviceStatus
import com.trusens.app.model.HistRange
import com.trusens.app.model.HistoryPoint
import com.trusens.app.model.SensorData
import com.trusens.app.model.Speed
import kotlin.math.PI
import kotlin.math.max
import kotlin.math.sin
import kotlin.random.Random

/** Sunucu ve cihaz olmadan ekranlari gezmek icin sahte cihaz. */
object DemoDevice {
    const val ID = "demo"
    private var t = 0

    fun nextSensor(prev: SensorData?): SensorData {
        t++
        val base = 38 + (25 * sin(t / 40.0)).toInt() + Random.nextInt(-3, 4)
        val pm25 = max(2, base / 2 + Random.nextInt(-2, 3))
        return SensorData(
            count = ((prev?.count ?: 0) + 20) and 0xFFFF,
            aqi = max(0, base),
            tempC = 22f + Random.nextInt(0, 2),
            humidity = 45 + Random.nextInt(-1, 2),
            voc = 120 + Random.nextInt(-10, 11),
            pm1 = max(1, pm25 * 2 / 3),
            pm25 = pm25,
            pm10 = pm25 + 6,
            receivedAtMs = System.currentTimeMillis(),
        )
    }

    fun initialState() = DeviceState(
        valid = true, power = true, speed = Speed.AUTO, uvOn = true,
        carbonPct = 64, hepaPct = 88, uvPct = 93, fanPwmPct = 33,
    )

    val status = DeviceStatus(
        ccVer = 102, gdVer = 30, espVer = 4,
        espAlive = true, gdSeen = true, wifiOk = true, serverOk = true, lfXosc = true,
        lastWifiResult = 0, minFreeHeap = 528, uptimeSec = 3600, bridgeStack = 616, appStack = 416,
    )

    /** Son 24 saat, 10 dk aralik. */
    fun history(now: Long = System.currentTimeMillis()): List<HistoryPoint> =
        (0 until 144).map { i -> demoPoint(now - (143 - i) * 10 * 60_000L, i / 144.0) }

    /** Ay / Yil gorunumu icin sahte noktalar (aralik adimiyla). */
    fun history(range: HistRange, now: Long = System.currentTimeMillis()): List<HistoryPoint> {
        val n = (range.spanSec / range.stepSec).toInt()
        return (0 until n).map { i ->
            val time = now - (n - 1 - i) * range.stepSec * 1000L
            val p = demoPoint(time, (time / 86_400_000.0) % 1.0)
            p.copy(aqiLo = p.aqi * 0.6f, aqiHi = p.aqi * 1.5f, tempLo = p.temp!! - 1.5f, tempHi = p.temp + 1.5f,
                humLo = p.hum!! - 6, humHi = p.hum + 6)
        }
    }

    private fun demoPoint(time: Long, dayFrac: Double): HistoryPoint {
        val day = sin(2 * PI * dayFrac - 1.2)
        val aqi = max(5, (45 + 35 * day + Random.nextInt(-6, 7)).toInt())
        return HistoryPoint(time, aqi, max(2, aqi / 2),
            temp = (21.5 + 1.5 * day + Random.nextDouble(-0.2, 0.2)).toFloat(),
            hum = (50 - 8 * day + Random.nextInt(-2, 3)).toFloat())
    }
}
