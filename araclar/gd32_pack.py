#!/usr/bin/env python3
"""
gd32_pack.py - Trusens GD32 imaj paketleyici

Kullanim:
  python gd32_pack.py --app trusens_app.bin --version 3 [--boot trusens_boot.bin] [--out cikti_klasoru]

Uretilenler:
  gd32_app_v<N>.bin   OTA ile sunucuya konacak ham uygulama imaji
  gd32_app_v<N>.json  sunucu manifestindeki GD32 kaydi (surum, boyut, crc32)
  gd32_meta_v<N>.bin  0x0800FC00'a yazilacak meta sayfasi
  gd32_full_v<N>.hex  (--boot verilirse) bootloader + uygulama + meta, tek
                      seferde ST-LINK ile yazmak icin:
                      ST-LINK_CLI.exe -c SWD -ME -P gd32_full_v<N>.hex -V -Rst
"""
import argparse, json, os, struct, zlib

BOOT_BASE = 0x08000000
APP_BASE  = 0x08002000
META_BASE = 0x0800FC00
APP_MAX   = META_BASE - APP_BASE
MAGIC     = 0x31414F54  # "TOA1"

def crc32(b):
    return zlib.crc32(b) & 0xFFFFFFFF

def meta_bytes(version, size, crc):
    head = struct.pack('<IIII', MAGIC, version, size, crc)
    return head + struct.pack('<I', crc32(head))

def ihex(chunks):
    """chunks: [(adres, bytes)] -> Intel HEX metni"""
    out = []
    def rec(t, addr, data):
        r = bytes([len(data), (addr >> 8) & 0xFF, addr & 0xFF, t]) + data
        out.append(':' + r.hex().upper() + '%02X' % ((-sum(r)) & 0xFF))
    for base, data in chunks:
        upper = None
        for i in range(0, len(data), 16):
            a = base + i
            if (a >> 16) != upper:
                upper = a >> 16
                rec(4, 0, struct.pack('>H', upper))
            rec(0, a & 0xFFFF, data[i:i + 16])
    rec(1, 0, b'')
    return '\n'.join(out) + '\n'

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--app', required=True)
    ap.add_argument('--version', type=int, required=True)
    ap.add_argument('--boot')
    ap.add_argument('--out', default='.')
    a = ap.parse_args()

    app = open(a.app, 'rb').read()
    if not 0 < len(app) <= APP_MAX:
        raise SystemExit('uygulama boyutu %d, en fazla %d olmali' % (len(app), APP_MAX))
    sp, pc = struct.unpack('<II', app[:8])
    if not (0x20000000 < sp <= 0x20002000) or not (APP_BASE <= pc < META_BASE):
        raise SystemExit('vektor tablosu 0x%08X icin linklenmemis (SP=%08X PC=%08X)' % (APP_BASE, sp, pc))
    if a.version <= 0:
        raise SystemExit('surum 1 veya daha buyuk olmali')

    crc = crc32(app)
    meta = meta_bytes(a.version, len(app), crc)
    os.makedirs(a.out, exist_ok=True)
    n = a.version
    open(os.path.join(a.out, 'gd32_app_v%d.bin' % n), 'wb').write(app)
    open(os.path.join(a.out, 'gd32_meta_v%d.bin' % n), 'wb').write(meta)
    json.dump({'target': 'gd32', 'version': n, 'size': len(app), 'crc32': '%08x' % crc,
               'file': 'gd32_app_v%d.bin' % n},
              open(os.path.join(a.out, 'gd32_app_v%d.json' % n), 'w'), indent=2)
    print('GD32 uygulama v%d: %d bayt, crc32=%08x' % (n, len(app), crc))

    if a.boot:
        boot = open(a.boot, 'rb').read()
        if len(boot) > APP_BASE - BOOT_BASE:
            raise SystemExit('bootloader 8 KB sinirini asiyor (%d bayt)' % len(boot))
        h = ihex([(BOOT_BASE, boot), (APP_BASE, app), (META_BASE, meta)])
        open(os.path.join(a.out, 'gd32_full_v%d.hex' % n), 'w').write(h)
        print('tam imaj: gd32_full_v%d.hex (bootloader %d bayt)' % (n, len(boot)))

if __name__ == '__main__':
    main()
