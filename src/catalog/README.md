# 2 号：图书管理与查询

本轮交付与接线方法见 [2 号交接说明](../../docs/catalog-ui-handoff.md)。

- `page.cpp`：列表、筛选、刷新、排序和管理员/读者入口。
- `dialogs.cpp/.h`：图书编辑、分类维护、详情和样式。
- `service.cpp`：输入检查、权限及册数规则。
- `repository.cpp`：图书与分类 SQL、并发检查、事务。
- `catalog.h`：Book、Filter、Service 和 Repository 接口。

测试：`tests/catalog_tests.cpp`。借书/预约按钮调用 main 注入的 3、4 号业务接口，不在本模块重复实现。

详见 [答辩导览](../../docs/defense-guide.md)。
