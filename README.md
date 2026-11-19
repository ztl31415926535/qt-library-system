# 基于 Qt 的图书管理系统

软件工程初级实训项目。读者可以查书、借书、还书和查看个人记录，管理员可以维护图书和读者信息并查询借阅记录。项目采用 C++17、Qt 6 Widgets、CMake 和 SQLite。

## 基础版验收目标

- 管理员录入图书，读者按书名或作者查询并查看可借数量。
- 借书后保存借阅记录并减少可借数量。管理员能查到记录，还书后可借数量恢复。
- 读者只能查看自己的借阅记录。无库存、重复还书等情况有明确提示，重启后数据仍能读取。

续借、预约和逾期查询排在基础版之后。小组提交可运行程序、源代码、数据库文件或配置说明和开发报告。报告附至少两次组会纪要，组长组织演示。

## 四人分工

每个人负责自己功能的 Qt 界面、按钮事件、SQL 和测试，并提供对应的报告内容。

| 成员 | 负责内容 | 主要目录 |
| --- | --- | --- |
| 1 号（组长） | 登录、身份跳转、读者账号管理。牵头维护建表脚本，组织联调、报告汇总和演示。 | `src/accounts/`、`database/` |
| 2 号 | 管理员录入、修改和下架图书，维护分类。读者按书名或作者查书并查看库存。 | `src/catalog/` |
| 3 号 | 借书、还书、借阅上限和库存检查。读者查个人借阅记录，管理员查全部记录。 | `src/loans/` |
| 4 号 | 基础版负责串联两端的验收测试和问题记录，并与 3 号约定到期时间字段。基础版联通后负责续借、预约和逾期查询。 | `src/services/` |

## 启动工程

1. 在 Qt Creator 打开根目录的 `CMakeLists.txt`，选择已配置的 Qt 6 桌面 Kit，然后构建并运行。
2. 程序启动时会在当前用户的应用数据目录创建 `library.db`，按 `database/schema.sql` 初始化 `users`、`readers`、`books` 和 `loans` 四张表。Windows 通常位于 `%LOCALAPPDATA%/QtLibraryTeam/QtLibrarySystem/library.db`。首次启动图书列表为空。
3. 启动后先进入登录页。管理员登录后看到「读者管理 / 图书管理 / 借阅记录 / 逾期查询」，读者登录后看到「图书查询 / 借还书和个人记录 / 续借和预约 / 个人资料」。账号停用或姓名变更会在切换页面时要求重新登录。
4. 课程演示账号：管理员 `admin` / `admin`，读者 `123456` / `123456`。密码以 PBKDF2-HMAC-SHA256（600000 次迭代）保存，正式使用前应修改。

也可以在已配置 Qt 和编译器的终端运行 `cmake -S . -B build`、`cmake --build build` 和 `ctest --test-dir build --output-on-failure`。只构建主程序可加 `-DBUILD_TESTING=OFF`。

## Git 协作

1. 从 `main` 拉取最新代码，再创建自己的功能分支，例如 `feat/accounts`、`feat/catalog`、`feat/loans` 或 `feat/services`。
2. 本地编译、测试后推送分支，开 Pull Request，请一名组员查看再合入 `main`。启动文件和表结构有变动时，在 PR 里写清需要其他模块一起改的地方。
3. 提交源代码和 SQL 脚本。本机数据库、编译产物和 Qt Creator 的本机配置由 `.gitignore` 排除。

基础版共用 `users.id`、`readers.id`、`books.id` 和 `loans.id`。读者账号通过 `readers.user_id` 关联 `users.id`，借阅的 `loans.reader_id` 指向 `readers.id`。`loans.returned_at` 为空表示尚未归还，日期统一用同一时区的 ISO 8601 格式。借还时用同一事务更新库存和借阅记录。首次联调一起跑「录书 → 查书 → 借书 → 后台查记录 → 还书」。
