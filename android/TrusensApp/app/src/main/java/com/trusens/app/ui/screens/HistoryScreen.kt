package com.trusens.app.ui.screens

import androidx.compose.foundation.Canvas
import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.gestures.awaitEachGesture
import androidx.compose.foundation.gestures.awaitFirstDown
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.navigationBarsPadding
import androidx.compose.foundation.layout.offset
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.LinearProgressIndicator
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.Path
import androidx.compose.ui.graphics.PathEffect
import androidx.compose.ui.graphics.StrokeCap
import androidx.compose.ui.graphics.drawscope.DrawScope
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.graphics.drawscope.clipRect
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.layout.onSizeChanged
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.text.SpanStyle
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.text.buildAnnotatedString
import androidx.compose.ui.text.drawText
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.rememberTextMeasurer
import androidx.compose.ui.text.withStyle
import androidx.compose.ui.unit.IntOffset
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import com.trusens.app.data.AppViewModel
import com.trusens.app.model.HistBar
import com.trusens.app.model.HistBuckets
import com.trusens.app.model.HistRange
import com.trusens.app.model.HistoryPoint
import com.trusens.app.model.Metric
import com.trusens.app.ui.components.TsCard
import com.trusens.app.ui.components.TsTopBar
import com.trusens.app.ui.theme.TsColor
import java.text.SimpleDateFormat
import java.util.Calendar
import java.util.Date
import java.util.Locale
import java.util.TimeZone
import kotlin.math.abs
import kotlin.math.ceil
import kotlin.math.floor
import kotlin.math.roundToInt

private val TR = Locale.forLanguageTag("tr-TR")

/**
 * Gecmis: AQI, sicaklik, nem. Gun = son 24 saat (dolgulu cizgi), Ay = gun basina, Yil = ay basina
 * en dusuk - en yuksek cubuk. Grafige dokununca balon cikar, birakinca kaybolur.
 * AQI renkleri cihazdaki LED ile ayni (50 / 100 sinirlari).
 */
@Composable
fun HistoryScreen(vm: AppViewModel, onBack: () -> Unit) {
    var range by remember { mutableStateOf(HistRange.DAY) }
    val day by vm.history.collectAsStateWithLifecycle()
    val long by vm.historyLong.collectAsStateWithLifecycle()
    val busy by vm.historyBusy.collectAsStateWithLifecycle()
    LaunchedEffect(range) { vm.loadHistory(range) }
    val tz = remember { vm.deviceTz() }
    val points = if (range == HistRange.DAY) day else long?.takeIf { it.first == range }?.second.orEmpty()

    Column(Modifier.fillMaxSize().navigationBarsPadding()) {
        TsTopBar("Geçmiş", onBack = onBack)
        RangeTabs(range) { range = it }
        if (busy) LinearProgressIndicator(Modifier.fillMaxWidth().padding(horizontal = 16.dp), color = TsColor.MintDark)
        else Spacer(Modifier.height(4.dp))
        Column(
            Modifier.weight(1f).verticalScroll(rememberScrollState()).padding(horizontal = 12.dp),
            verticalArrangement = Arrangement.spacedBy(12.dp),
        ) {
            Metric.entries.forEach { m -> ChartCard(m, range, points, tz) }
            Spacer(Modifier.height(8.dp))
        }
    }
}

@Composable
private fun RangeTabs(sel: HistRange, onPick: (HistRange) -> Unit) {
    Row(
        Modifier.fillMaxWidth().padding(horizontal = 16.dp, vertical = 8.dp)
            .clip(RoundedCornerShape(12.dp)).background(TsColor.GreyLight).padding(4.dp),
    ) {
        HistRange.entries.forEach { r ->
            val on = r == sel
            Box(
                Modifier.weight(1f).clip(RoundedCornerShape(9.dp))
                    .background(if (on) Color.White else Color.Transparent)
                    .clickable { onPick(r) }.padding(vertical = 9.dp),
                contentAlignment = Alignment.Center,
            ) {
                Text(r.label, style = MaterialTheme.typography.titleSmall,
                    color = if (on) TsColor.MintDark else TsColor.Grey,
                    fontWeight = if (on) FontWeight.SemiBold else FontWeight.Normal)
            }
        }
    }
}

private fun lineColor(m: Metric) = when (m) { Metric.AQI -> TsColor.AqiGood; Metric.TEMP -> TsColor.MintDark; Metric.HUM -> TsColor.Teal }
private fun valueColor(m: Metric, v: Float) = if (m == Metric.AQI) TsColor.aqi(v.roundToInt()) else TsColor.GreyDark

/** Eksen sinirlari ve yatay cizgi degerleri. */
private fun axis(m: Metric, lo: Float, hi: Float): Triple<Float, Float, List<Float>> = when (m) {
    Metric.AQI -> {
        val top = maxOf(150f, ceil(hi / 50f) * 50f)
        Triple(0f, top, generateSequence(0f) { it + 50f }.takeWhile { it <= top }.toList())
    }
    Metric.TEMP -> {
        var a = floor((lo - 1) / 5f) * 5f; var b = ceil((hi + 1) / 5f) * 5f
        if (b - a < 10f) { a -= 5f; b = a + 10f.coerceAtLeast(b - a) }
        Triple(a, b, listOf(a, (a + b) / 2, b))
    }
    Metric.HUM -> {
        var a = (floor((lo - 2) / 10f) * 10f).coerceAtLeast(0f); var b = (ceil((hi + 2) / 10f) * 10f).coerceAtMost(100f)
        if (b - a < 20f) { if (a >= 20f) a -= 20f else b = (b + 20f).coerceAtMost(100f) }
        Triple(a, b, listOf(a, (a + b) / 2, b))
    }
}

private sealed interface Sel {
    data class Pt(val p: HistoryPoint, val x: Float) : Sel
    data class Bar(val b: HistBar, val x: Float) : Sel
}

@Composable
private fun ChartCard(m: Metric, range: HistRange, points: List<HistoryPoint>, tzId: String) {
    val tz = remember(tzId) { TimeZone.getTimeZone(tzId) }
    val now = remember(points, range) { System.currentTimeMillis() }
    val buckets = remember(range, tzId, now) { if (range == HistRange.DAY) null else HistBuckets(range, tzId, now) }
    val dayPts = remember(points, m, range) {
        if (range != HistRange.DAY) emptyList()
        else points.filter { it.timeMs >= now - 86_400_000 && m.avg(it) != null }.sortedBy { it.timeMs }
    }
    val bars = remember(points, m, buckets) { buckets?.bars(points, m).orEmpty() }
    val lo: Float? = if (range == HistRange.DAY) dayPts.mapNotNull { m.lo(it) }.minOrNull() else bars.minOfOrNull { it.lo }
    val hi: Float? = if (range == HistRange.DAY) dayPts.mapNotNull { m.hi(it) }.maxOrNull() else bars.maxOfOrNull { it.hi }
    val (yMin, yMax, ticks) = axis(m, lo ?: 0f, hi ?: 0f)
    var sel by remember(range, points) { mutableStateOf<Sel?>(null) }
    var balloonW by remember { mutableIntStateOf(0) }
    val measurer = rememberTextMeasurer()
    val density = LocalDensity.current
    val lw = 30.dp; val bh = 20.dp; val chartH = 180.dp
    val axisStyle = TextStyle(fontSize = 10.sp, color = TsColor.Grey)
    fun tickText(v: Float) = m.fmt(v).removeSuffix(",0").removeSuffix(".0")
    // Grafik (eksen sayilari dahil) basligin sol kenarindan baslar; cizim alani genisligi sabit
    // (kart - 30 dp), sagda kalan bosluk sayfayi kaydirmak icin bos birakilir.
    val labW = remember(ticks, m) { ticks.maxOfOrNull { measurer.measure(tickText(it), axisStyle).size.width } ?: 0 }

    TsCard(Modifier.fillMaxWidth()) {
        Text(m.title, style = MaterialTheme.typography.titleMedium)
        Spacer(Modifier.height(4.dp))
        // Ust alan: normalde donem + en dusuk ~ en yuksek; dokununca yerine balon gelir (yukseklik sabit)
        BoxWithConstraints(Modifier.fillMaxWidth().height(46.dp)) {
            val s = sel
            if (s == null) {
                Column {
                    Text(periodText(range, buckets, tz), style = MaterialTheme.typography.bodySmall, color = TsColor.Grey)
                    if (lo != null && hi != null) Text(
                        buildAnnotatedString {
                            withStyle(SpanStyle(color = valueColor(m, lo))) { append(m.fmt(lo) + " " + m.unit) }
                            append("  ~  ")
                            withStyle(SpanStyle(color = valueColor(m, hi))) { append(m.fmt(hi) + " " + m.unit) }
                        },
                        style = MaterialTheme.typography.titleMedium, color = TsColor.GreyDark,
                    )
                }
            } else {
                val x = when (s) { is Sel.Pt -> s.x; is Sel.Bar -> s.x }
                val maxX = with(density) { maxWidth.toPx() } - balloonW
                val ox = (x - balloonW / 2f).coerceIn(0f, maxX.coerceAtLeast(0f)).roundToInt()
                Column(
                    Modifier.offset { IntOffset(ox, 0) }.onSizeChanged { balloonW = it.width }
                        .clip(RoundedCornerShape(10.dp)).background(TsColor.Mint.copy(alpha = 0.22f))
                        .padding(horizontal = 12.dp, vertical = 4.dp),
                    horizontalAlignment = Alignment.CenterHorizontally,
                ) {
                    when (s) {
                        is Sel.Pt -> {
                            Text(fmt("d MMM HH:mm", tz, s.p.timeMs), style = MaterialTheme.typography.bodySmall, color = TsColor.Grey)
                            val v = m.avg(s.p)!!
                            Text("${m.fmt(v)} ${m.unit}", style = MaterialTheme.typography.titleMedium, color = valueColor(m, v))
                        }
                        is Sel.Bar -> {
                            val start = buckets!!.starts[s.b.slot]
                            Text(fmt(if (range == HistRange.YEAR) "LLLL yyyy" else "d MMM yyyy", tz, start),
                                style = MaterialTheme.typography.bodySmall, color = TsColor.Grey)
                            Text(
                                buildAnnotatedString {
                                    withStyle(SpanStyle(color = valueColor(m, s.b.lo))) { append(m.fmt(s.b.lo)) }
                                    append(" - ")
                                    withStyle(SpanStyle(color = valueColor(m, s.b.hi))) { append(m.fmt(s.b.hi) + " " + m.unit) }
                                },
                                style = MaterialTheme.typography.titleMedium, color = TsColor.GreyDark,
                            )
                        }
                    }
                }
            }
        }
        Spacer(Modifier.height(6.dp))
        val empty = if (range == HistRange.DAY) dayPts.size < 2 else bars.isEmpty()
        Box(Modifier.fillMaxWidth().height(chartH + bh), contentAlignment = Alignment.Center) {
            Canvas(
                Modifier.fillMaxSize().pointerInput(range, points, m, labW) {
                    val lwPx = labW + 6.dp.toPx()
                    val w = size.width - lw.toPx()
                    fun pick(x: Float): Sel? {
                        if (w <= 0) return null
                        return if (range == HistRange.DAY) {
                            if (dayPts.isEmpty()) return null
                            val t0 = now - 86_400_000L
                            val t = t0 + (((x - lwPx) / w).coerceIn(0f, 1f) * 86_400_000L).toLong()
                            val p = dayPts.minByOrNull { abs(it.timeMs - t) } ?: return null
                            if (abs(p.timeMs - t) > 30 * 60_000L) null
                            else Sel.Pt(p, lwPx + (p.timeMs - t0).toFloat() / 86_400_000L * w)
                        } else {
                            val b = buckets ?: return null
                            val sw = w / b.count
                            val slot = ((x - lwPx) / sw).toInt().coerceIn(0, b.count - 1)
                            bars.firstOrNull { it.slot == slot }?.let { Sel.Bar(it, lwPx + (slot + 0.5f) * sw) }
                        }
                    }
                    awaitEachGesture {
                        val down = awaitFirstDown(requireUnconsumed = false)
                        // sagdaki bos alandan dokununca balon cikmaz, sayfa kayar
                        if (down.position.x > lwPx + w + 4.dp.toPx()) return@awaitEachGesture
                        sel = pick(down.position.x)
                        while (true) {
                            val ev = awaitPointerEvent()
                            val c = ev.changes.firstOrNull() ?: break
                            if (!c.pressed) break
                            sel = pick(c.position.x)
                            c.consume()
                        }
                        sel = null
                    }
                },
            ) {
                val lwPx = labW + 6.dp.toPx(); val ch = chartH.toPx()
                val w = size.width - lw.toPx()
                val right = lwPx + w
                fun y(v: Float) = ch - (v - yMin) / (yMax - yMin) * ch
                val dash = PathEffect.dashPathEffect(floatArrayOf(6f, 6f))
                val small = TextStyle(fontSize = 10.sp, color = TsColor.Grey)

                // yatay cizgiler ve degerleri
                ticks.forEach { v ->
                    val yy = y(v)
                    drawLine(TsColor.Line, Offset(lwPx, yy), Offset(right, yy), 1.5f, pathEffect = if (v == yMin) null else dash)
                    val t = measurer.measure(tickText(v), small)
                    drawText(t, topLeft = Offset(0f, (yy - t.size.height / 2f).coerceIn(0f, ch - t.size.height)))
                }
                // dikey cizgiler ve zaman etiketleri
                xMarks(range, buckets, tz, now).forEach { (frac, label) ->
                    val x = lwPx + frac * w
                    drawLine(TsColor.Line, Offset(x, 0f), Offset(x, ch), 1.5f, pathEffect = dash)
                    val t = measurer.measure(label, small)
                    drawText(t, topLeft = Offset((x - t.size.width / 2f).coerceIn(lwPx, right - t.size.width), ch + 4f))
                }

                // veri cizimi grafik alaniyla sinirli: eksen disindaki deger tasmaz (ust yazida yine gorunur)
                clipRect(left = lwPx - 4.dp.toPx(), top = 0f, right = right + 4.dp.toPx(), bottom = ch + 3.dp.toPx()) {
                if (range == HistRange.DAY) {
                    val t0 = now - 86_400_000L
                    fun x(p: HistoryPoint) = lwPx + (p.timeMs - t0).toFloat() / 86_400_000L * w
                    // bosluk (veri gelmeyen sure) varsa cizgi kopar
                    val segs = mutableListOf<MutableList<HistoryPoint>>()
                    dayPts.forEach { p ->
                        val last = segs.lastOrNull()?.lastOrNull()
                        if (last == null || p.timeMs - last.timeMs > 3L * range.stepSec * 1000 + 60_000) segs += mutableListOf(p)
                        else segs.last() += p
                    }
                    banded(m, ::y, ch) { color ->
                        segs.filter { it.size >= 2 }.forEach { seg ->
                            val line = Path(); val fill = Path()
                            seg.forEachIndexed { i, p ->
                                val px = x(p); val py = y(m.avg(p)!!)
                                if (i == 0) { line.moveTo(px, py); fill.moveTo(px, ch); fill.lineTo(px, py) }
                                else { line.lineTo(px, py); fill.lineTo(px, py) }
                            }
                            fill.lineTo(x(seg.last()), ch); fill.close()
                            drawPath(fill, Brush.verticalGradient(listOf(color.copy(alpha = 0.30f), color.copy(alpha = 0.03f)), 0f, ch))
                            drawPath(line, color, style = Stroke(2.5.dp.toPx(), cap = StrokeCap.Round))
                        }
                    }
                } else {
                    val b = buckets!!
                    val sw = w / b.count
                    val bw = minOf(sw * 0.5f, 6.dp.toPx())
                    banded(m, ::y, ch) { color ->
                        bars.forEach { bar ->
                            val cx = lwPx + (bar.slot + 0.5f) * sw
                            drawLine(color, Offset(cx, y(bar.hi)), Offset(cx, y(bar.lo)), bw, cap = StrokeCap.Round)
                        }
                    }
                }
                }

                // secim: dikey cizgi + nokta
                when (val s = sel) {
                    is Sel.Pt -> {
                        drawLine(TsColor.Grey, Offset(s.x, 0f), Offset(s.x, ch), 1.5f)
                        val v = m.avg(s.p)!!
                        val c = if (m == Metric.AQI) TsColor.aqi(v.roundToInt()) else lineColor(m)
                        drawCircle(Color.White, 6.dp.toPx(), Offset(s.x, y(v)))
                        drawCircle(c, 6.dp.toPx(), Offset(s.x, y(v)), style = Stroke(2.5.dp.toPx()))
                    }
                    is Sel.Bar -> drawLine(TsColor.Grey, Offset(s.x, 0f), Offset(s.x, ch), 1.5f)
                    null -> {}
                }
            }
            if (empty) Text("Bu aralıkta veri yok.", style = MaterialTheme.typography.bodySmall, color = TsColor.Grey)
        }
    }
}

/** AQI'de cizim uc kez, 0-50 mavi, 51-100 turuncu, 100 ustu kirmizi bantlara kirpilarak yapilir. */
private fun DrawScope.banded(m: Metric, y: (Float) -> Float, ch: Float, draw: DrawScope.(Color) -> Unit) {
    if (m != Metric.AQI) { draw(lineColor(m)); return }
    val y50 = y(50f).coerceIn(0f, ch); val y100 = y(100f).coerceIn(0f, ch)
    clipRect(top = y50, bottom = size.height) { draw(TsColor.AqiGood) }
    clipRect(top = y100, bottom = y50) { draw(TsColor.AqiFair) }
    clipRect(top = 0f, bottom = y100) { draw(TsColor.AqiBad) }
}

private fun fmt(pattern: String, tz: TimeZone, ms: Long): String =
    SimpleDateFormat(pattern, TR).apply { timeZone = tz }.format(Date(ms))

private fun periodText(range: HistRange, b: HistBuckets?, tz: TimeZone): String = when {
    range == HistRange.DAY || b == null -> "Son 24 saat"
    range == HistRange.YEAR -> fmt("LLLL yyyy", tz, b.starts[0]) + " ~ " + fmt("LLLL yyyy", tz, b.starts[b.count - 1])
    else -> fmt("d MMM yyyy", tz, b.starts[0]) + " ~ " + fmt("d MMM yyyy", tz, b.starts[b.count - 1])
}

/** Dikey cizgilerin yeri (0..1) ve etiketi. Gun: yerel 0/6/12/18; Ay: haftada bir; Yil: 3 ayda bir. */
private fun xMarks(range: HistRange, b: HistBuckets?, tz: TimeZone, now: Long): List<Pair<Float, String>> {
    if (range == HistRange.DAY || b == null) {
        val t0 = now - 86_400_000L
        val c = Calendar.getInstance(tz).apply {
            timeInMillis = t0; set(Calendar.MINUTE, 0); set(Calendar.SECOND, 0); set(Calendar.MILLISECOND, 0)
        }
        val out = mutableListOf<Pair<Float, String>>()
        while (c.timeInMillis <= now) {
            val h = c.get(Calendar.HOUR_OF_DAY)
            if (c.timeInMillis > t0 && h % 6 == 0) out += (c.timeInMillis - t0).toFloat() / 86_400_000L to h.toString()
            c.add(Calendar.HOUR_OF_DAY, 1)
        }
        return out
    }
    val every = if (range == HistRange.YEAR) 3 else 7
    return (0 until b.count).filter { (b.count - 1 - it) % every == 0 }.map { i ->
        (i + 0.5f) / b.count to fmt(if (range == HistRange.YEAR) "LLL" else "dd", tz, b.starts[i])
    }
}
