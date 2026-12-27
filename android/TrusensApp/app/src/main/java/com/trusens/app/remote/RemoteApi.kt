package com.trusens.app.remote

import com.trusens.app.model.DeviceState
import com.trusens.app.model.DeviceStatus
import com.trusens.app.model.HistoryPoint
import com.trusens.app.model.PendingUpdate
import com.trusens.app.model.SensorData
import com.trusens.app.model.Speed
import com.trusens.app.model.UpdateStage
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.channels.awaitClose
import kotlinx.coroutines.flow.Flow
import kotlinx.coroutines.flow.callbackFlow
import kotlinx.coroutines.withContext
import okhttp3.MediaType.Companion.toMediaType
import okhttp3.OkHttpClient
import okhttp3.Request
import okhttp3.RequestBody.Companion.toRequestBody
import okhttp3.Response
import okhttp3.sse.EventSource
import okhttp3.sse.EventSourceListener
import okhttp3.sse.EventSources
import org.json.JSONObject
import java.util.concurrent.TimeUnit

/** Sunucu adresi. Alan adi degisirse yalniz burasi degisir. */
object RemoteConfig {
    const val BASE = "https://trusens.tulgar.keenetic.pro/api/"
    /** QR icerigi: "TRUSENS:<kod>". Elle yazilan kod onekli ya da oneksiz olabilir. */
    const val QR_PREFIX = "TRUSENS:"
    fun cleanCode(raw: String): String = raw.trim().removePrefix(QR_PREFIX).trim()
}

class ApiException(val code: Int, message: String) : Exception(message)

data class RemoteState(
    val online: Boolean = false,
    val remoteControl: Boolean = false,
    val lastSeenSec: Long? = null,
    val sensor: SensorData? = null,
    val state: DeviceState? = null,
    val status: DeviceStatus? = null,
    val serial: String? = null,       // uretimde yazilan seri no (orn. AB1234567890); yoksa null
    val tempOffset: Float? = null,    // sicaklik kalibrasyonu (°C, ham + fark); sunucu kendi verisine uygular
    val humOffset: Float? = null,     // nem kalibrasyonu (yuzde puani)
    val humPoly: List<Double>? = null, // nem egrisi [a2, a1, a0]: y = a2*x^2 + a1*x + a0 (varsa humOffset yerine)
)

data class Redeemed(val token: String, val deviceId: String, val deviceName: String)
data class ShareCode(val code: String, val expiresSec: Long)
data class UpdateInfo(val pending: PendingUpdate?, val current: PendingUpdate?)

/** Telefon API'si (sunucu app/main.py, /api altindaki uclar). Tum cagrilar IO'da calisir, hata ApiException atar. */
class RemoteApi(private val token: String?) {

    companion object {
        private val JSON = "application/json; charset=utf-8".toMediaType()
        private val http = OkHttpClient.Builder()
            .connectTimeout(10, TimeUnit.SECONDS)
            .readTimeout(20, TimeUnit.SECONDS)
            .build()
        // Sunucu 15 sn'de bir bos satir yollar; 45 sn ses yoksa akis koptu sayilir
        private val sseHttp = http.newBuilder().readTimeout(45, TimeUnit.SECONDS).build()

        suspend fun redeem(code: String, phoneName: String): Redeemed {
            val o = RemoteApi(null).call("POST", "share/redeem",
                JSONObject().put("code", RemoteConfig.cleanCode(code)).put("name", phoneName.take(40)))
            return Redeemed(o.getString("token"), o.getString("deviceId"), o.getString("deviceName"))
        }

        private fun errorText(code: Int, body: String): String {
            val detail = runCatching { JSONObject(body).optString("detail") }.getOrNull().orEmpty()
            return when {
                code == 401 -> "Bu telefonun uzaktan erişimi kapandı (PIN değişmiş olabilir). Cihazın yanında Bluetooth ile bağlanıp PIN'i gir."
                code == 404 && detail.startsWith("kod") -> "Davet kodu geçersiz ya da süresi dolmuş."
                code == 409 && detail.contains("cevrim") -> "Cihaz şu an çevrim dışı."
                code == 409 && detail.contains("desteklemiyor") -> "Cihaz yazılımı uzaktan komutu henüz desteklemiyor."
                code == 409 -> "Bu sürüm artık onay beklemiyor."
                detail.isNotEmpty() -> "Sunucu hatası ($code): $detail"
                else -> "Sunucu hatası ($code)"
            }
        }
    }

    private fun request(path: String): Request.Builder {
        val b = Request.Builder().url(RemoteConfig.BASE + path)
        if (token != null) b.header("Authorization", "Bearer $token")
        return b
    }

    private suspend fun raw(method: String, path: String, body: JSONObject? = null): String = withContext(Dispatchers.IO) {
        val rb = when {
            body != null -> body.toString().toRequestBody(JSON)
            method == "GET" || method == "DELETE" -> null
            else -> "".toRequestBody(JSON)
        }
        val resp: Response = try {
            http.newCall(request(path).method(method, rb).build()).execute()
        } catch (e: java.io.IOException) {
            throw ApiException(0, "Sunucuya ulaşılamadı. İnternet bağlantını kontrol et.")
        }
        resp.use {
            val text = it.body?.string().orEmpty()
            if (!it.isSuccessful) throw ApiException(it.code, errorText(it.code, text))
            text
        }
    }

    private suspend fun call(method: String, path: String, body: JSONObject? = null) = JSONObject(raw(method, path, body))

    // ------------------------------------------------------------ uclar

    suspend fun state(dev: String): RemoteState {
        val o = call("GET", "devices/$dev/state")
        val online = o.optBoolean("online")
        val versions = o.optJSONObject("versions")
        return RemoteState(
            online = online,
            remoteControl = o.optBoolean("remoteControl"),
            lastSeenSec = if (o.isNull("lastSeen")) null else o.optLong("lastSeen"),
            serial = if (o.isNull("serial")) null else o.optString("serial").ifBlank { null },
            tempOffset = o.optJSONObject("calib")?.let { c -> if (c.isNull("tempOffset")) null else c.optDouble("tempOffset").toFloat() },
            humOffset = o.optJSONObject("calib")?.let { c -> if (c.isNull("humOffset")) null else c.optDouble("humOffset").toFloat() },
            humPoly = o.optJSONObject("calib")?.optJSONArray("humPoly")?.let { a -> (0 until a.length()).map { a.getDouble(it) } }?.takeIf { it.size == 3 },
            sensor = o.optJSONObject("sensor")?.let(::parseSensor),
            state = o.optJSONObject("state")?.let(::parseState),
            status = versions?.let {
                DeviceStatus(
                    ccVer = it.optLong("cc"), gdVer = it.optLong("gd"), espVer = it.optLong("esp"),
                    espAlive = online, gdSeen = it.optLong("gd") > 0, wifiOk = online, serverOk = online,
                )
            },
        )
    }

    suspend fun telemetry(dev: String, fromSec: Long, toSec: Long, stepSec: Int): List<HistoryPoint> {
        val o = call("GET", "devices/$dev/telemetry?from=$fromSec&to=$toSec&step=$stepSec")
        val pts = o.getJSONArray("points")
        return (0 until pts.length()).mapNotNull { i ->
            val p = pts.getJSONObject(i)
            fun f(k: String): Float? = if (!p.has(k) || p.isNull(k)) null else p.getDouble(k).toFloat()
            if (p.isNull("aqi")) null
            else HistoryPoint(p.getLong("t") * 1000, p.getDouble("aqi").toInt(),
                if (p.isNull("pm25")) 0 else p.getDouble("pm25").toInt(),
                temp = f("temp"), hum = f("hum"),
                aqiLo = f("aqiMin"), aqiHi = f("aqiMax"),
                tempLo = f("tempMin"), tempHi = f("tempMax"),
                humLo = f("humMin"), humHi = f("humMax"))
        }
    }

    suspend fun command(dev: String, cmd: Int, arg: Int): Long =
        call("POST", "devices/$dev/commands", JSONObject().put("cmd", cmd).put("arg", arg)).getLong("id")

    suspend fun updates(dev: String): UpdateInfo = parseUpdates(call("GET", "devices/$dev/updates"))

    /** true: cihaz cevrim ici, hemen indirir. false: en gec bir saat icinde kendisi bakar. */
    suspend fun approve(dev: String, seq: Int): Boolean =
        call("POST", "devices/$dev/updates/$seq/approve").optBoolean("immediate")

    suspend fun postpone(dev: String, seq: Int) { call("POST", "devices/$dev/updates/$seq/postpone") }

    suspend fun share(dev: String): ShareCode {
        val o = call("POST", "devices/$dev/share")
        return ShareCode(o.getString("code"), o.getLong("expires"))
    }

    /** Haftalik program (model/Schedule.kt biciminde 84 hex). Sunucuda uc yoksa 404/405 doner. */
    data class RemoteSchedule(val week: String, val enabled: Boolean, val applied: Boolean, val tz: String?, val modes: String? = null)

    suspend fun getSchedule(dev: String): RemoteSchedule {
        val o = call("GET", "devices/$dev/schedule")
        return RemoteSchedule(
            week = if (o.isNull("week")) "" else o.optString("week"),
            enabled = o.optBoolean("enabled"),
            applied = o.optBoolean("applied"),
            tz = if (o.isNull("tz")) null else o.optString("tz").ifBlank { null },
            modes = if (o.isNull("modes")) null else o.optString("modes").ifBlank { null },
        )
    }

    /** tz: cihazin bulundugu yerin saat dilimi (IANA, orn. Europe/Istanbul). */
    suspend fun putSchedule(dev: String, weekHex: String, modesHex: String, enabled: Boolean, tzId: String) {
        val tz = java.util.TimeZone.getTimeZone(tzId)
        call("PUT", "devices/$dev/schedule", JSONObject()
            .put("enabled", enabled).put("week", weekHex).put("modes", modesHex)
            .put("tz", tz.id).put("utcOffsetMin", tz.getOffset(System.currentTimeMillis()) / 60_000))
    }

    suspend fun setPush(aqiThreshold: Int, fcmToken: String? = null) {
        call("PUT", "phones/me/push", JSONObject().put("aqiThreshold", aqiThreshold).put("fcmToken", fcmToken ?: JSONObject.NULL))
    }

    /** Canli olaylar: (tur, json). Tur: sensor, state, command, update. Akis kapaninca biter ya da hata atar. */
    fun live(dev: String): Flow<Pair<String, String>> = callbackFlow {
        val req = request("devices/$dev/live").header("Accept", "text/event-stream").build()
        val es = EventSources.createFactory(sseHttp).newEventSource(req, object : EventSourceListener() {
            override fun onEvent(eventSource: EventSource, id: String?, type: String?, data: String) {
                trySend((type ?: "message") to data)
            }
            override fun onClosed(eventSource: EventSource) { close() }
            override fun onFailure(eventSource: EventSource, t: Throwable?, response: Response?) {
                val code = response?.code ?: 0
                close(ApiException(code, if (code == 401) errorText(401, "") else "Canlı akış koptu"))
            }
        })
        awaitClose { es.cancel() }
    }
}

// ------------------------------------------------------------ JSON -> model

fun parseSensor(o: JSONObject) = SensorData(
    count = o.optInt("n"),
    aqi = o.optInt("aqi"),
    tempC = o.optDouble("temp", 0.0).toFloat(),
    humidity = o.optDouble("hum", 0.0).let { kotlin.math.round(it).toInt() },
    voc = o.optInt("voc"),
    pm1 = o.optInt("pm1"),
    pm25 = o.optInt("pm25"),
    pm10 = o.optInt("pm10"),
    receivedAtMs = o.optLong("t", System.currentTimeMillis()),
)

fun parseState(o: JSONObject) = DeviceState(
    valid = true,
    power = o.optBoolean("power"),
    speed = Speed.of(o.optInt("speed")),
    night = o.optBoolean("night"),
    keyLock = o.optBoolean("keyLock"),
    uvOn = o.optBoolean("uvOn"),
    uvExpired = o.optBoolean("uvExpired"),
    ion = o.optBoolean("ion"),
    timerHours = o.optInt("timerHours"),
    timerLeftMin = o.optInt("timerLeftMin"),
    carbonPct = o.optInt("carbonPct", 100),
    hepaPct = o.optInt("hepaPct", 100),
    uvPct = o.optInt("uvPct", 100),
    fanPwmPct = o.optInt("fanPwmPct"),
)

private fun stageOf(s: String?) =
    UpdateStage.entries.firstOrNull { it.name == s } ?: UpdateStage.NONE

private fun parseRelease(o: JSONObject?): PendingUpdate? {
    if (o == null) return null
    val v = o.optJSONObject("versions") ?: JSONObject()
    fun ver(k: String) = if (v.has(k) && !v.isNull(k)) v.getLong(k) else null
    return PendingUpdate(
        seq = o.getInt("seq"),
        esp = ver("esp"), cc = ver("cc"), gd = ver("gd"),
        notes = if (o.isNull("notes")) "" else o.optString("notes"),
        stage = stageOf(o.optString("stage")),
    )
}

fun parseUpdates(o: JSONObject) = UpdateInfo(
    pending = parseRelease(o.optJSONObject("pending")),
    current = parseRelease(o.optJSONObject("current")),
)
