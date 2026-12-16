# 3 号：借还与借阅记录

- `page.cpp/.h`：我的借阅、还书申请和审核。管理员可按读者或图书筛选并导出借阅记录。
- `circulation.cpp/.h`：`borrowBook` 借书，`requestReturn` 申请还书，`reviewReturn` 审核，`listLoans` 查询记录及最新审核状态。
- `reader_history.cpp/.h`：管理员从读者管理进入个人借阅历史。

续借按钮调用 `src/services/service.cpp`，库存与事务工具位于 `src/shared/`。测试见 `tests/integration_tests.cpp`，讲解顺序见 [答辩导览](../../docs/defense-guide.md)。
