package com.trusens.app.ui.screens

import android.Manifest
import android.content.Context
import android.content.Intent
import android.location.LocationManager
import android.provider.Settings
import android.content.pm.PackageManager
import android.os.Build
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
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
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.material3.Button
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.CircularProgressIndicator
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.layout.ContentScale
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.unit.dp
import androidx.core.content.ContextCompat
import androidx.core.location.LocationManagerCompat
import androidx.lifecycle.compose.LifecycleResumeEffect
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import com.trusens.app.ble.ScannedDevice
import com.trusens.app.data.AppViewModel
import com.trusens.app.ui.components.AssetImage
import com.trusens.app.ui.components.Banner
import com.trusens.app.ui.components.TsCard
import com.trusens.app.ui.components.TsTopBar
import com.trusens.app.ui.theme.TsColor

fun blePermissions(): Array<String> =
    if (Build.VERSION.SDK_INT >= 31) arrayOf(Manifest.permission.BLUETOOTH_SCAN, Manifest.permission.BLUETOOTH_CONNECT)
    else arrayOf(Manifest.permission.ACCESS_FINE_LOCATION)

/** Android 11 ve oncesinde BLE taramasi icin telefonun Konum ayari acik olmali. */
fun locationOn(ctx: Context): Boolean =
    Build.VERSION.SDK_INT >= 31 ||
        (ctx.getSystemService(Context.LOCATION_SERVICE) as? LocationManager)
            ?.let { LocationManagerCompat.isLocationEnabled(it) } ?: true

private enum class Step { SCAN, CONNECTING, WIFI }   // PIN, CONNECTING sirasinda sorulur

@Composable
fun AddDeviceScreen(vm: AppViewModel, onBack: () -> Unit, onDone: () -> Unit) {
    val ctx = LocalContext.current
    var granted by remember {
        mutableStateOf(blePermissions().all { ContextCompat.checkSelfPermission(ctx, it) == PackageManager.PERMISSION_GRANTED })
    }
    val launcher = rememberLauncherForActivityResult(ActivityResultContracts.RequestMultiplePermissions()) { r ->
        granted = r.values.all { it }
    }
    var step by remember { mutableStateOf(Step.SCAN) }
    var chosen by remember { mutableStateOf<ScannedDevice?>(null) }
    val results by vm.ble.scanResults.collectAsStateWithLifecycle()
    val scanning by vm.ble.scanning.collectAsStateWithLifecycle()
    val prompt by vm.pinPrompt.collectAsStateWithLifecycle()
    var error by remember { mutableStateOf<String?>(null) }

    var locOn by remember { mutableStateOf(locationOn(ctx)) }
    LifecycleResumeEffect(Unit) {
        locOn = locationOn(ctx)
        onPauseOrDispose { }
    }
    LaunchedEffect(granted, locOn) { if (granted && locOn && vm.ble.isBluetoothOn) vm.ble.startScan() }
    DisposableEffect(Unit) {
        onDispose {
            vm.ble.stopScan()
            if (vm.pinPrompt.value?.adding == true) vm.cancelPin()
        }
    }

    Column(Modifier.fillMaxSize().navigationBarsPadding()) {
        TsTopBar("Cihaz ekle", onBack = onBack)
        Column(Modifier.padding(horizontal = 20.dp).weight(1f)) {
            when {
                !granted -> {
                    AssetImage("bg_setup.jpg", Modifier.fillMaxWidth().height(260.dp), contentScale = ContentScale.Crop)
                    Spacer(Modifier.height(16.dp))
                    Text("Cihazı bulmak için Bluetooth izni gerekiyor.", style = MaterialTheme.typography.bodyLarge)
                    Spacer(Modifier.height(16.dp))
                    Button(onClick = { launcher.launch(blePermissions()) }, colors = ButtonDefaults.buttonColors(containerColor = TsColor.MintDark)) {
                        Text("İzin ver")
                    }
                }
                !vm.ble.isBluetoothOn -> Banner("Telefonun Bluetooth'u kapalı. Açıp bu ekrana geri dön.")
                !locOn -> {
                    Banner("Bu Android sürümünde cihazı bulmak için telefonun Konum ayarı açık olmalı. Konum bilgin kullanılmaz.")
                    Spacer(Modifier.height(12.dp))
                    Button(
                        onClick = { ctx.startActivity(Intent(Settings.ACTION_LOCATION_SOURCE_SETTINGS)) },
                        colors = ButtonDefaults.buttonColors(containerColor = TsColor.MintDark),
                    ) { Text("Konumu aç") }
                }
                step == Step.SCAN -> {
                    Text("Cihazın yanında ol. Listede \"Trusens-XXXXXX\" adını seç.", style = MaterialTheme.typography.bodyMedium)
                    error?.let { Spacer(Modifier.height(12.dp)); Banner(it, TsColor.AqiBad) }
                    Spacer(Modifier.height(12.dp))
                    Row(verticalAlignment = Alignment.CenterVertically) {
                        if (scanning) CircularProgressIndicator(Modifier.size(18.dp), strokeWidth = 2.dp, color = TsColor.MintDark)
                        Spacer(Modifier.width(8.dp))
                        Text(if (scanning) "Aranıyor..." else "Arama durdu", style = MaterialTheme.typography.bodySmall)
                        Spacer(Modifier.weight(1f))
                        OutlinedButton(onClick = { vm.ble.stopScan(); vm.ble.startScan() }) { Text("Yeniden ara") }
                    }
                    Spacer(Modifier.height(12.dp))
                    LazyColumn(verticalArrangement = Arrangement.spacedBy(10.dp)) {
                        items(results, key = { it.address }) { d ->
                            TsCard(Modifier.fillMaxWidth(), onClick = {
                                vm.ble.stopScan()
                                chosen = d
                                step = Step.CONNECTING
                                error = null
                                vm.addDevice(d.address, d.name) { err ->
                                    when {
                                        err != null -> { error = err; step = Step.SCAN; vm.ble.startScan() }
                                        // WiFi'i zaten kurulu cihaza eklenen telefon
                                        vm.ble.status.value?.wifiOk == true -> onDone()
                                        else -> step = Step.WIFI
                                    }
                                }
                            }) {
                                Row(verticalAlignment = Alignment.CenterVertically) {
                                    AssetImage("purifier_logo.svg", Modifier.size(40.dp))
                                    Spacer(Modifier.width(12.dp))
                                    Column(Modifier.weight(1f)) {
                                        Text(d.name, style = MaterialTheme.typography.titleMedium)
                                        Text(d.address, style = MaterialTheme.typography.bodySmall)
                                    }
                                    Text("${d.rssi} dBm", style = MaterialTheme.typography.bodySmall)
                                }
                            }
                        }
                    }
                }
                step == Step.CONNECTING && prompt?.adding == true -> PinForm(prompt!!, onSubmit = vm::submitPin)
                step == Step.CONNECTING -> {
                    Spacer(Modifier.height(48.dp))
                    CircularProgressIndicator(Modifier.align(Alignment.CenterHorizontally), color = TsColor.MintDark)
                    Spacer(Modifier.height(16.dp))
                    Text("${chosen?.name ?: ""} cihazına bağlanılıyor...", Modifier.align(Alignment.CenterHorizontally))
                }
                step == Step.WIFI -> {
                    Text("Cihaz artık senin. Uzaktan erişim için ev WiFi'ını tanıt.", style = MaterialTheme.typography.bodyLarge)
                    Spacer(Modifier.height(8.dp))
                    Banner("Cihaz yalnız 2,4 GHz ağlara bağlanabilir.")
                    Spacer(Modifier.height(12.dp))
                    WifiForm(vm, onDone = onDone)
                    Spacer(Modifier.height(8.dp))
                    OutlinedButton(onClick = onDone, Modifier.fillMaxWidth()) { Text("Şimdilik geç") }
                }
            }
        }
    }
}
