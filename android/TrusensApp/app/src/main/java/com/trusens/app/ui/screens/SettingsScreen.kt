package com.trusens.app.ui.screens

import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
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
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.filled.KeyboardArrowRight
import androidx.compose.foundation.text.selection.SelectionContainer
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.CircularProgressIndicator
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Slider
import androidx.compose.material3.SliderDefaults
import androidx.compose.material3.Switch
import androidx.compose.material3.SwitchDefaults
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableFloatStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.unit.dp
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import com.trusens.app.ble.BleConn
import com.trusens.app.data.AppViewModel
import com.trusens.app.data.PinPrompt
import com.trusens.app.model.Link
import com.trusens.app.model.Product
import com.trusens.app.ui.components.InfoRow
import com.trusens.app.remote.ShareCode
import com.trusens.app.ui.Routes
import com.trusens.app.ui.components.AssetImage
import com.trusens.app.ui.components.Banner
import com.trusens.app.ui.components.TsCard
import com.trusens.app.ui.components.TsTopBar
import com.trusens.app.ui.theme.TsColor

@Composable
fun SettingsScreen(vm: AppViewModel, onBack: () -> Unit, onNavigate: (String) -> Unit, onRemoved: () -> Unit) {
    val dev by vm.current.collectAsStateWithLifecycle()
    val st by vm.state.collectAsStateWithLifecycle()
    val remote by vm.remote.collectAsStateWithLifecycle()
    var alarm by remember { mutableFloatStateOf(vm.aqiAlarm.toFloat()) }
    val conn by vm.ble.connection.collectAsStateWithLifecycle()
    val waiting by vm.remoteWaiting.collectAsStateWithLifecycle()
    var askPin by remember { mutableStateOf(false) }
    var askReset by remember { mutableStateOf(false) }
    var pinBusy by remember { mutableStateOf(false) }
    var pinErr by remember { mutableStateOf<String?>(null) }
    var askRemove by remember { mutableStateOf(false) }
    var showShare by remember { mutableStateOf(false) }
    var share by remember { mutableStateOf<ShareCode?>(null) }
    var shareErr by remember { mutableStateOf<String?>(null) }
    val d = dev ?: return

    Column(Modifier.fillMaxSize().navigationBarsPadding()) {
        TsTopBar("Ayarlar", onBack = onBack)
        Column(Modifier.verticalScroll(rememberScrollState()).padding(20.dp), verticalArrangement = Arrangement.spacedBy(12.dp)) {
            TsCard {
                Text(d.name, style = MaterialTheme.typography.titleMedium)
                Text(Product.KIND, style = MaterialTheme.typography.bodySmall)
                Spacer(Modifier.height(6.dp))
                InfoRow("Model", Product.MODEL)
                InfoRow("Seri no", if (d.link == Link.DEMO) "DEMO" else remote?.serial ?: "--")
                if (d.bleAddress != null) InfoRow("Bluetooth", d.bleAddress)
            }
            if (d.link != Link.DEMO) {
                TsCard {
                    if (d.serverId != null && remote != null && !waiting) {
                        Text("Uzaktan erişim açık", style = MaterialTheme.typography.titleMedium)
                        Text("Cihaz kimliği: ${d.serverId}", style = MaterialTheme.typography.bodySmall)
                    } else {
                        Text("Uzaktan erişim hazır değil", style = MaterialTheme.typography.titleMedium)
                        Text("Cihazın yanında PIN'i girdikten ve cihaz WiFi'a bağlandıktan sonra kendiliğinden açılır.",
                            style = MaterialTheme.typography.bodySmall)
                    }
                }
            }
            NavRow("WiFi ağını değiştir", "wifi") { onNavigate(Routes.WIFI) }
            if (d.bleAddress != null) {
                val near = conn == BleConn.READY
                NavRow("PIN'i değiştir", "pin") { if (near) { pinErr = null; askPin = true } else vm.pinNeedsBluetooth() }
                NavRow("PIN'i sıfırla", "pinreset") { if (near) { pinErr = null; askReset = true } else vm.pinNeedsBluetooth() }
            }
            TsCard {
                Row(verticalAlignment = Alignment.CenterVertically) {
                    AssetImage("notification.svg", Modifier.size(22.dp))
                    Spacer(Modifier.width(10.dp))
                    Text("Hava kalitesi bildirimi", style = MaterialTheme.typography.titleMedium)
                }
                Text("AQI ${alarm.toInt()} değerini geçince bildirim gelir.", style = MaterialTheme.typography.bodySmall)
                Slider(
                    value = alarm, onValueChange = { alarm = it }, onValueChangeFinished = { vm.aqiAlarm = alarm.toInt() },
                    valueRange = 50f..200f, steps = 14,
                    colors = SliderDefaults.colors(thumbColor = TsColor.MintDark, activeTrackColor = TsColor.MintDark),
                )
                Text("Bildirim gönderimi henüz hazır değil; eşik şimdiden sunucuya kaydedilir.", style = MaterialTheme.typography.labelSmall)
            }
            NavRow("Cihazı paylaş (QR)", "share") {
                showShare = true; share = null; shareErr = null
                vm.createShare { c, e -> share = c; shareErr = e }
            }
            NavRow("Tanılama", "diag") { onNavigate(Routes.DIAG) }
            if (d.link != Link.DEMO) {
                TsCard(Modifier.fillMaxWidth(), onClick = { askRemove = true }) {
                    Row(verticalAlignment = Alignment.CenterVertically) {
                        AssetImage("remove_icon.svg", Modifier.size(24.dp))
                        Spacer(Modifier.width(10.dp))
                        Text("Cihazı bu telefondan kaldır", color = TsColor.Red)
                    }
                }
            }
        }
    }

    if (showShare) AlertDialog(
        onDismissRequest = { showShare = false },
        title = { Text("Cihazı paylaş") },
        text = {
            Column(horizontalAlignment = Alignment.CenterHorizontally) {
                val c = share
                when {
                    shareErr != null -> Banner(shareErr!!, TsColor.AqiBad)
                    c == null -> CircularProgressIndicator(color = TsColor.MintDark)
                    else -> {
                        Text("Diğer telefonda TruSens > Davet koduyla ekle > QR kodu okut.", style = MaterialTheme.typography.bodySmall)
                        Spacer(Modifier.height(12.dp))
                        QrImage(c.code, Modifier.size(220.dp))
                        Spacer(Modifier.height(8.dp))
                        SelectionContainer { Text(c.code, style = MaterialTheme.typography.bodyMedium) }
                        Spacer(Modifier.height(4.dp))
                        Text("24 saat geçerli, tek kullanımlık.", style = MaterialTheme.typography.labelSmall)
                    }
                }
            }
        },
        confirmButton = { TextButton(onClick = { showShare = false }) { Text("Tamam") } },
    )
    if (askPin) PinDialog(
        PinPrompt(d, setNew = true, adding = false, busy = pinBusy, error = pinErr),
        title = "PIN'i değiştir",
        info = "Diğer telefonlar yeni PIN'i cihazın yanında girene kadar cihaza ulaşamaz.",
        onSubmit = { pin ->
            pinBusy = true; pinErr = null
            vm.changePin(pin) { err -> pinBusy = false; pinErr = err; if (err == null) askPin = false }
        },
        onDismiss = { if (!pinBusy) askPin = false },
    )
    if (askReset) AlertDialog(
        onDismissRequest = { if (!pinBusy) askReset = false },
        title = { Text("PIN sıfırlansın mı?") },
        text = {
            Column {
                Text("Cihaz sahipsiz kalır: bütün telefonların erişimi biter, yanındaki ilk telefon yeni PIN belirleyebilir. WiFi ayarı değişmez.")
                pinErr?.let { Spacer(Modifier.height(8.dp)); Banner(it, TsColor.AqiBad) }
            }
        },
        confirmButton = {
            TextButton(enabled = !pinBusy, onClick = {
                pinBusy = true; pinErr = null
                vm.resetPin { err -> pinBusy = false; pinErr = err; if (err == null) { askReset = false; onRemoved() } }
            }) { Text("Sıfırla", color = TsColor.Red) }
        },
        dismissButton = { TextButton(enabled = !pinBusy, onClick = { askReset = false }) { Text("Vazgeç") } },
    )
    if (askRemove) AlertDialog(
        onDismissRequest = { askRemove = false },
        title = { Text("Cihaz kaldırılsın mı?") },
        text = { Text("Tekrar eklemek için cihazın yanında PIN'i girmen gerekir. Cihazın PIN'i ve diğer telefonlar değişmez.") },
        confirmButton = { TextButton(onClick = { askRemove = false; vm.removeDevice(d.id); onRemoved() }) { Text("Kaldır", color = TsColor.Red) } },
        dismissButton = { TextButton(onClick = { askRemove = false }) { Text("Vazgeç") } },
    )
}

@Composable
private fun NavRow(label: String, key: String, onClick: () -> Unit) {
    TsCard(Modifier.fillMaxWidth(), onClick = onClick) {
        Row(verticalAlignment = Alignment.CenterVertically) {
            Text(label, style = MaterialTheme.typography.titleMedium, modifier = Modifier.weight(1f))
            Icon(Icons.AutoMirrored.Filled.KeyboardArrowRight, null, tint = TsColor.Grey)
        }
    }
}
