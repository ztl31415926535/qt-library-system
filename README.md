# Libra 智慧图书馆

**最新集成：**[2026-12-11 合并说明](docs/merge-20261211.md)。注册、角色入口、CSV 导入已接入现有主界面，保留原读者功能。

**2 号功能分支：**[图书页面、组合查询与接口交接](docs/catalog-ui-handoff.md)。包含本分支已完成功能、回调合同、验证记录及待其他成员接入项。

**最新四人分工：**[四人收尾分工与接口约定](docs/team-workplan-and-interfaces.md)，说明各人任务、功能接口、公共文件归属及联调验收。新增事项按计划实施，已有功能不重复开发。

**组员接下来怎么做：**[协作与验收指导书](docs/team-next-steps.md)，包含运行步骤、每人任务、材料清单、Git 提交和全组联调安排。

**按成员看代码：**[四人代码分工与答辩导览](docs/defense-guide.md)。1 号 `src/accounts/`，2 号 `src/catalog/`，3 号 `src/loans/`，4 号 `src/services/`；公共借阅/预约工具位于 `src/shared/`。每个目录有简短的 README。


## 读者端 VNext

- **读者首页**提供精选书籍、最近借阅和待处理提醒。选择封面可打开馆藏详情。
- **图书发现**分为精选推荐、全部图书、借阅榜单和主题书单。榜单以借阅流水统计本周、近 30 天和历史总榜，归还保留历史次数。
- **我的书架**按读者账号保留收藏，可查看详情或取消收藏。
- **个人信息**提供借阅日历、我的借阅、我的预约和连接诊断。昵称和头像保存后同步顶栏，账号、借阅证及历史借阅仍按原读者身份关联。
- **顶栏**统一搜索书名、作者、ISBN、分类、标签，并可进入 AI 馆长问答。模型服务不可用时，馆藏检索继续提供来自数据库的结果。

本地 SQLite 启动时增量创建资料表，已有账号与借阅数据继续使用。共享 MySQL 已有库需由维护者先应用 [读者资料迁移](database/mysql/migrations/002_reader_identities.sql)，其余模块沿用原表。

### 快速体验完整馆藏

使用 Qt 6、C++17 和 CMake 构建。Qt 不在默认查找路径时，用 `-DCMAKE_PREFIX_PATH` 指向 Qt 安装目录。以下为 macOS 或 Linux 命令。

```sh
cmake -S . -B build -DBUILD_TESTING=ON
cmake --build build --parallel
ctest --test-dir build --output-on-failure
env -u QT_LIBRARY_CONFIG ./build/qt-library-system --demo
```

使用读者账号 `123456 / 123456` 登录。演示库含 [55 本真实书目](database/reader-books.json)。其中 2 本使用获准展示的同版本出版封面，48 本使用馆藏自制封面，5 本使用统一默认封面。封面与书目资源可离线加载，出处和许可见书目清单。馆藏数量与借阅流水是实训数据，存在独立的临时 SQLite 库中，随演示程序退出清理。

团队本地集成在 macOS arm64、Qt 6.12 和 SQLite 上通过 7 套 CTest，覆盖注册与登录、演示库重连、CSV 导入、借还预约、统一详情、书架、提醒、日历和模型降级。模型接口以本机测试服务验证。Windows、共享 MySQL/QODBC 和第三方模型服务仍待实机复验。

### 持久库导入

普通启动继续使用持久化数据库，首次新建的本地库预置四本旧版示例。完整 SQLite 库自动补建书目扩展表。导入前关闭应用，通过 SQLite 的备份命令保存当前库，并优先在副本上核对导入结果。

```sh
sqlite3 /path/to/library-complete.db ".backup '/path/to/library-before-import.db'"
./build/catalog-import --validate-only
./build/catalog-import --sqlite /path/to/library-before-import.db --dry-run
./build/catalog-import --sqlite /path/to/library-complete.db --apply
```

导入按已校验的 ISBN 判重。同名同作者的旧书目若缺少 ISBN，会作为版本冲突列出，待管理员确认版次。新增记录初始为 0 册，管理员按实际持有量入库；库存、借阅和账号记录由原业务维护。发现问题时，关闭应用并在独立目录验证备份的库，再按团队恢复流程替换主库。

共享 MySQL 库使用 [reader-book-metadata.sql](database/mysql/reader-book-metadata.sql) 增量建表。部署者备份数据库后执行迁移，并通过 `QT_LIBRARY_CONFIG` 连接。将上述 `--sqlite <文件>` 换为 `--mysql` 即可预览或导入。书目扩展表缺失时，应用可以浏览原有馆藏。Windows 和共享 MySQL 环境仍需项目组实机验收。

### AI 馆长

配置 `QT_LIBRARY_AI_BASE_URL`、`QT_LIBRARY_AI_MODEL` 和 `QT_LIBRARY_AI_API_KEY` 可连接支持 JSON 输出的 OpenAI 兼容接口。地址可为 HTTPS 的 API 前缀或完整 `/chat/completions` 地址，HTTP 仅限本机回环测试。服务未配置、超时或返回无效数据时，仍可使用本地书名、关键词及标签匹配。对话历史随当前登录会话保留，借还、库存、统计与模型服务独立。

## Libra P0

管理员登录后进入「总览」，查看上架馆藏总册数、未归还册数、近 30 日有借阅的读者、逾期及三天内到期的册数，并可从最近借阅和分类洞察进入后台记录。读者可从「全部馆藏」按分类与可借状态浏览书目，或从独立搜索页按关键词查找，从详情办理借阅或预约。「借阅管理」下设「借阅记录」和「逾期查询」。

使用 Qt 6、C++17 和 CMake 构建。将 `Qt6_DIR` 或 `CMAKE_PREFIX_PATH` 指向本机 Qt 安装后执行：

```sh
cmake -S . -B build -DBUILD_TESTING=ON
cmake --build build --parallel
ctest --test-dir build -C Debug --output-on-failure
```

在 macOS 或 Linux 的终端中运行以下命令。Windows 可从对应构建配置的目录启动 `qt-library-system.exe`，并确保 Qt 运行库可用。

```sh
env -u QT_LIBRARY_CONFIG ./build/qt-library-system
env -u QT_LIBRARY_CONFIG ./build/qt-library-system --demo
env -u QT_LIBRARY_CONFIG ./build/qt-library-system --demo --preview
```

普通启动使用持久化的本地 SQLite 数据。`--demo` 使用带演示标记的临时库，每次启动重新载入 55 本书目和演示流水。`--preview` 打开旧版模块预览，与 `--demo` 组合时使用临时预览库。演示账号见下表。

## 2026-11-21 完整集成版

已合并 `feat/accounts`、`feat/catalog`、`feat/loans`，以已有集成分支的预约与续借流程为基础统一接口。合并决策及验证见 [集成说明](docs/integration.md)。

**直接运行：**不设置 `QT_LIBRARY_CONFIG` 时，启动即为完整 SQLite 本地模式，支持真实登录、图书管理、读者管理、借还、续借、预约及逾期查询。首次启动自动建库并加入四本演示图书和以下演示账号：

| 身份 | 账号 | 密码 |
| --- | --- | --- |
| 管理员 | admin | admin |
| 读者甲 | 123456 | 123456 |
| 读者乙 | reader2 | 123456 |

完整本地库 `library-complete.db` 保存在 Qt 的应用数据目录（`QStandardPaths::AppLocalDataLocation`）。例如，Windows 默认位于 `%LOCALAPPDATA%/QtLibraryTeam/QtLibrarySystem/`，macOS 默认为 `~/Library/Application Support/QtLibraryTeam/QtLibrarySystem/`。预览使用同目录下的独立 `library.db`，完整本地库重启后保留。本地模式用于单机演示，各电脑的 SQLite 数据不会自动同步。

在首次新建的普通启动库中，可以用仅有一册的《活着》演示预约接力。甲借书并退出登录，乙预约，甲归还，乙在「我的预约」取书。管理员可查看全过程。需要共享数据库时按下文配置 MySQL；本轮已实测 SQLite 全流程，MySQL 路径保留，但未在本机重新验收。

软件工程初级实训项目。读者可以查书、借书、还书和查看个人记录，管理员可以维护图书和读者信息并查询借阅记录。项目采用 C++17、Qt Widgets、Qt SQL 和 CMake。团队联调使用 MySQL 8.4.13 与 QODBC，已有 SQLite 数据用于开发预览。

## 基础版验收目标

- 管理员录入图书，读者按书名或作者查询并查看可借数量。
- 借书后保存借阅记录并减少可借数量。管理员能查到记录，还书后可借数量恢复。
- 读者只能查看自己的借阅记录。无库存、重复还书等情况有明确提示，重启后数据仍能读取。

续借、预约和逾期查询排在基础版之后。小组提交可运行程序、源代码、数据库文件或配置说明和开发报告。报告附至少两次组会纪要，组长组织演示。

## 四人分工

每个人负责自己功能的 Qt 界面、按钮事件、SQL 和测试，并提供对应的报告内容。

| 成员 | 负责内容 | 主要目录 |
| --- | --- | --- |
| 1 号 | 登录、身份跳转、读者账号管理，维护账号表结构。组长由小组另行指定。 | `src/accounts/`、`database/` |
| 2 号 | 管理员录入、修改和下架图书，维护分类。读者按书名或作者查书并查看库存。 | `src/catalog/` |
| 3 号 | 借书、还书、借阅上限和库存检查。读者查个人借阅记录，管理员查全部记录。 | `src/loans/` |
| 4 号 | 基础版负责串联两端的验收测试和问题记录，并与 3 号约定到期时间字段。基础版联通后负责续借、预约和逾期查询。 | `src/services/` |

## 构建与启动

Windows 联调使用 Qt 6.9.3 MinGW 64-bit、MinGW-w64 GCC 13.1.0、CMake 3.30.5 和 Ninja 1.12.1。在 Qt Creator 打开根目录的 `CMakeLists.txt`，选用对应的桌面套件。已配置 Qt 和编译器的终端也可运行 `cmake -S . -B build -G Ninja`、`cmake --build build`。

### 读者首页与个人服务

读者登录后可在首页查看逾期、即将到期和待领取提醒。书架从统一详情收藏馆藏，借阅日历可按月查看应还与领取截止，AI 馆长提供 C++ 入门、科幻阅读、历史入门主题书单。部署共享数据库时按成员 4 集成说明应用收藏迁移。

[成员 4 接口与迁移](docs/member4-interfaces.md) · [开发与验证记录](docs/member4-progress.md)

### MySQL 联调

1. 安装并启动 MySQL 8.4.13，安装 x64 MySQL Connector/ODBC 26.10.0 Unicode 驱动和 Microsoft Visual C++ x64 运行库。在 MySQL 中建独立开发库并导入 `database/mysql/schema.sql`。以下命令在 Windows 的 CMD 中执行，由本机 MySQL 管理员输入其口令。

   ```bat
   mysql --default-character-set=utf8mb4 -u root -p -e "CREATE DATABASE IF NOT EXISTS qt_library CHARACTER SET utf8mb4 COLLATE utf8mb4_0900_ai_ci"
   mysql --default-character-set=utf8mb4 -u root -p qt_library < database\mysql\schema.sql
   ```

2. 为该库创建本机专用应用账号，按需授予 SELECT、INSERT、UPDATE、DELETE 权限。复制 `database/mysql/connection.example.ini` 为本机的 `library.local.ini`，填写专用账号和口令。驱动名填写 64 位 ODBC 数据源管理器列出的 Unicode 驱动名。口令包含 INI 特殊字符时可在本机运行环境中设置 `QT_LIBRARY_DB_PASSWORD`，它优先于配置文件。
3. 把环境变量 `QT_LIBRARY_CONFIG` 设置为本机配置的完整路径。在 Qt Creator 的 **运行环境** 添加该变量，或在启动程序的终端中设置。程序使用同一 QODBC 连接供原有页面查询，连接成功后统一为 UTC 会话和 READ COMMITTED，并核查基础表。配置、驱动、连接或表权限出错时，启动会给出对应提示。
4. 若需合成账号及图书，从空的演示库开始，用 MySQL 客户端批量导入 `database/mysql/demo.sql`，沿用上一节的命令格式并把数据库名改为演示库。批量导入使用客户端默认的遇错停止模式。三位合成账号为 `demo_admin`、`demo_reader_a`、`demo_reader_b`，演示口令为 `QtLibraryDemo!2026`。口令存储格式使用 PBKDF2-HMAC-SHA256，600000 次迭代，字段按 `pbkdf2-sha256$迭代次数$Base64盐$Base64摘要` 编码。

正常启动进入登录页。成功登录时，按账号角色打开各自的功能导航。退出登录后回到登录页。图书查询中的可借册数扣除未归还借阅和仍有效的待领取预约。

管理员可在「读者管理」按证号、姓名或用户名查询、登记读者并修改姓名和联系方式。登记时设置初始密码，保留证号的前导零。选择读者后可打开其借阅记录，或注销已还清图书且没有有效预约的账号。注销后保留已有记录。读者登录后可在「个人资料」查询和刷新本人信息。

从早期 MySQL 底座升级时，再导入一次 `database/mysql/schema.sql`，补齐预约、续借和图书分类表，并沿用已有记录。借书和预约写入在锁住书目及读者行后复查账号状态，与注销保持一致。

「馆藏中心」支持分类维护、录入、修改和上下架。有未还借阅或有效预约的图书须处理完后再下架。读者端通过独立搜索页按书名、作者、ISBN、分类或标签查找，通过「全部馆藏」筛选分类和可借状态。管理员在馆藏中心还可按馆藏编号检索。现有图书模块与 SQLite 测试见 [图书管理与查询说明](docs/catalog.md)。配置、构建后可运行 `ctest --test-dir build --output-on-failure` 复验图书回归。

### 演示借还流程

1. 用 `demo_reader_a` 借出仅有一册的《活着》。在「我的借阅」查看应还日。
2. 退出并用 `demo_reader_b` 登录。按书名查询并预约《活着》。到「我的预约」查看等待状态。
3. 用读者甲归还。读者乙刷新「我的预约」后可以领取，其他读者不能借走为其保留的库存。
4. 用管理员账号在「借阅记录」按姓名或证号查询。读者自己只能查看本人借阅和预约。未还且超过应还日的记录显示在「逾期查询」。

每名读者最多同时借 5 册，标准借期 30 天。符合条件的借阅可续借一次，在原应还日后延长 14 天。预约按提交顺序分配，领取保留时间为 48 小时。应还日和提醒按北京时间计算。

### SQLite 预览

清除运行环境中的 `QT_LIBRARY_CONFIG` 并传入 `--preview`，可打开本地 SQLite 双端开发预览。预览使用应用数据目录里的 `library.db`，按原 `database/schema.sql` 初始化。正常启动按是否设置 `QT_LIBRARY_CONFIG` 选择共享 MySQL 或完整本地 SQLite。

## Git 协作

1. 从 `main` 拉取最新代码，再创建自己的功能分支，例如 `feat/accounts`、`feat/catalog`、`feat/loans` 或 `feat/services`。
2. 按阶段保留本地提交并进行组内复核。四个模块本地集成与验收通过后，统一推送集成分支并开 Pull Request。启动文件和表结构有变动时，写清涉及的模块和验证结果。
3. 提交源代码和 SQL 脚本。本机数据库、编译产物和 Qt Creator 的本机配置由 `.gitignore` 排除。

MySQL 基础表共用 `users.id`、`readers.id`、`books.id` 和 `loans.id`。读者通过 `readers.user_id` 关联账号。借阅的 `reader_id` 指向 `readers.id`，`returned_at` 为空表示尚未归还。应还日保存为日期，业务时间戳按 UTC 保存。借还时用同一事务维护馆藏状态和借阅记录。首次联调一起跑「录书 → 查书 → 借书 → 后台查记录 → 还书」。
