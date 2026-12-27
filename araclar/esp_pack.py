#!/usr/bin/env python3
"""
esp_pack.py - ESP8266 icin kabloyla yuklenen tek dosya (2 MB, adres 0x0)

  python esp_pack.py --build trusens_esp/build --out esp_full_v1.bin [--app baska_uygulama.bin]

Dosya butun flash'i kaplar: bos yerler 0xFF'tir, yani yuklemek eski WiFi'yi,
cihaz anahtarini ve eski yazilimlari da siler.
"""
import argparse, os

BOYUT = 0x200000
YER = ((0x0, 'bootloader/bootloader.bin', 0x8000), (0x8000, 'partitions.bin', 0x1000),
       (0xD000, 'ota_data_initial.bin', 0x2000), (0x10000, 'trusens_esp.bin', 0xC0000))


def birlestir(build, app=None):
    img = bytearray(b'\xff' * BOYUT)
    for adr, ad, en_cok in YER:
        p = app if app and ad == 'trusens_esp.bin' else os.path.join(build, ad)
        d = open(p, 'rb').read()
        if not 0 < len(d) <= en_cok:
            raise SystemExit('%s: %d bayt, en fazla %d' % (p, len(d), en_cok))
        img[adr:adr + len(d)] = d
    if img[0] != 0xE9 or img[0x10000] != 0xE9 or img[0x8000:0x8002] != b'\xaa\x50':
        raise SystemExit('bootloader, bolum tablosu ya da uygulama ESP8266 imaji degil')
    if img[2] != 2 or img[3] >> 4 != 3:
        raise SystemExit('bootloader DIO / 2 MB icin derlenmemis')
    return bytes(img)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--build', required=True)
    ap.add_argument('--app')
    ap.add_argument('--out', required=True)
    a = ap.parse_args()
    img = birlestir(a.build, a.app)
    with open(a.out, 'wb') as f:
        f.write(img)
    print('kablo dosyasi: %s' % a.out)


if __name__ == '__main__':
    main()
