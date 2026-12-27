package com.trusens.app.ui.screens

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.navigationBarsPadding
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.unit.dp
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import com.trusens.app.ble.TrusensGatt
import com.trusens.app.data.AppViewModel
import com.trusens.app.ui.components.InfoRow
import com.trusens.app.ui.components.TsCard
import com.trusens.app.ui.components.TsTopBar

@Composable
fun DiagnosticsScreen(vm: AppViewModel, onBack: () -> Unit) {
    val s by vm.status.collectAsStateWithLifecycle()
    val st by vm.state.collectAsStateWithLifecycle()
    val rssi by vm.ble.rssi.collectAsStateWithLifecycle()
    val sensor by vm.sensor.collectAsStateWithLifecycle()
    fun yn(b: Boolean?) = when (b) { null -> "--"; true -> "evet"; false -> "hayır" }
    Column(Modifier.fillMaxSize().navigationBarsPadding()) {
        TsTopBar("Tanılama", onBack = onBack)
        Column(Modifier.verticalScroll(rememberScrollState()).padding(20.dp), verticalArrangement = Arrangement.spacedBy(12.dp)) {
            TsCard {
                Text("Bağlantılar (A003)", style = MaterialTheme.typography.titleMedium)
                InfoRow("ESP canlı", yn(s?.espAlive))
                InfoRow("GD32 görüldü", yn(s?.gdSeen))
                InfoRow("WiFi bağlı", yn(s?.wifiOk))
                InfoRow("Sunucu erişimi", yn(s?.serverOk))
                InfoRow("ESP meşgul (indirme)", yn(s?.espBusy))
                InfoRow("32 kHz kristal", yn(s?.lfXosc))
                InfoRow("Bekleyen komut", yn(s?.ctrlPending))
                InfoRow("Son WiFi sonucu", s?.lastWifiResult?.let { if (it == 0xFF) "yok" else it.toString() } ?: "--")
                InfoRow("Son eşleşme hatası", s?.lastPairError?.toString() ?: "--")
                InfoRow("BLE sinyal", if (rssi == 0) "--" else "$rssi dBm")
            }
            TsCard {
                Text("CC2640", style = MaterialTheme.typography.titleMedium)
                InfoRow("Sürümler (CC / GD / ESP)", s?.let { "${TrusensGatt.versionText(it.ccVer)} / ${TrusensGatt.versionText(it.gdVer)} / ${TrusensGatt.versionText(it.espVer)}" } ?: "--")
                InfoRow("Çalışma süresi", s?.let { "${it.uptimeSec / 3600} sa ${(it.uptimeSec % 3600) / 60} dk ${it.uptimeSec % 60} sn" } ?: "--")
                InfoRow("En az boş heap", s?.let { "${it.minFreeHeap} B" } ?: "--")
                InfoRow("Köprü / uygulama yığını", s?.let { "${it.bridgeStack} / ${it.appStack} B" } ?: "--")
                InfoRow("SensorPod sayaç", sensor?.count?.toString() ?: "--")
            }
            TsCard {
                Text("GD32 durumu (A002)", style = MaterialTheme.typography.titleMedium)
                InfoRow("Geçerli", yn(st.valid))
                InfoRow("Fan PWM", "%${st.fanPwmPct}")
                InfoRow("Son komut kimliği", st.lastCmdId.toString())
                InfoRow("İyon", yn(st.ion))
            }
        }
    }
}
