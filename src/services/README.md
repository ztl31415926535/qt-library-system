# 4 号：续借、预约与逾期

- `page.cpp/.h`：我的预约、取书、取消和管理员逾期页面。
- `service.cpp/.h`：续借、预约提交/取消、预约列表、过期刷新与逾期查询入口。

取书复用 3 号 borrowBook；库存核对、排队分配和事务由 `src/shared/` 提供。续借按钮在“我的借阅”页，实际续借规则在本模块。

测试见 `tests/integration_tests.cpp`，联调窗口测试见 `tests/workspace_tests.cpp`。详见 [答辩导览](../../docs/defense-guide.md)。
