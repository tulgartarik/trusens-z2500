package com.trusens.app.ui

import androidx.compose.material3.SnackbarHost
import androidx.compose.material3.SnackbarHostState
import androidx.compose.material3.Scaffold
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.remember
import androidx.compose.ui.Modifier
import androidx.compose.foundation.layout.WindowInsets
import androidx.compose.foundation.layout.padding
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import androidx.lifecycle.viewmodel.compose.viewModel
import androidx.navigation.compose.NavHost
import androidx.navigation.compose.composable
import androidx.navigation.compose.rememberNavController
import com.trusens.app.data.AppViewModel
import com.trusens.app.ui.screens.AddDeviceScreen
import com.trusens.app.ui.screens.DevicesScreen
import com.trusens.app.ui.screens.DiagnosticsScreen
import com.trusens.app.ui.screens.FilterScreen
import com.trusens.app.ui.screens.HistoryScreen
import com.trusens.app.ui.screens.HomeScreen
import com.trusens.app.ui.screens.PinDialog
import com.trusens.app.ui.screens.RedeemScreen
import com.trusens.app.ui.screens.ScheduleScreen
import com.trusens.app.ui.screens.SensorsScreen
import com.trusens.app.ui.screens.SettingsScreen
import com.trusens.app.ui.screens.UpdateScreen
import com.trusens.app.ui.screens.WifiScreen

object Routes {
    const val DEVICES = "devices"
    const val ADD = "add"
    const val HOME = "home"
    const val SENSORS = "sensors"
    const val HISTORY = "history"
    const val FILTER = "filter"
    const val UPDATE = "update"
    const val SETTINGS = "settings"
    const val WIFI = "wifi"
    const val DIAG = "diag"
    const val REDEEM = "redeem"
    const val SCHEDULE = "schedule"
}

@Composable
fun TrusensNav() {
    val vm: AppViewModel = viewModel()
    val nav = rememberNavController()
    val snack = remember { SnackbarHostState() }
    val msg by vm.message.collectAsStateWithLifecycle()
    LaunchedEffect(msg) {
        msg?.let { snack.showSnackbar(it); vm.consumeMessage() }
    }
    val back: () -> Unit = { nav.popBackStack() }
    val prompt by vm.pinPrompt.collectAsStateWithLifecycle()
    prompt?.takeIf { !it.adding }?.let { p -> PinDialog(p, onSubmit = vm::submitPin, onDismiss = vm::cancelPin) }

    Scaffold(
        snackbarHost = { SnackbarHost(snack) },
        contentWindowInsets = WindowInsets(0, 0, 0, 0),
    ) { pad ->
        NavHost(nav, startDestination = Routes.DEVICES, modifier = Modifier.padding(pad)) {
            composable(Routes.DEVICES) {
                DevicesScreen(vm, onOpen = { vm.select(it); nav.navigate(Routes.HOME) }, onAdd = { nav.navigate(Routes.ADD) },
                    onRedeem = { nav.navigate(Routes.REDEEM) })
            }
            composable(Routes.ADD) {
                AddDeviceScreen(vm, onBack = back, onDone = { nav.popBackStack(Routes.DEVICES, false) })
            }
            composable(Routes.HOME) {
                HomeScreen(vm, onBack = back, onNavigate = { nav.navigate(it) })
            }
            composable(Routes.SENSORS) { SensorsScreen(vm, onBack = back) }
            composable(Routes.HISTORY) { HistoryScreen(vm, onBack = back) }
            composable(Routes.FILTER) { FilterScreen(vm, onBack = back) }
            composable(Routes.UPDATE) { UpdateScreen(vm, onBack = back) }
            composable(Routes.SETTINGS) {
                SettingsScreen(vm, onBack = back, onNavigate = { nav.navigate(it) },
                    onRemoved = { nav.popBackStack(Routes.DEVICES, false) })
            }
            composable(Routes.WIFI) { WifiScreen(vm, onBack = back, onDone = back) }
            composable(Routes.DIAG) { DiagnosticsScreen(vm, onBack = back) }
            composable(Routes.SCHEDULE) { ScheduleScreen(vm, onBack = back) }
            composable(Routes.REDEEM) {
                RedeemScreen(vm, onBack = back, onDone = { nav.popBackStack(Routes.DEVICES, false) })
            }
        }
    }
}
