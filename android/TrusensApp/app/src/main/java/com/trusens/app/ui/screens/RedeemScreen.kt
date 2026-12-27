package com.trusens.app.ui.screens

import android.graphics.Bitmap
import android.graphics.Color as AColor
import androidx.compose.foundation.Image
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.navigationBarsPadding
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.Button
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.CircularProgressIndicator
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.ImageBitmap
import androidx.compose.ui.graphics.asImageBitmap
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.unit.dp
import com.google.mlkit.vision.barcode.common.Barcode
import com.google.mlkit.vision.codescanner.GmsBarcodeScannerOptions
import com.google.mlkit.vision.codescanner.GmsBarcodeScanning
import com.google.zxing.BarcodeFormat
import com.google.zxing.EncodeHintType
import com.google.zxing.qrcode.QRCodeWriter
import com.trusens.app.data.AppViewModel
import com.trusens.app.remote.RemoteConfig
import com.trusens.app.ui.components.Banner
import com.trusens.app.ui.components.TsTopBar
import com.trusens.app.ui.theme.TsColor

/** Davet kodunu QR ile okut ya da elle yaz. */
@Composable
fun RedeemScreen(vm: AppViewModel, onBack: () -> Unit, onDone: () -> Unit) {
    val ctx = LocalContext.current
    var code by remember { mutableStateOf("") }
    var busy by remember { mutableStateOf(false) }
    var error by remember { mutableStateOf<String?>(null) }

    fun submit(c: String) {
        if (c.isBlank() || busy) return
        busy = true; error = null
        vm.redeem(c) { ok, text ->
            busy = false
            if (ok) onDone() else error = text
        }
    }

    Column(Modifier.fillMaxSize().navigationBarsPadding()) {
        TsTopBar("Davet koduyla ekle", onBack = onBack)
        Column(
            Modifier.verticalScroll(rememberScrollState()).padding(20.dp),
            verticalArrangement = Arrangement.spacedBy(12.dp),
        ) {
            Text(
                "Cihazı paylaşan kişinin telefonundaki QR kodu okut ya da kodu yaz.",
                style = MaterialTheme.typography.bodyLarge,
            )
            Button(
                onClick = {
                    val opts = GmsBarcodeScannerOptions.Builder().setBarcodeFormats(Barcode.FORMAT_QR_CODE).build()
                    GmsBarcodeScanning.getClient(ctx, opts).startScan()
                        .addOnSuccessListener { b -> b.rawValue?.let { code = RemoteConfig.cleanCode(it); submit(code) } }
                        .addOnFailureListener { error = "QR okuyucu açılamadı. Kodu elle yazabilirsin." }
                },
                enabled = !busy,
                modifier = Modifier.fillMaxWidth().height(52.dp),
                colors = ButtonDefaults.buttonColors(containerColor = TsColor.MintDark),
            ) { Text("QR kodu okut") }
            OutlinedTextField(
                code, { code = it }, Modifier.fillMaxWidth(),
                label = { Text("Davet kodu") }, singleLine = true, enabled = !busy,
            )
            OutlinedButton(onClick = { submit(code) }, enabled = !busy && code.isNotBlank(), modifier = Modifier.fillMaxWidth()) {
                if (busy) CircularProgressIndicator(Modifier.size(18.dp), strokeWidth = 2.dp, color = TsColor.MintDark)
                else Text("Kodu kullan")
            }
            error?.let { Banner(it, TsColor.AqiBad) }
            Spacer(Modifier.height(4.dp))
            Text("Kod 24 saat geçerlidir ve bir kez kullanılabilir.", style = MaterialTheme.typography.bodySmall)
        }
    }
}

/** Paylasim QR'i: "TRUSENS:<kod>". */
fun qrBitmap(text: String, size: Int = 600): ImageBitmap {
    val m = QRCodeWriter().encode(text, BarcodeFormat.QR_CODE, size, size, mapOf(EncodeHintType.MARGIN to 1))
    val px = IntArray(size * size) { i -> if (m[i % size, i / size]) AColor.BLACK else AColor.WHITE }
    return Bitmap.createBitmap(px, size, size, Bitmap.Config.ARGB_8888).asImageBitmap()
}

@Composable
fun QrImage(text: String, modifier: Modifier = Modifier) {
    val bmp = remember(text) { qrBitmap(RemoteConfig.QR_PREFIX + text) }
    Image(bmp, "QR kod", modifier)
}
