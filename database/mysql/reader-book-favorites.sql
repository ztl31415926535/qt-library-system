CREATE TABLE IF NOT EXISTS reader_book_favorites (
    reader_id BIGINT NOT NULL,
    book_id BIGINT NOT NULL,
    created_at_utc DATETIME(3) NOT NULL,
    PRIMARY KEY (reader_id, book_id),
    INDEX idx_favorites_reader_created (reader_id, created_at_utc, book_id),
    INDEX idx_favorites_book (book_id),
    FOREIGN KEY (reader_id) REFERENCES readers(id),
    FOREIGN KEY (book_id) REFERENCES books(id)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_0900_ai_ci;
