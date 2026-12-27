"""
Sunucu yonetimi:
  docker compose exec api python -m app.admin devices
  docker compose exec api python -m app.admin invite <cihaz_id>     # ilk telefon icin davet kodu
  docker compose exec api python -m app.admin baseline <seq>        # onaysiz dagitilan taban surum
  docker compose exec api python -m app.admin clear-key <cihaz_id>  # cihaz anahtari sifirlandiysa
  docker compose exec api python -m app.admin serial <cihaz_id> <seri_no>
  docker compose exec api python -m app.admin kalibrasyon <cihaz_id> <sicaklik farki> [nem farki]   # or. -4.5
  docker compose exec api python -m app.admin nem-formul <cihaz_id> <a> <b> <c>   # a*x^2 + b*x + c, x = ham nem; nem farki yerine gecer
  docker compose exec api python -m app.admin bozuk                 # reddedilen son olcumler
"""
import json
import math
import re
import sys
import time

from .calib import corrected
from .db import connect, new_invite


def main(a):
    db = connect()
    if a == ['devices']:
        for d in db.execute('SELECT * FROM devices ORDER BY created'):
            n = db.execute('SELECT count(*) FROM phones WHERE device_id=?', (d['id'],)).fetchone()[0]
            print('%s  %s  telefon: %d  imzali: %s%s' % (d['id'], d['name'], n, 'evet' if d['key'] else 'hayir',
                                                         '  kendi kaydoldu' if d['net'] else ''))
    elif len(a) == 2 and a[0] == 'invite':
        if not db.execute('SELECT 1 FROM devices WHERE id=?', (a[1],)).fetchone():
            sys.exit('cihaz yok (once sunucuya baglanmali)')
        print('Davet kodu (24 saat, tek kullanim): ' + new_invite(db, a[1])[0])
    elif len(a) == 2 and a[0] == 'baseline':
        if not db.execute('UPDATE releases SET baseline=1 WHERE seq=?', (int(a[1]),)).rowcount:
            sys.exit('yayin yok')
        print('tamam')
    elif len(a) == 2 and a[0] == 'clear-key':
        print('tamam' if db.execute('UPDATE devices SET key=NULL, ctr=0 WHERE id=?', (a[1],)).rowcount else 'cihaz yok')
    elif len(a) in (3, 4) and a[0] == 'kalibrasyon':
        try:
            off = [float(x.replace(',', '.')) for x in a[2:]]
        except ValueError:
            sys.exit('fark sayi olmali, or. -4.5')
        if not all(abs(x) <= 20 for x in off):
            sys.exit('fark en cok 20 olabilir')
        if not db.execute('SELECT 1 FROM devices WHERE id=?', (a[1],)).fetchone():
            sys.exit('cihaz yok')
        db.execute('INSERT OR IGNORE INTO settings(device_id) VALUES(?)', (a[1],))
        for name, x in zip(('temp_off', 'hum_off'), off):
            db.execute(f'UPDATE settings SET {name}=? WHERE device_id=?', (x, a[1]))
        if len(off) == 2:
            db.execute("UPDATE settings SET hum_poly='' WHERE device_id=?", (a[1],))
        s = db.execute('SELECT * FROM settings WHERE device_id=?', (a[1],)).fetchone()
        if s['hum_poly']:
            print('sicaklik %+.1f C, nem formulle' % s['temp_off'])
            return
        print('sicaklik %+.1f C, nem %+.1f %%' % (s['temp_off'], s['hum_off']))
    elif len(a) == 5 and a[0] == 'nem-formul':
        try:
            p = [float(x.replace(',', '.')) for x in a[2:]]
        except ValueError:
            sys.exit('uc sayi olmali: a b c')
        if not all(math.isfinite(x) and abs(x) <= 1000 for x in p) or p[0] == 0 and p[1] <= 0:
            sys.exit('formul gecersiz')
        if not db.execute('SELECT 1 FROM devices WHERE id=?', (a[1],)).fetchone():
            sys.exit('cihaz yok')
        db.execute('INSERT OR IGNORE INTO settings(device_id) VALUES(?)', (a[1],))
        db.execute('UPDATE settings SET hum_poly=? WHERE device_id=?', (json.dumps(p), a[1]))
        print('nem: ' + ', '.join('%d -> %.1f' % (x, corrected('hum', x, {'humPoly': p})) for x in (10, 18, 25, 30, 40)))
    elif a == ['bozuk']:
        rows = db.execute('SELECT * FROM bad_packets ORDER BY id DESC LIMIT 20').fetchall()
        print('kayitli: %d' % db.execute('SELECT count(*) FROM bad_packets').fetchone()[0])
        for r in rows:
            print(time.strftime('%Y-%m-%d %H:%M:%S UTC', time.gmtime(r['t'])), r['body'])
    elif len(a) == 3 and a[0] == 'serial':
        if not re.fullmatch(r'[0-9A-Z]{4,20}', a[2]):
            sys.exit('seri no 4-20 buyuk harf ya da rakam olmali')
        if not db.execute('SELECT 1 FROM devices WHERE id=?', (a[1],)).fetchone():
            sys.exit('cihaz yok')
        db.execute('INSERT INTO settings(device_id,serial) VALUES(?,?) '
                   'ON CONFLICT DO UPDATE SET serial=excluded.serial', (a[1], a[2]))
        print('tamam')
    else:
        sys.exit(__doc__)


if __name__ == '__main__':
    main(sys.argv[1:])
