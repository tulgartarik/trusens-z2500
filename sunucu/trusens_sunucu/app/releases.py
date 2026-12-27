"""Imzali yayinlar ve cihaz basina onay kapisi."""
import base64
import hashlib
import io
import json
import os
import re
import zipfile
import zlib

from cryptography.exceptions import InvalidSignature
from cryptography.hazmat.primitives import hashes, serialization
from cryptography.hazmat.primitives.asymmetric import ec

from .db import data_dir, now, tx

TARGETS = {'esp': 'esp', 'cc2640': 'cc', 'gd32': 'gd'}      # manifest adi -> rapor adi
LIMITS = {'esp': 0xC0000, 'cc2640': 0x20000, 'gd32': 56320}
FILE_RE = re.compile(r'^[A-Za-z0-9_][A-Za-z0-9_.-]{0,80}\.bin$')


class PublishError(Exception):
    pass


def file_path(name: str) -> str:
    return os.path.join(data_dir(), 'files', name)


def _verify(manifest: bytes, sig: bytes):
    try:
        with open(os.path.join(data_dir(), 'ota_pub.pem'), 'rb') as f:
            pub = serialization.load_pem_public_key(f.read())
    except FileNotFoundError:
        raise PublishError('sunucuda ota_pub.pem yok')
    try:
        pub.verify(sig, manifest, ec.ECDSA(hashes.SHA256()))
    except InvalidSignature:
        raise PublishError('imza gecersiz')


def publish(db, manifest: bytes, sig: bytes, files: dict[str, str], notes: str) -> dict:
    """Imza yetkidir: gecerli imzasi olmayan hicbir sey kaydedilmez."""
    if len(manifest) > 2047:                     # ESP MANIFEST_MAX
        raise PublishError('manifest cok buyuk')
    _verify(manifest, sig)
    m = json.loads(manifest)
    if m.get('product') != 'trusens-z2500':
        raise PublishError('product hatali')
    seq = m['seq']
    last = db.execute('SELECT max(seq) FROM releases').fetchone()[0]
    if last is not None and seq <= last:
        raise PublishError('seq %d, son yayindan (%d) buyuk olmali' % (seq, last))
    blobs = {}
    for t in TARGETS:
        if t not in m:
            continue
        e = m[t]
        name = e['file']
        if not FILE_RE.match(name):
            raise PublishError('dosya adi hatali: %r' % name)
        try:
            data = base64.b64decode(files[name], validate=True)
        except (KeyError, ValueError):
            raise PublishError('%s gonderilmedi ya da bozuk' % name)
        if len(data) != e['size'] or len(data) > LIMITS[t] or \
                hashlib.sha256(data).hexdigest() != e['sha256']:
            raise PublishError('%s manifestle uyusmuyor' % name)
        p = file_path(name)
        if os.path.exists(p):
            with open(p, 'rb') as f:
                if f.read() != data:
                    raise PublishError('%s baska icerikle zaten yayinlanmis; surumu artirin' % name)
        blobs[p] = data
    if not blobs:
        raise PublishError('manifestte imaj yok')
    for p, data in blobs.items():
        with open(p + '.tmp', 'wb') as f:
            f.write(data)
        os.replace(p + '.tmp', p)
    # Ilk yayin taban surumdur: cihazlar onay beklemeden alir
    base = 1 if last is None else 0
    db.execute('INSERT INTO releases VALUES(?,?,?,?,?,?)', (seq, manifest, sig, notes, now(), base))
    return {'seq': seq, 'baseline': bool(base)}


def _report(dev) -> dict:
    return json.loads(dev['report']) if dev['report'] else {}


def unpack(blob: bytes) -> tuple[bytes, bytes, dict[str, str], str]:
    """Tek dosyalik paket (zip): manifest.json, manifest.sig, *.bin, notlar.txt -> publish() girdisi."""
    try:
        with zipfile.ZipFile(io.BytesIO(blob)) as z:
            info = {i.filename: i for i in z.infolist()}

            def get(name, limit):
                if name not in info:
                    raise PublishError('pakette %s yok' % name)
                if info[name].file_size > limit:
                    raise PublishError('%s cok buyuk' % name)
                return z.read(name)

            manifest, sig = get('manifest.json', 2047), get('manifest.sig', 200)
            m = json.loads(manifest)
            files = {m[t]['file']: base64.b64encode(get(m[t]['file'], LIMITS[t])).decode()
                     for t in TARGETS if t in m}
            notes = get('notlar.txt', 8000).decode('utf-8') if 'notlar.txt' in info else ''
    except (zipfile.BadZipFile, zlib.error, EOFError, NotImplementedError, RuntimeError,
            KeyError, TypeError, ValueError):
        raise PublishError('paket bozuk')
    return manifest, sig, files, notes[:2000]


def active(db, dev):
    """Cihaza verilecek yayin: taban, onaylanan ya da cihazin zaten gordugu en yeni seq."""
    return db.execute('SELECT * FROM releases WHERE baseline=1 OR seq=? OR seq=? ORDER BY seq DESC LIMIT 1',
                      (dev['approved_seq'], _report(dev).get('seq', 0))).fetchone()


def pending(db, dev):
    act = active(db, dev)
    r = db.execute('SELECT * FROM releases ORDER BY seq DESC LIMIT 1').fetchone()
    # sunucuda olmayan daha yeni bir seq gormus cihaz eskisini reddeder
    if r is None or r['seq'] <= max(act['seq'] if act else 0, _report(dev).get('seq', 0)):
        return None
    return r


def versions(rel) -> dict:
    m = json.loads(rel['manifest'])
    return {short: m[t]['version'] for t, short in TARGETS.items() if t in m}


def label(rel) -> str | None:
    """Tek surum numarasi: CC2640.ESP.GD32 (ornek 102.4.30)."""
    v = versions(rel)
    return '%d.%d.%d' % (v['cc'], v['esp'], v['gd']) if len(v) == 3 else None


def stage(rel, dev) -> str:
    """Raporlardan ilerleme. Uygulamadaki UpdateStage adlariyla ayni."""
    rep = _report(dev)
    want = versions(rel)
    if rep.get('seq', 0) < rel['seq']:
        return 'APPROVED'
    if rep.get('seq', 0) == rel['seq']:
        for k, name in (('esp', None), ('cc', 'INSTALLING_CC'), ('gd', 'INSTALLING_GD')):
            if k in want and rep.get(k) != want[k]:
                # ESP rapordan once kendini kurup yeniden baslar: bu seq ile hala eski
                # surumu bildiriyorsa kuramadi ya da geri dondu.
                # 1..4 = OTA_RES_ERR_SIZE..COMM: cihaz bu hedefi kuramadi
                if k == 'esp' or rep.get(k + '_res') in (1, 2, 3, 4):
                    return 'FAILED'
                return name
    return 'DONE'


def approve(db, dev, seq: int, phone):
    p = pending(db, dev)
    if p is None or p['seq'] != seq:
        return False
    with tx(db):
        db.execute('UPDATE devices SET approved_seq=?, postponed_until=0 WHERE id=?', (seq, dev['id']))
        db.execute('INSERT OR REPLACE INTO approvals VALUES(?,?,?,?,?)',
                   (dev['id'], seq, phone['id'], phone['name'], now()))
    return True
