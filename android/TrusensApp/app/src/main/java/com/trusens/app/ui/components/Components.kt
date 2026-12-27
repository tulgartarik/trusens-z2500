package com.trusens.app.ui.components

import androidx.compose.foundation.Canvas
import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ColumnScope
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.aspectRatio
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.filled.ArrowBack
import androidx.compose.material3.ExperimentalMaterial3Api
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.material3.TopAppBar
import androidx.compose.material3.TopAppBarDefaults
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.StrokeCap
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.layout.ContentScale
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import coil.compose.AsyncImage
import com.trusens.app.ui.theme.TsColor

/** assets/img altindaki orijinal uygulama gorselleri (SVG ya da PNG). */
@Composable
fun AssetImage(
    name: String,
    modifier: Modifier = Modifier,
    contentDescription: String? = null,
    contentScale: ContentScale = ContentScale.Fit,
) {
    AsyncImage(
        model = "file:///android_asset/img/$name",
        contentDescription = contentDescription,
        modifier = modifier,
        contentScale = contentScale,
    )
}

@OptIn(ExperimentalMaterial3Api::class)
@Composable
fun TsTopBar(title: String, onBack: (() -> Unit)? = null, actions: @Composable () -> Unit = {}) {
    TopAppBar(
        title = { Text(title, style = MaterialTheme.typography.titleLarge) },
        navigationIcon = {
            if (onBack != null) IconButton(onClick = onBack) {
                Icon(Icons.AutoMirrored.Filled.ArrowBack, contentDescription = "Geri", tint = TsColor.Grey)
            }
        },
        actions = { actions() },
        colors = TopAppBarDefaults.topAppBarColors(containerColor = Color.White),
    )
}

@Composable
fun TsCard(modifier: Modifier = Modifier, onClick: (() -> Unit)? = null, content: @Composable ColumnScope.() -> Unit) {
    Column(
        modifier
            .clip(RoundedCornerShape(16.dp))
            .background(TsColor.GreyLight)
            .let { if (onClick != null) it.clickable(onClick = onClick) else it }
            .padding(16.dp),
        content = content,
    )
}

/** Cihaz uzerindeki halkaya benzeyen AQI gostergesi. */
@Composable
fun AqiRing(aqi: Int?, size: Dp = 220.dp) {
    val color = aqi?.let { TsColor.aqi(it) } ?: TsColor.Line
    val sweep = ((aqi ?: 0).coerceIn(0, 200) / 200f) * 300f
    Box(contentAlignment = Alignment.Center, modifier = Modifier.size(size)) {
        Canvas(Modifier.size(size)) {
            val w = 14.dp.toPx()
            val inset = w / 2
            val arcSize = Size(this.size.width - w, this.size.height - w)
            drawArc(TsColor.Line, 120f, 300f, false, Offset(inset, inset), arcSize, style = Stroke(w, cap = StrokeCap.Round))
            drawArc(color, 120f, sweep.coerceAtLeast(2f), false, Offset(inset, inset), arcSize, style = Stroke(w, cap = StrokeCap.Round))
        }
        Column(horizontalAlignment = Alignment.CenterHorizontally) {
            Text(aqi?.toString() ?: "--", fontSize = 64.sp, fontWeight = FontWeight.Light, color = TsColor.GreyDark)
            Text("AQI", style = MaterialTheme.typography.bodySmall)
            Spacer(Modifier.height(4.dp))
            Text(aqiLabel(aqi), color = color, style = MaterialTheme.typography.titleMedium)
        }
    }
}

fun aqiLabel(aqi: Int?): String = when {
    aqi == null -> "Veri bekleniyor"
    aqi <= 50 -> "İyi"
    aqi <= 100 -> "Orta"
    else -> "Kötü"
}

/** Alt bardaki orijinal ikonlu dugme. */
@Composable
fun FooterButton(icon: String, label: String, onClick: () -> Unit, modifier: Modifier = Modifier) {
    Column(
        modifier.clip(RoundedCornerShape(12.dp)).clickable(onClick = onClick).padding(vertical = 8.dp),
        horizontalAlignment = Alignment.CenterHorizontally,
    ) {
        AssetImage(icon, Modifier.size(40.dp), contentDescription = label)
        Spacer(Modifier.height(4.dp))
        Text(label, style = MaterialTheme.typography.labelSmall, textAlign = TextAlign.Center)
    }
}

/** Yuvarlak kontrol dugmesi: secili iken nane yesili. */
@Composable
fun RoundControl(
    label: String,
    selected: Boolean,
    onClick: () -> Unit,
    enabled: Boolean = true,
    size: Dp = 72.dp,
    icon: @Composable () -> Unit,
) {
    Column(horizontalAlignment = Alignment.CenterHorizontally) {
        Box(
            // Dar ekranda yer azsa kuculur ama hep tam daire kalir
            Modifier
                .widthIn(max = size)
                .fillMaxWidth()
                .aspectRatio(1f)
                .clip(CircleShape)
                .background(if (selected) TsColor.Mint else TsColor.GreyLight)
                .clickable(enabled = enabled, onClick = onClick),
            contentAlignment = Alignment.Center,
        ) { icon() }
        Spacer(Modifier.height(6.dp))
        Text(label, style = MaterialTheme.typography.labelSmall, maxLines = 1, softWrap = false, overflow = androidx.compose.ui.text.style.TextOverflow.Ellipsis)
    }
}

@Composable
fun LifeBar(label: String, pct: Int, warnBelow: Int = 10) {
    val c = if (pct <= warnBelow) TsColor.Red else TsColor.MintDark
    Column(Modifier.fillMaxWidth().padding(vertical = 6.dp)) {
        Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.SpaceBetween) {
            Text(label, style = MaterialTheme.typography.bodyLarge)
            Text("%$pct", style = MaterialTheme.typography.bodyLarge, color = c)
        }
        Spacer(Modifier.height(6.dp))
        Box(Modifier.fillMaxWidth().height(8.dp).clip(RoundedCornerShape(4.dp)).background(TsColor.Line)) {
            Box(Modifier.fillMaxWidth(pct.coerceIn(0, 100) / 100f).height(8.dp).clip(RoundedCornerShape(4.dp)).background(c))
        }
    }
}

@Composable
fun InfoRow(label: String, value: String) {
    Row(Modifier.fillMaxWidth().padding(vertical = 6.dp), horizontalArrangement = Arrangement.SpaceBetween) {
        Text(label, style = MaterialTheme.typography.bodyMedium, color = TsColor.Grey)
        Spacer(Modifier.width(12.dp))
        Text(value, style = MaterialTheme.typography.bodyMedium, textAlign = TextAlign.End)
    }
}

@Composable
fun Banner(text: String, color: Color = TsColor.AqiFair, modifier: Modifier = Modifier.fillMaxWidth()) {
    Text(
        text,
        modifier.clip(RoundedCornerShape(12.dp)).background(color.copy(alpha = 0.12f)).padding(12.dp),
        style = MaterialTheme.typography.bodySmall,
        color = TsColor.GreyDark,
    )
}
