#!/usr/bin/env python3
"""
yayinla.py - Trusens'in tek yayin araci (ana surum): tek surum numarasi, tek dosya.

Ilk kurulum (bir kez), uc proje derlendikten sonra:
  1. kablo_hazirla.bat  v1.1.1'in kablo dosyalarini ve ayni yazilimlarin
                        sunucu paketini kablo_v1.1.1 klasorune yazar.
  2. ilk_yayin.bat      o paketi bosaltilmis sunucuya taban surum olarak yukler.

Sonraki surumler: degisen projeleri derle, yayinla.bat'a cift tikla.
  - Son yayinla karsilastirip hangi islemcinin degistigini kendisi bulur.
  - Surum: v<CC2640>.<ESP>.<GD32>, ornek v1.2.3.
  - Uc yazilimi, imzali manifesti ve notu trusens_v1.2.3.bin adli tek
    pakete koyar ve sunucuya yukler. Telefondan onay bekler.
  - Yukleme basarisizsa hicbir sey degismez, yeniden calistirilabilir.

Yalniz bazi islemciler:  yayinla.bat --yalniz gd32        (ya da esp,cc2640)
Yuklemeden paketi hazirla: yayinla.bat --yukleme
"""
import argparse, hashlib, json, os, re, shutil, subprocess, sys, tempfile, urllib.error, urllib.request, zipfile

GD_WS   = r'C:\Program Files\GD32EB_v1.5.12_Rel\GD32EB\workspace'
CC_WS   = r'C:\Users\<kullanici>\workspace_ccstheia'
ESP_DIR = r'C:\msys32\home\<kullanici>\trusens_esp_ana'
PRIV    = r'C:\msys32\home\<kullanici>\ota_anahtar\ota_priv.pem'
SUNUCU  = ('http://192.168.1.10:8080/trusens',       # ev agi
           'http://localhost:18080/trusens')         # disaridan, ssh tuneli
TUNEL   = 'ssh -L 18080:localhost:8080 <kullanici>@<sunucu-adresi>'

ARAC    = os.path.dirname(os.path.abspath(__file__))
KABLO   = os.path.join(ARAC, 'kablo_v1.1.1')

HEDEF = ('cc2640', 'esp', 'gd32')                    # surum numarasindaki sira
AD    = {'cc2640': 'CC2640', 'esp': 'ESP', 'gd32': 'GD32'}
OPT   = {'cc2640': 'cc', 'esp': 'esp', 'gd32': 'gd'}


class Hata(Exception):
    pass


def oku(p):
    with open(p, 'rb') as f:
        return f.read()


def calistir(*args):
    r = subprocess.run([sys.executable, *args], stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    if r.returncode:
        raise Hata(r.stdout.decode('utf-8', 'replace').strip())


def taze_mi(ad, cikti, kaynaklar, derle):
    """Derleme ciktisi var mi ve kaynaklardan yeni mi."""
    if not os.path.exists(cikti):
        raise Hata('%s derlenmemis. Once %s.' % (ad, derle))
    t = os.path.getmtime(cikti)
    for k in kaynaklar:
        for p in ([k] if os.path.isfile(k) else
                  [os.path.join(d, f) for d, _, ff in os.walk(k) for f in ff]):
            if os.path.getmtime(p) > t:
                raise Hata('%s derlemesi eski: %s sonradan degismis. Once %s,\nya da bu islemciyi '
                           'disarida birakmak icin --yalniz kullan.' % (ad, os.path.basename(p), derle))


def hazirla_gd(tmp, surum, *ek):
    p = os.path.join(GD_WS, 'trusens_app_ana')
    b = os.path.join(p, 'GD ARM MCU Debug', 'trusens_app_ana.bin')
    taze_mi('GD32', b, [os.path.join(p, 'src'), os.path.join(p, 'inc')], "GD32EB'de Refresh + Build yap")
    calistir(os.path.join(ARAC, 'gd32_pack.py'), '--app', b, '--version', str(surum), '--out', tmp, *ek)
    return os.path.join(tmp, 'gd32_app_v%d.bin' % surum), surum


def hazirla_cc(tmp, surum, *ek):
    p = os.path.join(CC_WS, 'trusens_cc_ble_ana')
    b = os.path.join(p, 'FlashROM_StackLibrary', 'trusens_cc_ble_ana.out')
    taze_mi('CC2640', b, [os.path.join(p, d) for d in ('Application', 'Trusens', 'PROFILES', 'Include', 'Startup')],
            "CCS'te trusens_cc_ble_ana'yi Build et")
    calistir(os.path.join(ARAC, 'cc_pack.py'), '--app', b, '--version', str(surum), '--out', tmp, *ek)
    return os.path.join(tmp, 'cc_app_v%d.bin' % surum), surum


def hazirla_esp(tmp, surum):
    # ESP'nin surumu derlemenin icindedir, burada artirilamaz
    cfg = os.path.join(ESP_DIR, 'sdkconfig')
    b = os.path.join(ESP_DIR, 'build', 'trusens_esp.bin')
    taze_mi('ESP', b, [os.path.join(ESP_DIR, 'main'), cfg], "MSYS2'de make all calistir")
    m = re.search(r'^CONFIG_TRUSENS_FW_VERSION=(\d+)', oku(cfg).decode('utf-8'), re.M)
    if not m:
        raise Hata("sdkconfig'te CONFIG_TRUSENS_FW_VERSION yok.")
    return b, int(m.group(1))


HAZIRLA = {'cc2640': hazirla_cc, 'esp': hazirla_esp, 'gd32': hazirla_gd}


def degisenler(m, klasor, tmp, yalniz):
    """{hedef: (dosya, surum)}: son yayindan farkli olanlar."""
    out = {}
    for t in HEDEF:
        if t not in yalniz:
            continue
        eski = m[t]['version']
        dosya, surum = HAZIRLA[t](tmp, eski + 1)
        ayni = oku(dosya) == oku(os.path.join(klasor, m[t]['file']))
        if t == 'esp':
            if surum < eski:
                raise Hata('ESP derlemesi v%d, yayindaki v%d. Eski surum yayinlanmaz.' % (surum, eski))
            if surum == eski:
                if not ayni:
                    print('NOT: ESP yeniden derlenmis ama surumu hala v%d; ESP bu yayina GIRMEYECEK.\n'
                          "     Degisiklik yaptiysan menuconfig'te surumu artirip make all yap.\n" % eski)
                continue
        elif ayni:
            continue
        out[t] = (dosya, surum)
    return out


def paketle(m, klasor, yeni, notlar, tmp):
    """Imzali yayini tmp/yayin'a, tek paketi tmp'ye yazar. -> (paket yolu, yayin klasoru)"""
    yayin = os.path.join(tmp, 'yayin')
    rel = os.path.join(ARAC, 'trusens_release.py')
    args = [rel, 'release', '--priv', PRIV, '--out', yayin, '--seq', str(m['seq'] + 1)]
    for t in HEDEF:
        dosya, surum = yeni.get(t) or (os.path.join(klasor, m[t]['file']), m[t]['version'])
        args += ['--' + OPT[t], dosya, '--%s-version' % OPT[t], str(surum)]
    calistir(*args)
    calistir(rel, 'verify', '--pub', os.path.join(ESP_DIR, 'main', 'ota_pub.pem'), '--dir', yayin)
    n = json.loads(oku(os.path.join(yayin, 'manifest.json')))
    paket = os.path.join(tmp, 'trusens_v%s.bin' % surum_no(n))
    with zipfile.ZipFile(paket, 'w', zipfile.ZIP_DEFLATED) as z:
        for f in ['manifest.json', 'manifest.sig'] + [n[t]['file'] for t in HEDEF]:
            z.write(os.path.join(yayin, f), f)
        z.writestr('notlar.txt', notlar)
    return paket, yayin


def surum_no(m):
    return '.'.join(str(m[t]['version']) for t in HEDEF)


def sunucu_bul():
    while True:
        for u in SUNUCU:
            try:
                with urllib.request.urlopen(u + '/canli.json', timeout=4) as r:
                    json.load(r)
                return u
            except (OSError, ValueError):
                pass
        print("\nSunucuya ulasilamadi. Ev aginda degilsen ayri bir pencerede sunu calistirip acik birak:\n  "
              + TUNEL)
        if input('Hazir olunca Enter (vazgecmek icin H): ').strip().lower() == 'h':
            raise Hata('Yuklenmedi, hicbir sey degismedi.')


def yukle(url, paket):
    q = urllib.request.Request(url + '/paket', oku(paket), {'Content-Type': 'application/octet-stream'})
    try:
        with urllib.request.urlopen(q, timeout=120) as r:
            return json.load(r)
    except urllib.error.HTTPError as e:
        if e.code in (404, 405):
            raise Hata('Sunucu yazilimi tek dosyayi henuz tanimiyor, once sunucuyu guncelle.')
        raise Hata('Sunucu kabul etmedi: ' + e.read().decode('utf-8', 'replace'))
    except OSError as e:
        raise Hata('Baglanti koptu (%s). Yuklenip yuklenmedigi belli degil; uygulamada bekleyen '
                   'guncellemeye bak.' % e)


def kaydet(paket, yayin, klasor):
    """Yeni yayini 'son yayin' yapar. manifest.json en son yazilir."""
    pk = os.path.join(os.path.dirname(klasor), 'paketler')
    os.makedirs(pk, exist_ok=True)
    shutil.copy2(paket, pk)
    for f in sorted(os.listdir(yayin), key=lambda f: f == 'manifest.json'):
        shutil.copy2(os.path.join(yayin, f), klasor)
    return os.path.join(pk, os.path.basename(paket))


def kablo():
    """Kablo dosyalari ve ilk yayin AYNI derlemeden cikar: cihaz ilk yayinda kendi surumunu gorur."""
    if os.path.exists(os.path.join(ESP_DIR, 'sunucu', 'trusens', 'manifest.json')):
        raise Hata('Ilk yayin zaten yapilmis; kablo dosyalari artik degistirilmez.')
    boot = os.path.join(GD_WS, 'trusens_boot_ana')
    gd_boot = os.path.join(boot, 'GD ARM MCU Debug', 'trusens_boot_ana.bin')
    taze_mi('GD32 bootloader', gd_boot, [os.path.join(boot, 'src'), os.path.join(boot, 'inc')],
            "GD32EB'de trusens_boot_ana icin Refresh + Build yap")
    with tempfile.TemporaryDirectory() as tmp:
        yeni = {'cc2640': hazirla_cc(tmp, 1, '--boot2', os.path.join(ARAC, 'boot2.bin')),
                'esp': hazirla_esp(tmp, 1), 'gd32': hazirla_gd(tmp, 1, '--boot', gd_boot)}
        if yeni['esp'][1] != 1:
            raise Hata("sdkconfig'te ESP surumu %d, 1 olmali." % yeni['esp'][1])
        paket, _ = paketle({'seq': 0}, None, yeni, 'Ana sürüm', tmp)
        esp = os.path.join(tmp, 'esp.bin')
        calistir(os.path.join(ARAC, 'esp_pack.py'), '--build', os.path.join(ESP_DIR, 'build'), '--out', esp)
        os.makedirs(KABLO, exist_ok=True)
        ozet = []
        for src, ad in ((esp, '1_ESP_v1.bin'), (os.path.join(tmp, 'cc_full_v1.hex'), '2_CC2640_v1.hex'),
                        (os.path.join(tmp, 'gd32_full_v1.hex'), '3_GD32_v1.hex'), (paket, os.path.basename(paket))):
            shutil.copy2(src, os.path.join(KABLO, ad))
            ozet.append('%s  %s\n' % (hashlib.sha256(oku(src)).hexdigest(), ad))
        with open(os.path.join(KABLO, 'SHA256.txt'), 'w') as f:
            f.writelines(ozet)
    print('TAMAM. Dosyalar: %s\n%s' % (KABLO, ''.join('  ' + o[66:] for o in ozet)))


def ilk(klasor):
    """kablo_hazirla'nin paketini bos sunucuya taban surum olarak yukler."""
    if os.path.exists(os.path.join(klasor, 'manifest.json')):
        raise Hata('Ilk yayin zaten yapilmis. Yeni surum icin yayinla.bat kullan.')
    paket = os.path.join(KABLO, 'trusens_v1.1.1.bin')
    if not os.path.exists(paket):
        raise Hata('Once kablo_hazirla.bat calistir.')
    r = yukle(sunucu_bul(), paket)
    if not r['baseline']:
        raise Hata('Sunucu bosaltilmamis: yayin taban surum olmadi.')
    os.makedirs(klasor, exist_ok=True)
    with tempfile.TemporaryDirectory() as tmp:
        with zipfile.ZipFile(paket) as z:
            z.extractall(tmp)
        os.remove(os.path.join(tmp, 'notlar.txt'))
        kaydet(paket, tmp, klasor)
    print('\nTAMAM. v%s sunucuda taban surum.' % r['version'])


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--yalniz', default=','.join(HEDEF))
    ap.add_argument('--yukleme', action='store_true', help='yukleme yapma, yalniz paketi hazirla')
    ap.add_argument('--kablo', action='store_true', help='ilk surumun kablo dosyalarini hazirla')
    ap.add_argument('--ilk', action='store_true', help='ilk surumu bos sunucuya yukle')
    a = ap.parse_args()
    yalniz = a.yalniz.lower().split(',')
    if set(yalniz) - set(HEDEF):
        raise Hata('--yalniz icin: ' + ', '.join(HEDEF))

    klasor = os.path.join(ESP_DIR, 'sunucu', 'trusens')
    if a.kablo:
        return kablo()
    if a.ilk:
        return ilk(klasor)
    if not os.path.exists(os.path.join(klasor, 'manifest.json')):
        raise Hata('Ana surum henuz yuklenmemis. Once kablo_hazirla.bat, sonra ilk_yayin.bat.')
    m = json.loads(oku(os.path.join(klasor, 'manifest.json')))
    if any(t not in m for t in HEDEF):
        raise Hata('Son yayinda uc islemci birden yok.')
    with tempfile.TemporaryDirectory() as tmp:
        print('Son yayin : v%s\n' % surum_no(m))
        yeni = degisenler(m, klasor, tmp, yalniz)
        if not yeni:
            print('Degisen yazilim yok, yayinlanacak bir sey yok.')
            return
        for t in HEDEF:
            print('  %-7s %s' % (AD[t], 'v%d -> v%d' % (m[t]['version'], yeni[t][1]) if t in yeni
                                 else 'v%d (ayni)' % m[t]['version']))
        n = {t: {'version': yeni[t][1] if t in yeni else m[t]['version']} for t in HEDEF}
        print('\nYeni surum: v%s' % surum_no(n))
        if input('Hazirlansin mi? (E/H): ').strip().lower() != 'e':
            print('Vazgecildi, hicbir sey degismedi.')
            return
        notlar = input('Ne degisti? (uygulamada gorunur): ').strip()[:2000]
        paket, yayin = paketle(m, klasor, yeni, notlar, tmp)
        if a.yukleme:
            hedef = os.path.join(os.path.dirname(klasor), os.path.basename(paket))
            shutil.copy2(paket, hedef)
            print('\nPaket hazir, YUKLENMEDI: ' + hedef)
            return
        r = yukle(sunucu_bul(), paket)
        yer = kaydet(paket, yayin, klasor)
        print('\nTAMAM. v%s yuklendi, %s.\nPaket: %s' % (
            r['version'], 'taban surum' if r['baseline'] else 'telefondan onay bekliyor', yer))


if __name__ == '__main__':
    try:
        main()
    except (Hata, OSError, ValueError, KeyError) as e:
        print('\nHATA: %s' % e)
        sys.exit(1)
    except (KeyboardInterrupt, EOFError):
        print('\nVazgecildi.')
        sys.exit(1)
