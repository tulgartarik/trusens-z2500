"""Ana surum araclari: sahte derlemeler + gercek paketleyiciler + (yamali) gercek sunucu kodu.
Calistirma: SUNUCU=<yamali trusens_sunucu> python -m pytest -q test/test_ana.py"""
import importlib.util, json, os, shutil, struct, sys, time, zlib
import pytest
SUNUCU = os.environ['SUNUCU']; ARAC = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..')
sys.path[:0] = [SUNUCU, os.path.join(SUNUCU, 'tests')]
from test_server import c, phone, rep, esp_check, DEV      # noqa: F401,E402


def gd(x): return struct.pack('<II', 0x20001000, 0x08002101) + x * 400


def elf(x, gpram=False):
    d = struct.pack('<II', 0x20004000, 0x101) + x * 1000
    sh = struct.pack('<10I', 0, 8, 2, 0x11000000, 0, 64, 0, 0, 4, 0) if gpram else b''
    h = b'\x7fELF\x01\x01\x01' + bytes(9) + struct.pack('<HHIIIIIHHHHHH', 2, 40, 1, 0, 52, 84 + len(d), 0, 52, 32, 1, 40, len(sh) // 40, 0)
    return h + struct.pack('<IIIIIIII', 1, 84, 0, 0, len(d), len(d), 5, 4) + d + sh


def hexoku(p):
    m, u = {}, 0
    for l in open(p):
        b = bytes.fromhex(l.strip()[1:]); assert sum(b) & 255 == 0
        if b[3] == 4: u = (b[4] << 8 | b[5]) << 16
        elif b[3] == 0:
            for i in range(b[0]): m[u + (b[1] << 8 | b[2]) + i] = b[4 + i]
    return m


def al(m, a, n): return bytes(m.get(a + i, 0xFF) for i in range(n))


@pytest.fixture
def y(tmp_path, c, monkeypatch):              # noqa: F811
    b = tmp_path / 'pc'; ar = b / 'araclar'
    shutil.copytree(ARAC, ar, ignore=shutil.ignore_patterns('test', '__pycache__', 'kablo_*', 'boot2.bin'))
    s = importlib.util.spec_from_file_location('yayinla', ar / 'yayinla.py')
    m = importlib.util.module_from_spec(s); s.loader.exec_module(m)
    m.GD_WS, m.CC_WS, m.ESP_DIR, m.PRIV = str(b/'gd'), str(b/'cc'), str(b/'esp'), str(b/'priv.pem')
    for p in ('gd/trusens_app_ana/src', 'gd/trusens_app_ana/inc', 'gd/trusens_app_ana/GD ARM MCU Debug', 'gd/trusens_boot_ana/src',
              'gd/trusens_boot_ana/inc', 'gd/trusens_boot_ana/GD ARM MCU Debug', 'cc/trusens_cc_ble_ana/Application',
              'cc/trusens_cc_ble_ana/FlashROM_StackLibrary', 'esp/main', 'esp/build/bootloader'):
        (b/p).mkdir(parents=True)
    from cryptography.hazmat.primitives import serialization as S
    (b/'priv.pem').write_bytes(c.key.private_bytes(S.Encoding.PEM, S.PrivateFormat.PKCS8, S.NoEncryption()))
    (b/'esp/main/ota_pub.pem').write_bytes(c.key.public_key().public_bytes(S.Encoding.PEM, S.PublicFormat.SubjectPublicKeyInfo))
    old = time.time() - 100; os.utime(b/'esp/main/ota_pub.pem', (old, old))
    (ar/'boot2.bin').write_bytes(struct.pack('<II', 0x20004000, 0x1D041) + b'B' * 3000)
    (b/'gd/trusens_boot_ana/GD ARM MCU Debug/trusens_boot_ana.bin').write_bytes(b'G' * 7000)
    (b/'esp/build/bootloader/bootloader.bin').write_bytes(b'\xe9\x03\x02\x30' + b'L' * 10000)
    (b/'esp/build/partitions.bin').write_bytes(b'\xaa\x50' + b'P' * 3000)
    (b/'esp/build/ota_data_initial.bin').write_bytes(b'\xff' * 8192)
    m.b = b
    def build(g=b'a', cc=b'a', e=b'a', ev=1, gpram=False):
        (b/'gd/trusens_app_ana/GD ARM MCU Debug/trusens_app_ana.bin').write_bytes(gd(g))
        (b/'cc/trusens_cc_ble_ana/FlashROM_StackLibrary/trusens_cc_ble_ana.out').write_bytes(elf(cc, gpram))
        (b/'esp/sdkconfig').write_text('CONFIG_TRUSENS_FW_VERSION=%d\n' % ev); os.utime(b/'esp/sdkconfig', (old, old))
        (b/'esp/build/trusens_esp.bin').write_bytes(b'\xe9' + e * 5000)
    m.build = build; build()
    m.man = lambda: json.loads((b/'esp/sunucu/trusens/manifest.json').read_text())
    def up(url, paket):
        r = c.post('/trusens/paket', content=open(paket, 'rb').read())
        if r.status_code != 200: raise m.Hata(r.text)
        return r.json()
    monkeypatch.setattr(m, 'yukle', up); monkeypatch.setattr(m, 'sunucu_bul', lambda: 'x')
    def run(*args, cevap=('e', 'Not')):
        it = iter(cevap)
        monkeypatch.setattr('builtins.input', lambda *_: next(it)); monkeypatch.setattr('sys.argv', ['y', *args]); m.main()
    m.run = run
    return m


def test_kablo_ve_ilk(y, c):                  # noqa: F811
    with pytest.raises(y.Hata, match='henuz'): y.run()
    with pytest.raises(y.Hata, match='kablo_hazirla'): y.run('--ilk')
    y.build(gpram=True); y.run('--kablo'); k = y.b/'araclar/kablo_v1.1.1'
    assert sorted(os.listdir(k)) == ['1_ESP_v1.bin', '2_CC2640_v1.hex', '3_GD32_v1.hex', 'SHA256.txt', 'trusens_v1.1.1.bin']
    g = hexoku(k/'3_GD32_v1.hex'); app = gd(b'a')
    mg = struct.unpack('<5I', al(g, 0x0800FC00, 20))
    assert al(g, 0x08000000, 7000) == b'G' * 7000 and al(g, 0x08002000, len(app)) == app
    assert mg[:4] == (0x31414F54, 1, len(app), zlib.crc32(app)) and mg[4] == zlib.crc32(al(g, 0x0800FC00, 16))
    h = hexoku(k/'2_CC2640_v1.hex'); mc = struct.unpack('<5I', al(h, 0x1C000, 20)); a = al(h, 0, mc[2])
    assert mc[0] == 0x32434F54 and mc[1] == 1 and mc[3] == zlib.crc32(a) and mc[4] == zlib.crc32(al(h, 0x1C000, 16))
    assert al(h, 0x1FFEC, 4) == struct.pack('<I', 0x1D000) and al(h, 0x1FFB0, 4) == struct.pack('<I', 0x0058FFF9)
    assert not any(0x1D000 + 3008 <= x < 0x1FFA8 for x in h)
    e = (k/'1_ESP_v1.bin').read_bytes(); assert len(e) == 0x200000 and e[0x10000:0x10000 + 5001] == b'\xe9' + b'a' * 5000
    y.run('--ilk'); assert y.surum_no(y.man()) == '1.1.1' and y.man()['seq'] == 1
    assert esp_check(c) == 1                   # yeni cihaz onaysiz taban surumu gorur
    for t in y.HEDEF:                          # kablodaki yazilim = sunucudaki yazilim
        d = c.get('/trusens/' + y.man()[t]['file']).content
        assert d == {'gd32': app, 'cc2640': a, 'esp': e[0x10000:0x10000 + len(d)]}[t]
    for f in ('--ilk', '--kablo'):
        with pytest.raises(y.Hata, match='zaten'): y.run(f)
    rep(c, 1, esp=1, cc=1, gd=1); y.build(g=b'b', gpram=True); y.run()
    assert y.surum_no(y.man()) == '1.1.2' and esp_check(c) == 1
    h2 = phone(c); u = f'/api/devices/{DEV}/updates'
    assert c.get(u, headers=h2).json()['pending']['version'] == '1.1.2'
    assert c.post(u + '/2/approve', headers=h2).status_code == 200 and esp_check(c) == 2


def test_onbellek_acik(y):
    y.run('--kablo'); h = hexoku(y.b/'araclar/kablo_v1.1.1/2_CC2640_v1.hex')
    assert al(h, 0x1FFB0, 4) == struct.pack('<I', 0x0058FFFD)


def test_esp_surumu_1_olmali(y):
    y.build(ev=9)
    with pytest.raises(y.Hata, match='1 olmali'): y.run('--kablo')


def test_eski_yayin_reddedilir(y, c):         # noqa: F811
    y.run('--kablo'); p = y.b/'araclar/trusens_release.py'
    p.write_text(p.read_text().replace("'trusens-z2500'", "'trusens'")); y.run('--kablo')
    with pytest.raises(y.Hata): y.run('--ilk')
    assert not (y.b/'esp/sunucu/trusens/manifest.json').exists()
