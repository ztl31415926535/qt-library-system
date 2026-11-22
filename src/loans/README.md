# 3 号：借还与借阅记录

- `page.cpp/.h`：我的借阅、后台记录、归还按钮、额度及到期提示、筛选和定位。
- `circulation.cpp/.h`：借书 borrowBook、还书 returnLoan、记录查询 listLoans。
- `reader_history.cpp/.h`：管理员从读者管理进入个人借阅历史。

续借按钮调用 `src/services/service.cpp`，库存与事务工具位于 `src/shared/`。测试见 `tests/integration_tests.cpp`，讲解顺序见 [答辩导览](../../docs/defense-guide.md)。
