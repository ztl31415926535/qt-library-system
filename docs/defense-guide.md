# 四人代码分工与答辩导览

最新安排见[第三次收尾会议与四人分工](meeting-20261215.md)。

本表是当前维护和讲解范围，实际作者及修改记录以 Git 提交为准。组长由小组另行指定，不等同于 1 号。四个模块共同构成一个系统，读者端与管理员端按登录身份展示。

| 成员 | 负责目录 | 从哪里开始讲 | 业务逻辑与 SQL | 对应测试 |
| --- | --- | --- | --- | --- |
| 1 号 | `src/accounts/` | `login_page.cpp`、`reader_pages.cpp` | `authentication.cpp` 登录/会话/密码；`readers.cpp` 登记、资料、注销及 SQL | `tests/accounts_tests.cpp` |
| 2 号 | `src/catalog/` | `page.cpp` 查书/管理页；`dialogs.cpp` 编辑/分类窗口 | `service.cpp` 输入与库存规则；`repository.cpp` 参数化查询、保存和分类事务 | `tests/catalog_tests.cpp` |
| 3 号 | `src/loans/`、`src/overview/` | 借阅记录、还书申请与审核、管理员总览 | `borrowBook`、`requestReturn`、`reviewReturn`、`listLoans` | `integration_tests.cpp` 的事务及库存测试和 `workspace_tests.cpp` 的界面验收 |
| 4 号 | `src/services/` | `page.cpp` 预约、取书、取消及逾期页面 | `service.cpp` 的 `renewLoan`、`reserveBook`、`cancelReservation`、`listReservations`、`refreshCatalog`、`listOverdueLoans` | `tests/integration_tests.cpp` 中的续借、预约流转、过期和逾期场景 |

## 每个人答辩时展示的操作链

### 1 号：登录及读者管理

演示管理员登录 → 新建读者 → 读者登录查看本人资料 → 注销限制。

代码顺序：`createLoginPage` 中按钮触发登录回调 → `Accounts::login` 验证账号与密码 → 返回 `Session` → `main.cpp` 根据角色选择页面。读者登记和注销从 `reader_pages.cpp` 进入 `readers.cpp`。

应能说明：密码为什么保存哈希；`users` 与 `readers` 如何关联；普通读者为什么不能管理其他人；为什么有未还借阅或有效预约时不能注销。

### 2 号：图书管理与查询

演示新增分类和图书 → 读者搜索 → 修改册数 → 上下架 → 分类改名。

代码顺序：`page.cpp` 的按钮连接 → `dialogs.cpp::editBook` 收集输入 → `Service::save` 校验 → `Repository::insert/update` 写数据库 → 刷新列表。

应能说明：Qt 信号与槽怎样连接按钮；书名、作者、册数怎样检查；SQL 参数绑定；总册数变化如何保留已占用库存；旧编辑窗口如何避免覆盖最新数据；分类改名失败为何要回滚。

### 3 号还书审核与统计

先用读者账号借走唯一一册，让另一位读者预约。原读者申请还书后，管理员驳回一次，读者查看原因并重新提交。管理员确认收书后通过，预约者刷新查看待领取。最后打开概览筛选日期，核对趋势、热门书明细和当前未还。

申请按钮由 `loans/page.cpp` 调用 `requestReturn`，服务依据当前会话检查借阅归属。管理员审核走 `reviewReturn`。批准、更新归还时间、核对库存和分配预约使用同一个事务，提交后通知页面刷新。申请或驳回时借阅仍占用库存。锁住同一书目并复查审核状态，可以阻止重复审核。具体接口及测试见[3 号交付记录](member3-return-review.md)。

### 4 号：续借、预约和逾期

演示甲借唯一一本书，再由乙预约。甲申请归还并获得管理员通过后，乙取书。随后展示续借条件与逾期查询。

代码顺序：`services/page.cpp` 预约操作或 `loans/page.cpp` 的续借按钮 → `services/service.cpp` 对应接口 → 公共事务与库存工具 → 返回提示、刷新页面。

应能说明：续借一次延长 14 天；逾期或有人预约时不能续借；预约从 waiting 到 ready 再到 fulfilled；48 小时过期释放；取消与过期区别；逾期页面调用 `listOverdueLoans`，复用 3 号的记录查询与身份过滤。

## 公共代码：协作维护，不重复拆成四套

| 位置 | 用途 | 谁需要理解 |
| --- | --- | --- |
| `src/main.cpp`、`src/pages.h` | 启动、身份导航、模块间回调接线 | 负责集成的人；每人了解自己的入口 |
| `src/shared/circulation_types.h` | 借阅和预约记录结构、业务日期声明 | 3、4 号 |
| `src/shared/circulation_support.h/.cpp` | 事务、锁定、权限核对、库存及预约分配、时间处理 | 3、4 号共同理解；2 号了解库存约定 |
| `src/database.cpp`、`src/localdatabase.cpp`、`src/sqlcompat.h` | 连接、初始化与 SQLite/MySQL 语法差异 | 集成人与涉及数据库的成员 |
| `database/local/schema.sql`、`database/mysql/schema.sql` | 完整系统表结构 | 每人解释自己涉及的表；修改结构需沟通 |
| `src/workspace.qss` | 公共窗口样式 | 界面调整者 |
| `tests/integration_tests.cpp`、`tests/workspace_tests.cpp` | 跨模块业务与主窗口联调 | 全组；4 号可牵头整理执行结果 |

共享库存函数 `reconcileStock` 同时计算未还借阅和有效预约，保留一份才能保证规则一致。预约到号后的“取书”最终复用 3 号 `borrowBook`，因为取书仍是一笔借阅。续借按钮放在“我的借阅”页，业务实现则明确位于 4 号目录。

`src/loans/circulation.h` 为兼容已有调用包含 4 号接口头；这不代表 4 号实现仍在借还文件中。新写预约/续借代码直接包含 `src/services/service.h`。

## 改代码与准备答辩

1. 从最新 `main` 创建各自功能分支，通常只改自己目录；涉及公共接口、建表或库存规则时先同步组员。
2. 不提交本机数据库、密码配置、构建目录和 `.user` 文件。合并前编译并执行 `ctest --test-dir build --output-on-failure`。
3. 每个人准备一个正常流程和一个异常流程，按“按钮 → 业务函数 → SQL → 界面反馈”讲清楚；不要只背文件名。
4. 每个人提供本人模块的需求、设计、关键代码解释与测试材料。小组共同汇总报告和真实组会纪要。
