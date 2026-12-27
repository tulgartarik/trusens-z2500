package com.trusens.app.ui.screens

import androidx.compose.foundation.Canvas
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.heightIn
import androidx.compose.material3.OutlinedTextField
import androidx.compose.foundation.gestures.detectDragGestures
import androidx.compose.foundation.gestures.detectTapGestures
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.navigationBarsPadding
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.Button
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.Switch
import androidx.compose.material3.SwitchDefaults
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.geometry.CornerRadius
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.text.drawText
import androidx.compose.ui.text.rememberTextMeasurer
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import com.trusens.app.data.AppViewModel
import com.trusens.app.model.Schedule
import com.trusens.app.model.SlotMode
import com.trusens.app.model.Speed
import androidx.compose.material3.FilterChip
import androidx.compose.material3.FilterChipDefaults
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import com.trusens.app.ui.components.Banner
import com.trusens.app.ui.components.TsCard
import com.trusens.app.ui.components.TsTopBar
import com.trusens.app.ui.theme.TsColor
import kotlin.math.max
import kotlin.math.min

private data class Drag(val d0: Int, val s0: Int, val d1: Int, val s1: Int, val add: Boolean) {
    val days get() = min(d0, d1)..max(d0, d1)
    val slots get() = min(s0, s1)..max(s0, s1)
}

/** Ayari duzenlenen aralik; isNew = surukleyip yeni eklendi. */
private data class Picked(val days: IntRange, val range: IntRange, val isNew: Boolean) {
    val day get() = days.first
}

/**
 * Haftalik program: satirlar gunler, sutunlar saatler (yarim saat adim).
 * Bos yerden surukle = ekle (birakinca hiz/UV paneli acilir), secili yerden surukle = sil.
 * Bloga dokun = hiz/UV degistir, sil, kopyala.
 */
@Composable
fun ScheduleScreen(vm: AppViewModel, onBack: () -> Unit) {
    val saved by vm.schedule.collectAsStateWithLifecycle()
    val savedOn by vm.scheduleOn.collectAsStateWithLifecycle()
    val applied by vm.scheduleApplied.collectAsStateWithLifecycle()
    val savedTz by vm.scheduleTz.collectAsStateWithLifecycle()
    LaunchedEffect(Unit) { vm.loadSchedule() }

    var sched by remember { mutableStateOf(saved) }
    var enabled by remember { mutableStateOf(savedOn) }
    var tz by remember { mutableStateOf(savedTz) }
    var pickTz by remember { mutableStateOf(false) }
    LaunchedEffect(saved, savedOn, savedTz) { sched = saved; enabled = savedOn; tz = savedTz }
    var drag by remember { mutableStateOf<Drag?>(null) }
    var picked by remember { mutableStateOf<Picked?>(null) }
    var busy by remember { mutableStateOf(false) }
    val changed = sched != saved || enabled != savedOn || tz != savedTz

    val measurer = rememberTextMeasurer()
    val labelW = 34.dp
    val headH = 18.dp
    val rowH = 40.dp

    Column(Modifier.fillMaxSize().navigationBarsPadding()) {
        TsTopBar("Haftalık program", onBack = onBack)
        Column(
            Modifier.weight(1f).verticalScroll(rememberScrollState()).padding(horizontal = 12.dp),
            verticalArrangement = Arrangement.spacedBy(12.dp),
        ) {
            TsCard(Modifier.fillMaxWidth()) {
                Row(verticalAlignment = Alignment.CenterVertically) {
                    Column(Modifier.weight(1f)) {
                        Text("Program açık", style = MaterialTheme.typography.titleMedium)
                        Text("Yeşil saatlerde cihaz açılır, bitince kapanır.", style = MaterialTheme.typography.bodySmall)
                    }
                    Switch(enabled, { enabled = it }, colors = SwitchDefaults.colors(checkedTrackColor = TsColor.MintDark))
                }
            }

            TsCard(Modifier.fillMaxWidth(), onClick = { pickTz = true }) {
                Text("Cihazın saat dilimi", style = MaterialTheme.typography.titleMedium)
                Text(tzLabel(tz), style = MaterialTheme.typography.bodyMedium, color = TsColor.MintDark)
                Text("Program cihazın bulunduğu yerin saatine göre çalışır. Değiştirmek için dokun.", style = MaterialTheme.typography.bodySmall)
            }
            if (applied == false && !changed) Banner("Kayıtlı program cihaza henüz ulaşmadı. Cihaz yazılımı güncellenince ve internete bağlanınca alınır.")
            Text(
                "Boş bir yerden parmağını sürükleyerek saat ekle; bırakınca o saatler için fan hızını ve UV lambayı seç. Yeşil bir yerden sürükleyerek sil. Bir bloğa dokunarak ayarını değiştirebilir, silebilir ya da başka günlere kopyalayabilirsin.",
                style = MaterialTheme.typography.bodySmall,
            )

            Canvas(
                Modifier.fillMaxWidth().height(headH + rowH * Schedule.DAYS + 2.dp)
                    .pointerInput(Unit) {
                        fun cell(o: Offset): Pair<Int, Int> {
                            val cw = (size.width - labelW.toPx()) / Schedule.SLOTS
                            val day = ((o.y - headH.toPx()) / rowH.toPx()).toInt().coerceIn(0, Schedule.DAYS - 1)
                            val slot = ((o.x - labelW.toPx()) / cw).toInt().coerceIn(0, Schedule.SLOTS - 1)
                            return day to slot
                        }
                        detectDragGestures(
                            onDragStart = { o ->
                                val (d, s) = cell(o)
                                drag = Drag(d, s, d, s, add = !sched[d, s])
                            },
                            onDrag = { change, _ ->
                                change.consume()
                                val (d, s) = cell(change.position)
                                drag = drag?.copy(d1 = d, s1 = s)
                            },
                            onDragEnd = {
                                drag?.let { g ->
                                    var n = sched
                                    for (d in g.days) n = n.with(d, g.slots, g.add, if (g.add) SlotMode() else null)
                                    sched = n
                                    if (g.add) picked = Picked(g.days, g.slots, isNew = true)
                                }
                                drag = null
                            },
                            onDragCancel = { drag = null },
                        )
                    }
                    .pointerInput(Unit) {
                        detectTapGestures { o ->
                            val cw = (size.width - labelW.toPx()) / Schedule.SLOTS
                            val day = ((o.y - headH.toPx()) / rowH.toPx()).toInt()
                            val slot = ((o.x - labelW.toPx()) / cw).toInt()
                            if (day in 0 until Schedule.DAYS && slot in 0 until Schedule.SLOTS) {
                                sched.blocks(day).firstOrNull { slot in it }?.let { picked = Picked(day..day, it, isNew = false) }
                            }
                        }
                    },
            ) {
                val lw = labelW.toPx(); val hh = headH.toPx(); val rh = rowH.toPx()
                val cw = (size.width - lw) / Schedule.SLOTS
                val gridH = rh * Schedule.DAYS
                val small = TextStyle(fontSize = 10.sp, color = TsColor.Grey)

                // saat basliklari (3 saatte bir) ve dikey cizgiler
                for (h in 0..24) {
                    val x = lw + h * 2 * cw
                    val major = h % 3 == 0
                    drawLine(if (major) TsColor.MintDark.copy(alpha = 0.6f) else TsColor.Line, Offset(x, hh), Offset(x, hh + gridH), strokeWidth = if (major) 1.5f else 1f)
                    if (major) {
                        val t = measurer.measure(h.toString(), small)
                        drawText(t, topLeft = Offset((x - t.size.width / 2f).coerceIn(0f, size.width - t.size.width), 0f))
                    }
                }
                // gun satirlari
                for (d in 0 until Schedule.DAYS) {
                    val y = hh + d * rh
                    if (d % 2 == 1) drawRect(TsColor.GreyLight, Offset(lw, y), Size(size.width - lw, rh))
                    val t = measurer.measure(Schedule.DAY_SHORT[d], TextStyle(fontSize = 12.sp, color = TsColor.GreyDark))
                    drawText(t, topLeft = Offset(0f, y + (rh - t.size.height) / 2))
                    // kayitli bloklar
                    for (b in sched.blocks(d)) {
                        val x0 = lw + b.first * cw; val w = (b.last + 1 - b.first) * cw
                        drawRoundRect(TsColor.Mint.copy(alpha = 0.45f), Offset(x0, y + 3), Size(w, rh - 6), CornerRadius(6f))
                        drawRoundRect(TsColor.MintDark, Offset(x0, y + 3), Size(w, rh - 6), CornerRadius(6f), style = Stroke(1.5f))
                        // ayar (Oto / Fis / H1 / H2 / Tur + UV) ustte, yer varsa saat altta
                        val m = sched.mode(d, b.first)
                        val st = TextStyle(fontSize = 9.sp, color = TsColor.GreyDark)
                        val top = m?.let { measurer.measure(it.short, st.copy(color = if (it.uv) TsColor.Teal else TsColor.GreyDark)) }
                        val time = measurer.measure(Schedule.rangeText(b), st)
                        if (top != null && top.size.width + 6 < w) {
                            val both = time.size.width + 8 < w
                            val ty = if (both) y + rh / 2 - top.size.height else y + (rh - top.size.height) / 2
                            drawText(top, topLeft = Offset(x0 + 3, ty))
                            if (both) drawText(time, topLeft = Offset(x0 + 3, y + rh / 2))
                        } else if (time.size.width + 8 < w) drawText(time, topLeft = Offset(x0 + 4, y + (rh - time.size.height) / 2))
                    }
                }
                // surukleme onizlemesi: ekleme yesil, silme gri
                drag?.let { g ->
                    val x0 = lw + g.slots.first * cw
                    val y0 = hh + g.days.first * rh
                    val w = (g.slots.last + 1 - g.slots.first) * cw
                    val h = (g.days.last + 1 - g.days.first) * rh
                    drawRoundRect(if (g.add) TsColor.MintDark.copy(alpha = 0.55f) else TsColor.Grey.copy(alpha = 0.45f), Offset(x0, y0 + 2), Size(w, h - 4), CornerRadius(6f))
                    val label = measurer.measure(Schedule.rangeText(g.slots), TextStyle(fontSize = 11.sp, color = Color.White))
                    drawText(label, topLeft = Offset((x0 + 4).coerceAtMost(size.width - label.size.width), y0 + 4))
                }
                drawRect(TsColor.MintDark.copy(alpha = 0.6f), Offset(lw, hh), Size(size.width - lw, gridH), style = Stroke(1.5f))
            }

            // ozet
            TsCard(Modifier.fillMaxWidth()) {
                Text("Özet", style = MaterialTheme.typography.titleMedium)
                if (sched.isEmpty) Text("Henüz saat seçilmedi.", style = MaterialTheme.typography.bodySmall)
                for (d in 0 until Schedule.DAYS) {
                    val bl = sched.blocks(d)
                    if (bl.isNotEmpty()) Text(
                        "${Schedule.DAY_LONG[d]}: " + bl.joinToString(", ") { r -> Schedule.rangeText(r) + (sched.mode(d, r.first)?.let { " (${it.long})" } ?: "") },
                        style = MaterialTheme.typography.bodySmall,
                    )
                }
            }
            Banner("Program internet bağlantısıyla çalışır: cihaz sunucuya 5 dakika ulaşamazsa program durur ve cihaz o anki durumunda kalır. Bağlantı gelince bir sonraki açma/kapama saatinden devam eder, kaçan saat sonradan uygulanmaz. Elle açıp kapatırsan da program bir sonraki saatte yeniden devreye girer. Cihazdaki 2/4/8/12 saat zamanlayıcısı internetsiz de çalışır.", TsColor.Teal)
            OutlinedButton(onClick = { sched = Schedule() }, enabled = !sched.isEmpty, modifier = Modifier.fillMaxWidth()) {
                Text("Tümünü temizle", color = TsColor.Red)
            }
            Spacer(Modifier.height(4.dp))
        }
        Button(
            onClick = { busy = true; vm.saveSchedule(sched, enabled, tz) { busy = false } },
            enabled = changed && !busy,
            modifier = Modifier.fillMaxWidth().padding(12.dp).height(52.dp),
            colors = ButtonDefaults.buttonColors(containerColor = TsColor.MintDark),
        ) { Text(if (busy) "Kaydediliyor..." else "Kaydet") }
    }

    if (pickTz) TimeZoneDialog(current = tz, onPick = { tz = it; pickTz = false }, onDismiss = { pickTz = false })

    picked?.let { p ->
        ModeDialog(
            p = p,
            initial = sched.mode(p.day, p.range.first) ?: SlotMode(),
            onApply = { m -> var n = sched; for (d in p.days) n = n.with(d, p.range, true, m); sched = n; picked = null },
            onCopy = { to -> sched = sched.copyDay(p.day, to); picked = null },
            onDelete = { var n = sched; for (d in p.days) n = n.with(d, p.range, false); sched = n; picked = null },
            onDismiss = { picked = null },
        )
    }
}

@OptIn(ExperimentalLayoutApi::class)
@Composable
private fun ModeDialog(
    p: Picked,
    initial: SlotMode,
    onApply: (SlotMode) -> Unit,
    onCopy: (IntRange) -> Unit,
    onDelete: () -> Unit,
    onDismiss: () -> Unit,
) {
    var speed by remember(p) { mutableStateOf(initial.speed) }
    var uv by remember(p) { mutableStateOf(initial.uv) }
    val dayText = if (p.days.first == p.days.last) Schedule.DAY_LONG[p.day]
        else "${Schedule.DAY_LONG[p.days.first]} - ${Schedule.DAY_LONG[p.days.last]}"
    AlertDialog(
        onDismissRequest = onDismiss,
        title = { Text("$dayText, ${Schedule.rangeText(p.range)}") },
        text = {
            Column(verticalArrangement = Arrangement.spacedBy(8.dp)) {
                Text("Fan hızı", style = MaterialTheme.typography.titleSmall)
                FlowRow(horizontalArrangement = Arrangement.spacedBy(6.dp)) {
                    Speed.entries.forEach { sp ->
                        FilterChip(
                            selected = speed == sp,
                            onClick = { speed = sp },
                            label = { Text(if (sp.label.length == 1) "Hız ${sp.label}" else sp.label) },
                            colors = FilterChipDefaults.filterChipColors(selectedContainerColor = TsColor.Mint, selectedLabelColor = Color.White),
                        )
                    }
                }
                Row(verticalAlignment = Alignment.CenterVertically) {
                    Text("UV lamba", style = MaterialTheme.typography.titleSmall, modifier = Modifier.weight(1f))
                    Switch(uv, { uv = it }, colors = SwitchDefaults.colors(checkedTrackColor = TsColor.MintDark))
                }
                if (!p.isNew) {
                    Text("Bu günün tüm programını başka günlere de kopyalayabilirsin.", style = MaterialTheme.typography.bodySmall)
                    TextButton(onClick = { onCopy(0..4) }) { Text("Hafta içine kopyala") }
                    TextButton(onClick = { onCopy(0 until Schedule.DAYS) }) { Text("Tüm günlere kopyala") }
                }
                TextButton(onClick = onDelete) { Text("Bu aralığı sil", color = TsColor.Red) }
            }
        },
        confirmButton = { TextButton(onClick = { onApply(SlotMode(speed, uv)) }) { Text("Tamam") } },
        dismissButton = { TextButton(onClick = onDismiss) { Text("Vazgeç") } },
    )
}

// ---------------------------------------------------------------- saat dilimi

private val COMMON_TZ = listOf(
    "Europe/Istanbul", "Europe/Berlin", "Europe/London", "Europe/Paris", "Europe/Amsterdam",
    "Europe/Moscow", "Asia/Dubai", "Asia/Baku", "America/New_York", "America/Los_Angeles",
)

fun tzLabel(id: String): String {
    val tz = java.util.TimeZone.getTimeZone(id)
    val m = tz.getOffset(System.currentTimeMillis()) / 60_000
    val sign = if (m < 0) "-" else "+"
    val a = kotlin.math.abs(m)
    val off = if (a % 60 == 0) "UTC$sign${a / 60}" else "UTC$sign${a / 60}:%02d".format(a % 60)
    return "${id.substringAfterLast('/').replace('_', ' ')} ($off)"
}

@Composable
private fun TimeZoneDialog(current: String, onPick: (String) -> Unit, onDismiss: () -> Unit) {
    var q by remember { mutableStateOf("") }
    val all = remember {
        val phone = java.util.TimeZone.getDefault().id
        (listOf(phone) + COMMON_TZ + java.util.TimeZone.getAvailableIDs().filter { it.contains('/') && !it.startsWith("Etc") }.sorted()).distinct()
    }
    val list = if (q.isBlank()) all.take(12) else all.filter { it.contains(q.trim(), ignoreCase = true) }.take(40)
    AlertDialog(
        onDismissRequest = onDismiss,
        title = { Text("Cihazın saat dilimi") },
        text = {
            Column {
                OutlinedTextField(q, { q = it }, Modifier.fillMaxWidth(), singleLine = true, label = { Text("Şehir ara (ör. Istanbul)") })
                Spacer(Modifier.height(8.dp))
                Column(Modifier.heightIn(max = 320.dp).verticalScroll(rememberScrollState())) {
                    list.forEach { id ->
                        Text(
                            tzLabel(id),
                            style = MaterialTheme.typography.bodyLarge,
                            color = if (id == current) TsColor.MintDark else TsColor.GreyDark,
                            modifier = Modifier.fillMaxWidth().clickable { onPick(id) }.padding(vertical = 10.dp),
                        )
                    }
                }
            }
        },
        confirmButton = { TextButton(onClick = onDismiss) { Text("Kapat") } },
    )
}
