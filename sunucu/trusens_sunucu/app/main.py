"""
Trusens sunucusu.

  /trusens/*  cihaz (ESP) uclari ve yayin yukleme. nginx 8080'de yerel aga acar.
              8092 (internet) yalniz cihaz uclarini gecirir ve X-Trusens-Genel: 1
              ekler; o yoldan gelen her istek kayitli cihaz anahtariyla imzali olmali.
              Tek istisna ilk kayit (dev/enroll): anahtar sifreli gelir (enroll.py).
  /api/*      telefon uclari, HTTPS uzerinden internete acik. Bearer anahtar ister.

Tek islem (uvicorn --workers 1) varsayilir: canli akis ve son degerler bellektedir.
"""
import asyncio
import base64
import contextlib
import hashlib
import hmac
import json
import os
import re
import secrets
import time
import zlib
from collections import defaultdict
from datetime import datetime
from zoneinfo import ZoneInfo

from fastapi import Depends, FastAPI, HTTPException, Request
from fastapi.responses import FileResponse, HTMLResponse, Response, StreamingResponse
from fastapi.routing import APIRoute
from pydantic import BaseModel, Field

from . import enroll as enr
from . import releases as rel
from .calib import corrected
from .db import connect, h, new_invite, now, tx
from .live_page import LIVE_HTML

FIELDS = ('aqi', 'temp', 'hum', 'voc', 'pm1', 'pm25', 'pm10')
# Olanakli sinirlar. Ortalamalar dakikalik, aqi_max ise ham degerdir: bozuk tek paket de gorunur
AQI_MAX, TEMP_MIN, TEMP_MAX, HUM_MIN, HUM_MAX = 999, -40, 85, 1, 100
PM_MAX = 1000                 # ug/m3; VOC'un birimi belirsiz, yalniz eksi olamaz
MINUTE_OK = f'aqi_max<={AQI_MAX} AND temp BETWEEN {TEMP_MIN} AND {TEMP_MAX} AND hum BETWEEN {HUM_MIN} AND {HUM_MAX}'
HOUR_OK = (f'aqi_max<={AQI_MAX} AND temp_min>={TEMP_MIN} AND temp_max<={TEMP_MAX} '
           f'AND hum_min>={HUM_MIN} AND hum_max<={HUM_MAX}')
BAD_KEEP = 1000               # incelemek icin saklanan reddedilmis olcum
ONLINE_S = 30                 # bu kadar sure ses yoksa cevrim disi
CMD_TTL_S = 30                # eski komut sonradan uygulanmasin
CMD_RESEND_S = 3
RETENTION_DAYS = int(os.environ.get('TRUSENS_RETENTION_DAYS', '90'))
HOURLY_DAYS = int(os.environ.get('TRUSENS_HOURLY_DAYS', '400'))
MAX_DEVICES = int(os.environ.get('TRUSENS_MAX_DEVICES', '5000'))
# Internetten kayit herkese acik: telefonu olmayan kayitlar sinirlidir ve kullanilmazsa silinir
MAX_UNCLAIMED = int(os.environ.get('TRUSENS_MAX_UNCLAIMED', '500'))
NEW_PER_IP_DAY = int(os.environ.get('TRUSENS_NEW_PER_IP_DAY', '20'))
UNUSED_S = 3600               # hic imzali istek gondermediyse
UNCLAIMED_DAYS = 30           # gonderdi ama telefon baglanmadi ve sustu
ID_RE = re.compile(r'^[0-9a-f]{12}$')
CHECK_NOW = 0xF0              # yalniz ESP isler, GD32'ye gitmez
CTRL_ARGS = {1: {0, 1}, 2: set(range(5)), 3: {0, 1}, 4: {0, 2, 4, 8, 12},
             5: {0, 1}, 6: {0, 1}, 7: set(range(1, 8)), 8: {0, 1}}

db = None
last = {}                     # cihaz -> son sensor degerleri
seen = {}                     # cihaz -> son istek zamani
cfg_seen = {}                 # cihaz -> elindeki ayarin surumu ("sv")
buckets = {}                  # cihaz -> (dakika, adet, toplamlar, en yuksek aqi)
new_ips = {}                  # istemci IP -> (gun, internetten acilan kayit)
listeners = defaultdict(set)  # cihaz -> SSE kuyruklari
served = {}                   # cihaz id ya da istemci IP -> (seq, zaman); imzasiz manifest.sig kimlik tasimaz


# ---------------------------------------------------------------- telemetri

def flush(dev_id):
    b = buckets.pop(dev_id, None)
    if not b:
        return
    t, n, s, mx = b
    avg = [x / n for x in s]
    sets = ','.join('%s=(%s*n+excluded.%s*excluded.n)/(n+excluded.n)' % (f, f, f) for f in FIELDS)
    db.execute('INSERT INTO telemetry VALUES(?,?,?,?,?,?,?,?,?,?,?) ON CONFLICT DO UPDATE SET '
               + sets + ',aqi_max=max(aqi_max,excluded.aqi_max),n=n+excluded.n',
               (dev_id, t, n, *avg, mx))


def accumulate(dev_id, v):
    t = now() // 60 * 60
    b = buckets.get(dev_id)
    if b and b[0] != t:
        flush(dev_id)
        b = None
    if b is None:
        b = (t, 0, [0] * len(FIELDS), 0)
    buckets[dev_id] = (t, b[1] + 1, [a + v[f] for a, f in zip(b[2], FIELDS)], max(b[3], v['aqi']))


def rollup(since):
    """Dakika satirlarindan saatlik ozet. since saat basi olmali ve o saatin dakikalari silinmemis olmali."""
    avg = ','.join('sum(%s*n)/sum(n)' % f for f in FIELDS)
    db.execute('INSERT OR REPLACE INTO telemetry_h SELECT device_id, t/3600*3600 AS b, sum(n),' + avg +
               ',min(aqi),max(aqi_max),min(temp),max(temp),min(hum),max(hum) '
               'FROM telemetry WHERE t>=? AND ' + MINUTE_OK + ' GROUP BY device_id, b', (since,))


UNCLAIMED = 'net=1 AND NOT EXISTS(SELECT 1 FROM phones p WHERE p.device_id=devices.id)'


def purge_unclaimed():
    """Yalniz kendi (sifreli) kaydolmus ve telefonu olmayan cihazlar. Gercek bir cihazsa 401 alinca kendi yeniden kaydolur."""
    t = now()
    for d in db.execute(f'SELECT id, ctr, max(created, coalesce(report_at,0), coalesce(state_at,0)) AS at '
                        f'FROM devices WHERE {UNCLAIMED}').fetchall():
        idle = t - max(d['at'], int(seen.get(d['id'], 0)))
        if idle > (UNUSED_S if d['ctr'] == 0 else UNCLAIMED_DAYS * 86400) and d['id'] not in buckets:
            db.execute('DELETE FROM devices WHERE id=?', (d['id'],))
            for x in (last, seen, cfg_seen, served):
                x.pop(d['id'], None)


async def housekeeping():
    while True:
        await asyncio.sleep(60)
        t = now()
        for d in [d for d, b in buckets.items() if b[0] < t // 60 * 60]:
            flush(d)
        expire_commands()
        rollup(t // 3600 * 3600 - 3600)
        db.execute('DELETE FROM telemetry WHERE t < ?', (t - RETENTION_DAYS * 86400,))
        db.execute('DELETE FROM bad_packets WHERE id <= (SELECT max(id) FROM bad_packets) - ?', (BAD_KEEP,))
        db.execute('DELETE FROM telemetry_h WHERE t < ?', (t - HOURLY_DAYS * 86400,))
        db.execute('DELETE FROM commands WHERE created < ?', (t - 30 * 86400,))
        for ip in [i for i, x in served.items() if x[1] < t - 600]:
            del served[ip]
        for ip in [i for i, x in new_ips.items() if x[0] != t // 86400]:
            del new_ips[ip]
        purge_unclaimed()


@contextlib.asynccontextmanager
async def lifespan(_):
    global db
    db = connect()
    enr.load()
    rollup((now() - RETENTION_DAYS * 86400) // 3600 * 3600 + 7200)   # eski dakikalar ve kapali kalinan sure
    task = asyncio.create_task(housekeeping())
    yield
    task.cancel()
    for d in list(buckets):
        flush(d)
    db.close()


def reply_signature(key: str, path: str, ctr: str, status: int, body: bytes) -> str:
    """X-Trusens-RSig: hex HMAC-SHA256(anahtar, R \\n yol \\n istegin ctr'si \\n durum \\n govde).
    ctr her istekte degistigi icin eski bir cevap yeniden oynatilamaz (esp srvlink.c)."""
    msg = b'R\n%s\n%s\n%d\n' % (path.encode(), ctr.encode(), status) + body
    return hmac.new(bytes.fromhex(key), msg, hashlib.sha256).hexdigest()


class SignedRoute(APIRoute):
    """Imzasi dogrulanmis cihaz POST'larinin cevabini cihazin anahtariyla imzalar."""

    def get_route_handler(self):
        handler = super().get_route_handler()

        async def wrapped(req: Request):
            resp = await handler(req)
            who = getattr(req.state, 'signed', None)
            if who and req.method == 'POST':
                resp.headers['X-Trusens-RSig'] = reply_signature(*who, resp.status_code, resp.body)
            return resp

        return wrapped


app = FastAPI(title='Trusens', lifespan=lifespan, docs_url=None, redoc_url=None, openapi_url=None)
app.router.route_class = SignedRoute


def push(dev_id, event, data):
    for q in listeners.get(dev_id, ()):
        if q.full():
            q.get_nowait()        # yavas telefon: en eskiyi at
        q.put_nowait((event, data))


# ---------------------------------------------------------------- cihaz tarafi

def client_ip(req: Request) -> str:
    return req.headers.get('x-real-ip') or (req.client.host if req.client else '?')


def get_device(dev_id, create=False):
    d = db.execute('SELECT * FROM devices WHERE id=?', (dev_id,)).fetchone()
    if d is None and create:
        if db.execute('SELECT count(*) FROM devices').fetchone()[0] >= MAX_DEVICES:
            raise HTTPException(403, 'cihaz siniri doldu')
        db.execute('INSERT INTO devices(id,name,created) VALUES(?,?,?)',
                   (dev_id, 'Trusens-' + dev_id[-6:].upper(), now()))
        d = get_device(dev_id)
    return d


async def read_json(req: Request) -> tuple[bytes, dict]:
    body = b''
    async for chunk in req.stream():
        body += chunk
        if len(body) > 4096:
            raise HTTPException(413)
    try:
        j = json.loads(body)
        if not isinstance(j, dict):
            raise ValueError
    except ValueError:
        raise HTTPException(400, 'JSON hatali')
    return body, j


def is_public(req: Request) -> bool:
    return req.headers.get('x-trusens-genel') == '1'


def check_signature(req: Request, d, body: bytes):
    """X-Trusens-Ctr: her istekte artan sayi. X-Trusens-Sig: hex HMAC-SHA256(anahtar,
    METHOD \\n yol \\n ctr \\n govde). ESP istekleri tek kilit altinda, sirayla gondermeli."""
    ctr = req.headers.get('x-trusens-ctr', '')
    if not re.fullmatch(r'[0-9]{1,18}', ctr):
        raise HTTPException(401, 'imza yok')
    msg = b'%s\n%s\n%s\n' % (req.method.encode(), req.url.path.encode(), ctr.encode()) + body
    want = hmac.new(bytes.fromhex(d['key']), msg, hashlib.sha256).hexdigest()
    if not hmac.compare_digest(want.encode(), req.headers.get('x-trusens-sig', '').lower().encode()):
        raise HTTPException(401, 'imza hatali')
    if int(ctr) <= d['ctr']:
        raise HTTPException(401, 'sayac eski')
    db.execute('UPDATE devices SET ctr=? WHERE id=?', (int(ctr), d['id']))
    req.state.signed = (d['key'], req.url.path, ctr)


async def device_request(req: Request, signed_only=False):
    """Govdedeki id'yi bulur, cihazin anahtari varsa imzayi zorunlu tutar."""
    signed_only = signed_only or is_public(req)
    body, j = await read_json(req)
    dev_id = str(j.get('id', '')).lower()
    if not ID_RE.match(dev_id):
        raise HTTPException(400, 'id hatali')
    d = get_device(dev_id, create=not signed_only)
    if d is None:
        raise HTTPException(401, 'cihaz bilinmiyor')
    if d['key']:
        check_signature(req, d, body)
    elif signed_only:
        raise HTTPException(401, 'cihaz anahtari kayitli degil')
    seen[dev_id] = time.time()
    return d, j


def device_get(req: Request):
    """GET: imzaliysa cihaz, ev agindan imzasizsa None. Internetten imzasiz gecmez."""
    dev_id = req.headers.get('x-trusens-id', '').lower()
    d = get_device(dev_id) if ID_RE.match(dev_id) else None
    if d is None or not d['key']:
        if dev_id or is_public(req):
            raise HTTPException(401, 'cihaz bilinmiyor')
        return None
    check_signature(req, d, b'')
    seen[dev_id] = time.time()
    return d


def expire_commands():
    db.execute("UPDATE commands SET status='expired', updated=? "
               "WHERE status IN ('queued','sent') AND created < ?", (now(), now() - CMD_TTL_S))


def device_reply(d, j):
    """Bekleyen komutlar yalniz bunu destekledigini bildiren ("cap":1) yazilima verilir."""
    cap = 1 if j.get('cap') == 1 else 0
    if cap != d['cap']:
        db.execute('UPDATE devices SET cap=? WHERE id=?', (cap, d['id']))
    out = []
    if cap:
        expire_commands()
        for c in db.execute("SELECT * FROM commands WHERE device_id=? AND (status='queued' OR "
                            "(status='sent' AND updated<=?)) ORDER BY id LIMIT 4",
                            (d['id'], now() - CMD_RESEND_S)).fetchall():
            out.append({'id': c['id'], 'c': c['cmd'], 'a': c['arg']})
            db.execute("UPDATE commands SET status='sent', updated=? WHERE id=?", (now(), c['id']))
    r = {'ok': 1, 'cmds': out}
    a = rel.active(db, d)
    if a:
        r['seq'] = a['seq']       # ESP v6: kendi gordugunden buyukse manifesti hemen kontrol eder
    if type(j.get('sv')) is int:  # ESP v7: saat, haftalik program ve seri no (esp schedule.h)
        c = device_config(d['id'], j.get('sm') == 1)
        cfg_seen[d['id']] = j['sv']
        r['t'] = now()
        if j['sv'] != c['v']:
            r['cfg'] = c
    return r


NO_WEEK = '00' * 42
NO_MODES = '0' * 336


def settings_of(dev_id):
    return db.execute('SELECT * FROM settings WHERE device_id=?', (dev_id,)).fetchone()


def zone(tz):
    try:
        return ZoneInfo(tz) if tz else None
    except (KeyError, ValueError, OSError):
        return None


def device_config(dev_id, modes=True):
    """m (aralik ayarlari) yalniz alabilen yazilima ve ayar varsa verilir: ESP v7'nin cevap yeri dar.
    v ayarin icerigine baglidir: yaz saatine gecince off, dolayisiyla v de degisir."""
    s = settings_of(dev_id)
    z = zone(s['tz']) if s else None
    off = int(datetime.fromtimestamp(now(), z).utcoffset().total_seconds() // 60) if z \
        else s['offset_min'] if s else 0
    c = {'en': s['enabled'] if s else 0, 'w': s['week'] or NO_WEEK if s else NO_WEEK, 'off': off,
         'sn': s['serial'] if s else ''}
    if modes and s and s['modes'].strip('0'):
        c['m'] = s['modes']
    c['v'] = zlib.crc32(json.dumps(c, sort_keys=True).encode()) or 1
    return c


def calibration(dev_id):
    s = settings_of(dev_id)
    return {'temp': s['temp_off'] if s else 0, 'hum': s['hum_off'] if s else 0,
            'humPoly': json.loads(s['hum_poly']) if s and s['hum_poly'] else None}


@app.post('/trusens/sensor')
async def sensor(req: Request):
    d, j = await device_request(req)
    v = {}
    for f in FIELDS:
        x = j.get(f)
        if type(x) is not int or not -32768 <= x <= 65535:
            raise HTTPException(400, f + ' hatali')
        v[f] = x
    if not (0 <= v['aqi'] <= AQI_MAX and TEMP_MIN <= v['temp'] <= TEMP_MAX and HUM_MIN <= v['hum'] <= HUM_MAX
            and v['voc'] >= 0 and all(0 <= v[f] <= PM_MAX for f in ('pm1', 'pm25', 'pm10'))):
        # bir alan bozuksa paketin tamami supheli: ne gecmise ne canli ekrana
        db.execute('INSERT INTO bad_packets(device_id,t,body) VALUES(?,?,?)', (d['id'], now(), json.dumps(j)[:400]))
        return device_reply(d, j)
    accumulate(d['id'], v)        # gecmis ham saklanir, duzeltme sorguda eklenir
    v['tempRaw'], v['humRaw'] = v['temp'], v['hum']
    c = calibration(d['id'])
    for f in ('temp', 'hum'):
        v[f] = corrected(f, v[f], c)
    n = j.get('n')
    v['n'] = n if type(n) is int else 0
    v['t'] = int(time.time() * 1000)
    last[d['id']] = v
    push(d['id'], 'sensor', v)
    return device_reply(d, j)


@app.post('/trusens/dev/poll')
async def dev_poll(req: Request):
    """SensorPod susunca da komut alabilmek icin."""
    d, j = await device_request(req)
    return device_reply(d, j)


def parse_state(hexs):
    """GD32 STATE, 16 bayt (uygulamadaki TrusensGatt.parseState ile ayni yerlesim)."""
    try:
        b = bytes.fromhex(hexs)
    except (ValueError, TypeError):
        raise HTTPException(400, 'state hatali')
    if len(b) != 16:
        raise HTTPException(400, 'state 16 bayt olmali')
    if not any(b):
        return None
    f = b[3]
    return {'power': b[1] != 0, 'speed': b[2], 'night': bool(f & 1), 'keyLock': bool(f & 2),
            'uvOn': bool(f & 4), 'uvExpired': bool(f & 8), 'ion': bool(f & 16),
            'timerHours': b[4], 'timerLeftMin': b[5] | b[6] << 8, 'carbonPct': b[7],
            'hepaPct': b[8], 'uvPct': b[9], 'fanPwmPct': b[10]}


def save_state(dev_id, hexs):
    st = parse_state(hexs)
    if st:
        db.execute('UPDATE devices SET state=?, state_at=? WHERE id=?', (json.dumps(st), now(), dev_id))
        push(dev_id, 'state', st)


@app.post('/trusens/dev/state')
async def dev_state(req: Request):
    d, j = await device_request(req)
    save_state(d['id'], j.get('state'))
    return device_reply(d, j)


@app.post('/trusens/dev/cmd_result')
async def cmd_result(req: Request):
    d, j = await device_request(req)
    if type(j.get('cmd')) is not int or type(j.get('status')) is not int:
        raise HTTPException(400)
    st = 'done' if j['status'] == 0 else 'failed'
    n = db.execute("UPDATE commands SET status=?, updated=? WHERE id=? AND device_id=? "
                   "AND status IN ('queued','sent')", (st, now(), j['cmd'], d['id'])).rowcount
    if n:
        push(d['id'], 'command', {'id': j['cmd'], 'status': st})
    if j.get('state'):
        save_state(d['id'], j['state'])
    return {'ok': 1}


@app.post('/trusens/dev/enroll')
async def enroll(req: Request):
    """Ilk gorulene guven: anahtari olmayan cihaz bir kez anahtar kaydeder, kayitli anahtar degismez.
    ESP v9+ anahtari sifreli yollar (enroll.py); acik anahtar (v8 ve oncesi) yalniz ev aginda gecer."""
    _, j = await read_json(req)
    dev_id = str(j.get('id', '')).lower()
    if not ID_RE.match(dev_id):
        raise HTTPException(400)
    if 'epk' in j:
        key = enr.open_key(dev_id, j)
        if key is None:
            raise HTTPException(400, 'kayit cozulemedi')
    elif is_public(req):
        raise HTTPException(403, 'sifresiz anahtar yalniz ev aginda kaydedilir')
    else:
        key = str(j.get('key', '')).lower()
        if not re.fullmatch(r'[0-9a-f]{64}', key):
            raise HTTPException(400)
    d = get_device(dev_id)
    if d is None and is_public(req):
        ip, day = client_ip(req), now() // 86400
        n = new_ips.get(ip, (day, 0))
        n = n[1] if n[0] == day else 0
        if n >= NEW_PER_IP_DAY or \
                db.execute(f'SELECT count(*) FROM devices WHERE {UNCLAIMED}').fetchone()[0] >= MAX_UNCLAIMED:
            raise HTTPException(429, 'cok fazla yeni kayit')
        new_ips[ip] = (day, n + 1)
    if d is None:
        d = get_device(dev_id, create=True)
        if 'epk' in j:
            db.execute('UPDATE devices SET net=1 WHERE id=?', (dev_id,))
    if d['key'] and not hmac.compare_digest(d['key'], key):
        raise HTTPException(409, 'bu cihazin baska anahtari kayitli')
    if not d['key']:
        db.execute('UPDATE devices SET key=?, ctr=0 WHERE id=?', (key, dev_id))
    return {'ok': 1}


def drop_phones(dev_id, where='1', args=()):
    """Telefonlari sil; cihazin davetleri ve silinen telefonlarin bekleyen komutlari da duser. tx icinde cagrilir."""
    sel = f'SELECT id FROM phones WHERE device_id=? AND {where}'
    db.execute(f"UPDATE commands SET status='expired', updated=? WHERE device_id=? AND status IN ('queued','sent') "
               f'AND phone_id IN ({sel})', (now(), dev_id, dev_id, *args))
    db.execute('DELETE FROM invites WHERE device_id=?', (dev_id,))
    return db.execute(f'DELETE FROM phones WHERE device_id=? AND {where}', (dev_id, *args)).rowcount


def pair_key(d, j) -> str | None:
    """ESP v2+: ek = anahtar XOR HMAC(cihaz anahtari, "trusens-pair-key" n)[:16]. Eski ESP acik "key" yollar."""
    if 'ek' not in j:
        key = str(j.get('key', '')).lower()
        return key if re.fullmatch(r'[0-9a-f]{32}', key) else None
    n, ek = str(j.get('n', '')), str(j['ek'])
    if not (re.fullmatch(r'[0-9a-f]{32}', n) and re.fullmatch(r'[0-9a-f]{32}', ek)):
        return None
    pad = hmac.new(bytes.fromhex(d['key']), b'trusens-pair-key' + bytes.fromhex(n), hashlib.sha256).digest()
    return bytes(a ^ b for a, b in zip(bytes.fromhex(ek), pad)).hex()


@app.post('/trusens/dev/pair')
async def dev_pair(req: Request):
    """BLE'den gelen telefon anahtari. Imzasiz cihazdan asla kabul edilmez."""
    d, j = await device_request(req, signed_only=True)
    key = pair_key(d, j)
    if key is None:
        raise HTTPException(400)
    name = str(j.get('name') or 'Telefon')[:40]
    only = j.get('only') is True         # PIN belirlendi ya da degisti: digerleri yeni PIN'i girmeli
    with tx(db):
        if only:
            drop_phones(d['id'], 'token_hash<>?', (h(key),))
        db.execute('INSERT OR IGNORE INTO phones(device_id,name,token_hash,created) VALUES(?,?,?,?)',
                   (d['id'], name, h(key), now()))
    if only:
        push(d['id'], 'close', {})
    return {'ok': 1}


@app.post('/trusens/dev/reset')
async def dev_reset(req: Request):
    d, _ = await device_request(req, signed_only=True)
    with tx(db):
        drop_phones(d['id'])
    push(d['id'], 'close', {})
    return {'ok': 1}


# ---- OTA (ESP'nin mevcut istekleri) ----

@app.get('/trusens/manifest.json')
async def manifest(req: Request, id: str = ''):
    d = device_get(req)
    who = d['id'] if d else client_ip(req)
    if d is None and ID_RE.match(id.lower()):
        d = get_device(id.lower(), create=True)
        seen[d['id']] = time.time()
    r = rel.active(db, d) if d else None
    if r is None:
        raise HTTPException(404, 'yayin yok')
    served[who] = (r['seq'], now())
    return Response(r['manifest'], media_type='application/json')


@app.get('/trusens/manifest.sig')
async def manifest_sig(req: Request):
    # ESP imzayi manifestten hemen sonra, kimliksiz ister: ayni IP'ye verilen yayinla eslesir
    d = device_get(req)
    s = served.get(d['id'] if d else client_ip(req))
    r = db.execute('SELECT sig FROM releases WHERE seq=?', (s[0],)).fetchone() if s else None
    if r is None:
        raise HTTPException(404)
    return Response(r['sig'], media_type='application/octet-stream')


@app.post('/trusens/report')
async def report(req: Request):
    d, j = await device_request(req)
    for k in ('seq', 'esp', 'cc', 'gd'):
        if type(j.get(k)) is not int:
            raise HTTPException(400, k + ' hatali')
    db.execute('UPDATE devices SET report=?, report_at=? WHERE id=?', (json.dumps(j), now(), d['id']))
    push(d['id'], 'update', updates_of(get_device(d['id'])))
    return {'ok': 1}


class Publish(BaseModel):
    manifest: str
    sig: str
    files: dict[str, str]
    notes: str = Field('', max_length=2000)


def do_publish(manifest: bytes, sig: bytes, files: dict[str, str], notes: str) -> dict:
    try:
        r = rel.publish(db, manifest, sig, files, notes)
    except rel.PublishError as e:
        raise HTTPException(400, str(e))
    except (KeyError, TypeError, ValueError):
        raise HTTPException(400, 'yayin bozuk')
    r['version'] = rel.label({'manifest': manifest})
    for d in list(listeners):
        dev = get_device(d)
        if dev:
            push(d, 'update', updates_of(dev))
    return r


@app.post('/trusens/publish')
async def publish(p: Publish):
    try:
        manifest, sig = base64.b64decode(p.manifest), base64.b64decode(p.sig)
    except ValueError:
        raise HTTPException(400, 'yayin bozuk')
    return do_publish(manifest, sig, p.files, p.notes)


@app.post('/trusens/paket')
async def publish_package(req: Request):
    """Tek dosyalik yayin: govde trusens_v<CC>.<ESP>.<GD>.bin paketinin kendisi."""
    blob = await req.body()                      # boyutu nginx sinirlar (4 MB)
    try:
        parts = rel.unpack(blob)
    except rel.PublishError as e:
        raise HTTPException(400, str(e))
    return do_publish(*parts)


@app.get('/trusens/canli')
async def live_page():
    return HTMLResponse(LIVE_HTML)


@app.get('/trusens/canli.json')
async def live_json():
    t = time.time() * 1000
    return {k: dict(v, _yas=(t - v['t']) / 1000) for k, v in last.items()}


@app.get('/trusens/{name}')
async def image(req: Request, name: str):
    device_get(req)
    if not rel.FILE_RE.match(name) or not os.path.exists(rel.file_path(name)):
        raise HTTPException(404)
    return FileResponse(rel.file_path(name), media_type='application/octet-stream')


# ---------------------------------------------------------------- telefon tarafi

async def phone(req: Request):
    a = req.headers.get('authorization', '')
    p = db.execute('SELECT * FROM phones WHERE token_hash=?', (h(a[7:]),)).fetchone() \
        if a.startswith('Bearer ') else None
    if p is None:
        raise HTTPException(401, 'anahtar gecersiz')
    if (p['last_seen'] or 0) < now() - 60:
        db.execute('UPDATE phones SET last_seen=? WHERE id=?', (now(), p['id']))
    return p


async def device(dev_id: str, p=Depends(phone)):
    if p['device_id'] != dev_id.lower():
        raise HTTPException(404, 'cihaz bulunamadi')
    return get_device(p['device_id'])


def is_online(dev_id):
    return time.time() - seen.get(dev_id, 0) < ONLINE_S


def updates_of(d):
    p = rel.pending(db, d)
    a = rel.active(db, d)
    out = {'current': None, 'pending': None, 'history': []}
    if a:
        out['current'] = {'seq': a['seq'], 'version': rel.label(a), 'versions': rel.versions(a), 'notes': a['notes'],
                          'stage': rel.stage(a, d)}
    if p:
        out['pending'] = {'seq': p['seq'], 'version': rel.label(p), 'versions': rel.versions(p), 'notes': p['notes'],
                          'stage': 'WAITING_APPROVAL', 'postponedUntil': d['postponed_until']}
    out['history'] = [dict(x) for x in db.execute(
        'SELECT a.seq, a.phone_name AS phone, a.at, r.notes FROM approvals a JOIN releases r USING(seq) '
        'WHERE a.device_id=? ORDER BY a.seq DESC LIMIT 20', (d['id'],))]
    return out


@app.get('/api/health')
async def health():
    db.execute('SELECT 1')
    return {'ok': True}


@app.get('/api/kayit-anahtari')
async def enroll_pub():
    """ESP'nin enroll_pub.h dosyasina yazilan acik anahtar; gizli degildir."""
    return {'pub': enr.pub_hex()}


@app.get('/api/phones/me')
async def me(p=Depends(phone)):
    d = get_device(p['device_id'])
    return {'phoneId': p['id'], 'phoneName': p['name'], 'deviceId': d['id'], 'deviceName': d['name'],
            'aqiThreshold': p['aqi_threshold']}


class PushBody(BaseModel):
    fcmToken: str | None = Field(None, max_length=512)
    aqiThreshold: int = Field(100, ge=1, le=500)


@app.put('/api/phones/me/push')
async def set_push(b: PushBody, p=Depends(phone)):
    db.execute('UPDATE phones SET fcm_token=?, aqi_threshold=? WHERE id=?',
               (b.fcmToken, b.aqiThreshold, p['id']))
    return {'ok': True}


@app.get('/api/devices/{dev_id}/state')
async def state(d=Depends(device)):
    rep = json.loads(d['report']) if d['report'] else None
    c = calibration(d['id'])
    return {'id': d['id'], 'name': d['name'], 'online': is_online(d['id']),
            'lastSeen': int(seen[d['id']]) if d['id'] in seen else None,
            'remoteControl': bool(d['cap']),
            'calib': {'tempOffset': c['temp'], 'humOffset': c['hum'], 'humPoly': c['humPoly']},  # yalniz BLE'den okunan ham degere uygulanir
            'sensor': last.get(d['id']),
            'serial': (settings_of(d['id']) or {'serial': ''})['serial'] or None,
            'state': json.loads(d['state']) if d['state'] else None, 'stateAt': d['state_at'],
            'versions': {k: rep[k] for k in ('esp', 'cc', 'gd')} if rep else None,
            'diag': rep, 'diagAt': d['report_at']}


class NameBody(BaseModel):
    name: str = Field(min_length=1, max_length=40)


@app.put('/api/devices/{dev_id}/name')
async def rename(b: NameBody, d=Depends(device)):
    db.execute('UPDATE devices SET name=? WHERE id=?', (b.name, d['id']))
    return {'ok': True}


class ScheduleBody(BaseModel):
    enabled: bool
    week: str = Field(pattern=r'^[0-9a-fA-F]{84}$')
    modes: str = Field(NO_MODES, pattern=r'^[0-9aA]{336}$')
    tz: str = Field('', max_length=64)
    utcOffsetMin: int | None = Field(None, ge=-1080, le=1080)


def schedule_of(d):
    c, s = device_config(d['id']), settings_of(d['id'])
    return {'enabled': bool(c['en']), 'week': c['w'], 'modes': c.get('m', NO_MODES), 'tz': s['tz'] or None if s else None,
            'applied': cfg_seen.get(d['id']) == c['v']}


@app.get('/api/devices/{dev_id}/schedule')
async def get_schedule(d=Depends(device)):
    return schedule_of(d)


@app.put('/api/devices/{dev_id}/schedule')
async def put_schedule(b: ScheduleBody, d=Depends(device)):
    """7 gun (Pazartesi = 0) x 48 yarim saat, LSB once. modes: yarim saat basina bir hane,
    0 = hiz ve UV'ye dokunma, yoksa 1 + hiz (0..4) + 5 * uv (0/1). tz taninmazsa sabit utcOffsetMin kullanilir."""
    tz = b.tz if zone(b.tz) else ''
    if not tz and b.utcOffsetMin is None:
        raise HTTPException(400, 'saat dilimi hatali')
    db.execute('INSERT INTO settings(device_id,enabled,week,tz,offset_min,modes) VALUES(?,?,?,?,?,?) '
               'ON CONFLICT DO UPDATE SET enabled=excluded.enabled, week=excluded.week, tz=excluded.tz, '
               'offset_min=excluded.offset_min, modes=excluded.modes',
               (d['id'], int(b.enabled), b.week.lower(), tz, b.utcOffsetMin or 0, b.modes.lower()))
    return schedule_of(d)


@app.get('/api/devices/{dev_id}/telemetry')
async def telemetry(req: Request, step: int = 300, d=Depends(device)):
    try:
        to = int(req.query_params.get('to', now()))
        frm = int(req.query_params.get('from', to - 86400))
    except ValueError:
        raise HTTPException(400)
    if step < 60 or step % 60 or to <= frm or (to - frm) / step > 3000:
        raise HTTPException(400, 'aralik ya da step hatali')
    if step >= 3600 or frm < now() - RETENTION_DAYS * 86400:
        ok = HOUR_OK
        table, mm = 'telemetry_h', {f: (f + '_min', f + '_max') for f in ('aqi', 'temp', 'hum')}
    else:
        ok = MINUTE_OK
        table, mm = 'telemetry', {'aqi': ('aqi', 'aqi_max'), 'temp': ('temp', 'temp'), 'hum': ('hum', 'hum')}
    names = [f + x for f in mm for x in ('Min', 'Max')]
    cols = ','.join('round(sum(%s*n)/sum(n),1) AS %s' % (f, f) for f in FIELDS)
    rows = db.execute('SELECT t/?*? AS b, ' + cols + ''.join(', round(min(%s),1) AS %sMin, round(max(%s),1) AS %sMax' % (a, f, b, f)
                                                            for f, (a, b) in mm.items()) + ' FROM ' + table + ' '
                      'WHERE device_id=? AND t>=? AND t<? AND ' + ok + ' GROUP BY b ORDER BY b',
                      (step, step, d['id'], frm, to)).fetchall()
    c = calibration(d['id'])
    return {'step': step, 'points': [{'t': r['b'], **{k: corrected(k, r[k], c) for k in (*FIELDS, *names)}} for r in rows]}


@app.get('/api/devices/{dev_id}/live')
async def live(p=Depends(phone), d=Depends(device)):
    q = asyncio.Queue(maxsize=16)
    dev_id, token = d['id'], p['token_hash']     # id degil: silinen telefonun id'si yeniden verilebilir

    async def gen():
        listeners[dev_id].add(q)
        try:
            if dev_id in last:
                yield 'event: sensor\ndata: %s\n\n' % json.dumps(last[dev_id])
            while True:
                try:
                    ev, data = await asyncio.wait_for(q.get(), 15)
                except asyncio.TimeoutError:
                    ev, data = None, None
                # her olayda bakilir: dolu kuyrukta 'close' dusse de akis kapanir
                if not db.execute('SELECT 1 FROM phones WHERE token_hash=?', (token,)).fetchone():
                    return
                if ev is None:
                    yield ': bekliyor\n\n'
                elif ev != 'close':
                    yield 'event: %s\ndata: %s\n\n' % (ev, json.dumps(data))
        finally:
            listeners[dev_id].discard(q)
            if not listeners[dev_id]:
                del listeners[dev_id]

    return StreamingResponse(gen(), media_type='text/event-stream',
                             headers={'Cache-Control': 'no-store', 'X-Accel-Buffering': 'no'})


class Command(BaseModel):
    cmd: int
    arg: int


def queue_command(d, pid, cmd, arg):
    t = now()
    return db.execute("INSERT INTO commands(device_id,phone_id,cmd,arg,status,created,updated) "
                      "VALUES(?,?,?,?,'queued',?,?)", (d['id'], pid, cmd, arg, t, t)).lastrowid


@app.post('/api/devices/{dev_id}/commands', status_code=202)
async def command(c: Command, p=Depends(phone), d=Depends(device)):
    if c.cmd not in CTRL_ARGS or c.arg not in CTRL_ARGS[c.cmd]:
        raise HTTPException(400, 'komut hatali')
    if not is_online(d['id']):
        raise HTTPException(409, 'cihaz cevrim disi')
    if not d['cap']:
        raise HTTPException(409, 'cihaz yazilimi uzaktan komutu desteklemiyor')
    return {'id': queue_command(d, p['id'], c.cmd, c.arg), 'status': 'queued'}


@app.get('/api/devices/{dev_id}/commands/{cid}')
async def command_status(cid: int, d=Depends(device)):
    expire_commands()
    c = db.execute('SELECT id,cmd,arg,status FROM commands WHERE id=? AND device_id=?', (cid, d['id'])).fetchone()
    if c is None:
        raise HTTPException(404)
    return dict(c)


@app.get('/api/devices/{dev_id}/updates')
async def updates(d=Depends(device)):
    return updates_of(d)


@app.post('/api/devices/{dev_id}/updates/{seq}/approve')
async def approve(seq: int, p=Depends(phone), d=Depends(device)):
    if not rel.approve(db, d, seq, p):
        raise HTTPException(409, 'bu surum onay beklemiyor')
    # ESP v6 yeni yayini cevaplardaki seq'ten gorur; v5'e komut gerekir ve o yalniz cap 1 iken sorar
    esp = json.loads(d['report']).get('esp', 0) if d['report'] else 0
    immediate = is_online(d['id']) and (bool(d['cap']) or esp >= 6)
    if immediate and esp < 6:
        queue_command(d, p['id'], CHECK_NOW, 0)
    # immediate degilse ESP acilista ya da en gec 60 dk icinde kendisi kontrol eder
    return {'ok': True, 'immediate': immediate}


@app.post('/api/devices/{dev_id}/updates/{seq}/postpone')
async def postpone(seq: int, d=Depends(device)):
    r = rel.pending(db, d)
    if r is None or r['seq'] != seq:
        raise HTTPException(409, 'bu surum onay beklemiyor')
    until = now() + 86400
    db.execute('UPDATE devices SET postponed_until=? WHERE id=?', (until, d['id']))
    return {'postponedUntil': until}


@app.post('/api/devices/{dev_id}/share')
async def share(d=Depends(device)):
    code, exp = new_invite(db, d['id'])
    return {'code': code, 'expires': exp}


class Redeem(BaseModel):
    code: str = Field(max_length=100)
    name: str = Field('Telefon', min_length=1, max_length=40)


@app.post('/api/share/redeem')
async def redeem(b: Redeem):
    with tx(db):
        i = db.execute('DELETE FROM invites WHERE code_hash=? RETURNING device_id, expires',
                       (h(b.code),)).fetchone()
        ok = i is not None and i['expires'] >= now()
        if ok:
            token = secrets.token_urlsafe(32)
            db.execute('INSERT INTO phones(device_id,name,token_hash,created) VALUES(?,?,?,?)',
                       (i['device_id'], b.name, h(token), now()))
    if not ok:
        raise HTTPException(404, 'kod gecersiz ya da suresi dolmus')
    return {'token': token, 'deviceId': i['device_id'], 'deviceName': get_device(i['device_id'])['name']}


@app.get('/api/devices/{dev_id}/phones')
async def phones(p=Depends(phone), d=Depends(device)):
    return [{'id': x['id'], 'name': x['name'], 'created': x['created'], 'lastSeen': x['last_seen'],
             'me': x['id'] == p['id']}
            for x in db.execute('SELECT * FROM phones WHERE device_id=? ORDER BY id', (d['id'],))]


@app.delete('/api/devices/{dev_id}/phones/{pid}')
async def remove_phone(pid: int, d=Depends(device)):
    if not db.execute('SELECT 1 FROM phones WHERE id=? AND device_id=?', (pid, d['id'])).fetchone():
        raise HTTPException(404)
    with tx(db):
        drop_phones(d['id'], 'id=?', (pid,))
    push(d['id'], 'close', {})
    return {'ok': True}
