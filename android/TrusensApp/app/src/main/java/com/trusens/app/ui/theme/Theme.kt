package com.trusens.app.ui.theme

import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Typography
import androidx.compose.material3.lightColorScheme
import androidx.compose.runtime.Composable
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.sp

/** Orijinal TruSens uygulamasinin renkleri (assets/www/assets SVG'lerinden). */
object TsColor {
    val Mint = Color(0xFF87D6AF)        // vurgu, logo noktasi
    val MintDark = Color(0xFF7AC29E)    // secili ikonlar
    val Teal = Color(0xFF20B2AA)        // sinyal cubuklari, linkler
    val Grey = Color(0xFF7C7C7C)        // ikonlar, ikincil yazi
    val GreyDark = Color(0xFF5E5F5E)    // basliklar
    val GreyLight = Color(0xFFF2F2F2)   // kart zemini
    val Line = Color(0xFFE3E3E3)
    val Red = Color(0xFFD60E59)         // sil / hata
    val Night = Color(0xFF304E64)       // gece modu
    val Sun = Color(0xFFFBCF33)

    // Cihazdaki AQI LED'i ile ayni: 0-50 mavi, 51-100 turuncu, >100 kirmizi
    val AqiGood = Color(0xFF3D8BFD)
    val AqiFair = Color(0xFFF59E0B)
    val AqiBad = Color(0xFFE5484D)

    fun aqi(v: Int): Color = when {
        v <= 50 -> AqiGood
        v <= 100 -> AqiFair
        else -> AqiBad
    }
}

private val scheme = lightColorScheme(
    primary = TsColor.MintDark,
    onPrimary = Color.White,
    primaryContainer = TsColor.Mint.copy(alpha = 0.25f),
    onPrimaryContainer = TsColor.GreyDark,
    secondary = TsColor.Teal,
    onSecondary = Color.White,
    background = Color.White,
    onBackground = TsColor.GreyDark,
    surface = Color.White,
    onSurface = TsColor.GreyDark,
    surfaceVariant = TsColor.GreyLight,
    onSurfaceVariant = TsColor.Grey,
    outline = TsColor.Line,
    error = TsColor.Red,
)

private val typography = Typography(
    headlineLarge = TextStyle(fontSize = 30.sp, fontWeight = FontWeight.Light, color = TsColor.GreyDark),
    headlineMedium = TextStyle(fontSize = 24.sp, fontWeight = FontWeight.Light, color = TsColor.GreyDark),
    titleLarge = TextStyle(fontSize = 20.sp, fontWeight = FontWeight.Normal, color = TsColor.GreyDark),
    titleMedium = TextStyle(fontSize = 16.sp, fontWeight = FontWeight.Medium, color = TsColor.GreyDark),
    bodyLarge = TextStyle(fontSize = 16.sp, color = TsColor.GreyDark),
    bodyMedium = TextStyle(fontSize = 14.sp, color = TsColor.GreyDark),
    bodySmall = TextStyle(fontSize = 12.sp, color = TsColor.Grey),
    labelLarge = TextStyle(fontSize = 14.sp, fontWeight = FontWeight.Medium),
    labelSmall = TextStyle(fontSize = 11.sp, color = TsColor.Grey),
)

@Composable
fun TrusensTheme(content: @Composable () -> Unit) {
    MaterialTheme(colorScheme = scheme, typography = typography, content = content)
}
