"""Cevap imzasi, sifreli telefon anahtari, telefon silme ve sensor sinirlari."""
import asyncio, hashlib, hmac, json

import pytest
from starlette.requests import Request

from tests.test_server import DEV, S, M, c  # noqa: F401
from app.db import h, now

KEY = '11' * 32


@pytest.fixture
def dev(c):
    assert c.post('/trusens/sensor', json=dict(S, cap=1)).status_code == 200
    M.db.execute('UPDATE devices SET key=? WHERE id=?', (KEY, DEV))
    n = [0]

    def post(path, **j):
        n[0] += 1
        body = json.dumps({'id': DEV, **j}).encode()
        sig = hmac.new(bytes.fromhex(KEY), b'POST\n%s\n%d\n' % (path.encode(), n[0]) + body, hashlib.sha256).hexdigest()
        r = c.post(path, content=body, headers={'X-Trusens-Ctr': str(n[0]), 'X-Trusens-Sig': sig})
        r.ctr = str(n[0])
        return r
    return post


def phone(tok, name='t'):
    return M.db.execute('INSERT INTO phones(device_id,name,token_hash,created) VALUES(?,?,?,?)',
                        (DEV, name, h(tok), now())).lastrowid


def H(t):
    return {'Authorization': 'Bearer ' + t}


@pytest.mark.parametrize('path,extra', [
    ('/trusens/sensor', {k: v for k, v in S.items() if k != 'id'}), ('/trusens/dev/poll', {'cap': 1}),
    ('/trusens/dev/state', {'state': '01' * 16}), ('/trusens/dev/cmd_result', {'cmd': 1, 'status': 0}),
    ('/trusens/report', {'seq': 1, 'esp': 2, 'cc': 1, 'gd': 1}), ('/trusens/dev/pair', {'key': 'ab' * 16}),
    ('/trusens/dev/reset', {})])
def test_every_signed_reply_is_signed(dev, path, extra):
    r = dev(path, **extra)
    assert r.status_code == 200
    want = hmac.new(bytes.fromhex(KEY), b'R\n%s\n%s\n200\n' % (path.encode(), r.ctr.encode()) + r.content, hashlib.sha256)
    assert r.headers['x-trusens-rsig'] == want.hexdigest()


def test_unsigned_request_gets_no_signature(c):
    assert 'x-trusens-rsig' not in c.post('/trusens/sensor', json=S).headers


def test_sealed_pair_key(c, dev):
    n, key = bytes(range(16)), bytes.fromhex('ab' * 16)
    pad = hmac.new(bytes.fromhex(KEY), b'trusens-pair-key' + n, hashlib.sha256).digest()
    ek = bytes(a ^ b for a, b in zip(key, pad)).hex()
    assert dev('/trusens/dev/pair', n=n.hex(), ek=ek, name='x').status_code == 200
    assert c.get('/api/phones/me', headers=H('ab' * 16)).status_code == 200
    for bad in ({'ek': ek}, {'n': n.hex(), 'ek': ek[:-2]}, {'n': 'zz' * 16, 'ek': ek}):
        assert dev('/trusens/dev/pair', **bad).status_code == 400


@pytest.mark.parametrize('how', ['sil', 'pin', 'sifirla'])
def test_removed_phone_loses_everything(c, dev, how):
    phone('A')
    b = phone('B')
    code = c.post(f'/api/devices/{DEV}/share', headers=H('B')).json()['code']
    assert c.post(f'/api/devices/{DEV}/commands', json={'cmd': 1, 'arg': 0}, headers=H('B')).status_code == 202
    keep = c.post(f'/api/devices/{DEV}/commands', json={'cmd': 2, 'arg': 4}, headers=H('A')).json()['id']
    if how == 'sil':
        assert c.delete(f'/api/devices/{DEV}/phones/{b}', headers=H('A')).status_code == 200
        assert c.delete(f'/api/devices/{DEV}/phones/{b}', headers=H('A')).status_code == 404
    elif how == 'pin':
        dev('/trusens/dev/pair', key='ab' * 16, only=True)
    else:
        dev('/trusens/dev/reset')
    cmds = [x['id'] for x in dev('/trusens/dev/poll', cap=1).json()['cmds']]
    assert cmds == ([keep] if how == 'sil' else [])
    assert c.post('/api/share/redeem', json={'code': code, 'name': 'B'}).status_code == 404


def test_stream_closes_even_if_id_reused_or_close_dropped(c, dev):
    b = phone('B')

    async def run():
        p = M.db.execute('SELECT * FROM phones WHERE id=?', (b,)).fetchone()
        g = (await M.live(p, M.get_device(DEV))).body_iterator
        await g.__anext__()
        M.drop_phones(DEV)
        assert phone('YENI') == b                      # SQLite ayni id'yi verir
        for _ in range(20):                            # kuyruk tasar, 'close' hic gelmese de
            M.push(DEV, 'sensor', {})
        with pytest.raises(StopAsyncIteration):
            await asyncio.wait_for(g.__anext__(), 2)
    asyncio.run(run())


@pytest.mark.parametrize('bad', [{'pm1': -1}, {'pm25': -5}, {'pm10': 1001}, {'pm10': 65535}, {'voc': -1}])
def test_bad_particles_rejected(c, bad):
    assert c.post('/trusens/sensor', json=S).status_code == 200
    assert c.post('/trusens/sensor', json=dict(S, **bad)).status_code == 200
    assert M.last[DEV]['pm10'] == S['pm10'] and M.db.execute('SELECT count(*) FROM bad_packets').fetchone()[0] == 1
    assert c.post('/trusens/sensor', json=dict(S, pm10=1000, voc=65535)).status_code == 200
    assert M.last[DEV]['pm10'] == 1000
