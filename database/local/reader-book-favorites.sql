CREATE TABLE IF NOT EXISTS reader_book_favorites (
    reader_id INTEGER NOT NULL REFERENCES readers(id),
    book_id INTEGER NOT NULL REFERENCES books(id),
    created_at_utc TEXT NOT NULL,
    PRIMARY KEY (reader_id, book_id)
);

CREATE INDEX IF NOT EXISTS idx_favorites_reader_created
    ON reader_book_favorites (reader_id, created_at_utc, book_id);

CREATE INDEX IF NOT EXISTS idx_favorites_book
    ON reader_book_favorites (book_id);
