package com.trusens.app.model

/**
 * Haftalik calisma programi: 7 gun (Pazartesi = 0) x 48 yarim saat.
 * Secili yarim saatlerde cihaz acik, digerlerinde kapali.
 * Her secili yarim saatin bir ayari var: fan hizi + UV lamba.
 *
 * Tel bicimi (sunucu, ESP, BLE icin ayni):
 *  week : 42 bayt = 336 bit, gun gun, her gun 6 bayt; bit i = o gunun i. yarim saati
 *         (0 = 00:00-00:30), LSB once. Hex olarak 84 karakter.
 *  modes: 336 hex karakter, yarim saat basina bir karakter, ayni sira (gun*48 + yarim saat).
 *         0 = ayar yok (hiz ve UV'ye dokunulmaz, eski davranis).
 *         1..a = 1 + hiz + 5*uv; hiz 0 Otomatik, 1 Fisilti, 2 Hiz 1, 3 Hiz 2, 4 Turbo; uv 0/1.
 *         Secili olmayan yarim saatlerde 0. modes yoksa (eski kayit/sunucu) hepsi 0.
 *         (Sunucu konusuyla kararlastirildi, 2026-12-24.)
 */
data class SlotMode(val speed: Speed = Speed.AUTO, val uv: Boolean = false) {
    val code get() = 1 + speed.code + if (uv) 5 else 0
    val short get() = when (speed) {
        Speed.AUTO -> "Oto"; Speed.WHISPER -> "Fıs"; Speed.S1 -> "H1"; Speed.S2 -> "H2"; Speed.TURBO -> "Tur"
    } + if (uv) " UV" else ""
    val long get() = (if (speed.label.length == 1) "Hız ${speed.label}" else speed.label) + if (uv) ", UV açık" else ""

    companion object {
        /** 0 (ayar yok) icin null. */
        fun of(code: Int): SlotMode? = if (code !in 1..10) null else SlotMode(Speed.of((code - 1) % 5), code > 5)
    }
}

class Schedule(
    private val bits: BooleanArray = BooleanArray(DAYS * SLOTS),
    private val modes: IntArray = IntArray(DAYS * SLOTS),
) {

    operator fun get(day: Int, slot: Int) = bits[day * SLOTS + slot]
    fun mode(day: Int, slot: Int) = SlotMode.of(modes[day * SLOTS + slot])

    fun with(day: Int, slots: IntRange, on: Boolean, mode: SlotMode? = null): Schedule {
        val b = bits.copyOf(); val m = modes.copyOf()
        for (s in slots) {
            val i = day * SLOTS + s
            b[i] = on
            if (!on) m[i] = 0 else if (mode != null) m[i] = mode.code
        }
        return Schedule(b, m)
    }

    /** Bir gunun programini baska gunlere kopyala. */
    fun copyDay(from: Int, to: Iterable<Int>): Schedule {
        val b = bits.copyOf(); val m = modes.copyOf()
        for (d in to) for (s in 0 until SLOTS) { b[d * SLOTS + s] = b[from * SLOTS + s]; m[d * SLOTS + s] = m[from * SLOTS + s] }
        return Schedule(b, m)
    }

    val isEmpty get() = bits.none { it }

    /** Bir gundeki ardisik, ayni ayarli secili araliklar: [baslangic, bitis) yarim saat. */
    fun blocks(day: Int): List<IntRange> {
        val out = mutableListOf<IntRange>()
        var s = -1
        for (i in 0..SLOTS) {
            val on = i < SLOTS && this[day, i]
            if (s >= 0 && (!on || modes[day * SLOTS + i] != modes[day * SLOTS + s])) { out += s until i; s = -1 }
            if (on && s < 0) s = i
        }
        return out
    }

    fun toHex(): String {
        val bytes = ByteArray(DAYS * SLOTS / 8)
        bits.forEachIndexed { i, on -> if (on) bytes[i / 8] = (bytes[i / 8].toInt() or (1 shl (i % 8))).toByte() }
        return bytes.joinToString("") { "%02x".format(it.toInt() and 0xFF) }
    }

    fun modesHex(): String = modes.indices.joinToString("") { i -> "%x".format(if (bits[i]) modes[i].coerceIn(0, 10) else 0) }

    override fun equals(other: Any?) = other is Schedule && other.bits.contentEquals(bits) && other.modes.contentEquals(modes)
    override fun hashCode() = 31 * bits.contentHashCode() + modes.contentHashCode()

    companion object {
        const val DAYS = 7
        const val SLOTS = 48
        val DAY_SHORT = listOf("Pzt", "Sal", "Çar", "Per", "Cum", "Cmt", "Paz")
        val DAY_LONG = listOf("Pazartesi", "Salı", "Çarşamba", "Perşembe", "Cuma", "Cumartesi", "Pazar")

        fun fromHex(hex: String?, modesHex: String? = null): Schedule {
            val b = BooleanArray(DAYS * SLOTS)
            val m = IntArray(DAYS * SLOTS)
            if (hex == null || hex.length != DAYS * SLOTS / 4) return Schedule(b, m)
            for (i in b.indices) {
                val byte = hex.substring(i / 8 * 2, i / 8 * 2 + 2).toIntOrNull(16) ?: return Schedule()
                b[i] = byte and (1 shl (i % 8)) != 0
            }
            if (modesHex != null && modesHex.length == DAYS * SLOTS) {
                for (i in m.indices) if (b[i]) m[i] = Character.digit(modesHex[i], 16).let { if (it in 1..10) it else 0 }
            }
            return Schedule(b, m)
        }

        /** Yarim saat sinirini "HH:MM" yazar (48 = 24:00). */
        fun time(slot: Int) = "%02d:%02d".format(slot / 2, if (slot % 2 == 0) 0 else 30)
        fun rangeText(r: IntRange) = "${time(r.first)} - ${time(r.last + 1)}"
    }
}
