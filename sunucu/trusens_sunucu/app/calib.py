"""Sicaklik ve nem kalibrasyonu. Kayitlar hamdir, duzeltme yalniz verilirken uygulanir."""


def hum_curve(x, p):
    """y = a*x^2 + b*x + c. Ham nem artarken sonuc dusmesin: tepe noktasindan sonra egri sabit kalir."""
    a, b, c = p
    if a:
        top = -b / (2 * a)
        x = min(x, top) if a < 0 else max(x, top)
    return a * x * x + b * x + c


def corrected(field, x, c):
    """field: temp, hum ya da onlarin Min/Max'i"""
    k = field.removesuffix('Min').removesuffix('Max')
    poly = c['humPoly'] if k == 'hum' else None
    if x is None or not (poly or c.get(k)):
        return x
    x = round(hum_curve(x, poly) if poly else x + c[k], 1)
    return min(max(x, 0), 100) if k == 'hum' else x
