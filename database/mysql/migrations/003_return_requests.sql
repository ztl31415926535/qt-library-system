-- Existing shared MySQL databases. Apply once before starting this version of Libra.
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
