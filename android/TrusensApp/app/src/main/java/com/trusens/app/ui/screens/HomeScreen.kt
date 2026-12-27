package com.trusens.app.ui.screens

import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.navigationBarsPadding
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.filled.Lock
import androidx.compose.material.icons.filled.LockOpen
import androidx.compose.material.icons.filled.SystemUpdate
import androidx.compose.material3.ExperimentalMaterial3Api
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.ModalBottomSheet
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.alpha
import androidx.compose.ui.draw.clip
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import com.trusens.app.ble.BleConn
import com.trusens.app.model.Link
import com.trusens.app.model.Speed
import com.trusens.app.ui.Routes
import com.trusens.app.data.AppViewModel
import com.trusens.app.ui.components.AqiRing
import com.trusens.app.ui.components.AssetImage
import com.trusens.app.ui.components.Banner
import com.trusens.app.ui.components.FooterButton
import com.trusens.app.ui.components.RoundControl
import com.trusens.app.ui.components.TsTopBar
import com.trusens.app.ui.theme.TsColor

@OptIn(ExperimentalMaterial3Api::class)
@Composable
fun HomeScreen(vm: AppViewModel, onBack: () -> Unit, onNavigate: (String) -> Unit) {
    val dev by vm.current.collectAsStateWithLifecycle()
    val sensor by vm.sensor.collectAsStateWithLifecycle()
    val st by vm.state.collectAsStateWithLifecycle()
    val conn by vm.ble.connection.collectAsStateWithLifecycle()
    val update by vm.update.collectAsStateWithLifecycle()
    val canControl by vm.canControl.collectAsStateWithLifecycle()
    val remote by vm.remote.collectAsStateWithLifecycle()

    val d = dev ?: return
    val online = canControl

    Column(Modifier.fillMaxSize().navigationBarsPadding()) {
        TsTopBar(d.name, onBack = onBack) {
            IconButton(onClick = { onNavigate(Routes.SETTINGS) }) {
                AssetImage("settings_logo.svg", Modifier.size(26.dp), "Ayarlar")
            }
        }
        Column(
            Modifier.weight(1f).verticalScroll(rememberScrollState()).padding(horizontal = 20.dp),
            horizontalAlignment = Alignment.CenterHorizontally,
        ) {
            when {
                d.link == Link.OFFLINE && d.bleAddress != null && conn == BleConn.CONNECTING -> Banner("Bağlanılıyor...", TsColor.Teal)
                d.link == Link.OFFLINE -> Row(verticalAlignment = Alignment.CenterVertically) {
                    Banner(
                        if (d.serverId != null && remote != null) "Cihaz çevrim dışı görünüyor (sunucuya veri göndermiyor)."
                        else "Cihaza bağlı değil. Yanındaysan yeniden dene.",
                        modifier = Modifier.weight(1f),
                    )
                    TextButton(onClick = vm::reconnect) { Text("Bağlan") }
                }
                d.link == Link.REMOTE && !online ->
                    Banner("Uzaktan izleniyor. Cihaz yazılımı uzaktan komutu henüz desteklemiyor; düğmeler yakındayken (Bluetooth) çalışır.", TsColor.Teal)
            }

            // Urun gorseli + AQI halkasi (orijinal ana ekran duzeni)
            Box(contentAlignment = Alignment.Center, modifier = Modifier.padding(top = 8.dp)) {
                AssetImage("z2000.png", Modifier.size(300.dp).alpha(0.18f))
                Box(Modifier.clickable { onNavigate(Routes.SENSORS) }) {
                    AqiRing(sensor?.aqi)
                }
            }

            // Ozet: PM2.5, sicaklik, nem
            Row(Modifier.fillMaxWidth().clickable { onNavigate(Routes.SENSORS) }, horizontalArrangement = Arrangement.SpaceEvenly) {
                MiniValue("PM2.5", sensor?.pm25?.toString() ?: "--", "µg/m³")
                MiniValue("Sıcaklık", sensor?.tempC?.let { "%.1f".format(it) } ?: "--", "°C")
                MiniValue("Nem", sensor?.humidity?.toString() ?: "--", "%")
            }
            Spacer(Modifier.height(20.dp))

            // Kontroller: guc buyuk, digerleri kucuk. Sira: guc, hiz, gece, zamanlayici, UV
            val small = 54.dp
            Row(Modifier.fillMaxWidth(), verticalAlignment = Alignment.Bottom) {
                val cell = Modifier.weight(1f)
                Box(Modifier.weight(1.3f), contentAlignment = Alignment.BottomCenter) {
                    RoundControl("Güç", st.power, onClick = { vm.setPower(!st.power) }, enabled = online && !st.keyLock) {
                        AssetImage("power_white.svg", Modifier.size(34.dp))
                    }
                }
                Box(cell, contentAlignment = Alignment.BottomCenter) {
                    RoundControl(if (st.speed.label.length == 1) "Hız ${st.speed.label}" else st.speed.label, st.power, onClick = { vm.setSpeed(nextSpeed(st.speed)) }, enabled = online && st.power, size = small) {
                        AssetImage(if (st.power) "fan_white.svg" else "fandark.svg", Modifier.size(28.dp))
                    }
                }
                Box(cell, contentAlignment = Alignment.BottomCenter) {
                    RoundControl("Gece", st.night, onClick = { vm.setNight(!st.night) }, enabled = online && st.power, size = small) {
                        AssetImage(if (st.night) "moon_white.svg" else "moon_grey.svg", Modifier.size(24.dp), "Gece modu")
                    }
                }
                // Fiziksel tus gibi: kapali -> 2 -> 4 -> 8 -> 12 -> kapali
                Box(cell, contentAlignment = Alignment.BottomCenter) {
                    RoundControl(if (st.timerHours > 0) "${st.timerHours} sa" else "Zamanlayıcı", st.timerHours > 0,
                        onClick = { vm.setTimer(nextTimer(st.timerHours)) }, enabled = online && st.power, size = small) {
                        AssetImage(if (st.timerHours > 0) "timer_white.svg" else "timer_grey.svg", Modifier.size(26.dp), "Zamanlayıcı")
                    }
                }
                Box(cell, contentAlignment = Alignment.BottomCenter) {
                    RoundControl(if (st.uvExpired) "UV doldu" else "UV", st.uvOn,
                        onClick = { vm.setUv(!st.uvOn) }, enabled = online && st.power && !st.uvExpired, size = small) {
                        AssetImage(if (st.uvOn) "uv_white.svg" else "uv_grey.svg", Modifier.size(24.dp), "UV lamba")
                    }
                }
            }
            Spacer(Modifier.height(12.dp))
            Row(verticalAlignment = Alignment.CenterVertically) {
                // Tus kilidi: yaziya dokununca acilir / kilitlenir
                Row(
                    Modifier.clip(RoundedCornerShape(16.dp))
                        .background(if (st.keyLock) TsColor.Mint.copy(alpha = 0.25f) else TsColor.GreyLight)
                        .clickable(enabled = online) { vm.setLock(!st.keyLock) }
                        .padding(horizontal = 12.dp, vertical = 6.dp),
                    verticalAlignment = Alignment.CenterVertically,
                ) {
                    Icon(if (st.keyLock) Icons.Filled.Lock else Icons.Filled.LockOpen, "Tuş kilidi",
                        tint = if (st.keyLock) TsColor.MintDark else TsColor.Grey, modifier = Modifier.size(18.dp))
                    Spacer(Modifier.width(6.dp))
                    Text(if (st.keyLock) "Tuşlar kilitli" else "Tuşlar açık", style = MaterialTheme.typography.bodySmall)
                }
            }
            Spacer(Modifier.height(16.dp))
        }

        HorizontalDivider(color = TsColor.Line)
        Row(Modifier.fillMaxWidth().background(TsColor.GreyLight.copy(alpha = 0.5f)).padding(horizontal = 8.dp), horizontalArrangement = Arrangement.SpaceEvenly) {
            FooterButton("footer_filter.svg", "Filtre", { onNavigate(Routes.FILTER) }, Modifier.weight(1f))
            FooterButton("footer_history.svg", "Geçmiş", { onNavigate(Routes.HISTORY) }, Modifier.weight(1f))
            FooterButton("footer_schedule.svg", "Program", { onNavigate(Routes.SCHEDULE) }, Modifier.weight(1f))
            Box(Modifier.weight(1f)) {
                Column(
                    Modifier.fillMaxWidth().clip(RoundedCornerShape(12.dp)).clickable { onNavigate(Routes.UPDATE) }.padding(vertical = 8.dp),
                    horizontalAlignment = Alignment.CenterHorizontally,
                ) {
                    Box {
                        Icon(Icons.Filled.SystemUpdate, "Güncelleme", tint = TsColor.Grey, modifier = Modifier.size(40.dp).padding(4.dp))
                        if (update != null) Box(Modifier.size(12.dp).clip(RoundedCornerShape(6.dp)).background(TsColor.Red).align(Alignment.TopEnd))
                    }
                    Spacer(Modifier.height(4.dp))
                    Text("Güncelleme", style = MaterialTheme.typography.labelSmall)
                }
            }
        }
    }
}

@Composable
private fun MiniValue(label: String, value: String, unit: String) {
    Column(horizontalAlignment = Alignment.CenterHorizontally) {
        Row(verticalAlignment = Alignment.Bottom) {
            Text(value, style = MaterialTheme.typography.headlineMedium)
            Spacer(Modifier.width(2.dp))
            Text(unit, style = MaterialTheme.typography.bodySmall, modifier = Modifier.padding(bottom = 4.dp))
        }
        Text(label, style = MaterialTheme.typography.bodySmall)
    }
}

@Composable
private fun Choice(label: String, selected: Boolean, onClick: () -> Unit) {
    Row(
        Modifier.fillMaxWidth().clip(RoundedCornerShape(12.dp)).clickable(onClick = onClick)
            .background(if (selected) TsColor.Mint.copy(alpha = 0.25f) else androidx.compose.ui.graphics.Color.Transparent)
            .padding(horizontal = 12.dp, vertical = 14.dp),
        verticalAlignment = Alignment.CenterVertically,
    ) {
        Text(label, style = MaterialTheme.typography.bodyLarge, fontWeight = if (selected) FontWeight.SemiBold else FontWeight.Normal, modifier = Modifier.weight(1f))
        if (selected) AssetImage("icon_tick.svg", Modifier.size(24.dp))
    }
}

private fun nextTimer(h: Int) = when (h) { 0 -> 2; 2 -> 4; 4 -> 8; 8 -> 12; else -> 0 }

// Fiziksel hiz tusu gibi: Otomatik -> Fisilti -> 1 -> 2 -> Turbo -> Otomatik
private fun nextSpeed(sp: Speed) = Speed.entries[(sp.ordinal + 1) % Speed.entries.size]
