"""Build an independent SQLite classroom database. Never overwrite an existing file."""
import argparse
import base64
import datetime as dt
import hashlib
import json
import os
from pathlib import Path
import sqlite3

folder = Path(__file__).resolve().parent
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--snapshot', action='store_true', help='Keep original dates')
args = parser.parse_args()
output = Path.cwd() / 'library-complete.db'
if output.exists():
    parser.error('library-complete.db already exists. Choose an empty folder.')
data = json.loads((folder / 'data.json').read_text(encoding='utf8'))
today = dt.datetime.now(dt.timezone(dt.timedelta(hours=8))).date()
shift = dt.timedelta() if args.snapshot else today - dt.date(2026, 12, 15)
db = sqlite3.connect(':memory:')
db.execute('PRAGMA foreign_keys=ON')
for name in ('schema.sql', 'reader-book-favorites.sql'):
    db.executescript((folder.parents[1] / 'local' / name).read_text(encoding='utf8'))

for reader in data.pop('readers'):
    salt = os.urandom(16)
    digest = hashlib.pbkdf2_hmac('sha256', b'123456', salt, 600000)
    encoded = 'pbkdf2-sha256$600000$' + '$'.join(base64.b64encode(x).decode() for x in (salt, digest))
    user = db.execute("INSERT INTO users(username,display_name,password_hash,role) VALUES(?,?,?,'reader')",
                      (reader['username'], reader['full_name'], encoded))
    db.execute('INSERT INTO readers(id,user_id,card_no,full_name) VALUES(?,?,?,?)',
               (reader['id'], user.lastrowid, reader['card_no'], reader['full_name']))

for table in ('books', 'catalog_categories', 'reader_book_metadata', 'loans',
              'reservations', 'reader_book_favorites', 'loan_renewals'):
    columns = [col[1] for col in db.execute(f'PRAGMA table_info({table})')]
    fields = ','.join(columns)
    params = ','.join('?' for _ in columns)
    for row in data[table]:
        if table == 'reader_book_metadata' and not row['cover_path'].startswith(':/'):
            row['cover_path'] = (folder / row['cover_path']).resolve(strict=True).as_posix()
        for key in ('borrowed_at', 'due_at', 'returned_at', 'renewed_at', 'requested_at', 'expires_at', 'created_at_utc'):
            if row.get(key):
                row[key] = (dt.date.fromisoformat(row[key][:10]) + shift).isoformat() + row[key][10:]
        db.execute(f'INSERT INTO {table} ({fields}) VALUES ({params})', [row[k] for k in columns])
db.commit()
bad = db.execute("""SELECT id FROM books b WHERE total_copies - available_copies <>
    (SELECT COUNT(*) FROM loans WHERE book_id=b.id AND returned_at IS NULL) +
    (SELECT COUNT(*) FROM reservations WHERE book_id=b.id AND status='ready')""").fetchall()
if bad or db.execute('PRAGMA foreign_key_check').fetchall() or db.execute('PRAGMA integrity_check').fetchone()[0] != 'ok':
    raise ValueError('Inventory or database integrity check failed')
output.touch(exist_ok=False)
dest = sqlite3.connect(output)
db.backup(dest)
dest.close()
print(output)
