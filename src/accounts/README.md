# 1 号：登录与读者管理

- `login_page.cpp`：登录界面和按钮回调。
- `authentication.cpp/.h`：密码校验、角色、Session 和会话有效性。
- `reader_pages.cpp/.h`：读者管理和个人资料界面。
- `readers.cpp/.h`：登记、查询、修改和注销读者，包含参数化 SQL。
- `page.cpp`：旧开发预览占位入口，正式页面使用上述 reader_pages。

测试：`tests/accounts_tests.cpp`。完整讲解顺序见 [答辩导览](../../docs/defense-guide.md)。
