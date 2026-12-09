CREATE TABLE IF NOT EXISTS reader_book_metadata (
    book_id BIGINT NOT NULL PRIMARY KEY,
    isbn CHAR(13) CHARACTER SET ascii COLLATE ascii_bin NOT NULL UNIQUE,
    publisher VARCHAR(255) NOT NULL,
    publication_date VARCHAR(10) NOT NULL,
    description TEXT NOT NULL,
    cover_path VARCHAR(255) NOT NULL,
    cover_kind VARCHAR(20) NOT NULL,
    source_url VARCHAR(1024) NOT NULL,
    tags_json JSON NOT NULL,
    FOREIGN KEY (book_id) REFERENCES books(id) ON DELETE CASCADE
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_0900_ai_ci;
