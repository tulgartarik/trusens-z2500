"""SQLite semasi ve kucuk yardimcilar."""
import hashlib
import os
import secrets
import sqlite3
import time

SCHEMA = """
CREATE TABLE IF NOT EXISTS devices(
  id TEXT PRIMARY KEY, name TEXT NOT NULL, created INTEGER NOT NULL,
  key TEXT, ctr INTEGER NOT NULL DEFAULT 0, cap INTEGER NOT NULL DEFAULT 0,
  approved_seq INTEGER NOT NULL DEFAULT 0, postponed_until INTEGER NOT NULL DEFAULT 0,
  report TEXT, report_at INTEGER, state TEXT, state_at INTEGER, net INTEGER NOT NULL DEFAULT 0);
CREATE TABLE IF NOT EXISTS settings(
  device_id TEXT PRIMARY KEY REFERENCES devices(id) ON DELETE CASCADE,
  enabled INTEGER NOT NULL DEFAULT 0, week TEXT NOT NULL DEFAULT '', tz TEXT NOT NULL DEFAULT '',
  offset_min INTEGER NOT NULL DEFAULT 0, serial TEXT NOT NULL DEFAULT '',
  modes TEXT NOT NULL DEFAULT '', temp_off REAL NOT NULL DEFAULT 0, hum_off REAL NOT NULL DEFAULT 0,
  hum_poly TEXT NOT NULL DEFAULT '');
CREATE TABLE IF NOT EXISTS phones(
  id INTEGER PRIMARY KEY, device_id TEXT NOT NULL REFERENCES devices(id) ON DELETE CASCADE,
  name TEXT NOT NULL, token_hash TEXT NOT NULL UNIQUE, created INTEGER NOT NULL,
  last_seen INTEGER, fcm_token TEXT, aqi_threshold INTEGER NOT NULL DEFAULT 100);
CREATE TABLE IF NOT EXISTS invites(
  code_hash TEXT PRIMARY KEY, device_id TEXT NOT NULL REFERENCES devices(id) ON DELETE CASCADE,
  expires INTEGER NOT NULL);
CREATE TABLE IF NOT EXISTS commands(
  id INTEGER PRIMARY KEY AUTOINCREMENT, device_id TEXT NOT NULL REFERENCES devices(id) ON DELETE CASCADE,
  phone_id INTEGER, cmd INTEGER NOT NULL, arg INTEGER NOT NULL,
  status TEXT NOT NULL, created INTEGER NOT NULL, updated INTEGER NOT NULL);
CREATE INDEX IF NOT EXISTS commands_dev ON commands(device_id, id);
CREATE TABLE IF NOT EXISTS telemetry(
  device_id TEXT NOT NULL REFERENCES devices(id) ON DELETE CASCADE, t INTEGER NOT NULL,
  n INTEGER NOT NULL, aqi REAL, temp REAL, hum REAL, voc REAL, pm1 REAL, pm25 REAL, pm10 REAL,
  aqi_max INTEGER, PRIMARY KEY(device_id, t)) WITHOUT ROWID;
CREATE TABLE IF NOT EXISTS telemetry_h(
  device_id TEXT NOT NULL REFERENCES devices(id) ON DELETE CASCADE, t INTEGER NOT NULL,
  n INTEGER NOT NULL, aqi REAL, temp REAL, hum REAL, voc REAL, pm1 REAL, pm25 REAL, pm10 REAL,
  aqi_min REAL, aqi_max REAL, temp_min REAL, temp_max REAL, hum_min REAL, hum_max REAL,
  PRIMARY KEY(device_id, t)) WITHOUT ROWID;
CREATE TABLE IF NOT EXISTS bad_packets(
  id INTEGER PRIMARY KEY, device_id TEXT NOT NULL REFERENCES devices(id) ON DELETE CASCADE,
  t INTEGER NOT NULL, body TEXT NOT NULL);
CREATE TABLE IF NOT EXISTS releases(
  seq INTEGER PRIMARY KEY, manifest BLOB NOT NULL, sig BLOB NOT NULL,
  notes TEXT NOT NULL, created INTEGER NOT NULL, baseline INTEGER NOT NULL DEFAULT 0);
CREATE TABLE IF NOT EXISTS approvals(
  device_id TEXT NOT NULL REFERENCES devices(id) ON DELETE CASCADE, seq INTEGER NOT NULL,
  phone_id INTEGER, phone_name TEXT, at INTEGER NOT NULL, PRIMARY KEY(device_id, seq));
"""


def now() -> int:
    return int(time.time())


def data_dir() -> str:
    return os.environ.get('TRUSENS_DATA', '/data')


def connect() -> sqlite3.Connection:
    os.makedirs(os.path.join(data_dir(), 'files'), exist_ok=True)
    # autocommit: her ifade tek basina kalici; cok adimli isler "with tx(db)" kullanir
    db = sqlite3.connect(os.path.join(data_dir(), 'trusens.db'), isolation_level=None,
                         check_same_thread=False, timeout=10)
    db.row_factory = sqlite3.Row
    db.execute('PRAGMA journal_mode=WAL')
    db.execute('PRAGMA synchronous=NORMAL')
    db.execute('PRAGMA foreign_keys=ON')
    db.executescript(SCHEMA)
    if 'net' not in [c['name'] for c in db.execute('PRAGMA table_info(devices)')]:
        db.execute('ALTER TABLE devices ADD COLUMN net INTEGER NOT NULL DEFAULT 0')   # 1 = sifreli kayitla kendi eklendi
    have = [c['name'] for c in db.execute('PRAGMA table_info(settings)')]
    for name, kind in (('modes', "TEXT NOT NULL DEFAULT ''"), ('temp_off', 'REAL NOT NULL DEFAULT 0'),
                       ('hum_off', 'REAL NOT NULL DEFAULT 0'), ('hum_poly', "TEXT NOT NULL DEFAULT ''")):
        if name not in have:
            db.execute(f'ALTER TABLE settings ADD COLUMN {name} {kind}')
    return db


class tx:
    def __init__(self, db):
        self.db = db

    def __enter__(self):
        self.db.execute('BEGIN IMMEDIATE')

    def __exit__(self, et, *_):
        self.db.execute('ROLLBACK' if et else 'COMMIT')


def h(token: str) -> str:
    return hashlib.sha256(token.encode()).hexdigest()


def new_invite(db, device_id: str, hours: int = 24) -> tuple[str, int]:
    code = secrets.token_urlsafe(16)
    exp = now() + hours * 3600
    db.execute('DELETE FROM invites WHERE expires < ?', (now(),))
    db.execute('INSERT INTO invites VALUES(?,?,?)', (h(code), device_id, exp))
    return code, exp
