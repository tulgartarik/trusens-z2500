package com.trusens.app.model

import java.util.Calendar
import java.util.TimeZone

/** Ay / Yil gorunumunde bir cubuk: o gunun (ayin) en dusuk ve en yuksek degeri. */
data class HistBar(val slot: Int, val lo: Float, val hi: Float)

/**
 * Ay: son 30 gun (bugun dahil), Yil: son 12 ay (bu ay dahil). Gun / ay sinirlari cihazin saat
 * dilimine gore. Verisi olmayan dilimde cubuk yok (0 gosterilmez).
 */
class HistBuckets(range: HistRange, tzId: String, nowMs: Long = System.currentTimeMillis()) {
    val tz: TimeZone = TimeZone.getTimeZone(tzId)
    /** Dilim baslangiclari (ms); son eleman bitis siniri. */
    val starts: LongArray

    init {
        val c = Calendar.getInstance(tz).apply {
            timeInMillis = nowMs
            set(Calendar.HOUR_OF_DAY, 0); set(Calendar.MINUTE, 0); set(Calendar.SECOND, 0); set(Calendar.MILLISECOND, 0)
            if (range == HistRange.YEAR) set(Calendar.DAY_OF_MONTH, 1)
        }
        val field = if (range == HistRange.YEAR) Calendar.MONTH else Calendar.DAY_OF_MONTH
        val n = if (range == HistRange.YEAR) 12 else 30
        c.add(field, -(n - 1))
        starts = LongArray(n + 1) { i -> if (i > 0) c.add(field, 1); c.timeInMillis }
    }

    val count get() = starts.size - 1

    fun slotOf(tMs: Long): Int {
        if (tMs < starts[0] || tMs >= starts[count]) return -1
        var lo = 0; var hi = count - 1
        while (lo < hi) { val m = (lo + hi + 1) / 2; if (starts[m] <= tMs) lo = m else hi = m - 1 }
        return lo
    }

    fun bars(points: List<HistoryPoint>, metric: Metric): List<HistBar> {
        val lo = FloatArray(count) { Float.NaN }; val hi = FloatArray(count) { Float.NaN }
        for (p in points) {
            val s = slotOf(p.timeMs); if (s < 0) continue
            val l = metric.lo(p) ?: continue; val h = metric.hi(p) ?: continue
            lo[s] = if (lo[s].isNaN()) l else minOf(lo[s], l)
            hi[s] = if (hi[s].isNaN()) h else maxOf(hi[s], h)
        }
        return (0 until count).filter { !lo[it].isNaN() }.map { HistBar(it, lo[it], hi[it]) }
    }
}
