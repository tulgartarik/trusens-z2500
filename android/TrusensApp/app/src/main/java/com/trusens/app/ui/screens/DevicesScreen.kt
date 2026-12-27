package com.trusens.app.ui.screens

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
import androidx.compose.foundation.layout.statusBarsPadding
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.material3.Button
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.unit.dp
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import com.trusens.app.data.AppViewModel
import com.trusens.app.model.Device
import com.trusens.app.model.Link
import com.trusens.app.ui.components.AssetImage
import com.trusens.app.ui.components.TsCard
import com.trusens.app.ui.theme.TsColor

@Composable
fun DevicesScreen(vm: AppViewModel, onOpen: (Device) -> Unit, onAdd: () -> Unit, onRedeem: () -> Unit) {
    val devices by vm.devices.collectAsStateWithLifecycle()
    Column(Modifier.fillMaxSize().statusBarsPadding().navigationBarsPadding().padding(horizontal = 20.dp)) {
        Spacer(Modifier.height(24.dp))
        AssetImage("trusens_smartech.svg", Modifier.width(180.dp).height(64.dp).align(Alignment.CenterHorizontally), "TruSens")
        Spacer(Modifier.height(24.dp))
        Text("Cihazlarım", style = MaterialTheme.typography.headlineMedium)
        Spacer(Modifier.height(12.dp))
        LazyColumn(Modifier.weight(1f), verticalArrangement = Arrangement.spacedBy(12.dp)) {
            items(devices, key = { it.id }) { d -> DeviceRow(d) { onOpen(d) } }
        }
        Button(
            onClick = onAdd,
            modifier = Modifier.fillMaxWidth().height(52.dp),
            colors = ButtonDefaults.buttonColors(containerColor = TsColor.MintDark),
        ) {
            Text("Cihaz ekle")
        }
        Spacer(Modifier.height(8.dp))
        OutlinedButton(onClick = onRedeem, modifier = Modifier.fillMaxWidth().height(48.dp)) {
            Text("Davet koduyla ekle", color = TsColor.GreyDark)
        }
        Spacer(Modifier.height(16.dp))
    }
}

@Composable
private fun DeviceRow(d: Device, onClick: () -> Unit) {
    TsCard(Modifier.fillMaxWidth(), onClick = onClick) {
        Row(verticalAlignment = Alignment.CenterVertically) {
            AssetImage("purifier_logo.svg", Modifier.size(48.dp))
            Spacer(Modifier.width(16.dp))
            Column(Modifier.weight(1f)) {
                Text(d.name, style = MaterialTheme.typography.titleMedium)
                Text(
                    when (d.link) {
                        Link.NEAR_BLE -> "Yakında (Bluetooth)"
                        Link.REMOTE -> "Uzakta (internet)"
                        Link.OFFLINE -> if (d.bleAddress == null) "Çevrim dışı" else "Dokun, bağlan"
                        Link.DEMO -> "Sahte verili deneme cihazı"
                    },
                    style = MaterialTheme.typography.bodySmall,
                )
            }
            AssetImage(
                when {
                    d.link == Link.NEAR_BLE -> "icon_bluetooth_green.svg"
                    d.link == Link.REMOTE -> "icon_wifi_green.svg"
                    d.bleAddress == null && d.serverId != null -> "icon_wifi_grey.svg"
                    else -> "icon_bluetooth_grey.svg"
                },
                Modifier.size(width = 64.dp, height = 32.dp),
            )
        }
    }
}
