import base64, hashlib, hmac, json, os, subprocess, sys

import pytest
from cryptography.hazmat.primitives import hashes, serialization
from cryptography.hazmat.primitives.asymmetric import ec
from fastapi.testclient import TestClient

from app import main as M
from app import db as D

DEV = 'a0b1c2d3e4f5'
S = {'id': DEV, 'n': 1, 'aqi': 42, 'temp': -3, 'hum': 45, 'voc': 110, 'pm1': 5, 'pm25': 8, 'pm10': 12, 'raw': '2a'}


@pytest.fixture
def c(tmp_path, monkeypatch):
    monkeypatch.setenv('TRUSENS_DATA', str(tmp_path))
    for x in (M.last, M.seen, M.buckets, M.listeners, M.served, M.new_ips):
        x.clear()
    k = ec.generate_private_key(ec.SECP256R1())
    (tmp_path / 'ota_pub.pem').write_bytes(k.public_key().public_bytes(
        serialization.Encoding.PEM, serialization.PublicFormat.SubjectPublicKeyInfo))
    with TestClient(M.app) as cl:
        cl.key = k
        yield cl


def pub(c, seq, notes='', key=None, **ver):
    m, files = {'product': 'trusens-z2500', 'seq': seq}, {}
    for t, v in ver.items():
        d = ('%s-%d' % (t, v)).encode() * 10
        f = '%s_v%d.bin' % (t, v)
        m[t] = {'version': v, 'file': f, 'size': len(d), 'sha256': hashlib.sha256(d).hexdigest()}
        files[f] = base64.b64encode(d).decode()
    b = json.dumps(m).encode()
    sig = (key or c.key).sign(b, ec.ECDSA(hashes.SHA256()))
    return c.post('/trusens/publish', json={'manifest': base64.b64encode(b).decode(),
                  'sig': base64.b64encode(sig).decode(), 'files': files, 'notes': notes})


def phone(c, name='Tel'):
    code, _ = D.new_invite(M.db, DEV)
    r = c.post('/api/share/redeem', json={'code': code, 'name': name})
    assert r.status_code == 200
    assert c.post('/api/share/redeem', json={'code': code}).status_code == 404   # tek kullanim
    return {'Authorization': 'Bearer ' + r.json()['token']}


def test_current_esp_and_phone(c):
    assert c.post('/trusens/sensor', json=S).json() == {'ok': 1, 'cmds': []}
    a = phone(c)
    j = c.get(f'/api/devices/{DEV}/state', headers=a).json()
    assert j['online'] and j['sensor']['temp'] == -3 and not j['remoteControl']
    assert c.get(f'/api/devices/{DEV}/state').status_code == 401
    assert c.get('/api/devices/000000000000/state', headers=a).status_code == 404
    # bugunku ESP komut anlamaz: sessizce kaybolmamali
    assert c.post(f'/api/devices/{DEV}/commands', json={'cmd': 1, 'arg': 1}, headers=a).status_code == 409


def test_telemetry_merge(c, monkeypatch):
    t = [D.now() // 60 * 60]
    monkeypatch.setattr(M, 'now', lambda: t[0])
    c.post('/trusens/sensor', json=S)
    c.post('/trusens/sensor', json={**S, 'aqi': 44})
    M.flush(DEV)
    c.post('/trusens/sensor', json={**S, 'aqi': 46})     # ayni dakika, ikinci yazma
    t[0] += 60
    c.post('/trusens/sensor', json=S)
    a = phone(c)
    r = c.get(f'/api/devices/{DEV}/telemetry?from={t[0]-600}&to={t[0]+60}&step=60', headers=a).json()
    assert [(p['aqi'], p['aqiMax']) for p in r['points']] == [(44, 46)]


def test_commands(c):
    P = {**S, 'cap': 1}
    c.post('/trusens/sensor', json=P)
    a = phone(c)
    u = f'/api/devices/{DEV}/commands'
    assert c.post(u, json={'cmd': 4, 'arg': 3}, headers=a).status_code == 400
    cid = c.post(u, json={'cmd': 2, 'arg': 4}, headers=a).json()['id']
    assert c.post('/trusens/dev/poll', json={'id': DEV, 'cap': 1}).json()['cmds'] == [{'id': cid, 'c': 2, 'a': 4}]
    assert c.post('/trusens/sensor', json=P).json()['cmds'] == []      # hemen tekrar yok
    st = bytes([1, 1, 4, 0b101, 2, 0x2C, 1, 90, 80, 70, 100, 0, 0, 0, 0, cid]).hex()
    c.post('/trusens/dev/cmd_result', json={'id': DEV, 'cmd': cid, 'status': 0, 'state': st})
    assert c.get(f'{u}/{cid}', headers=a).json()['status'] == 'done'
    s = c.get(f'/api/devices/{DEV}/state', headers=a).json()['state']
    assert s['speed'] == 4 and s['night'] and s['uvOn'] and not s['keyLock'] and s['timerLeftMin'] == 300
    cid = c.post(u, json={'cmd': 1, 'arg': 0}, headers=a).json()['id']
    M.db.execute('UPDATE commands SET created=created-60 WHERE id=?', (cid,))
    assert c.post('/trusens/sensor', json=P).json()['cmds'] == []      # bayat komut gitmez
    assert c.get(f'{u}/{cid}', headers=a).json()['status'] == 'expired'


def test_signature_and_pair(c):
    K = '11' * 32
    pair = {'id': DEV, 'key': 'ab' * 16}
    c.post('/trusens/sensor', json=S)
    assert c.post('/trusens/dev/pair', json=pair).status_code == 401
    assert c.post('/trusens/dev/enroll', json={'id': DEV, 'key': K}).status_code == 200
    assert c.post('/trusens/dev/enroll', json={'id': DEV, 'key': '22' * 32}).status_code == 409
    assert c.post('/trusens/sensor', json=S).status_code == 401

    def signed(path, j, ctr):
        b = json.dumps(j).encode()
        g = hmac.new(bytes.fromhex(K), b'POST\n%s\n%d\n' % (path.encode(), ctr) + b, hashlib.sha256).hexdigest()
        return c.post(path, content=b, headers={'X-Trusens-Ctr': str(ctr), 'X-Trusens-Sig': g})
    assert signed('/trusens/dev/pair', pair, 5).status_code == 200
    assert signed('/trusens/dev/pair', pair, 5).status_code == 401     # tekrar oynatma
    a = {'Authorization': 'Bearer ' + 'ab' * 16}
    assert c.get('/api/phones/me', headers=a).json()['deviceId'] == DEV
    assert signed('/trusens/dev/reset', {'id': DEV}, 6).status_code == 200
    assert c.get('/api/phones/me', headers=a).status_code == 401


def esp_check(c, **v):
    m = c.get(f'/trusens/manifest.json?id={DEV}&esp=2&cc=102&gd=20')
    sig = c.get('/trusens/manifest.sig')
    c.key.public_key().verify(sig.content, m.content, ec.ECDSA(hashes.SHA256()))
    j = m.json()
    for t in ('esp', 'cc2640', 'gd32'):
        if t in j:
            assert hashlib.sha256(c.get('/trusens/' + j[t]['file']).content).hexdigest() == j[t]['sha256']
    return j['seq']


def rep(c, seq, **k):
    assert c.post('/trusens/report', json={'id': DEV, 'seq': seq, 'esp': 2, 'cc': 102, 'gd': 20,
                                          'cc_res': 0, 'gd_res': 0, **k}).status_code == 200


def test_update_gate(c):
    assert c.get(f'/trusens/manifest.json?id={DEV}').status_code == 404
    assert pub(c, 26, esp=2, cc2640=102, gd32=20).json()['baseline']
    assert esp_check(c) == 26
    rep(c, 26)
    a = phone(c)
    assert pub(c, 27, 'yeni', key=ec.generate_private_key(ec.SECP256R1()), gd32=21).status_code == 400
    assert pub(c, 26, gd32=21).status_code == 400
    assert not pub(c, 27, 'Fan sessiz', esp=2, cc2640=102, gd32=21).json()['baseline']
    assert esp_check(c) == 26                                          # onaysiz gitmez
    u = f'/api/devices/{DEV}/updates'
    assert c.get(u, headers=a).json()['pending']['notes'] == 'Fan sessiz'
    assert c.post(u + '/27/postpone', headers=a).status_code == 200
    assert c.post(u + '/28/approve', headers=a).status_code == 409
    assert c.post(u + '/27/approve', headers=a).json() == {'ok': True, 'immediate': False}
    assert c.get(u, headers=a).json()['current']['stage'] == 'APPROVED'
    assert esp_check(c) == 27
    rep(c, 27)
    assert c.get(u, headers=a).json()['current']['stage'] == 'INSTALLING_GD'
    rep(c, 27, gd_res=3)
    assert c.get(u, headers=a).json()['current']['stage'] == 'FAILED'
    rep(c, 27, gd=21)
    j = c.get(u, headers=a).json()
    assert j['current']['stage'] == 'DONE' and j['pending'] is None and j['history'][0]['phone'] == 'Tel'


def test_esp_failed(c):
    pub(c, 26, esp=2, cc2640=102, gd32=20)
    rep(c, 26)
    a = phone(c)
    pub(c, 27, esp=3, cc2640=103, gd32=20)
    u = f'/api/devices/{DEV}/updates'
    assert c.get(u, headers=a).json()['pending']['version'] == '103.3.20'
    c.post(u + '/27/approve', headers=a)
    rep(c, 27, cc=103)                                     # ESP geri dondu, digerleri kuruldu
    assert c.get(u, headers=a).json()['current']['stage'] == 'FAILED'
    rep(c, 27, esp=3, cc=103)
    assert c.get(u, headers=a).json()['current']['stage'] == 'DONE'


def test_check_now(c):
    pub(c, 1, gd32=1); pub(c, 2, gd32=2)
    c.post('/trusens/sensor', json={**S, 'cap': 1})
    a = phone(c)
    assert c.post(f'/api/devices/{DEV}/updates/2/approve', headers=a).json()['immediate']
    assert c.post('/trusens/sensor', json={**S, 'cap': 1}).json()['cmds'][0]['c'] == M.CHECK_NOW


def test_esp6_sees_seq(c):
    """ESP v6: GD32 baglantisi kopukken (cap 0) onayi cevaptaki seq'ten gorur."""
    poll = {'id': DEV, 'cap': 0}
    assert 'seq' not in c.post('/trusens/dev/poll', json=poll).json()
    pub(c, 1, esp=6, gd32=1); pub(c, 2, esp=6, gd32=2)
    rep(c, 1, esp=6)
    a = phone(c)
    assert c.post('/trusens/dev/poll', json=poll).json() == {'ok': 1, 'cmds': [], 'seq': 1}
    assert c.post(f'/api/devices/{DEV}/updates/2/approve', headers=a).json()['immediate']
    assert c.post('/trusens/dev/poll', json=poll).json() == {'ok': 1, 'cmds': [], 'seq': 2}


def test_phones(c):
    c.post('/trusens/sensor', json=S)
    a, b = phone(c, 'A'), phone(c, 'B')
    l = c.get(f'/api/devices/{DEV}/phones', headers=a).json()
    bid = next(x['id'] for x in l if not x['me'])
    assert c.delete(f'/api/devices/{DEV}/phones/{bid}', headers=a).status_code == 200
    assert c.get('/api/phones/me', headers=b).status_code == 401


def test_bad_input(c):
    for j in ({**S, 'id': '../x'}, {**S, 'aqi': 'x'}, {**S, 'aqi': 10**9}, {'id': DEV}):
        assert c.post('/trusens/sensor', json=j).status_code == 400
    assert c.post('/trusens/sensor', content='x' * 5000).status_code == 413
    assert c.get('/trusens/..%2ftrusens.db').status_code == 404


def test_public_gate(c):
    K, G, ctr = '33' * 32, {'X-Trusens-Genel': '1'}, [0]
    pub(c, 1, esp=3)
    assert c.post('/trusens/sensor', json=S, headers=G).status_code == 401
    assert M.get_device(DEV) is None                                   # internetten kayit acilmaz
    c.post('/trusens/sensor', json=S)
    assert c.post('/trusens/sensor', json=S, headers=G).status_code == 401
    e = {'id': DEV, 'key': K}
    assert c.post('/trusens/dev/enroll', json=e, headers=G).status_code == 403
    assert c.post('/trusens/dev/enroll', json=e).status_code == 200

    def sg(method, path, body=b'', q='', **h):
        ctr[0] += 1
        g = hmac.new(bytes.fromhex(K), b'%s\n%s\n%d\n' % (method.encode(), path.encode(), ctr[0]) + body,
                     hashlib.sha256).hexdigest()
        return c.request(method, path + q, content=body or None, headers={**G, 'X-Trusens-Id': DEV,
                         'X-Trusens-Ctr': str(ctr[0]), 'X-Trusens-Sig': g, **h})
    assert sg('POST', '/trusens/sensor', json.dumps(S).encode()).status_code == 200
    m = sg('GET', '/trusens/manifest.json', q=f'?id={DEV}&esp=3')
    c.key.public_key().verify(sg('GET', '/trusens/manifest.sig').content, m.content, ec.ECDSA(hashes.SHA256()))
    assert sg('GET', '/trusens/esp_v3.bin').status_code == 200
    for p in ('manifest.json?id=' + DEV, 'manifest.sig', 'esp_v3.bin'):
        assert c.get('/trusens/' + p, headers=G).status_code == 401
    assert sg('GET', '/trusens/esp_v3.bin', **{'X-Trusens-Sig': '00' * 32}).status_code == 401
    assert c.get(f'/trusens/manifest.json?id={DEV}').status_code == 200    # v3, ev agi


def seal(c, dev, key, **bad):
    """ESP srvlink.c build_enroll ile ayni"""
    s = bytes.fromhex(c.get('/api/kayit-anahtari').json()['pub'])
    k = ec.generate_private_key(ec.SECP256R1())
    e = k.public_key().public_bytes(serialization.Encoding.X962, serialization.PublicFormat.UncompressedPoint)
    z = k.exchange(ec.ECDH(), ec.EllipticCurvePublicKey.from_encoded_point(ec.SECP256R1(), s))
    f = lambda m: hmac.new(z, m, hashlib.sha256).digest()
    ct = bytes(a ^ b for a, b in zip(bytes.fromhex(key), f(b'trusens-enroll-key' + e)))
    return {'id': dev, 'epk': e.hex(), 'ct': ct.hex(), 'mac': f(b'trusens-enroll-mac' + dev.encode() + e + ct).hex(), **bad}


def test_enroll_from_internet(c, monkeypatch):
    G, u, K = {'X-Trusens-Genel': '1', 'X-Real-IP': '9.9.9.9'}, '/trusens/dev/enroll', '44' * 32
    keyof = lambda d: (M.get_device(d) or {'key': None})['key']
    for bad in ({'mac': '00' * 32}, {'epk': '04' + '11' * 64}, {'epk': 'x'}, {'ct': '00' * 32}, {'id': 'a0b1c2d3e4f6'}):
        assert c.post(u, json=seal(c, DEV, K, **bad), headers=G).status_code == 400
    assert M.get_device(DEV) is None
    e = seal(c, DEV, K)
    assert K not in json.dumps(e)
    assert c.post(u, json=e, headers=G).status_code == 200 and keyof(DEV) == K
    assert c.post(u, json=e, headers=G).status_code == 200                       # tekrar zararsiz
    for h in (G, {}):
        assert c.post(u, json=seal(c, DEV, '55' * 32), headers=h).status_code == 409 and keyof(DEV) == K
    b = json.dumps(S).encode()
    g = hmac.new(bytes.fromhex(K), b'POST\n/trusens/sensor\n1\n' + b, hashlib.sha256).hexdigest()
    assert c.post('/trusens/sensor', content=b, headers={**G, 'X-Trusens-Ctr': '1', 'X-Trusens-Sig': g}).status_code == 200
    assert M.get_device(DEV)['name'] == 'Trusens-D3E4F5'
    pub(c, 1, esp=1)                                          # ilk yayin taban: yeni cihaz hemen alir
    assert M.rel.active(M.db, M.get_device(DEV))['seq'] == 1
    pub(c, 2, esp=2)                                          # sonraki onay bekler
    assert M.rel.active(M.db, M.get_device(DEV))['seq'] == 1
    # sinirlar: IP basina gunluk, toplam telefonsuz
    n = [c.post(u, json=seal(c, '%012x' % i, K), headers=G).status_code for i in range(M.NEW_PER_IP_DAY)]
    assert n == [200] * (M.NEW_PER_IP_DAY - 1) + [429]
    G2 = {**G, 'X-Real-IP': '8.8.8.8'}
    monkeypatch.setattr(M, 'MAX_UNCLAIMED', M.NEW_PER_IP_DAY)
    assert c.post(u, json=seal(c, 'ffffffffffff', K), headers=G2).status_code == 429
    # temizlik: hic istek gondermeyen 1 saatte, telefonsuz susan 30 gunde; ev agindan ya da telefonlu cihaz kalir
    M.flush(DEV)
    c.post(u, json={'id': 'eeeeeeeeeeee', 'key': K})
    t0 = D.now()
    monkeypatch.setattr(M, 'now', lambda: t0 + 3700)
    M.purge_unclaimed()
    assert {r['id'] for r in M.db.execute('SELECT id FROM devices')} == {DEV, 'eeeeeeeeeeee'}
    assert c.post(u, json=seal(c, 'ffffffffffff', K), headers=G2).status_code == 200
    phone(c)
    monkeypatch.setattr(M, 'now', lambda: t0 + 40 * 86400)
    M.purge_unclaimed()
    assert {r['id'] for r in M.db.execute('SELECT id FROM devices')} == {DEV, 'eeeeeeeeeeee'}
    M.db.execute('DELETE FROM phones')
    M.purge_unclaimed()
    assert {r['id'] for r in M.db.execute('SELECT id FROM devices')} == {'eeeeeeeeeeee'}


def test_old_database(c, tmp_path, monkeypatch):
    """Kurulu sunucunun veritabanina sutun eklenir, kayitlar kalir."""
    import sqlite3
    d = tmp_path / 'eski'
    d.mkdir()
    o = sqlite3.connect(d / 'trusens.db')
    o.executescript(D.SCHEMA.replace(', net INTEGER NOT NULL DEFAULT 0', ''))
    o.execute("INSERT INTO devices(id,name,created,key,ctr) VALUES('b1c2d3e4f5a6','x',1,'aa',7)")
    o.commit()
    monkeypatch.setenv('TRUSENS_DATA', str(d))
    r = D.connect().execute('SELECT * FROM devices').fetchone()
    assert (r['key'], r['ctr'], r['net']) == ('aa', 7, 0)


def test_schedule_and_serial(c, monkeypatch):
    t = [1782000000]                                      # 2026-06-21, yaz saati
    monkeypatch.setattr(M, 'now', lambda: t[0])
    assert 't' not in c.post('/trusens/sensor', json=S).json()      # v5/v6: cevap degismez
    a, u = phone(c), f'/api/devices/{DEV}/schedule'
    assert c.get(u, headers=a).json() == {'enabled': False, 'week': '00' * 42, 'modes': '0' * 336, 'tz': None, 'applied': False}
    W = 'FF' * 42
    good = {'enabled': True, 'week': W, 'tz': 'Europe/Berlin', 'utcOffsetMin': 120}
    assert c.put(u, json=good).status_code == 401
    assert c.put(u, json={**good, 'week': 'ff'}, headers=a).status_code == 422
    assert c.put(u, json={'enabled': True, 'week': W, 'tz': '../x'}, headers=a).status_code == 400
    assert c.put(u, json=good, headers=a).json() == {'enabled': True, 'week': W.lower(), 'modes': '0' * 336, 'tz': 'Europe/Berlin', 'applied': False}

    def poll(sv):
        return c.post('/trusens/dev/poll', json={'id': DEV, 'cap': 1, 'sv': sv}).json()
    r = poll(0)
    v = r['cfg'].pop('v')
    assert v and r['t'] == t[0] and r['cfg'] == {'en': 1, 'w': W.lower(), 'off': 120, 'sn': ''}
    assert 'cfg' not in poll(v) and c.get(u, headers=a).json()['applied']
    t[0] = 1796000000                                     # 2026-11-30, kis saati
    r = poll(v)['cfg']
    assert r['off'] == 60 and r['v'] != v and not c.get(u, headers=a).json()['applied']
    c.put(u, json={**good, 'tz': 'GMT+05:30', 'utcOffsetMin': 330}, headers=a)
    assert poll(0)['cfg']['off'] == 330

    assert c.get(f'/api/devices/{DEV}/state', headers=a).json()['serial'] is None
    from app.admin import main
    main(['serial', DEV, 'AB1234567890'])
    assert c.get(f'/api/devices/{DEV}/state', headers=a).json()['serial'] == 'AB1234567890'
    r = poll(0)['cfg']
    assert r['sn'] == 'AB1234567890' and r['en'] == 1     # program silinmedi


def test_schedule_modes(c):
    c.post('/trusens/sensor', json=S)
    a, u = phone(c), f'/api/devices/{DEV}/schedule'
    good = {'enabled': True, 'week': 'ff' * 42, 'tz': 'Europe/Istanbul', 'utcOffsetMin': 180}
    c.put(u, json=good, headers=a)

    def poll(sv, **k):
        return c.post('/trusens/dev/poll', json={'id': DEV, 'cap': 1, 'sv': sv, **k})
    v0 = poll(0).json()['cfg']['v']
    assert poll(0, sm=1).json()['cfg']['v'] == v0 and 'm' not in poll(0, sm=1).json()['cfg']
    for bad in ('0' * 335, 'b' * 336):
        assert c.put(u, json={**good, 'modes': bad}, headers=a).status_code == 422
    m = '0123456789A' * 30 + '000000'
    assert c.put(u, json={**good, 'modes': m}, headers=a).json()['modes'] == m.lower()
    r = poll(0)                                            # v7: ayar gitmez, cevap 511 bayti asmaz
    assert 'm' not in r.json()['cfg'] and r.json()['cfg']['v'] == v0 and len(r.content) < 400
    assert 'cfg' not in poll(v0).json() and not c.get(u, headers=a).json()['applied']
    r = poll(v0, sm=1)                                     # v7'den v8'e gecis
    j = r.json()['cfg']
    assert j['m'] == m.lower() and j['v'] != v0 and len(r.content) < 850
    assert 'cfg' not in poll(j['v'], sm=1).json() and c.get(u, headers=a).json()['applied']
    c.put(u, json=good, headers=a)                         # eski uygulama: ayarlar silinir
    assert c.get(u, headers=a).json()['modes'] == '0' * 336


def test_settings_migration(tmp_path, monkeypatch):
    import sqlite3
    monkeypatch.setenv('TRUSENS_DATA', str(tmp_path))
    q = sqlite3.connect(tmp_path / 'trusens.db')
    q.executescript("CREATE TABLE devices(id TEXT PRIMARY KEY);CREATE TABLE settings(device_id TEXT PRIMARY KEY,"
                    "enabled INTEGER,week TEXT,tz TEXT,offset_min INTEGER,serial TEXT);"
                    "INSERT INTO settings VALUES('x',1,'ab','Europe/Istanbul',180,'S1');")
    q.close()
    for _ in range(2):
        s = D.connect().execute('SELECT * FROM settings').fetchone()
        assert s['week'] == 'ab' and s['serial'] == 'S1' and s['modes'] == '' and s['temp_off'] == 0


def test_history_min_max_hourly(c, monkeypatch):
    H = D.now() // 3600 * 3600 - 86400
    c.post('/trusens/sensor', json=S)
    M.buckets.clear()
    ins = 'INSERT INTO telemetry VALUES(?,?,?,?,?,?,?,?,?,?,?)'
    for i, (n, aqi, temp, hum, mx) in enumerate([(60, 10, 20, 40, 15), (30, 40, 26, 55, 90), (60, 20, 23, 50, 25)]):
        M.db.execute(ins, (DEV, H + i * 1800, n, aqi, temp, hum, 1, 1, 1, 1, mx))
    a = phone(c)

    def q(frm, to, step):
        r = c.get(f'/api/devices/{DEV}/telemetry?from={frm}&to={to}&step={step}', headers=a)
        assert r.status_code == 200
        return r.json()['points']
    keys = ('aqi', 'aqiMin', 'aqiMax', 'temp', 'tempMin', 'tempMax', 'humMin', 'humMax')
    day = [[p[k] for k in keys] for p in q(H, H + 7200, 1800)]
    assert day == [[10, 10, 15, 20, 20, 20, 40, 40], [40, 40, 90, 26, 26, 26, 55, 55], [20, 20, 25, 23, 23, 23, 50, 50]]
    M.rollup(H)
    M.rollup(H)                                            # iki kez: ayni sonuc
    p = q(H, H + 7200, 3600)
    assert [p[0][k] for k in keys] == [20, 10, 90, 22, 20, 26, 40, 55] and p[0]['t'] == H and len(p) == 2
    p = q(H // 21600 * 21600, H // 21600 * 21600 + 43200, 21600)
    assert min(x['tempMin'] for x in p) == 20 and max(x['aqiMax'] for x in p) == 90
    # dakikalar silinince saatlik ozet kalir; 90 gunden eskiye kucuk adimla da ondan cevap verilir
    M.db.execute('DELETE FROM telemetry')
    assert len(q(H, H + 7200, 3600)) == 2 and q(H, H + 7200, 1800) == []
    assert len(q(H - 91 * 86400, H + 7200, 7200)) >= 1


def test_hourly_backfill(tmp_path, monkeypatch):
    from fastapi.testclient import TestClient
    monkeypatch.setenv('TRUSENS_DATA', str(tmp_path))
    db = D.connect()
    db.execute("INSERT INTO devices(id,name,created) VALUES(?,'x',0)", (DEV,))
    H = D.now() // 3600 * 3600 - 10 * 86400
    for i in range(120):
        db.execute('INSERT INTO telemetry VALUES(?,?,60,5,20,40,1,1,1,1,7)', (DEV, H + i * 60))
    db.execute('INSERT INTO telemetry_h VALUES(?,?,60,5,20,40,1,1,1,1,5,7,20,20,40,40)', (DEV, H - 200 * 86400))
    db.close()
    with TestClient(M.app):
        assert [x['t'] - H for x in M.db.execute('SELECT t FROM telemetry_h')] == [-200 * 86400, 0, 3600]


def test_bad_packets(c):
    c.post('/trusens/sensor', json={**S, 'cap': 1})
    a = phone(c)
    cid = c.post(f'/api/devices/{DEV}/commands', json={'cmd': 1, 'arg': 0}, headers=a).json()['id']
    good, bucket = dict(M.last[DEV]), M.buckets[DEV]
    for x in ({'aqi': 10752}, {'temp': 6144}, {'temp': -300}, {'hum': 401}, {'hum': 0}):
        r = c.post('/trusens/sensor', json={**S, 'cap': 1, **x})
        assert r.status_code == 200
        if 'aqi' in x:
            assert r.json()['cmds'][0]['id'] == cid        # komutlar yine gider
    assert M.last[DEV] == good and M.buckets[DEV] == bucket
    assert M.db.execute('SELECT count(*) FROM bad_packets').fetchone()[0] == 5


def test_old_bad_minutes_ignored(c):
    H = D.now() // 3600 * 3600 - 86400
    c.post('/trusens/sensor', json=S)
    M.buckets.clear()
    ins = 'INSERT INTO telemetry VALUES(?,?,60,?,?,?,1,1,1,1,?)'
    for i, row in enumerate([(10, 24, 40, 12), (300, 446.8, 401, 10752), (30, 25, 41, 9000), (12, 25, 42, 13)]):
        M.db.execute(ins, (DEV, H + i * 60, *row))
    M.db.execute(ins, (DEV, H + 3600, 1, 446.8, 401, 5))
    bad_h = 'INSERT INTO telemetry_h VALUES(?,?,60,1,99,99,1,1,1,1,1,10752,24,446.8,40,401)'
    M.db.execute(bad_h, (DEV, H))                          # eski surumun yazdigi ozetler
    M.db.execute(bad_h, (DEV, H + 3600))
    M.rollup(H)
    a = phone(c)
    for step in (300, 3600, 21600):
        p = c.get(f'/api/devices/{DEV}/telemetry?from={H}&to={H + 7200}&step={step}', headers=a).json()['points']
        assert len(p) == 1 and (p[0]['tempMax'], p[0]['humMax'], p[0]['aqiMax'], p[0]['aqi']) == (25, 42, 13, 11)
    assert M.db.execute('SELECT count(*) FROM telemetry').fetchone()[0] == 5      # hicbir sey silinmedi


def test_calibration(c):
    from app.admin import main
    w = {**S, 'temp': 25, 'hum': 40}
    c.post('/trusens/sensor', json=w)
    a = phone(c)
    H = D.now() // 3600 * 3600 - 86400
    M.db.execute('INSERT INTO telemetry VALUES(?,?,60,5,42,99,1,1,1,1,7)', (DEV, H))
    M.rollup(H)
    c.put(f'/api/devices/{DEV}/schedule', json={'enabled': True, 'week': 'ff' * 42, 'tz': 'Europe/Istanbul'}, headers=a)

    def state():
        return c.get(f'/api/devices/{DEV}/state', headers=a).json()
    assert state()['sensor']['temp'] == 25 and state()['calib'] == {'tempOffset': 0, 'humOffset': 0, 'humPoly': None}
    main(['kalibrasyon', DEV, '-4.5'])
    c.post('/trusens/sensor', json=w)
    j = state()
    assert (j['sensor']['temp'], j['sensor']['tempRaw'], j['sensor']['hum']) == (20.5, 25, 40)
    assert j['calib'] == {'tempOffset': -4.5, 'humOffset': 0, 'humPoly': None}
    assert M.buckets[DEV][2][1] == 50                      # gecmise ham deger (2 x 25)
    for step in (300, 3600):
        p = c.get(f'/api/devices/{DEV}/telemetry?from={H}&to={H + 3600}&step={step}', headers=a).json()['points'][0]
        assert (p['temp'], p['tempMin'], p['tempMax'], p['hum'], p['aqi']) == (37.5, 37.5, 37.5, 99, 5)
    main(['kalibrasyon', DEV, '-4,5', '3'])
    p = c.get(f'/api/devices/{DEV}/telemetry?from={H}&to={H + 3600}&step=300', headers=a).json()['points'][0]
    assert p['hum'] == 100 and p['temp'] == 37.5
    c.post('/trusens/sensor', json={**w, 'temp': 88})      # suzgec ham degere bakar (88 - 4.5 < 85)
    assert M.db.execute('SELECT count(*) FROM bad_packets').fetchone()[0] == 1
    assert c.get(f'/api/devices/{DEV}/schedule', headers=a).json()['enabled']      # program silinmedi
    for bad in (['x'], ['-50'], ['nan']):
        with pytest.raises(SystemExit):
            main(['kalibrasyon', DEV, *bad])


def test_humidity_curve(c, capsys):
    from app.admin import main
    c.post('/trusens/sensor', json=S)
    a = phone(c)
    P = ['-0.09531', '6,94590', '-58.29762']
    main(['kalibrasyon', DEV, '-5', '20'])
    main(['nem-formul', DEV, *P])
    assert '10 -> 1.6, 18 -> 35.8, 25 -> 55.8, 30 -> 64.3, 40 -> 68.3' in capsys.readouterr().out
    H = D.now() // 3600 * 3600 - 86400
    M.db.execute('INSERT INTO telemetry VALUES(?,?,60,5,25,18,1,1,1,1,7)', (DEV, H))
    M.db.execute('INSERT INTO telemetry VALUES(?,?,60,5,25,60,1,1,1,1,7)', (DEV, H + 60))
    M.rollup(H)
    p = c.get(f'/api/devices/{DEV}/telemetry?from={H}&to={H + 3600}&step=3600', headers=a).json()['points'][0]
    assert (p['humMin'], p['humMax'], p['temp']) == (35.8, 68.3, 20)

    def hum(x):
        c.post('/trusens/sensor', json={**S, 'hum': x})
        return c.get(f'/api/devices/{DEV}/state', headers=a).json()
    ys = [M.corrected('hum', x, M.calibration(DEV)) for x in range(101)]
    assert ys == sorted(ys) and ys[0] == 0 and ys[100] == 68.3
    j = hum(18)
    assert (j['sensor']['hum'], j['sensor']['humRaw']) == (35.8, 18)
    assert j['calib'] == {'tempOffset': -5, 'humOffset': 20, 'humPoly': [-0.09531, 6.9459, -58.29762]}
    main(['kalibrasyon', DEV, '-4'])                       # yalniz sicaklik: formul kalir
    assert hum(18)['sensor']['hum'] == 35.8
    main(['kalibrasyon', DEV, '-5', '20'])                 # nem farki verilince formul kalkar
    j = hum(18)
    assert j['sensor']['hum'] == 38 and j['calib']['humPoly'] is None
    for bad in (['x', '1', '1'], ['nan', '1', '1'], ['0', '-1', '5']):
        with pytest.raises(SystemExit):
            main(['nem-formul', DEV, *bad])
