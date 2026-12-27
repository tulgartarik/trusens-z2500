package com.trusens.app.ui.screens

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.navigationBarsPadding
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.lazy.grid.GridCells
import androidx.compose.foundation.lazy.grid.LazyVerticalGrid
import androidx.compose.foundation.lazy.grid.items
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableLongStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.unit.dp
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import com.trusens.app.data.AppViewModel
import com.trusens.app.ui.components.TsCard
import com.trusens.app.ui.components.TsTopBar
import com.trusens.app.ui.components.aqiLabel
import com.trusens.app.ui.theme.TsColor
import kotlinx.coroutines.delay

private data class Cell(val label: String, val value: String, val unit: String, val color: Color = TsColor.GreyDark, val note: String = "")

@Composable
fun SensorsScreen(vm: AppViewModel, onBack: () -> Unit) {
    val s by vm.sensor.collectAsStateWithLifecycle()
    var now by remember { mutableLongStateOf(System.currentTimeMillis()) }
    LaunchedEffect(Unit) { while (true) { delay(1000); now = System.currentTimeMillis() } }

    fun v(x: Int?) = x?.toString() ?: "--"
    val cells = listOf(
        Cell("Hava kalitesi (AQI)", v(s?.aqi), "", s?.aqi?.let { TsColor.aqi(it) } ?: TsColor.Grey, aqiLabel(s?.aqi)),
        Cell("PM2.5", v(s?.pm25), "µg/m³"),
        Cell("PM10", v(s?.pm10), "µg/m³"),
        Cell("PM1", v(s?.pm1), "µg/m³"),
        Cell("VOC", v(s?.voc), ""),
        Cell("Sıcaklık", s?.tempC?.let { "%.1f".format(it) } ?: "--", "°C"),
        Cell("Nem", v(s?.humidity), "%"),
    )
    Column(Modifier.fillMaxSize().navigationBarsPadding()) {
        TsTopBar("Sensörler", onBack = onBack)
        val age = s?.let { (now - it.receivedAtMs) / 1000 }
        Text(
            if (age == null) "SensorPod verisi bekleniyor" else "Son paket ${age} sn önce · sayaç ${s?.count}",
            style = MaterialTheme.typography.bodySmall,
            modifier = Modifier.padding(horizontal = 20.dp),
        )
        Spacer(Modifier.height(12.dp))
        LazyVerticalGrid(
            GridCells.Fixed(2),
            Modifier.padding(horizontal = 16.dp),
            horizontalArrangement = Arrangement.spacedBy(12.dp),
            verticalArrangement = Arrangement.spacedBy(12.dp),
        ) {
            items(cells) { c ->
                TsCard {
                    Text(c.label, style = MaterialTheme.typography.bodySmall)
                    Spacer(Modifier.height(8.dp))
                    Row(verticalAlignment = Alignment.Bottom) {
                        Text(c.value, style = MaterialTheme.typography.headlineLarge, color = c.color)
                        Spacer(Modifier.width(4.dp))
                        Text(c.unit, style = MaterialTheme.typography.bodySmall, modifier = Modifier.padding(bottom = 6.dp))
                    }
                    if (c.note.isNotEmpty()) Text(c.note, color = c.color, style = MaterialTheme.typography.bodyMedium)
                }
            }
        }
    }
}
