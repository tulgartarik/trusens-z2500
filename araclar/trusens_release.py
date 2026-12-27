#!/usr/bin/env python3
"""
trusens_release.py - Trusens OTA anahtar ve surum araci

Gerekli: pip install cryptography

1) Bir kez: anahtar cifti uret
     python trusens_release.py keygen --priv anahtar\\ota_priv.pem --pub ..\\main\\ota_pub.pem
   ota_priv.pem GIZLIDIR: sunucuya/depoya koymayin, yedekleyin.
   ota_pub.pem ESP yazilimina gomulur (main/ota_pub.pem).

2) Her surumde: imajlari bir klasore koyup manifest uret + imzala
     python trusens_release.py release --priv anahtar\\ota_priv.pem --out sunucu --seq 7 ^
         --esp build\\trusens_esp.bin --esp-version 2 ^
         --cc cc2640_app_v3.bin --cc-version 3 ^
         --gd paket\\gd32_app_v5.bin --gd-version 5 [--gd-force]
   Herhangi bir hedef verilmeyebilir; verilmeyen hedef manifestte yer almaz
   (cihaz o hedefte hicbir sey yapmaz).
   --seq her yayinda bir oncekinden BUYUK olmali (cihaz daha kucuk seq'i
   reddeder). Geri almak icin eski surumu daha buyuk seq ile yayinlayin.

   Cikti klasorundekileri (manifest.json, manifest.sig, *.bin) sunucunun
   CONFIG_TRUSENS_SERVER_URL adresine aynen kopyalayin.

3) Kontrol: python trusens_release.py verify --pub ..\\main\\ota_pub.pem --dir sunucu
"""
import argparse, hashlib, json, os, shutil, sys, zlib

try:
    from cryptography.hazmat.primitives import hashes, serialization
    from cryptography.hazmat.primitives.asymmetric import ec
except ImportError:
    sys.exit('once: pip install cryptography')

LIMITS = {'esp': 0xC0000, 'cc2640': 0x20000, 'gd32': 56320}


def keygen(a):
    if os.path.exists(a.priv):
        sys.exit('%s zaten var, uzerine yazilmadi' % a.priv)
    k = ec.generate_private_key(ec.SECP256R1())
    os.makedirs(os.path.dirname(os.path.abspath(a.priv)), exist_ok=True)
    with open(a.priv, 'wb') as f:
        f.write(k.private_bytes(serialization.Encoding.PEM, serialization.PrivateFormat.PKCS8,
                                serialization.NoEncryption()))
    os.makedirs(os.path.dirname(os.path.abspath(a.pub)), exist_ok=True)
    with open(a.pub, 'wb') as f:
        f.write(k.public_key().public_bytes(serialization.Encoding.PEM,
                                            serialization.PublicFormat.SubjectPublicKeyInfo))
    print('ozel anahtar: %s (GIZLI)\nacik anahtar: %s' % (a.priv, a.pub))


def entry(name, path, version, force, out):
    data = open(path, 'rb').read()
    if not 0 < len(data) <= LIMITS[name]:
        sys.exit('%s: boyut %d, en fazla %d' % (name, len(data), LIMITS[name]))
    if version < 1:
        sys.exit('%s: surum 1 veya buyuk olmali' % name)
    if name == 'esp' and data[0] != 0xE9:
        sys.exit('esp: ESP8266 uygulama imaji degil (ilk bayt 0xE9 olmali)')
    fname = '%s_v%d.bin' % (name, version)
    shutil.copyfile(path, os.path.join(out, fname))
    e = {'version': version, 'file': fname, 'size': len(data),
         'sha256': hashlib.sha256(data).hexdigest(),
         'crc32': '%08x' % (zlib.crc32(data) & 0xFFFFFFFF)}
    if force:
        e['force'] = True
    print('%-7s v%-4d %7d bayt  sha256=%s..' % (name, version, len(data), e['sha256'][:16]))
    return e


def release(a):
    key = serialization.load_pem_private_key(open(a.priv, 'rb').read(), None)
    os.makedirs(a.out, exist_ok=True)
    m = {'product': a.product, 'seq': a.seq}
    if a.esp:
        m['esp'] = entry('esp', a.esp, a.esp_version, False, a.out)
    if a.cc:
        m['cc2640'] = entry('cc2640', a.cc, a.cc_version, a.cc_force, a.out)
    if a.gd:
        m['gd32'] = entry('gd32', a.gd, a.gd_version, a.gd_force, a.out)
    body = json.dumps(m, indent=1).encode()
    if len(body) > 2047:
        sys.exit('manifest cok buyuk')
    sig = key.sign(body, ec.ECDSA(hashes.SHA256()))
    open(os.path.join(a.out, 'manifest.json'), 'wb').write(body)
    open(os.path.join(a.out, 'manifest.sig'), 'wb').write(sig)
    print('manifest seq=%d imzalandi -> %s' % (a.seq, a.out))


def verify(a):
    pub = serialization.load_pem_public_key(open(a.pub, 'rb').read())
    body = open(os.path.join(a.dir, 'manifest.json'), 'rb').read()
    sig = open(os.path.join(a.dir, 'manifest.sig'), 'rb').read()
    pub.verify(sig, body, ec.ECDSA(hashes.SHA256()))
    m = json.loads(body)
    for name in ('esp', 'cc2640', 'gd32'):
        if name in m:
            e = m[name]
            d = open(os.path.join(a.dir, e['file']), 'rb').read()
            assert len(d) == e['size'] and hashlib.sha256(d).hexdigest() == e['sha256'], name
    print('imza ve imajlar dogru (seq=%d)' % m['seq'])


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sp = ap.add_subparsers(dest='cmd', required=True)
    k = sp.add_parser('keygen')
    k.add_argument('--priv', required=True)
    k.add_argument('--pub', required=True)
    r = sp.add_parser('release')
    r.add_argument('--priv', required=True)
    r.add_argument('--out', required=True)
    r.add_argument('--seq', type=int, required=True)
    r.add_argument('--product', default='trusens-z2500')
    for t in ('esp', 'cc', 'gd'):
        r.add_argument('--' + t)
        r.add_argument('--%s-version' % t, type=int, default=0)
    r.add_argument('--cc-force', action='store_true')
    r.add_argument('--gd-force', action='store_true')
    v = sp.add_parser('verify')
    v.add_argument('--pub', required=True)
    v.add_argument('--dir', required=True)
    a = ap.parse_args()
    {'keygen': keygen, 'release': release, 'verify': verify}[a.cmd](a)


if __name__ == '__main__':
    main()
