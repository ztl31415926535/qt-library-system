START TRANSACTION;

INSERT INTO users (username, display_name, password_hash, role) VALUES
    ('demo_admin', '演示管理员', 'pbkdf2-sha256$600000$NccrQI2fBt8Oyj+nJQUzHQ==$NNKt884ZQWw45wNuL1enccNeBEXM4lb+nE+I1pACYx4=', 'admin'),
    ('demo_reader_a', '演示读者甲', 'pbkdf2-sha256$600000$lCN+2vsbC2KiMSowQ0ocEA==$CWIBGXRYe2wFAnYqySAYz8V1g+GOFe/KpSJgDV6RDh0=', 'reader'),
    ('demo_reader_b', '演示读者乙', 'pbkdf2-sha256$600000$nvgWuxWHJ4A1EF6/EVotIg==$dmm7kcL1Vi3gpoU3UPuf72zOJvI+EgR88u2HA7njFxE=', 'reader');

INSERT INTO readers (user_id, card_no, full_name)
SELECT id, CASE username WHEN 'demo_reader_a' THEN '0001' ELSE '0002' END, display_name
FROM users WHERE username IN ('demo_reader_a', 'demo_reader_b');

INSERT INTO catalog_categories (name) VALUES ('文学');

INSERT INTO books (title, author, category, total_copies, available_copies)
VALUES ('活着', '余华', '文学', 1, 1);

COMMIT;
