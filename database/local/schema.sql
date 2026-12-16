CREATE TABLE IF NOT EXISTS users (
    id INTEGER PRIMARY KEY,
    username TEXT NOT NULL UNIQUE,
    display_name TEXT NOT NULL,
    password_hash TEXT NOT NULL,
    role TEXT NOT NULL CHECK (role IN ('reader', 'admin')),
    is_active INTEGER NOT NULL DEFAULT 1 CHECK (is_active IN (0, 1))
);

CREATE TABLE IF NOT EXISTS readers (
    id INTEGER PRIMARY KEY,
    user_id INTEGER NOT NULL UNIQUE REFERENCES users(id),
    card_no TEXT NOT NULL UNIQUE,
    full_name TEXT NOT NULL,
    contact TEXT NOT NULL DEFAULT ''
);

CREATE TABLE IF NOT EXISTS reader_identities (
    reader_id INTEGER PRIMARY KEY REFERENCES readers(id) ON DELETE CASCADE,
    nickname TEXT NOT NULL,
    avatar_png BLOB NOT NULL
);

-- Existing reader accounts get a profile with the same numeric id, so any
-- historical loans.reader_id values keep pointing at the same reader.
INSERT OR IGNORE INTO readers (id, user_id, card_no, full_name, contact)
SELECT u.id, u.id, 'R' || printf('%06d', u.id), u.display_name, ''
FROM users u
WHERE u.role = 'reader'
  AND NOT EXISTS (SELECT 1 FROM readers r WHERE r.user_id = u.id);

CREATE TABLE IF NOT EXISTS books (
    id INTEGER PRIMARY KEY,
    title TEXT NOT NULL,
    author TEXT NOT NULL,
    category TEXT NOT NULL DEFAULT '',
    total_copies INTEGER NOT NULL CHECK (total_copies >= 0),
    available_copies INTEGER NOT NULL CHECK (available_copies BETWEEN 0 AND total_copies),
    is_active INTEGER NOT NULL DEFAULT 1 CHECK (is_active IN (0, 1)),
    isbn TEXT NOT NULL DEFAULT '',
    publisher TEXT NOT NULL DEFAULT '',
    published_at TEXT NOT NULL DEFAULT '',
    summary TEXT NOT NULL DEFAULT ''
);

CREATE TABLE IF NOT EXISTS loans (
    id INTEGER PRIMARY KEY,
    reader_id INTEGER NOT NULL REFERENCES readers(id),
    book_id INTEGER NOT NULL REFERENCES books(id),
    borrowed_at TEXT NOT NULL,
    due_at TEXT NOT NULL,
    returned_at TEXT
);

CREATE INDEX IF NOT EXISTS idx_loans_reader_returned ON loans (reader_id, returned_at);
CREATE INDEX IF NOT EXISTS idx_loans_book_returned ON loans (book_id, returned_at);

-- Course-demo accounts. Passwords use pbkdf2-sha256 with 600000 iterations.
-- Change them before any real deployment.
INSERT OR IGNORE INTO users (username, display_name, password_hash, role, is_active)
VALUES ('admin', '管理员',
        'pbkdf2-sha256$600000$hAA3a8zCvff9q4RBCwKj0w==$ZsO+pY+GNIUDC5dhAQINAG0sdtVrEx3RPmtUTtm4g8w=',
        'admin', 1);

INSERT OR IGNORE INTO users (username, display_name, password_hash, role, is_active)
VALUES ('123456', '示例读者',
        'pbkdf2-sha256$600000$JeP4zJwRGqGyQnYtMtAU3A==$i3cB3kn3NoxXpFrHDshPoOBp8hZ+lxMITXcV/tloMgo=',
        'reader', 1);

INSERT OR IGNORE INTO readers (user_id, card_no, full_name, contact)
SELECT u.id, '0001', u.display_name, ''
FROM users u
WHERE u.username = '123456' AND u.role = 'reader';

CREATE TABLE IF NOT EXISTS catalog_categories (
    name TEXT NOT NULL PRIMARY KEY COLLATE NOCASE
);

INSERT OR IGNORE INTO catalog_categories(name)
SELECT DISTINCT category FROM books WHERE category <> '';

UPDATE books SET category = (
    SELECT name FROM catalog_categories WHERE name = books.category COLLATE NOCASE
) WHERE category <> '';

CREATE INDEX IF NOT EXISTS idx_books_catalog ON books(is_active, category);

CREATE TABLE IF NOT EXISTS reservations (
 id INTEGER PRIMARY KEY, reader_id INTEGER NOT NULL REFERENCES readers(id), book_id INTEGER NOT NULL REFERENCES books(id),
 requested_at TEXT NOT NULL, status TEXT NOT NULL DEFAULT 'waiting' CHECK(status IN ('waiting','ready','fulfilled','cancelled','expired')), expires_at TEXT,
 CHECK(status <> 'ready' OR expires_at IS NOT NULL));
CREATE INDEX IF NOT EXISTS idx_reservation_queue ON reservations(book_id,status,requested_at,id);
CREATE TABLE IF NOT EXISTS loan_renewals (loan_id INTEGER PRIMARY KEY REFERENCES loans(id), renewed_at TEXT NOT NULL);

CREATE TABLE IF NOT EXISTS return_requests (
    id INTEGER PRIMARY KEY,
    loan_id INTEGER NOT NULL REFERENCES loans(id),
    status TEXT NOT NULL DEFAULT 'pending' CHECK (status IN ('pending', 'approved', 'rejected')),
    requested_at TEXT NOT NULL,
    reviewed_at TEXT,
    reviewed_by INTEGER REFERENCES users(id),
    reason TEXT NOT NULL DEFAULT '' CHECK (length(reason) <= 250),
    CHECK ((status = 'pending' AND reviewed_at IS NULL AND reviewed_by IS NULL)
        OR (status <> 'pending' AND reviewed_at IS NOT NULL AND reviewed_by IS NOT NULL)),
    CHECK (status <> 'rejected' OR length(trim(reason)) > 0)
);
CREATE INDEX IF NOT EXISTS idx_return_requests_loan ON return_requests (loan_id, id);

CREATE TABLE IF NOT EXISTS reader_book_metadata (
    book_id INTEGER PRIMARY KEY REFERENCES books(id) ON DELETE CASCADE,
    isbn TEXT NOT NULL UNIQUE,
    publisher TEXT NOT NULL,
    publication_date TEXT NOT NULL,
    description TEXT NOT NULL,
    cover_path TEXT NOT NULL,
    cover_kind TEXT NOT NULL,
    source_url TEXT NOT NULL,
    tags_json TEXT NOT NULL
);
