-- 2026-12 收尾：给已有 MySQL 库补上书目元数据列。
-- 全新的库直接导入 database/mysql/schema.sql 即可，不需要执行本文件。
-- 每句只执行一次；如果提示列已存在，说明这一步已经做过，跳过即可。

ALTER TABLE books ADD COLUMN isbn VARCHAR(32) NOT NULL DEFAULT '' AFTER is_active;
ALTER TABLE books ADD COLUMN publisher VARCHAR(160) NOT NULL DEFAULT '' AFTER isbn;
ALTER TABLE books ADD COLUMN published_at VARCHAR(10) NOT NULL DEFAULT '' AFTER publisher;
ALTER TABLE books ADD COLUMN summary TEXT AFTER published_at;
