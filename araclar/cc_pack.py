#!/usr/bin/env python3
"""
cc_pack.py - Trusens CC2640R2F imaj paketleyici (ana surum, BLE yerlesimi)

  python cc_pack.py --app trusens_cc_ble.out --version 2 --out paket
        -> cc_app_v2.bin           sunucuya giden uygulama imaji
  python cc_pack.py --app trusens_cc_ble.out --version 1 --boot2 boot2.bin --out paket
        -> ayrica cc_full_v1.hex   kabloyla yuklenen tek dosya (once tum flash silinir)

Flash yerlesimi (cc_ota2.h ile ayni):
  0x00000 112 KB  uygulama
  0x1C000   4 KB  meta "TOC2"
  0x1D000   4 KB  boot2
  0x1E000   4 KB  BLE eslesme kayitlari (bos birakilir)
  0x1F000   4 KB  yalniz CCFG (0x1FFA8), IMAGE_VALID_CONF = 0x1D000
"""
import argparse, hashlib, os, struct, zlib

from gd32_pack import ihex

APP_END    = 0x1C000
META_BASE  = 0x1C000
BOOT2_BASE = 0x1D000
CCFG_BASE  = 0x1FFA8
RAM_BASE, RAM_END = 0x20000000, 0x20005000
GPRAM_BASE, GPRAM_END = 0x11000000, 0x11002000
MAGIC      = 0x32434F54  # "TOC2"

# SDK ccfg.c'nin urettigi 88 bayt; karttaki ilk kurulumdan (cc_full_v1.hex) alindi
CCFG = bytes.fromhex('00008001100082fffdff58003affbff3ffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff00ffffffff00ffffffc500c5ff000000ff00000000ffffffffffffffffffffffffffffffff')
CCFG_DIS     = 0x08      # SIZE_AND_DIS_FLAGS
DIS_GPRAM    = 0x4       # 1: onbellek acik, 0: onbellek 8 KB RAM olarak kullanilir
CCFG_IMAGE   = 0x44      # IMAGE_VALID_CONF
# v103 ve oncesinin boot2'si 100'den kucuk surumu gecersiz sayar
ESKI_BOOT2 = '3f5ef4548281d3ea31dc231855f502b1a3d3a8763d941dd454b64c76e1c174ae'


def crc32(b):
    return zlib.crc32(b) & 0xFFFFFFFF


def elf_oku(path):
    """ELF32 LE -> (flash bolumleri [(adres, bytes)], onbellek RAM olarak kullaniliyor mu)"""
    d = open(path, 'rb').read()
    if d[:4] != b'\x7fELF' or d[4] != 1 or d[5] != 1:
        raise SystemExit('%s: 32-bit little-endian ELF degil' % path)
    phoff, shoff = struct.unpack_from('<II', d, 0x1C)
    phsz, phn, shsz, shn = struct.unpack_from('<HHHH', d, 0x2A)
    segs = []
    for i in range(phn):
        typ, off, _, pa, fsz = struct.unpack_from('<IIIII', d, phoff + i * phsz)
        if typ == 1 and fsz and pa < 0x20000:
            segs.append((pa, d[off:off + fsz]))
    if not segs:
        raise SystemExit('%s: flash bolumu bulunamadi' % path)
    gpram = False
    for i in range(shn):
        flags, addr, _, size = struct.unpack_from('<IIII', d, shoff + i * shsz + 8)
        if flags & 2 and size and GPRAM_BASE <= addr < GPRAM_END:      # SHF_ALLOC
            gpram = True
    return sorted(segs), gpram


def app_yukle(path):
    if path.lower().endswith('.bin'):
        return open(path, 'rb').read(), False
    segs, gpram = elf_oku(path)
    for a, b in segs:
        if a + len(b) > APP_END:
            raise SystemExit('0x%05X: uygulama 0x%05X sinirini asiyor (CCFG/SNV/boot2 imaja girmemeli)' % (a, APP_END))
    img = bytearray(b'\xff' * max(a + len(b) for a, b in segs))
    for a, b in segs:
        img[a:a + len(b)] = b
    return bytes(img) + b'\xff' * (-len(img) % 4), gpram


def ccfg(gpram):
    c = bytearray(CCFG)
    dis, = struct.unpack_from('<I', c, CCFG_DIS)
    assert len(c) == 88 and dis >> 16 == 88 and dis & DIS_GPRAM and c[CCFG_IMAGE:CCFG_IMAGE + 4] == bytes(4)
    if gpram:
        struct.pack_into('<I', c, CCFG_DIS, dis & ~DIS_GPRAM)
    struct.pack_into('<I', c, CCFG_IMAGE, BOOT2_BASE)
    return bytes(c)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--app', required=True)
    ap.add_argument('--version', type=int, required=True)
    ap.add_argument('--boot2')
    ap.add_argument('--out', default='.')
    a = ap.parse_args()
    if not 0 < a.version < 0xFFFFFFFF:
        raise SystemExit('surum 1..0xFFFFFFFE olmali')

    app, gpram = app_yukle(a.app)
    if not 8 <= len(app) <= APP_END:
        raise SystemExit('uygulama %d bayt, en fazla %d' % (len(app), APP_END))
    sp, pc = struct.unpack('<II', app[:8])
    if not RAM_BASE < sp <= RAM_END:
        raise SystemExit('ilk kelime (SP) 0x%08X RAM disinda' % sp)
    if not 8 <= (pc & ~1) < len(app):
        raise SystemExit('reset vektoru 0x%08X uygulama disinda' % pc)
    os.makedirs(a.out, exist_ok=True)
    with open(os.path.join(a.out, 'cc_app_v%d.bin' % a.version), 'wb') as f:
        f.write(app)
    print('CC2640 uygulama v%d: %d bayt / %d, onbellek %s' % (a.version, len(app), APP_END,
                                                            'RAM olarak' if gpram else 'acik'))
    if not a.boot2:
        return
    boot2 = open(a.boot2, 'rb').read()
    sp, pc = struct.unpack('<II', boot2[:8])
    if len(boot2) > 0x1000 or not RAM_BASE < sp <= RAM_END or not BOOT2_BASE < pc < BOOT2_BASE + len(boot2):
        raise SystemExit('boot2 0x1D000 icin derlenmemis')
    if a.version < 100 and hashlib.sha256(boot2).hexdigest() == ESKI_BOOT2:
        raise SystemExit('bu boot2 100 altindaki surumu calistirmaz; ana surumun boot2.bin dosyasi gerekli')
    head = struct.pack('<IIII', MAGIC, a.version, len(app), crc32(app))
    meta = head + struct.pack('<I', crc32(head))
    with open(os.path.join(a.out, 'cc_full_v%d.hex' % a.version), 'w') as f:
        f.write(ihex([(0, app), (META_BASE, meta), (BOOT2_BASE, boot2), (CCFG_BASE, ccfg(gpram))]))
    print('kablo dosyasi: cc_full_v%d.hex' % a.version)


if __name__ == '__main__':
    main()
