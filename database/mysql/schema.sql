CREATE TABLE IF NOT EXISTS users (
    id BIGINT NOT NULL AUTO_INCREMENT PRIMARY KEY,
    username VARCHAR(64) NOT NULL UNIQUE,
    display_name VARCHAR(120) NOT NULL,
    password_hash VARCHAR(255) CHARACTER SET ascii COLLATE ascii_bin NOT NULL,
    role ENUM('reader', 'admin') NOT NULL,
    is_active TINYINT NOT NULL DEFAULT 1 CHECK (is_active IN (0, 1))
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_0900_ai_ci;

CREATE TABLE IF NOT EXISTS readers (
    id BIGINT NOT NULL AUTO_INCREMENT PRIMARY KEY,
    user_id BIGINT NOT NULL UNIQUE,
    card_no VARCHAR(40) NOT NULL UNIQUE,
    full_name VARCHAR(120) NOT NULL,
    contact VARCHAR(120) NOT NULL DEFAULT '',
    FOREIGN KEY (user_id) REFERENCES users(id)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_0900_ai_ci;

CREATE TABLE IF NOT EXISTS reader_identities (
    reader_id BIGINT NOT NULL PRIMARY KEY,
    nickname VARCHAR(24) NOT NULL,
    avatar_png MEDIUMBLOB NOT NULL,
    FOREIGN KEY (reader_id) REFERENCES readers(id) ON DELETE CASCADE
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_0900_ai_ci;

CREATE TABLE IF NOT EXISTS books (
    id BIGINT NOT NULL AUTO_INCREMENT PRIMARY KEY,
    title VARCHAR(255) NOT NULL,
    author VARCHAR(160) NOT NULL,
    category VARCHAR(80) NOT NULL DEFAULT '',
    total_copies INT NOT NULL CHECK (total_copies >= 0),
    available_copies INT NOT NULL,
    is_active TINYINT NOT NULL DEFAULT 1 CHECK (is_active IN (0, 1)),
    isbn VARCHAR(32) NOT NULL DEFAULT '',
    publisher VARCHAR(160) NOT NULL DEFAULT '',
    published_at VARCHAR(10) NOT NULL DEFAULT '',
    summary TEXT,
    CHECK (available_copies BETWEEN 0 AND total_copies)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_0900_ai_ci;

CREATE TABLE IF NOT EXISTS loans (
    id BIGINT NOT NULL AUTO_INCREMENT PRIMARY KEY,
    reader_id BIGINT NOT NULL,
    book_id BIGINT NOT NULL,
    borrowed_at DATETIME(3) NOT NULL,
    due_at DATE NOT NULL,
    returned_at DATETIME(3),
    FOREIGN KEY (reader_id) REFERENCES readers(id),
    FOREIGN KEY (book_id) REFERENCES books(id),
    INDEX idx_loans_reader_returned (reader_id, returned_at),
    INDEX idx_loans_book_returned (book_id, returned_at)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_0900_ai_ci;

CREATE TABLE IF NOT EXISTS return_requests (
    id BIGINT NOT NULL AUTO_INCREMENT PRIMARY KEY,
    loan_id BIGINT NOT NULL,
    status ENUM('pending', 'approved', 'rejected') NOT NULL DEFAULT 'pending',
    requested_at DATETIME(3) NOT NULL,
    reviewed_at DATETIME(3),
    reviewed_by BIGINT,
    reason VARCHAR(250) NOT NULL DEFAULT '',
    FOREIGN KEY (loan_id) REFERENCES loans(id),
    FOREIGN KEY (reviewed_by) REFERENCES users(id),
    CHECK ((status = 'pending' AND reviewed_at IS NULL AND reviewed_by IS NULL)
        OR (status <> 'pending' AND reviewed_at IS NOT NULL AND reviewed_by IS NOT NULL)),
    CHECK (status <> 'rejected' OR CHAR_LENGTH(TRIM(reason)) > 0),
    INDEX idx_return_requests_loan (loan_id, id)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_0900_ai_ci;

CREATE TABLE IF NOT EXISTS reservations (
    id BIGINT NOT NULL AUTO_INCREMENT PRIMARY KEY,
    reader_id BIGINT NOT NULL,
    book_id BIGINT NOT NULL,
    requested_at DATETIME(3) NOT NULL,
    status ENUM('waiting', 'ready', 'fulfilled', 'cancelled', 'expired') NOT NULL DEFAULT 'waiting',
    expires_at DATETIME(3),
    FOREIGN KEY (reader_id) REFERENCES readers(id),
    FOREIGN KEY (book_id) REFERENCES books(id),
    CHECK (status <> 'ready' OR expires_at IS NOT NULL),
    INDEX idx_reservations_reader_status (reader_id, status, expires_at),
    INDEX idx_reservations_book_queue (book_id, status, requested_at, id)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_0900_ai_ci;

CREATE TABLE IF NOT EXISTS loan_renewals (
    loan_id BIGINT NOT NULL PRIMARY KEY,
    renewed_at DATETIME(3) NOT NULL,
    FOREIGN KEY (loan_id) REFERENCES loans(id)
) ENGINE=InnoDB;

CREATE TABLE IF NOT EXISTS catalog_categories (
    name VARCHAR(80) NOT NULL PRIMARY KEY
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_0900_as_ci;

INSERT INTO catalog_categories (name)
SELECT MIN(category COLLATE utf8mb4_0900_bin)
FROM books
WHERE category <> ''
GROUP BY category COLLATE utf8mb4_0900_as_ci
ON DUPLICATE KEY UPDATE name = catalog_categories.name;

UPDATE books b
JOIN catalog_categories c ON b.category COLLATE utf8mb4_0900_as_ci = c.name
SET b.category = c.name
WHERE b.category COLLATE utf8mb4_0900_bin <> c.name COLLATE utf8mb4_0900_bin;
