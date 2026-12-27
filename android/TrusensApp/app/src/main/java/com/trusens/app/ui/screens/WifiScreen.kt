package com.trusens.app.ui.screens

import android.Manifest
import android.content.BroadcastReceiver
import android.content.Context
import android.content.Intent
import android.content.IntentFilter
import android.content.pm.PackageManager
import android.location.LocationManager
import android.net.wifi.WifiManager
import android.os.Build
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.filled.Lock
import androidx.compose.material3.Icon
import androidx.compose.material3.TextButton
import androidx.compose.runtime.DisposableEffect
import androidx.compose.ui.Alignment
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.platform.LocalContext
import androidx.core.content.ContextCompat
import androidx.core.location.LocationManagerCompat
import com.trusens.app.ui.components.AssetImage

import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.navigationBarsPadding
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.material3.Button
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.CircularProgressIndicator
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.text.input.PasswordVisualTransformation
import androidx.compose.ui.unit.dp
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import com.trusens.app.ble.BleConn
import com.trusens.app.data.AppViewModel
import com.trusens.app.ui.components.Banner
import com.trusens.app.ui.components.TsTopBar
import com.trusens.app.ui.theme.TsColor

@Composable
fun WifiScreen(vm: AppViewModel, onBack: () -> Unit, onDone: () -> Unit) {
    val conn by vm.ble.connection.collectAsStateWithLifecycle()
    Column(Modifier.fillMaxSize().navigationBarsPadding()) {
        TsTopBar("WiFi ayarı", onBack = onBack)
        Column(Modifier.padding(20.dp)) {
            if (conn != BleConn.READY) {
                Banner("WiFi bilgisi yalnız Bluetooth ile, cihazın yanındayken değiştirilebilir.")
            } else {
                Banner("Cihaz yalnız 2,4 GHz ağlara bağlanabilir.")
                Spacer(Modifier.height(12.dp))
                WifiForm(vm, onDone)
            }
        }
    }
}

@Composable
fun WifiForm(vm: AppViewModel, onDone: () -> Unit) {
    var ssid by remember { mutableStateOf("") }
    var pass by remember { mutableStateOf("") }
    var picked by remember { mutableStateOf<String?>(null) }   // listeden secilen ad oldugu gibi gider
    var busy by remember { mutableStateOf(false) }
    var result by remember { mutableStateOf<String?>(null) }
    Column {
        WifiScanList(onPick = { ssid = it; picked = it; pass = "" })
        Spacer(Modifier.height(12.dp))
        OutlinedTextField(ssid, { ssid = it }, Modifier.fillMaxWidth(), label = { Text("Ağ adı (listede yoksa elle yaz)") }, singleLine = true)
        Spacer(Modifier.height(8.dp))
        OutlinedTextField(
            pass, { pass = it }, Modifier.fillMaxWidth(), label = { Text("Şifre") }, singleLine = true,
            visualTransformation = PasswordVisualTransformation(),
            keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Password),
        )
        Spacer(Modifier.height(12.dp))
        Button(
            onClick = {
                busy = true; result = null
                vm.sendWifi(if (ssid == picked) ssid else ssid.trim(), pass) { ok, text ->
                    busy = false; result = text
                    if (ok) onDone()
                }
            },
            enabled = !busy && ssid.isNotBlank(),
            modifier = Modifier.fillMaxWidth().height(52.dp),
            colors = ButtonDefaults.buttonColors(containerColor = TsColor.MintDark),
        ) {
            if (busy) CircularProgressIndicator(Modifier.size(20.dp), color = TsColor.GreyLight, strokeWidth = 2.dp) else Text("Cihaza gönder")
        }
        result?.let { Spacer(Modifier.height(8.dp)); Text(it, style = MaterialTheme.typography.bodySmall) }
    }
}

// ---------------------------------------------------------------- ag taramasi

private data class WifiNet(val ssid: String, val level: Int, val secured: Boolean)

/** Telefonun gordugu 2,4 GHz aglar (ESP8266 5 GHz'i goremez). Ayni ad tek satir, en guclu sinyal. */
@Suppress("DEPRECATION")
private fun wifiNets(wm: WifiManager): List<WifiNet> =
    try {
        wm.scanResults
            .filter { it.frequency in 2400..2500 && !it.SSID.isNullOrBlank() && !it.capabilities.contains("EAP") }
            .groupBy { it.SSID }
            .map { (ssid, l) ->
                val best = l.maxBy { it.level }
                WifiNet(ssid, best.level, best.capabilities.contains("WPA") || best.capabilities.contains("WEP"))
            }
            .sortedByDescending { it.level }
    } catch (e: SecurityException) { emptyList() }

/** getScanResults her surumde konum izni ister; Android 13+ icin yakindaki cihazlar da eklenir. */
private fun wifiScanPermissions(): Array<String> {
    val p = mutableListOf(Manifest.permission.ACCESS_FINE_LOCATION, Manifest.permission.ACCESS_COARSE_LOCATION)
    if (Build.VERSION.SDK_INT >= 33) p += Manifest.permission.NEARBY_WIFI_DEVICES
    return p.toTypedArray()
}

@Composable
private fun WifiScanList(onPick: (String) -> Unit) {
    val ctx = LocalContext.current
    val wm = remember { ctx.applicationContext.getSystemService(Context.WIFI_SERVICE) as WifiManager }
    var granted by remember {
        mutableStateOf(ContextCompat.checkSelfPermission(ctx, Manifest.permission.ACCESS_FINE_LOCATION) == PackageManager.PERMISSION_GRANTED)
    }
    val launcher = rememberLauncherForActivityResult(ActivityResultContracts.RequestMultiplePermissions()) { r ->
        granted = r[Manifest.permission.ACCESS_FINE_LOCATION] == true ||
            ContextCompat.checkSelfPermission(ctx, Manifest.permission.ACCESS_FINE_LOCATION) == PackageManager.PERMISSION_GRANTED
    }
    var nets by remember { mutableStateOf<List<WifiNet>>(emptyList()) }
    var scanning by remember { mutableStateOf(false) }
    var selected by remember { mutableStateOf<String?>(null) }

    @Suppress("DEPRECATION")
    fun scan() {
        nets = wifiNets(wm)            // onceki sonuclar hemen gorunsun
        scanning = wm.startScan()      // Android sik taramayi kisitlar; false ise eldekiler kalir
    }

    DisposableEffect(granted) {
        if (!granted) return@DisposableEffect onDispose { }
        val rx = object : BroadcastReceiver() {
            override fun onReceive(c: Context, i: Intent) { nets = wifiNets(wm); scanning = false }
        }
        ContextCompat.registerReceiver(ctx, rx, IntentFilter(WifiManager.SCAN_RESULTS_AVAILABLE_ACTION), ContextCompat.RECEIVER_EXPORTED)
        scan()
        onDispose { ctx.unregisterReceiver(rx) }
    }

    Column {
        Row(verticalAlignment = Alignment.CenterVertically) {
            Text("Yakındaki ağlar", style = MaterialTheme.typography.titleMedium, modifier = Modifier.weight(1f))
            if (scanning) CircularProgressIndicator(Modifier.size(18.dp), strokeWidth = 2.dp, color = TsColor.MintDark)
            if (granted) TextButton(onClick = { scan() }) { Text("Yenile") }
        }
        when {
            !granted -> {
                Text("Ağları listelemek için konum izni gerekiyor (Android bunu WiFi listesi için ister, konumun kullanılmaz).", style = MaterialTheme.typography.bodySmall)
                TextButton(onClick = { launcher.launch(wifiScanPermissions()) }) { Text("İzin ver") }
            }
            !wifiLocationOn(ctx) -> Banner("Ağları görmek için telefonun Konum ayarı açık olmalı.")
            nets.isEmpty() && !scanning -> Text("2,4 GHz ağ bulunamadı. Yenile ya da adı elle yaz.", style = MaterialTheme.typography.bodySmall)
            else -> Column(Modifier.heightIn(max = 260.dp).verticalScroll(rememberScrollState())) {
                nets.forEach { n ->
                    Row(
                        Modifier.fillMaxWidth().clip(RoundedCornerShape(10.dp))
                            .background(if (selected == n.ssid) TsColor.Mint.copy(alpha = 0.25f) else Color.Transparent)
                            .clickable { selected = n.ssid; onPick(n.ssid) }
                            .padding(horizontal = 8.dp, vertical = 10.dp),
                        verticalAlignment = Alignment.CenterVertically,
                    ) {
                        AssetImage(signalIcon(n.level), Modifier.size(22.dp))
                        Spacer(Modifier.width(10.dp))
                        Text(n.ssid, style = MaterialTheme.typography.bodyLarge, modifier = Modifier.weight(1f))
                        if (n.secured) Icon(Icons.Filled.Lock, "Şifreli", tint = TsColor.Grey, modifier = Modifier.size(16.dp))
                    }
                }
            }
        }
        Text("Cihaz yalnız 2,4 GHz ağlara bağlanır; 5 GHz ağlar listelenmez.", style = MaterialTheme.typography.labelSmall)
    }
}

/** Ag listesi icin telefonun Konum ayari acik olmali. */
private fun wifiLocationOn(ctx: Context): Boolean =
    (ctx.getSystemService(Context.LOCATION_SERVICE) as? LocationManager)
        ?.let { LocationManagerCompat.isLocationEnabled(it) } ?: true

private fun signalIcon(level: Int) = when {
    level >= -55 -> "signal_excel_connected.svg"
    level >= -67 -> "signal_good_connected.svg"
    level >= -78 -> "signal_fair_connected.svg"
    else -> "signal_low_connected.svg"
}
