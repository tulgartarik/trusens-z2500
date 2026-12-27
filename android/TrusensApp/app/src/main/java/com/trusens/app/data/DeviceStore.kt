package com.trusens.app.data

import android.content.Context
import com.trusens.app.model.Device
import com.trusens.app.model.Link

/**
 * Eslesmis cihazlar telefonda saklanir (hesap yok).
 * Satir: id|ad|bleAdresi|sunucuKimligi. Eski surumdeki "id|ad" satirlari BLE cihazidir.
 * Sunucu anahtari uygulamanin ozel alaninda durur (allowBackup=false).
 */
class DeviceStore(context: Context) {
    private val prefs = context.getSharedPreferences("devices", Context.MODE_PRIVATE)

    private fun rows() = prefs.getStringSet("list", emptySet()) ?: emptySet()

    fun load(): List<Device> = rows().mapNotNull { row ->
        val p = row.split('|')
        when {
            p.size >= 4 -> Device(p[0], p[1], Link.OFFLINE,
                bleAddress = p[2].ifEmpty { null }, serverId = p[3].ifEmpty { null })
            p.size >= 2 -> Device(p[0], p[1], Link.OFFLINE, bleAddress = p[0])
            else -> null
        }
    }.sortedBy { it.name }

    fun save(d: Device) {
        val name = d.name.replace('|', ' ')
        val r = rows().filterNot { it.startsWith(d.id + "|") }.toMutableSet()
        r += "${d.id}|$name|${d.bleAddress.orEmpty()}|${d.serverId.orEmpty()}"
        prefs.edit().putStringSet("list", r).apply()
    }

    fun remove(id: String) {
        prefs.edit()
            .putStringSet("list", rows().filterNot { it.startsWith("$id|") }.toSet())
            .remove("token_$id").remove("token_wait_$id").remove("pin_$id")
            .apply()
    }

    fun token(id: String): String? = prefs.getString("token_$id", null)
    /** pending: anahtar cihaza Bluetooth'tan verildi, sunucu henuz tanimiyor olabilir. */
    fun setToken(id: String, token: String, pending: Boolean = false) {
        prefs.edit().putString("token_$id", token).putBoolean("token_wait_$id", pending).apply()
    }
    fun tokenPending(id: String): Boolean = prefs.getBoolean("token_wait_$id", false)
    fun clearToken(id: String) { prefs.edit().remove("token_$id").remove("token_wait_$id").apply() }

    /** Cihazin Bluetooth PIN'i; her baglantida yeniden sorulmasin. */
    fun pin(id: String): String? = prefs.getString("pin_$id", null)
    fun setPin(id: String, pin: String?) { prefs.edit().putString("pin_$id", pin).apply() }

    fun schedule(id: String): Pair<String?, Boolean> =
        prefs.getString("sched_$id", null) to prefs.getBoolean("sched_on_$id", false)
    fun scheduleModes(id: String): String? = prefs.getString("sched_modes_$id", null)
    fun setSchedule(id: String, hex: String, on: Boolean, modes: String? = null) {
        prefs.edit().putString("sched_$id", hex).putBoolean("sched_on_$id", on).putString("sched_modes_$id", modes).apply()
    }

    /** Sicaklik kalibrasyon farki (°C); sunucudan ogrenilir, Bluetooth'ta da kullanilmak uzere saklanir. */
    fun tempOffset(id: String): Float = prefs.getFloat("toff_$id", 0f)
    fun setTempOffset(id: String, v: Float) { prefs.edit().putFloat("toff_$id", v).apply() }
    fun humOffset(id: String): Float = prefs.getFloat("hoff_$id", 0f)
    fun setHumOffset(id: String, v: Float) { prefs.edit().putFloat("hoff_$id", v).apply() }
    /** Nem egrisi katsayilari "a2,a1,a0"; bos = egri yok (humOffset kullanilir). */
    fun humPoly(id: String): List<Double>? =
        prefs.getString("hpoly_$id", null)?.split(',')?.mapNotNull { it.toDoubleOrNull() }?.takeIf { it.size == 3 }
    fun setHumPoly(id: String, v: List<Double>?) { prefs.edit().putString("hpoly_$id", v?.joinToString(",")).apply() }

    /** Cihazin saat dilimi; kayit yoksa telefonunki. */
    fun timeZone(id: String): String = prefs.getString("tz_$id", null) ?: java.util.TimeZone.getDefault().id
    fun setTimeZone(id: String, tz: String) { prefs.edit().putString("tz_$id", tz).apply() }

    var aqiAlarm: Int
        get() = prefs.getInt("aqi_alarm", 100)
        set(v) { prefs.edit().putInt("aqi_alarm", v).apply() }
}
