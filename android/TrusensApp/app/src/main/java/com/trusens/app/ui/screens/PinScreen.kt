package com.trusens.app.ui.screens

import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.Button
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.CircularProgressIndicator
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.text.input.PasswordVisualTransformation
import androidx.compose.ui.unit.dp
import com.trusens.app.ble.TrusensGatt
import com.trusens.app.data.PinPrompt
import com.trusens.app.ui.components.Banner
import com.trusens.app.ui.theme.TsColor

private fun promptText(p: PinPrompt) =
    if (p.setNew) "${p.device.name} için ${TrusensGatt.PIN_LEN} haneli bir PIN belirle. Bu PIN'i bilmeyen telefon cihaza bağlanamaz; unutma, bir yere not et."
    else "${p.device.name} cihazının PIN'ini gir."

/** PIN belirleme (iki kez yazilir) ya da girme. */
@Composable
fun PinForm(p: PinPrompt, info: String = promptText(p), onSubmit: (String) -> Unit) {
    var pin by remember(p.setNew) { mutableStateOf("") }
    var again by remember(p.setNew) { mutableStateOf("") }
    val full = pin.length == TrusensGatt.PIN_LEN
    val mismatch = p.setNew && again.length == TrusensGatt.PIN_LEN && again != pin
    Column {
        Text(info, style = MaterialTheme.typography.bodyLarge)
        Spacer(Modifier.height(12.dp))
        PinField(pin, if (p.setNew) "Yeni PIN" else "PIN", !p.busy) { pin = it }
        if (p.setNew) {
            Spacer(Modifier.height(8.dp))
            PinField(again, "Yeni PIN (tekrar)", !p.busy) { again = it }
        }
        val err = if (mismatch) "İki PIN aynı değil." else p.error
        err?.let { Spacer(Modifier.height(8.dp)); Banner(it, TsColor.AqiBad) }
        Spacer(Modifier.height(12.dp))
        Button(
            onClick = { onSubmit(pin) },
            enabled = !p.busy && full && (!p.setNew || again == pin),
            modifier = Modifier.fillMaxWidth().height(52.dp),
            colors = ButtonDefaults.buttonColors(containerColor = TsColor.MintDark),
        ) {
            if (p.busy) CircularProgressIndicator(Modifier.size(20.dp), color = TsColor.GreyLight, strokeWidth = 2.dp)
            else Text(if (p.setNew) "PIN'i kaydet" else "Bağlan")
        }
        Spacer(Modifier.height(8.dp))
        Text("Telefon eşleşme izni isterse onayla.", style = MaterialTheme.typography.labelSmall)
    }
}

@Composable
private fun PinField(value: String, label: String, enabled: Boolean, onChange: (String) -> Unit) {
    OutlinedTextField(
        value, { v -> onChange(v.filter { it in '0'..'9' }.take(TrusensGatt.PIN_LEN)) },
        Modifier.fillMaxWidth(), label = { Text(label) }, singleLine = true, enabled = enabled,
        visualTransformation = PasswordVisualTransformation(),
        keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.NumberPassword),
    )
}

@Composable
fun PinDialog(
    p: PinPrompt, title: String = if (p.setNew) "PIN belirle" else "PIN gerekli",
    info: String = promptText(p), onSubmit: (String) -> Unit, onDismiss: () -> Unit,
) = AlertDialog(
    onDismissRequest = onDismiss,
    title = { Text(title) },
    text = { PinForm(p, info, onSubmit) },
    confirmButton = {},
    dismissButton = { TextButton(onClick = onDismiss) { Text("Vazgeç") } },
)
