# 构建、运行与交付

适用版本：2026-12-09 的 `feat/accounts-final`。项目地址：https://github.com/ztl31415926535/qt-library-system

这份文档给两种情况用：换一台电脑把项目跑起来，或者把可执行程序打包交给老师。命令都在 PowerShell 里执行。

## 一、环境

本机实际验收环境：

| 项目 | 版本 |
| --- | --- |
| 系统 | Windows 10/11 64 位 |
| Qt | 6.12.0 MinGW 64-bit |
| 编译器 | GCC 13.1.0（MinGW-w64） |
| CMake | 3.30.5 |
| Ninja | 1.12.1 |

需要 Qt 的 Widgets、Sql、Network、Test 四个模块。项目里用到了 `QPasswordDigestor`，它属于 Qt Network，所以 `Qt6::Network` 不能省。Qt 6.9.3 也验证过可以编译，换版本后请自己重新跑一遍测试，不要只看版本号。

本机 Qt 装在 `D:\Qt`，`cmake`、`ninja` 不在 PATH 里，所以下面的命令用完整路径。你的安装位置不同就替换路径。

## 二、构建

在项目根目录执行：

```powershell
& 'D:\Qt\Tools\CMake_64\bin\cmake.exe' -S . -B build -G Ninja `
  -DCMAKE_PREFIX_PATH='D:/Qt/6.12.0/mingw_64' `
  -DCMAKE_CXX_COMPILER='D:/Qt/Tools/mingw1310_64/bin/g++.exe' `
  -DCMAKE_MAKE_PROGRAM='D:/Qt/Tools/Ninja/ninja.exe' -DBUILD_TESTING=ON

& 'D:\Qt\Tools\CMake_64\bin\cmake.exe' --build build
```

只编译主程序、不编译测试，把 `-DBUILD_TESTING=ON` 改成 `OFF`。换 Qt 套件或编译器后，先删掉 `build` 目录再配置，否则 CMake 缓存还指着旧工具链。

编译产物是 `build\qt-library-system.exe`。

## 三、本地模式（默认，单机演示用）

不设置 `QT_LIBRARY_CONFIG` 时，程序使用本机 SQLite：

- 数据库：`%LOCALAPPDATA%\QtLibraryTeam\QtLibrarySystem\library-complete.db`
- 首次启动自动建表，并写入 50 本演示图书和三个演示账号。
- 之后每次启动沿用同一个文件，重启不丢数据。

| 身份 | 账号 | 密码 |
| --- | --- | --- |
| 管理员 | admin | admin |
| 读者甲 | 123456 | 123456 |
| 读者乙 | reader2 | 123456 |

想恢复成刚建库的样子：先退出程序，删除上面那个 `library-complete.db`，再启动。注意这会清掉本机录入的所有图书和借阅记录。

旧的 `--preview` 参数仍然保留，用的是 `library.db` 和早期表结构，只为了对照旧截图，日常演示不需要加。

## 四、共享模式（MySQL）

多人同时操作时才需要。一台电脑装 MySQL，其他电脑通过 ODBC 连过去。

1. 安装 MySQL 8.x 和 64 位 **MySQL Connector/ODBC**（Unicode 版），再装 Microsoft Visual C++ x64 运行库。
2. 建库并导入表结构，字符集用 utf8mb4：

   ```bat
   mysql --default-character-set=utf8mb4 -u root -p -e "CREATE DATABASE IF NOT EXISTS qt_library CHARACTER SET utf8mb4 COLLATE utf8mb4_0900_ai_ci"
   mysql --default-character-set=utf8mb4 -u root -p qt_library < database\mysql\schema.sql
   ```

3. 复制 `database/mysql/connection.example.ini` 为 `library.local.ini`，填数据库地址、库名、应用账号和口令。驱动名照抄 ODBC 数据源管理器里显示的 64 位 Unicode 驱动名，例如 `MySQL ODBC 26.10 Unicode Driver`。
4. 设置环境变量 `QT_LIBRARY_CONFIG` 指向这个 ini 的完整路径。口令里如果有特殊字符，可以不改文件，改设 `QT_LIBRARY_DB_PASSWORD`，它的优先级更高。
5. 启动程序，工作台右上角显示“共享模式 · 已连接”，说明连上了。连不上会回到登录页，红框里给出具体原因，点“重新连接”可以重试。

已经有旧库的，导入一次 `database/mysql/migrations/001_book_metadata.sql`，给 `books` 补 ISBN、出版社、出版日期和简介四列。全新的库直接导入 `schema.sql`，不用执行这个迁移。

## 五、打包给老师

```powershell
$env:PATH = 'D:\Qt\6.12.0\mingw_64\bin;D:\Qt\Tools\mingw1310_64\bin;' + $env:PATH
& 'D:\Qt\6.12.0\mingw_64\bin\windeployqt.exe' --release --compiler-runtime --dir dist\Libra build\qt-library-system.exe
```

打包后重点检查三样东西，缺一个程序就起不来：

- `sqldrivers\qsqlite.dll`：本地模式用。
- `sqldrivers\qsqlodbc.dll`：共享模式用。
- `platforms\qwindows.dll`。

把 `dist\Libra` 整个目录压缩提交。换电脑解压后直接双击 `qt-library-system.exe`，不需要装 Qt。数据库仍然生成在那台电脑的 `%LOCALAPPDATA%` 下，所以每台机器的演示数据是独立的。

## 六、测试

```powershell
$env:PATH = 'D:\Qt\6.12.0\mingw_64\bin;D:\Qt\Tools\mingw1310_64\bin;' + $env:PATH
& 'D:\Qt\Tools\CMake_64\bin\ctest.exe' --test-dir build --output-on-failure
```

五套测试：catalog、accounts、integration、workspace、import。全跑完约 30 秒，登录相关的用例每次要做 60 万次 PBKDF2，慢是正常的。

想重新生成界面截图（登录页、工作台各页），设置两个环境变量后单独跑 workspace-tests：

```powershell
$env:CATALOG_SCREENSHOT_DIR = 'D:\qt_libaray\qt-library-system\build\shots'
$env:CATALOG_TEST_FONT = 'C:\Windows\Fonts\msyh.ttc'
& '.\build\workspace-tests.exe' -platform offscreen
```

截图会写到 `build\shots`，一共六张：`login`、`login-error`、`admin-catalog`、`admin-import`、`admin-readers`、`reader-loans`。

## 七、常见问题

**启动报“Driver not loaded”或找不到 SQLite 驱动。** 打包时漏了 `sqldrivers\qsqlite.dll`，或者运行时 Qt 插件目录不对。重新执行 windeployqt，确认 `sqldrivers` 和 `platforms` 两个目录都在 exe 旁边。

**启动报 could not find or load the Qt platform plugin “windows”。** 缺 `platforms\qwindows.dll`，同上处理。

**登录后右上角一直是“数据库未连接”。** 本地模式看 `%LOCALAPPDATA%\QtLibraryTeam\QtLibrarySystem` 是否有写权限；共享模式看 `QT_LIBRARY_CONFIG` 是否指对、ODBC 驱动位数是否是 64 位。

**共享模式提示表不存在或权限不足。** 导入 `database/mysql/schema.sql`，并确认应用账号对 `qt_library` 库有 SELECT、INSERT、UPDATE、DELETE 权限。

**改完表结构后程序仍用旧库。** SQLite 删除 `library-complete.db` 重建；MySQL 执行对应迁移脚本。`database/local/schema.sql` 每次启动都会幂等执行，但不会自动补列，旧库需要删掉重来。
