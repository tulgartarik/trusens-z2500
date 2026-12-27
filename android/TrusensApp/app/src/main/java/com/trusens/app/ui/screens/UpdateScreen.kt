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
import androidx.compose.foundation.layout.width
import androidx.compose.material3.Button
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.CircularProgressIndicator
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.unit.dp
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import com.trusens.app.ble.TrusensGatt
import com.trusens.app.data.AppViewModel
import com.trusens.app.model.UpdateStage
import com.trusens.app.ui.components.AssetImage
import com.trusens.app.ui.components.Banner
import com.trusens.app.ui.components.InfoRow
import com.trusens.app.ui.components.TsCard
import com.trusens.app.ui.components.TsTopBar
import com.trusens.app.ui.theme.TsColor

@Composable
fun UpdateScreen(vm: AppViewModel, onBack: () -> Unit) {
    val status by vm.status.collectAsStateWithLifecycle()
    val up by vm.update.collectAsStateWithLifecycle()
    Column(Modifier.fillMaxSize().navigationBarsPadding()) {
        TsTopBar("Yazılım güncelleme", onBack = onBack)
        Column(Modifier.padding(20.dp), verticalArrangement = Arrangement.spacedBy(16.dp)) {
            TsCard {
                InfoRow("Çalışan sürüm", status?.let { TrusensGatt.releaseText(it.ccVer, it.espVer, it.gdVer) } ?: "--")
            }
            val u = up
            if (u == null) {
                Row(verticalAlignment = Alignment.CenterVertically) {
                    AssetImage("icon_tick.svg", Modifier.size(28.dp))
                    Spacer(Modifier.width(8.dp))
                    Text("Bekleyen güncelleme yok.", style = MaterialTheme.typography.bodyLarge)
                }
                val dev by vm.current.collectAsStateWithLifecycle()
                if (dev?.serverId == null && dev?.link != com.trusens.app.model.Link.DEMO)
                    Banner("Güncellemeler sunucu üzerinden gelir. Bu cihaz için Ayarlar'dan uzaktan erişimi ekle.", TsColor.Teal)
            } else {
                TsCard {
                    Text(if (u.stage == UpdateStage.WAITING_APPROVAL) "Yeni sürüm hazır" else "Güncelleme", style = MaterialTheme.typography.titleMedium)
                    TrusensGatt.releaseText(u.cc, u.esp, u.gd)?.let { InfoRow("Sürüm", it) }
                    Spacer(Modifier.height(8.dp))
                    Text(u.notes, style = MaterialTheme.typography.bodyMedium)
                }
                when (u.stage) {
                    UpdateStage.WAITING_APPROVAL -> {
                        Text("Onay vermeden cihaz bu sürümü indirmez. Kurulum sırasında cihaz birkaç kez yeniden başlar.", style = MaterialTheme.typography.bodySmall)
                        Button(
                            onClick = vm::approveUpdate, modifier = Modifier.fillMaxWidth().height(52.dp),
                            colors = ButtonDefaults.buttonColors(containerColor = TsColor.MintDark),
                        ) { Text("Onayla ve kur") }
                        OutlinedButton(onClick = vm::postponeUpdate, modifier = Modifier.fillMaxWidth()) { Text("24 saat ertele") }
                    }
                    UpdateStage.DONE -> Row(verticalAlignment = Alignment.CenterVertically) {
                        AssetImage("icon_tick.svg", Modifier.size(28.dp)); Spacer(Modifier.width(8.dp)); Text("Güncelleme tamamlandı.")
                    }
                    UpdateStage.FAILED -> Banner("Güncelleme tamamlanmadı. Cihazın bir parçası eski sürümde kaldı, cihaz çalışmaya devam ediyor.", TsColor.AqiBad)
                    UpdateStage.ROLLED_BACK -> Banner("Kurulum başarısız oldu, cihaz önceki sürüme döndü.", TsColor.AqiBad)
                    else -> Row(verticalAlignment = Alignment.CenterVertically) {
                        CircularProgressIndicator(Modifier.size(22.dp), color = TsColor.MintDark, strokeWidth = 2.dp)
                        Spacer(Modifier.width(12.dp))
                        Text(
                            when (u.stage) {
                                UpdateStage.APPROVED -> "Onaylandı, cihaz bekleniyor"
                                UpdateStage.DOWNLOADING -> "İndiriliyor"
                                UpdateStage.INSTALLING_CC -> "Bluetooth modülü kuruluyor"
                                UpdateStage.INSTALLING_GD -> "Ana kart kuruluyor"
                                else -> ""
                            },
                        )
                    }
                }
            }
        }
    }
}
