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
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.Switch
import androidx.compose.material3.SwitchDefaults
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.unit.dp
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import com.trusens.app.data.AppViewModel
import com.trusens.app.ui.components.AssetImage
import com.trusens.app.ui.components.Banner
import com.trusens.app.ui.components.LifeBar
import com.trusens.app.ui.components.TsCard
import com.trusens.app.ui.components.TsTopBar
import com.trusens.app.ui.theme.TsColor

@Composable
fun FilterScreen(vm: AppViewModel, onBack: () -> Unit) {
    val st by vm.state.collectAsStateWithLifecycle()
    val fromDevice by vm.stateFromDevice.collectAsStateWithLifecycle()
    var confirm by remember { mutableStateOf<Triple<Boolean, Boolean, Boolean>?>(null) }

    Column(Modifier.fillMaxSize().navigationBarsPadding()) {
        TsTopBar("Filtreler", onBack = onBack)
        Column(Modifier.verticalScroll(rememberScrollState()).padding(20.dp), verticalArrangement = Arrangement.spacedBy(16.dp)) {
            if (!fromDevice) Banner("Ömür bilgisi cihazdan henüz gelmiyor.")
            AssetImage("filter.svg", Modifier.size(96.dp).align(Alignment.CenterHorizontally))
            Text(
                "Filtre ömrü sabit saatle değil, fan hızı ve havadaki toz miktarıyla birlikte hesaplanır.",
                style = MaterialTheme.typography.bodySmall,
            )
            TsCard {
                LifeBar("Karbon ön filtre", st.carbonPct)
                LifeBar("HEPA filtre", st.hepaPct)
                LifeBar("UV lamba", st.uvPct)
                if (st.uvExpired) Text("UV lamba ömrü doldu, lamba açılmıyor.", color = TsColor.Red, style = MaterialTheme.typography.bodySmall)
            }
            Text("Filtreyi değiştirdiysen sayacı sıfırla:", style = MaterialTheme.typography.bodyMedium)
            Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                OutlinedButton(onClick = { confirm = Triple(true, false, false) }, Modifier.weight(1f)) { Text("Karbon") }
                OutlinedButton(onClick = { confirm = Triple(false, true, false) }, Modifier.weight(1f)) { Text("HEPA") }
                OutlinedButton(onClick = { confirm = Triple(false, false, true) }, Modifier.weight(1f)) { Text("UV") }
            }
            Spacer(Modifier.height(8.dp))
        }
    }

    confirm?.let { (c, h, u) ->
        val name = when { c -> "karbon filtre"; h -> "HEPA filtre"; else -> "UV lamba" }
        AlertDialog(
            onDismissRequest = { confirm = null },
            title = { Text("Sayaç sıfırlansın mı?") },
            text = { Text("Yeni $name taktıysan sayaç %100'e döner.") },
            confirmButton = { TextButton(onClick = { vm.resetFilter(c, h, u); confirm = null }) { Text("Sıfırla") } },
            dismissButton = { TextButton(onClick = { confirm = null }) { Text("Vazgeç") } },
        )
    }
}
