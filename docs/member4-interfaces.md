# Libra 成员 4 接口与集成

## 会话和刷新

以下服务统一接收已打开的 `QSqlDatabase` 和由登录流程签发的 `Accounts::Session`。读者操作验证 `session.userId`、角色、状态与 `session.readerId` 的真实绑定，所有数据按读者主键筛选。空 `QString` 表示成功。列表失败时清空输出，单本收藏查询失败时保留传入的布尔值。调用方按返回值判断结果。

读者首页、月历和主题书单在展示、重试或相应导航时向当前连接重新取数。预约过期和排队推进由现有 `Circulation::refreshCatalog` 与借还事务处理。聚合服务只读查询。借阅操作页和预约操作页在办理后重新查询，页面切换带来新查询。另一台电脑上的变更在页面进入或手动刷新时读取。共享连接恢复由成员 1 的连接层提供，恢复后调用相同刷新入口。

## 成员 1 · 启动、数据库和导入

- SQLite 加载 `database/local/schema.sql` 和 `database/local/reader-book-favorites.sql`，同一事务执行。已有本地库重启时自动补表和索引。
- 共享库迁移由数据库负责人先备份并选择独立演示库，再执行 `database/mysql/reader-book-favorites.sql`。复跑为幂等操作。应用账号对新表使用 SELECT、INSERT、DELETE，按既有账号管理方式授权。
- 基线的 `catalog-import` 保留，默认验证当前馆藏 JSON。成员 1 分支 `e51b304` 的导入入口使用 `BookImport::loadPreview` 与 `BookImport::commit`。随交付的 CSV 使用其模板。先预览同名同作者的版本冲突，再决定归并或保留不同版本。
- SQLite 本地集成可运行。成员 1 分支的共享连接重试与公共文件整合由团队集成时复核。

## 成员 2 · 统一详情与收藏

`src/reader/favorites.h`

| 接口 | 调用契约 |
| --- | --- |
| `queryFavoriteState(db, session, bookId, state)` | 本人单本状态，使用书目 ID。 |
| `setFavorite(db, session, bookId, desired)` | 设置目标状态。重复收藏、重复取消均幂等。成功持久化后更新界面。已有下架书可以取消收藏。 |
| `queryFavorites(db, session, books)` | 返回 `FavoriteBook` 列表，含基础书目、封面、上下架状态以及 UTC 收藏时间。按收藏时间和书目 ID 倒序。 |

在 `CatalogActions::isFavorite(qint64, bool &)` 和 `setFavorite(qint64, bool)` 中绑定当前连接和会话。书架与主题入口通过现有 `openReaderBookDetail(discovery, bookId, returnToSource)` 跳转。收藏列表保留已收藏的下架书目。详情继续执行原有上架权限检查。书架可直接移除下架书。

将 `9e34270` 集成时，保留其库存明细、导入与变更通知接口。两分支的收藏回调签名与 `favoriteBook` 控件名一致，需要在公共头和详情页面保留一套接线。

## 成员 3 · 借还、预约与导出

`src/services/service.h` 提供 `Circulation::queryReservationRecords(db, session, filter, records)`。服务核验管理员会话后刷新预约状态；支持可选 `readerId`、`bookId`、状态及北京时间申请日期首尾范围。状态为 `waiting`、`ready`、`fulfilled`、`cancelled`、`expired`。日期端点可以单独省略。

结果按申请时间和预约 ID 倒序。导出可使用 `ReservationExportRecord::reservation` 的记录 ID、书目 ID、书名、状态、UTC 申请时间和截止时间，以及外层读者 ID、姓名和借书证号。显示时间转为北京时间。读取错误时停止导出。

归还路径调用既有事务，按申请时间、预约 ID 推进排队。有效 `ready` 占用库存。领取时校验预约属于当前会话，成功生成一笔借阅，并将该预约置为 `fulfilled`。导出模块对接上述接口后由成员 3 负责文件写入与 UI 验收。

## 成员 4 · 提醒及跳转

`src/services/reader_events.h` 提供 `ReaderEvents::queryReminders` 与 `queryCalendar`。两者返回 `Event` 的类型、记录 ID、书目 ID、书名、北京时间业务日期及领取 UTC 截止。提醒按逾期、待领取、即将到期排序，类型内按日期、截止时间及记录 ID 排序。应还窗口含当日及之后三天，逾期依据未还且应还日早于当日。日历查询首尾均含，不展示已归还或结束的预约。跨午夜按北京时间归属日期。

`focusReaderLoan` 和 `focusReaderReservation` 在既有页面已重新读取后按记录 ID 定位。若日期、领取状态或截止已变化，显示当前记录并提示变化。
