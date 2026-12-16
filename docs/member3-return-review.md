# 3 号交付记录

本分支基于 `dadb540`，实现还书申请、管理员审核和管理概览调整。

## 操作和接入

- 读者仍可直接借书，最多同时借 5 册。在「我的借阅」选择未还记录并点「申请还书」。待审核期间不能重复申请或续借。
- 管理员在「借阅管理 → 借阅记录」用同一个输入框查询书名、读者姓名或借书证号。筛选「待审核」后可通过或驳回。驳回时填写原因，读者可在原记录查看原因并重新申请。
- 通过时，在同一个事务内更新审核记录、归还时间和图书库存。排队预约按现有顺序获得预留。申请和驳回保留原借阅及库存占用。借阅页、馆藏、书架、日历与概览沿用提交后的刷新通知，另一台电脑可重新查询。
- 概览保留北京时间筛选、借阅次数、趋势和库存统计。热门图书饼图及明细表位于趋势图下方，悬停扇区可放大并显示书名与次数。

`Circulation::requestReturn(database, session, loanId)` 和 `Circulation::reviewReturn(database, session, requestId, decision, reason)` 沿用空字符串表示成功。调用方传当前登录会话，无需提供读者编号。4 号可按 `LoanRecord.id` 定位借阅，通过 `LoanRecord.returnRequest` 获取最新申请 ID、审核状态和原因。状态为 `None`、`Pending`、`Approved` 或 `Rejected`。

已有共享 MySQL 库由主机管理员执行 [003_return_requests.sql](../database/mysql/migrations/003_return_requests.sql)。新建 MySQL 库已包含审核表，SQLite 由应用启动时创建，原借阅记录无需回填。

## 验收记录

| 环境 | 结果 |
| --- | --- |
| Windows、Qt 6.9.3、MinGW 13.1、SQLite | 7 组 CTest 通过。覆盖最多借 5 册、重复申请、越权、待审核禁续借、驳回、重提、事务失败回滚、批准、库存与预约流转、趋势和筛选导出。 |
| 本机临时 MySQL 8.0、64 位 QODBC | 旧库迁移重复执行成功。两个连接争抢最后一册时恰好一人成功。审核端和读者端使用独立连接，核对批准后归还、预约转待领取，且重复审核无效。 |
| 两台实际电脑共享团队验收库 | 待现场执行并记录。按 [双电脑验收步骤](last-copy-test.md) 核对两端版本、申请和审核结果及库存。 |

截图使用自动测试创建的示例读者和馆藏。

1. [读者提交申请，状态待审核](images/member3-return-pending.png)
2. [管理员筛选待审核记录](images/member3-admin-review.png)
3. [读者查看驳回原因](images/member3-return-rejected.png)
4. [审核通过，借阅已归还](images/member3-return-approved.png)
5. [管理员借阅趋势及热门图书饼图](images/member3-overview.png)
