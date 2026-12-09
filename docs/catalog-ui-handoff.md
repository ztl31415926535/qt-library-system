# 2 号交付：图书页面、组合查询与接口接入

分支：`feat/catalog-ui-and-integration`。基于 `9dbb118`，单独提交，尚未合并 main。
对应[四人分工](team-workplan-and-interfaces.md)中的 2 号核心功能。本文区分已实现页面与待其他成员提供的服务。

## 已完成

| 内容 | 使用方式和结果 |
| --- | --- |
| 管理员组合查询 | 独立书名、作者框，叠加分类、上下架、可借条件；各条件为 AND；一键重置 |
| 读者组合查询 | 搜索页新增书名、作者、分类、只看可借；分类输入完整名称；原关键词仍支持 ISBN、标签；只返回上架图书 |
| 自然语言搜索约束 | 推荐结果仍需满足填写的书名、作者、分类和库存条件 |
| 库存拆分 | 管理列表及详情分别显示借出未还、预约预留；等待预约不计入预留，已领取不重复计算 |
| 库存异常提示 | 明细不完整、跨查询变化或不一致时提示刷新，不显示虚假的零库存明细 |
| 编辑提示 | 明确“占用＝借出＋预留”，总册数不得低于占用册数；继续复用原保存校验与事务 |
| 详情资料 | 管理员原详情补齐 ISBN、出版社、出版日期、简介；没有资料显示待补录；长内容可滚动；点击与双击使用原详情入口 |
| 界面 | 增加预留统计卡和表格列，明确选中行颜色，保留错误提示与缩放布局 |
| 收藏入口 | 读者详情提供加入／移出书架；读取真实状态，失败不伪装成功，提交期间禁用重复操作 |
| 导入入口 | 管理页提供 CSV 导入按钮，调用注入的预览／确认流程，结束后刷新列表 |

收藏和 CSV 按钮在未注入服务时禁用并显示原因。本分支不新增收藏表或 CSV 导入业务，不宣称已完成全组联调。借阅、预约仍调用原服务。

## 文件归属

- `src/catalog/page.cpp`：管理员列表、组合查询、库存统计、导入入口。
- `src/catalog/discovery.cpp`：读者搜索与统一详情跳转。
- `src/catalog/dialogs.cpp`：管理员详情、编辑提示。
- `src/catalog/catalog.h`、`repository.cpp`、`service.cpp`：查询参数、绑定 SQL、输入和占用检查。
- `src/catalog/integration.h`：库存输出类型及当前表结构的只读适配器。
- `src/reader/catalog_data.cpp`：读者组合查询；保留上架权限和关键词匹配。
- `src/reader/book_detail.cpp`：读者详情的库存与收藏交互。
- `src/pages.h`：向后兼容扩展 `CatalogActions`，供 1 号最终接线。

未修改 `main.cpp`、数据库初始化及全局样式。现有调用不提供新增接口也能构建和运行。

## 固定接口

统一返回空 `QString` 表示无错误，非空为用户可理解的错误。查询结果通过输出参数返回。回调在界面线程执行，提供者捕获当前已认证会话，不从页面接收可任意指定的 readerId。

| 提供者 | `CatalogActions` 成员 | 合同 |
| --- | --- | --- |
| 3 号 | `readStock(ids, output)` | 批量返回 `QHash<qint64, Catalog::StockView>`；每个 ID 必须有结果，字段为 total、available、borrowed、reserved，均非负且满足总数等式 |
| 3／4 号 | `synchronizeStock()` | 继续复用原过期处理；页面先调用，再查询库存，不另写扣减逻辑 |
| 4 号 | `isFavorite(bookId, bool &value)` | 查询当前会话本人收藏状态；失败不得当作未收藏 |
| 4 号 | `setFavorite(bookId, bool enabled)` | 幂等设置本人收藏；自行校验会话及书目，不占库存、不创建预约 |
| 1 号 | `importCatalog(QWidget *parent)` | 同步打开文件选择、预览、确认及结果弹窗；用户取消返回空且不写入；失败返回错误；提供者展示逐行结果，不静默跳过 |
| 1 号 | `dataChanged()` | 操作成功后通知相关页面数据可能变化；只能安排刷新，不能重复执行借阅等写操作 |

`importCatalog` 取消也会触发一次无害刷新通知，不能把该通知用作审计或导入成功计数。只有提供者确认写入的结果才能计入成功数量。分类维护关闭时也可能触发刷新通知。

没有 `readStock` 时使用只读适配器读取现有 books、loans、reservations；只有 `ready` 预约计入预留。适配器本身不处理过期、不修改数据库，主窗口应继续提供原 `synchronizeStock`。3 号可用正式服务替换适配器，页面无需改动。

读者详情会重新读取收藏状态；服务失败时显示原因。提供者必须检查权限，不能只依赖按钮是否可见。

### 1 号如何接线

在现有创建 `CatalogActions` 的位置保留借阅、预约和过期回调，再给新增成员赋值。形状如下，服务名称按对应成员的实际实现替换：

```cpp
actions.isFavorite = [session, &favorites](qint64 id, bool &value) {
    return favorites.isFavorite(session, id, value);
};
actions.setFavorite = [session, &favorites](qint64 id, bool enabled) {
    return favorites.setFavorite(session, id, enabled);
};
// favorites 的生命周期必须长于页面；退出登录时销毁对应页面和回调。
```

这是接线示例，不是已经存在的服务名。收藏后列表刷新、统计刷新应排入事件循环，避免在回调中销毁当前页面或递归调用自身。

跨页面打开图书统一用 `openReaderBookDetail(discoveryPage, bookId, returnToSource)`。书架、日历、主题书单负责传入 ID 和返回来源，不另写详情。管理员外部刷新调用 `refreshCatalogPage(catalogPage)`。

## 验证与运行

Windows、Qt 6.9.3、MinGW 13.1、SQLite；CMake Release 构建，6 套 CTest 通过。共享 MySQL、双电脑并发和其他成员真实收藏／CSV 服务还需联调，本分支不据本机测试宣布通过。

新增回归覆盖：

- 书名与作者同时匹配、条件不符的空结果、分类和库存筛选、读者不可见下架图书。
- SQL 参数绑定、输入引号及 `%`／`_` 等特殊字符。
- 未还、等待预约、待领取、已领取及取消后的库存口径；数据不一致时拒绝显示拆分结果。
- 库存不能减少到占用数量以下。
- 管理员重置筛选、导入回调与刷新通知、未配置服务时禁用入口。
- 收藏成功、取消、服务失败保留真实状态、未配置服务时禁用入口。

Qt Creator 打开根目录 `CMakeLists.txt`，选择本机 Qt 6 MinGW 套件构建。可用 `--demo` 启动独立演示库；普通启动沿用原数据库配置。

测试截图：设置 `CATALOG_TEST_FONT` 为可用中文字体文件路径；`CATALOG_SCREENSHOT_DIR` 和 `LIBRA_SCREENSHOT_DIR` 为截图目录，然后运行 CTest。Windows offscreen 测试需要显式加载中文字体；该设置只影响测试。

## 联调与后续范围

1. 1 号接入 CSV 预览确认服务和公共刷新；4 号接入收藏服务，并将书架、日历、主题书单链接到统一详情。
2. 3 号接入正式库存服务；与 1 号完成 MySQL 双机验收。
3. 全组约 200 条书目仍是共同资料整理任务，本次不改动用户原有 30 本持久库，也不将现有 50 本演示库重复扩充凑数。
4. 图书损坏登记依赖 3／4 号的新业务和迁移，按原计划属于第二阶段，本分支不提前修改库存状态。

答辩可说明：页面收集条件 → 业务层校验 → 数据层绑定查询 → 页面展示；写操作由业务服务负责，页面通过接口调用，完成后刷新相关数据。
