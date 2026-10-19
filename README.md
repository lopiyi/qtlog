# qtlog —— Qt6 + spdlog 多窗口日志系统

一个可直接复用的多窗口日志库：**每个窗口有自己的日志视图和日志文件，总日志窗口/总文件汇总所有窗口的日志**，
支持按级别着色、每条日志实时落盘、运行时开关控制台输出、窗口动态创建与销毁。

底层用 [spdlog](https://github.com/gabime/spdlog) 负责落盘与级别/格式化，Qt6 Widgets 负责界面与跨线程投递。

## 行为矩阵（先看这张表）

| 日志通道 | 写法 | 本窗口视图 | 本窗口文件 | 总日志窗口 | 总文件 | 控制台 |
|---|---|---|---|---|---|---|
| **广播日志** | `wlog.info(...)` | ✅ | ✅ `W1_<日期>.log` | ✅（带 `[W1]` 来源） | ✅ `ALL_<日期>.log` | ✅ 若开关打开 |
| **专属日志** | `wlog.local().info(...)` | ✅（标记 `(private)`） | ✅ `W1_<日期>.log` | ❌ | ❌ | ✅ 若开关打开 |
| **总日志窗口自己的日志** | `hub.allLogger().info(...)` | ✅ | ✅ `ALL_<日期>.log` | ✅（只出现一次，不二次广播） | ✅ | ✅ 若开关打开 |

- 所有日志都会**按级别着色**（视图与控制台）、**每条立即 flush 到磁盘**、**视图里自动标注来源窗口**（`[W1]`）。
- **来源自动识别**：视图里显示的 `[来源]` 不是调用方传入的，而是从 spdlog 的 logger 名推断出来的
  （`W1` = 广播通道，`W1.local` = 专属通道，`ALL` = 总日志），所以总日志窗口能自动区分每条日志来自哪个窗口。
- **文件续写而不是覆盖**：默认追加到同一天的日志文件；只有显式配置 `truncateOnStart = true`（或 `--truncate`）才清空。
- **文件名带日期**：`<窗口id>_yyyy-MM-dd.log`（如 `W1_2026-10-16.log`），跨天会自动切到新日期的文件。
- **自动滚动**：单个文件超过 `maxFileSize`（字节）或 `maxFileLines`（行）时，当前文件被滚成
  `<窗口id>_yyyy-MM-dd.1.log`，历史依次后移（数字越小越新），只保留 `maxHistoryFiles` 个。
- 窗口 id 会被清理成合法文件名（非法字符替换为 `_`）。

## 目录结构

```
qtlog-demo/
├── qtlog/                ← 可复用库（整个目录可直接拷进其他项目）
│   ├── include/qtlog/    ← 公共头文件（只依赖 Qt，不需要 include spdlog）
│   ├── src/              ← 实现（spdlog 在这里面，使用者看不到）
│   ├── cmake/            ← install 用的 package config
│   └── CMakeLists.txt    （-DQTLOG_BUILD_SHARED=ON 可编成 qtlogd.dll）
├── demo/                 ← MDI 示例程序（主窗口 + 多个子窗口 + 总日志窗口 + 后台线程）
├── samples/multidll/     ← 多 DLL 示例：exe + 2 个插件 DLL 共用同一套日志
└── docs/                 ← 新人教程 PPT（qtlog-新人教程.pptx / .pdf）与生成脚本 make_ppt.py
```

## 构建与运行（Visual Studio 2026 + Qt 6.11）

```powershell
# 用 VS2026 自带的 CMake（系统 CMake 4.3.2 还不认识 "Visual Studio 18 2026" 生成器）
$cmake = 'C:\Program Files\Microsoft Visual Studio\18\Professional\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe'

& $cmake -S . -B build -G "Visual Studio 18 2026" -A x64 `
    -DCMAKE_PREFIX_PATH='C:/Qt/6.11.1/msvc2022_64' `
    -DQTLOG_SPDLOG_DIR='D:/projects/spdlog-1.17.0'

& $cmake --build build --config Debug --parallel
```

> 如果这是**多个 DLL/EXE 共用的日志库**，配置时加 `-DQTLOG_BUILD_SHARED=ON` 编成 `qtlogd.dll`
> （原因见上一节「静态库还是动态库」）。

运行：

```powershell
$env:PATH = 'C:\Qt\6.11.1\msvc2022_64\bin;' + $env:PATH
.\build\demo\Debug\qtlog_demo.exe                 # 正常使用
.\build\demo\Debug\qtlog_demo.exe --console       # 启动即打开控制台输出
.\build\demo\Debug\qtlog_demo.exe --no-auto-log   # 关掉“后台线程自动打日志”（界面上也能切换）
.\build\demo\Debug\qtlog_demo.exe --log-dir D:\tmp\logs --max-file-lines 2000 --keep-history 5
.\build\demo\Debug\qtlog_demo.exe --selftest 8 --log-dir D:\tmp\qtlog-logs   # 无人值守自检
```

可用命令行参数：

- 通用：`--log-dir <路径>`、`--console`、`--no-auto-log`、`--selftest <秒>`
- 文件滚动：`--max-file-lines <行>`、`--max-file-size <字节>`、`--keep-history <个数>`、`--truncate`、`--no-date-in-name`
- 通道级别：`--file-level <级别>`、`--view-level <级别>`、`--console-level <级别>`（`trace/debug/info/warn/error/critical/off`）
- 落盘策略：`--flush-interval <秒>`、`--no-flush-each-message`、`--async-logging`、`--async-queue-size <n>`、`--async-threads <n>`
- 诊断/自证：`--bench <每线程条数>`、`--bench-threads <n>`、`--crash-test`、`--no-crash-handler`、`--headless`

例如「文件全记 + 界面只看 info + 控制台只看 error + 异步写盘 + 每秒 flush」：

```powershell
.\build\demo\Debug\qtlog_demo.exe --console `
    --log-dir D:\logs --file-level trace --view-level info --console-level error `
    --async-logging --async-threads 2 --no-flush-each-message --flush-interval 1
```

> `qtlog_demo` 是 `WIN32`（GUI 子系统）程序，所以默认没有控制台；勾选"输出到控制台"时会
> `AllocConsole` 动态创建控制台窗口，关闭时 `FreeConsole` 释放。若进程本来就有控制台
> （命令行/调试器启动），只做显示，不接管、不关闭它。

### demo 里能试什么

- 菜单/工具栏：新建窗口、关闭当前窗口、显示总日志窗口、控制台输出开关、**自动测试日志开关**、全局最低级别
- 菜单「日志」里还有：
  - **通道级别**：落盘 ≥ / 界面 ≥ / 控制台 ≥ 各自独立选择；另有「界面显示过滤 ≥」
  - **落盘策略**：每条日志立即落盘（勾选）、周期 flush（关闭/1s/5s/30s）、以及当前写入模式提示
- 每个子窗口：
  - **手写日志**：输入框 + 级别下拉 + `广播`/`专属` 按钮（输入框里回车 = 广播）
  - 快捷按钮：`Trace/Debug/Info/Warn/Error/Critical`（各打一条广播）、`专属日志`
- 后台工作线程每 250 ms 换一个窗口打一条日志（验证跨线程投递 + 多窗口并发写总文件），
  可用工具栏的"自动测试日志（后台线程）"或 `Ctrl+L`／`--no-auto-log` 开关
- 每个日志视图自带：级别过滤、暂停、自动滚动、清空、另存为

### `--selftest`

`--selftest <秒>` 会自动建窗口、打标记日志、关闭一个窗口，并在日志目录里留下：

| 文件 | 内容 |
|---|---|
| `selftest-summary.txt` | 日志目录、各文件大小 |
| `selftest-views.txt` | 注册中的窗口、控制台状态、各视图条数、总视图是否收到了专属日志（应为 `false`） |
| `selftest-allview.html` | 总视图导出的 HTML，可核对按级别着色 |

## 静态库还是动态库？（多个 DLL 共用时必看）

**结论：只要有第二个 DLL/EXE 要用它，就必须用动态库（`-DQTLOG_BUILD_SHARED=ON`）。**

`LogHub` 是**单例**。静态库会把库代码和数据分别链进每个模块（exe 一份、每个插件 DLL 各一份），
于是每个模块都会**各有一份 `LogHub`**：各自的文件句柄、logger 注册表、级别设置、控制台开关、崩溃兜底 ——
彼此完全看不见对方。

实测对比（同一份代码：exe + 两个插件 DLL 都写日志，配置相同；示例见 `samples/multidll/`）：

| 观测点 | 静态库 | 动态库（`qtlogd.dll`） |
|---|---|---|
| 主程序看到的已登记窗口 | `MainExe` —— **只有 1 个** | `MainExe, PluginA, PluginB` —— 3 个 |
| 插件日志落在哪 | 插件里那份 LogHub 用**默认配置**（`<exe>/logs`），不受主程序 `configure()` 影响 → 日志跑到别的目录 | 与主程序同一个日志目录、同一个 `ALL_<日期>.log` |
| 总日志窗口 | 收不到插件日志 | 三个模块的日志都在，顺序完整 |
| 文件滚动 | 多个模块同时打开同名文件，`rename` 失败 → 曾出现**文件被清空** | 单一写入者，滚动正常（`ALL.log` + `ALL.1.log`） |
| 级别 / 控制台开关 / 崩溃兜底 | 各管各的 | 全局统一 |

复现：

```powershell
# 静态
& $cmake -S . -B build-static -G "Visual Studio 18 2026" -A x64 -DQTLOG_SPDLOG_DIR=D:/projects/spdlog-1.17.0 -DQTLOG_BUILD_SHARED=OFF
# 动态
& $cmake -S . -B build-shared -G "Visual Studio 18 2026" -A x64 -DQTLOG_SPDLOG_DIR=D:/projects/spdlog-1.17.0 -DQTLOG_BUILD_SHARED=ON
& $cmake --build <build-dir> --config Debug --parallel
# 跑 samples/multidll/Debug/multidll_main.exe（设 MULTIDLL_LOG_DIR），看 <log-dir>/multidll-result.txt 的 registeredWindows
```

### 两种模式怎么选

| | 静态库（默认） | 动态库 `-DQTLOG_BUILD_SHARED=ON` |
|---|---|---|
| 适用 | 单个 exe（或只有一个模块用日志） | **多个 DLL/EXE 共用**、插件架构、需要统一日志 |
| 部署 | 无额外文件 | 必须随程序发布 `qtlogd.dll` / `qtlog.dll` |
| 使用者要不要链 spdlog | 手写工程时要 | **不要**（spdlog 已编进 qtlog.dll 内部） |
| 升级/体积 | 每个模块都要重编 | 只换这一个 DLL |

注意事项：
- 动态库模式下，链接的是**导入库** `qtlogd.lib`（很小），运行时必须有 `qtlogd.dll`（放在 exe 旁或 PATH 里）；
- 库名与静态库相同（`qtlogd.lib`），**不要混用两种模式构建出来的库**；
- Debug/Release 仍然必须配套（`qtlogd.dll` 配 Debug 使用者）。

## 新人教程 PPT

`docs/qtlog-新人教程.pptx`（23 页，附 `.pdf`）——面向第一次接触本库的同学，按「痛点 → 核心概念 → 架构原理 → 上手 → 各级别/落盘 → 迁移集成 → 排错」的顺序讲。
内容与 README 一致，含实测数据与架构图。

修改内容后重新生成：

```powershell
python docs/make_ppt.py        # 依赖 python-pptx；输出覆盖 docs/qtlog-新人教程.pptx
```

脚本是数据驱动的（每页一个函数 + 统一的 header/bullets/code/table/图示 helper），改文字只需改对应函数。

## 集成到其他项目

**先回答最常见的问题：要不要链接 spdlog？**

- **源代码层面：不用。** qtlog 的公共头（`include/qtlog/*.h`）只 `#include` Qt，不包含任何 spdlog 头，
  你也不需要调用 spdlog 的 API，并且**不需要把 spdlog 的 include 目录加进你的工程**。
- **链接层面：用 CMake 的话不用你操心**（`qtlog::qtlog` 会自动带上 spdlog）；**手写 VS 工程 / 直接 cl 时要链接它**
  （静态库不能自带依赖）。实测：只链接 `qtlogd.lib` 会报 **34 个未解析符号，全部是 `spdlog::...`**；
  加上 `spdlogd.lib` 后编译、链接、运行全部通过。

### 库文件名（Debug 带 `d`，与 MSVC / Qt 惯例一致）

| 配置 | qtlog | spdlog | Qt 模块 |
|---|---|---|---|
| Debug | `qtlogd.lib` | `spdlogd.lib` | `Qt6Widgetsd.lib` / `Qt6Guid.lib` / `Qt6Cored.lib` |
| Release | `qtlog.lib` | `spdlog.lib` | `Qt6Widgets.lib` / `Qt6Gui.lib` / `Qt6Core.lib` |

**Debug 必须配 Debug、Release 必须配 Release**。混用会立刻 `LNK2038`
（`RuntimeLibrary: MDd_DynamicDebug 不匹配 MD_DynamicRelease`、`_ITERATOR_DEBUG_LEVEL: 2 不匹配 0`），
所以看到带 `d` 的库名就知道该配哪个配置 —— 这也是给 Debug 加后缀的意义。

### 方式一：CMake `add_subdirectory`（推荐，完全不用管 spdlog）

```cmake
add_subdirectory(path/to/qtlog)          # 或把 qtlog/ 目录拷进你的仓库
target_link_libraries(your_app PRIVATE qtlog::qtlog)
```

spdlog 的解析顺序：`find_package(spdlog CONFIG)` → 若找不到，用 `-DQTLOG_SPDLOG_DIR=<spdlog 源码目录>` 一起编译；
Debug/Release 会各自带上对应配置的 spdlog。

### 方式二：install 后 find_package

```powershell
& $cmake -S qtlog -B build-qtlog -G "Visual Studio 18 2026" -A x64 `
    -DCMAKE_PREFIX_PATH='C:/Qt/6.11.1/msvc2022_64' `
    -Dspdlog_DIR='<spdlog 安装前缀>/lib/cmake/spdlog' `
    -DQTLOG_INSTALL=ON -DCMAKE_INSTALL_PREFIX='C:/libs/qtlog'
& $cmake --build build-qtlog --config Release --target INSTALL
```

```cmake
find_package(qtlog CONFIG REQUIRED)
target_link_libraries(your_app PRIVATE qtlog::qtlog)
```

> 下游项目也要能解析 spdlog（`qtlogConfig.cmake` 里会 `find_dependency(spdlog)`），
> 配置时把 spdlog 的位置一起给它，例如 `-Dspdlog_DIR=<spdlog前缀>/lib/cmake/spdlog`
> 或让 `CMAKE_PREFIX_PATH` 同时包含 Qt、spdlog、qtlog 三者的前缀。

> `QTLOG_INSTALL=ON` 要求 spdlog 来自 `find_package`（已安装），因为导出的目标需要下游也能解析它；
> 源码模式（`QTLOG_SPDLOG_DIR`）下开启会直接报错提示。

### 方式三：不用 CMake（手写 VS 工程 / 直接 cl.exe）

1. **包含目录**：`<qtlog>/include`（**不需要** spdlog 的头文件目录）
2. **链接库**（Debug）：`qtlogd.lib` + `spdlogd.lib` + `Qt6Widgetsd.lib` `Qt6Guid.lib` `Qt6Cored.lib`
   （Release 换成不带 `d` 的同名库）
3. **运行库**：Debug 用 `/MDd`、Release 用 `/MD`，必须与所链接库的配置一致
4. **编译选项**：`/std:c++20 /Zc:__cplusplus /utf-8`（Qt6 需要前者，中文日志需要后者）
5. 程序运行时别忘了 Qt 平台插件（`windeployqt` 或把 `plugins/platforms` 放到 exe 旁）

参考命令行（路径按需替换）：

```bat
cl /nologo /EHsc /std:c++20 /Zc:__cplusplus /utf-8 /MDd ^
   /I"path\to\qtlog\include" ^
   /I"%QT%\include" /I"%QT%\include\QtCore" /I"%QT%\include\QtGui" /I"%QT%\include\QtWidgets" ^
   main.cpp ^
   /link /SUBSYSTEM:CONSOLE ^
   /LIBPATH:"path\to\qtlogd.lib" /LIBPATH:"path\to\spdlogd.lib" /LIBPATH:"%QT%\lib" ^
   qtlogd.lib spdlogd.lib Qt6Widgetsd.lib Qt6Guid.lib Qt6Cored.lib
```

> 如果你希望**连 spdlog 都不用手动加**，用方式一/方式二（CMake）即可；CMake 会自动把 spdlog 带进链接行。

**动态库模式（多 DLL 共用）的手写工程清单**：把上面的 `qtlogd.lib` 换成导入库即可 ——
Debug 链接 `qtlogd.lib`（+ `Qt6Widgetsd.lib …`），**不用**再链 `spdlogd.lib`
（spdlog 已编进 `qtlogd.dll`），但运行时必须把 `qtlogd.dll` 放到 exe 旁。

### 最小使用示例

```cpp
#include <qtlog/qtlog.h>

// 1) 全局初始化（可省略，首次使用会自动初始化）
auto &hub = qtlog::LogHub::instance();
qtlog::LogConfig config;
config.directory     = "D:/logs";   // 默认 <exe目录>/logs
config.consoleEnabled = false;      // 运行时可用 setConsoleEnabled 切换
config.level          = qtlog::LogLevel::Trace;
hub.configure(config);
hub.initialize();

// 2) 总日志窗口：任何 QWidget 都能当视图
qtlog::LogWindow *allView = hub.createAllLogWindow();   // 或自己 new 后 hub.setAllLogWindow(allView)

// 3) 某个业务窗口（窗口形态随你：MDI / Dock / 独立窗口）
qtlog::LogWindow *myView = hub.createLogWindow();
auto wlog = hub.createWindowLogger("W1", myView);

wlog.info("广播日志：本窗口 + 总窗口 + W1_<日期>.log + ALL_<日期>.log");
wlog.local().info("专属日志：只有本窗口 + W1_<日期>.log");

// 4) 窗口销毁时注销（释放文件句柄、断开视图连接）
hub.destroyWindowLogger("W1");
```

## 不需要窗口的用法（后台服务 / 算法进程 / 单元测试）

**不创建任何窗口也能写日志。**

```cpp
auto &hub = qtlog::LogHub::instance();
hub.configure(config);              // 连 initialize() 都可以不调：首次使用时自动初始化

// ① 全局通道：写总文件 ALL_<日期>.log（+ 控制台，如果开着）
hub.allLogger().info("服务启动");

// ② 需要区分来源时，登记“逻辑窗口”，视图传 nullptr（只落盘、不显示）
auto camera = hub.createWindowLogger("Camera1", nullptr);
camera.info("采集线程启动");
camera.local().info("这条只进 Camera1_<日期>.log，不进总文件");
```

- 没有视图时，库内部**不会**构造界面消息、也不发信号（`QtLogSink` 被置为 inactive），
  纯后台模式没有 UI 开销；
- 事后想加界面，随时 `hub.setAllLogWindow(view)` / `hub.setWindowView("Camera1", view)` 补上即可；
- 反过来，只想要界面不落盘：把 `LogConfig::fileLevel` 设为 `LogLevel::Off`。

demo 可直接跑（`createdWindows=0`，只产出日志文件）：

```powershell
.\build\demo\Debug\qtlog_demo.exe --headless --console --log-dir D:\tmp\hl
```

## API 速查

**`qtlog::LogHub`（单例）**

| 成员 | 说明 |
|---|---|
| `configure(const LogConfig&)` | 必须在 `initialize()` 之前调用 |
| `initialize()` / `shutdown()` | 幂等；`shutdown()` 只清理自己的 logger，不影响你项目里其它 spdlog logger |
| `setLevel(LogLevel)` / `level()` | 全局最低级别（总闸），作用于所有窗口（广播 + 专属）与总日志 |
| `setFileLevel` / `setViewLevel` / `setConsoleLevel` | 落盘 / UI / 控制台**各自**的最低级别（可单独设置） |
| `setViewMinLevel(LogLevel)` | 统一设置所有视图的“显示过滤”（日志仍保留在视图里，只是不显示） |
| `setConsoleEnabled(bool)` / `isConsoleEnabled()` / `isConsoleAttached()` | 运行时开关控制台输出 |
| `setFlushEachMessage(bool)` / `flushEachMessage()` | 是否每条日志立即落盘 |
| `setFlushIntervalSeconds(int)` / `flushIntervalSeconds()` | 周期 flush（秒，`0` = 关闭） |
| `isAsyncLogging()` | 是否异步写入（初始化时决定，运行中不可切换） |
| `installCrashHandler()` / `isCrashHandlerInstalled()` / `flushOnCrash(reason)` | 崩溃兜底：未处理异常时刷盘 + 写 `!!! CRASH` 记录 |
| `logFileBytes()` | 当前所有日志文件已写入字节数合计（不含滚动历史文件） |
| `createLogWindow(parent)` | 按配置创建日志视图控件（应用 `maxViewMessages`） |
| `createAllLogWindow(parent)` / `setAllLogWindow(view)` / `allLogWindow()` | 总日志视图 |
| `allLogger()` | 总日志窗口自己的日志通道 |
| `createWindowLogger(id, view = nullptr)` | 注册一个窗口，返回日志句柄；`view` 传 `nullptr` 表示只落盘不显示 |
| `setWindowView(id, view)` | 事后绑定/更换视图 |
| `destroyWindowLogger(id)` | 注销窗口（释放文件句柄、断开视图） |
| `windowIds()` / `hasWindowLogger(id)` | 查询 |
| `logDirectory()` / `logFilePath(id)` | 路径查询 |
| `flushAll()` | 手动 flush 全部 |

**`qtlog::WindowLogger`（值语义、可跨线程拷贝）**

`trace/debug/info/warn/error/critical/log(level, msg)` —— 广播；
`local()` —— 取专属日志句柄；`setLevel(level)`、`flush()`、`windowId()`、`isValid()`。

**`qtlog::LogWindow`（日志视图控件）**

`setMaxMessages(n)`、`setMinLevel(level)`、`setAutoScroll(bool)`、`setPaused(bool)`、
`setToolBarVisible(bool)`、`setShowSource(bool)`、`setShowThread(bool)`、
`setAlignColumns(bool)`（级别名与来源窗口名是否补到 8 宽，默认开；关掉就是 `[INFO] [W1]` 的紧凑写法）、
`setLevelColor(level, QColor)`、`setTimestampFormat(QString)`、
`clearMessages()`、`saveToFile(path)`、`messages()`、`textEdit()`。

**`qtlog::LogConfig`**

| 字段 | 默认 | 说明 |
|---|---|---|
| `directory` | `""` | 日志目录，空则 `<exe目录>/logs` |
| `filePattern` | `[%Y-%m-%d %H:%M:%S.%e] [%-8l] [%-8n] %v` | 文件行格式（spdlog pattern）。`%-8l` 级别补到 8 宽、`%-8n` 来源补到 8 宽，**两列都补正文才会真正对齐**；想紧凑就改回 `[%l] [%n]` |
| `consolePattern` | `[%H:%M:%S.%e] [%-8l] [%-8n] %v` | 控制台行格式 |
| `level` | `Trace` | 全局最低级别（logger 级“总闸”） |
| `fileLevel` | `Trace` | **落盘**通道最低级别（窗口文件 + 总文件） |
| `viewLevel` | `Trace` | **UI 视图**通道最低级别（低于它的日志不投递给界面） |
| `consoleLevel` | `Trace` | **控制台**通道最低级别 |
| `consoleEnabled` | `false` | 启动时是否输出到控制台 |
| `colorizeConsole` | `true` | 控制台是否用颜色 |
| `truncateOnStart` | `false` | 启动时清空日志文件（默认 `false` = 续写追加） |
| `dateInFileName` | `true` | 文件名带日期：`<窗口id>_yyyy-MM-dd.log`，跨天自动切换 |
| `maxFileSize` | `8 * 1024 * 1024` | 单文件字节上限，超过自动滚动（`0` = 不限） |
| `maxFileLines` | `0` | 单文件行数上限，超过自动滚动（`0` = 不限，按“条”统计） |
| `maxHistoryFiles` | `5` | 滚动后保留的历史文件个数（`0` = 不留历史） |
| `flushEachMessage` | `true` | 每条日志立即落盘（实时写盘） |
| `flushIntervalSeconds` | `0` | 周期性 flush 间隔（秒），`0` = 关闭 |
| `asyncLogging` | `false` | 异步写入（spdlog `async_logger` + 线程池），需在 `initialize()` 前配置 |
| `asyncQueueSize` | `8192` | 异步队列容量 |
| `asyncThreadCount` | `1` | 异步后台线程数 |
| `maxViewMessages` | `5000` | 每个视图保留的最大条数（`<=0` 不限） |

## 日志级别：两级过滤 + 视图显示过滤

| 层级 | 设置位置 | 作用 |
|---|---|---|
| logger 级（总闸） | `LogConfig::level` / `hub.setLevel()` | 低于它的日志**任何通道都拿不到** |
| 通道级（各自独立） | `LogConfig::fileLevel` / `viewLevel` / `consoleLevel`，运行时 `hub.setFileLevel()` / `setViewLevel()` / `setConsoleLevel()` | 落盘、UI、控制台分别过滤 |
| 视图显示过滤 | `LogWindow::setMinLevel()` / `hub.setViewMinLevel()` | 日志**已经送到界面**，只是不显示（视图内存里仍保留，随时切回来看） |

例如：文件全记、界面只看 info 以上、控制台只看 error：

```cpp
qtlog::LogConfig config;
config.level        = qtlog::LogLevel::Trace;   // 总闸不限
config.fileLevel    = qtlog::LogLevel::Trace;   // 文件全记
config.viewLevel    = qtlog::LogLevel::Info;    // debug/trace 不投递给界面
config.consoleLevel = qtlog::LogLevel::Error;   // 控制台只看 error
```

运行时也能改（demo 里在「日志 → 通道级别」菜单）：

```cpp
hub.setFileLevel(qtlog::LogLevel::Warn);
hub.setViewLevel(qtlog::LogLevel::Info);
hub.setConsoleLevel(qtlog::LogLevel::Error);
hub.setViewMinLevel(qtlog::LogLevel::Info);   // 仅界面显示过滤，不丢日志
```

## 落盘策略：在哪设置

| 策略 | 配置 | 运行时接口 |
|---|---|---|
| **一条一落盘**（实时，默认） | `LogConfig::flushEachMessage = true` | `hub.setFlushEachMessage(true/false)` |
| **周期 flush** | `LogConfig::flushIntervalSeconds = 5`（秒，`0` = 关） | `hub.setFlushIntervalSeconds(5)` |
| **异步写入**（高频场景） | `LogConfig::asyncLogging = true`，另有 `asyncQueueSize` / `asyncThreadCount` | 只能在 `initialize()` 之前配置；`hub.isAsyncLogging()` 查询 |

- 三者可叠加：异步 + "每条 flush 请求" + 周期 flush 兜底。
- **异步**用 spdlog 的 `async_logger` + 线程池，写盘在后台线程；此时"每条 flush"只是**请求后台尽快写**，调用方不阻塞。
- **周期 flush** 用 LogHub 自己的 `QTimer`（GUI 线程）+ `flushAll()`，不额外起线程，可随时启停。
- 即使两种 flush 都关掉也不会丢日志：`hub.shutdown()`（或进程退出）时会 flush。

## 工业现场：崩溃不丢日志该怎么配（含实测数据）

**结论先说：要“进程崩溃不丢日志”，就必须用同步写入 + 每条 flush；异步写入在崩溃时会丢掉队列里还没落盘的部分。**

为什么：
- `flush`（本库每条日志都做）把数据从应用缓冲交给操作系统 → **之后进程崩溃（访问冲突、abort、未捕获异常）都不丢**，
  数据已在 OS 页缓存里，由内核负责最终落盘。
- **异步写入**先把日志放在内存队列，进程一崩，队列里的那部分直接丢（队列越深、磁盘越慢，丢得越多）。
- 只有**断电/蓝屏**才需要 `fsync`（本库不做），代价是 10~100 倍，工业软件通常不值得。

### 推荐配置（视觉检测）

```cpp
qtlog::LogHub &hub = qtlog::LogHub::instance();
qtlog::LogConfig config;
config.directory        = "D:/vision/logs";         // 放独立盘更稳
config.asyncLogging     = false;                    // ① 同步：崩溃不丢
config.flushEachMessage = true;                     // ② 每条落盘（默认就是）
config.fileLevel        = qtlog::LogLevel::Trace;   // 关键数据全记
config.viewLevel        = qtlog::LogLevel::Info;    // ③ 界面别被 debug/trace 刷爆
config.consoleLevel     = qtlog::LogLevel::Warn;    // 控制台只看问题
config.maxFileSize      = 64 * 1024 * 1024;
config.maxHistoryFiles  = 20;
hub.configure(config);
hub.initialize();
hub.installCrashHandler();                          // ④ 崩溃兜底
```

### 实测吞吐（Release / MSVC 19.51 / 4 线程 × 4 个窗口 / SSD / 单条约 190 字节）

| 落盘方式 | 配置 | 吞吐 | 每行成本 | 崩溃时 |
|---|---|---|---|---|
| **同步 + 每条 flush** | `asyncLogging=false`，`flushEachMessage=true` | **约 8 万行/秒** | 12~13 µs | ✅ 不丢 |
| 同步 + 周期 flush 1s | `flushEachMessage=false`，`flushIntervalSeconds=1` | 82~98 万行/秒 | 1.0~1.2 µs | ⚠️ 最多丢 1 秒 |
| 异步 + 每条 flush 请求 | `asyncLogging=true`，`flushEachMessage=true` | 9.9~10.9 万行/秒 | 9~10 µs | ⚠️ 丢队列内 |
| 异步 + 周期 flush 1s | `asyncLogging=true`，`flushIntervalSeconds=1` | 64~71 万行/秒 | 1.4~1.6 µs | ❌ 丢队列内 |

- 视觉检测软件典型日志量是**几十 ~ 几百行/秒**，同步每条 flush 只用到这个上限的约 1%，**"崩溃不丢"的代价完全付得起**。
- 反过来，异步在这里**既没快多少**（每条 flush 请求同样要排队处理），又丢日志，不划算。

### 什么时候需要退让

- 日志量到 **10 万行/秒以上**（多相机 × 高帧率 × 每帧几十条）：先用 `fileLevel` 挡掉 trace/debug（最有效），
  再把高体积的调试细节单独用异步写。
- 磁盘同时被图像写入占用时，同步 flush 可能偶发阻塞（单条几十毫秒）：把日志放独立盘，或降低记录量。
- 需要"断电也不丢"：只能上 `fsync`，代价极大，建议只对关键通道使用。

### 崩溃兜底 API

```cpp
hub.installCrashHandler();     // SetUnhandledExceptionFilter + std::set_terminate
hub.isCrashHandlerInstalled();
hub.flushOnCrash("reason");    // 可在自己的 crash handler 里调用
```

崩溃时（内部用 `tryLock`，拿不到锁就立刻放弃，**绝不会把进程卡死**）：
把每个窗口的日志刷出去，并写一条 `!!! CRASH: <原因>` 到总日志和各窗口日志。

demo 用 `--crash-test` 可自证：退出码 `0xC0000005`，但崩溃前的日志与崩溃标记都在文件里。

### 多进程注意（视觉软件很常见）

多个进程写同一个日志文件会互相破坏（本库没有跨进程锁）。若有独立的相机/算法进程：

```cpp
config.directory = base + "/" + QString::number(QCoreApplication::applicationPid());
```

## 实现要点 / 注意事项

1. **颜色不写进文件**：视图 sink 不经过 spdlog 的 pattern formatter，直接按级别生成带颜色的 HTML；
   文件 sink 用纯文本 pattern。所以日志文件是干净的纯文本（UTF-8）。
2. **跨线程安全**：`WindowLogger` 的日志方法可以在任意线程调用。自定义 sink 只 `emit` 信号、
   不碰控件，Qt 队列连接把消息送到 GUI 线程后才渲染。
3. **实时写盘**：`flush_on(trace)`，一条一 flush。这让日志即时可读，代价是高频率日志下 IO 开销明显；
   需要吞吐量时可把 `flushEachMessage` 关掉，或改用 spdlog 的 `async_logger`（本项目未开启，避免丢日志）。
4. **控制台开关的实现**：常驻一个 `ConsoleSink`，开关只改它自己的状态，**不动态增删 logger 的 sink 列表**，
   因此切换时不存在竞态。控制台文字用 `WriteConsoleW`（UTF-16）输出，中文不会乱码；
   若 stdout 被重定向到文件/管道，则直接 `WriteFile`，同样支持 `app.exe --console > out.txt`。
5. **窗口生命周期**：`destroyWindowLogger()` 会 drop logger；已发出的 `WindowLogger` 句柄仍然可用（拷贝安全），
   但该窗口的文件句柄会一直保留到最后一个句柄析构。窗口关闭 → 句柄释放 → 日志文件可被其他程序独占打开。
6. **`LogHub` 的窗口管理接口请在 GUI 线程调用**；只有 `WindowLogger` 的日志方法可以跨线程。
7. **文件命名与滚动**：默认 `<窗口id>_yyyy-MM-dd.log`；超过 `maxFileSize`/`maxFileLines` 时滚成
   `..._yyyy-MM-dd.1.log`（数字越小越新），只保留 `maxHistoryFiles` 个。续写模式下如果启动时
   发现当天的文件已经超限，会先滚动一次再继续写。滚动用 Qt 的文件操作实现（`rename`/`remove`），
   写入仍走 spdlog 的 `file_helper`。
   **若 `rename` 失败**（文件被别的进程/杀软/编辑器占用、或多个模块写同一文件），
   不会清空文件，而是退化成继续追加写并停止反复重试 —— 避免"滚动一下把日志全清掉"。
8. **不要多个模块/进程写同一套日志目录**：静态库 + 多 DLL 会各持一份 `LogHub`（见上文选型章节）；
   多进程则没有跨进程锁。每个进程/模块用自己的目录（或带 pid 的子目录）。
9. **文件名**：窗口 id 中的 `\ / : * ? " < > |` 与空格会被替换成 `_`。
10. **退出时的行为**：`LogHub` 是"永不析构"的单例（避免 C++ 静态析构顺序问题：spdlog 的 logger 注册表、
   Qt 的全局对象都可能先于它销毁）。推荐在 `main` 结束前显式 `hub.shutdown()`；**不调用也不会崩溃**，
   因为日志是逐条实时落盘的，文件句柄由操作系统回收。
11. **视图控件的生命周期归你**：`createLogWindow(parent)` 建议传 `parent`（或自己 delete），
   否则该 `QWidget` 不会随主窗口销毁。

## 已验证的行为（在本机实测）

- MSVC 19.51（VS2026 工具链）+ Qt 6.11.1 + spdlog 1.17.0，`/W4` 无警告编译通过；
  **静态库与动态库两种构建 × Debug/Release 四种组合都构建并跑过**（`build/` 与 `build-shared/`）
- `--selftest`：专属日志**不出现**在总文件和总日志视图，只出现在本窗口文件与本窗口视图
- 广播日志同时出现在本窗口视图/本窗口文件/总视图/总文件
- 运行中读取总文件行数持续增长（2s→15 行，4s→23 行，6s→31 行）＝ 实时写盘
- 关闭窗口后其日志文件可被独占打开 ＝ 文件句柄已释放
- `--console` 输出行格式与级别着色正常，且无多余空行；中文在文件（UTF-8）与控制台（UTF-16）均正确
- 总视图 HTML 中各级别颜色（trace 灰 / debug 青 / warn 橙 / error 红 …）正确应用，
  且每条日志带 `[来源窗口]` 前缀（含总文件/总视图的来源标识）
- **续写**：同一日志目录连跑两次，总文件行数 21 → 42（追加而不是覆盖）
- **日期文件名**：`ALL_2026-10-16.log` / `W1_2026-10-16.log` …
- **按行滚动**：`--max-file-lines 15 --keep-history 2` → `.1` 15 行、`.2` 15 行、当前 14 行，只保留 2 个历史
- **按大小滚动**：`--max-file-size 1500` → 当前 1279 字节、历史 1479 字节，都在上限内
- **续写遇超额**：连跑两次（`--max-file-lines 5`）当前文件从 1 行续到 2 行，未覆盖、未丢历史
- **自动日志开关**：`--no-auto-log` 时总文件中 `worker tick` 条数为 0
- **通道级别独立**：`--file-level warn --view-level info --console-level error` 时，
  落盘文件里只有 `warning/error`，控制台只有 `error`，而总视图收到 `info` 及以上（`allView.messages=11`）
- **异步写入**：`--async-logging --async-threads 2` 正常退出，33 行日志全部落盘，专属日志仍未混入总文件
- **周期 flush**：`--no-flush-each-message --flush-interval 1` 运行中 4 秒已落盘 19 行、退出后 40 行（不丢日志）
- **崩溃兜底**：`--crash-test` 故意触发访问冲突（退出码 `0xC0000005`），
  崩溃前的 5 条日志与 `!!! CRASH: unhandled exception (访问冲突/异常)` 都在总文件与窗口文件里
  （静态库与动态库的 Release 版都验证过）
- **吞吐基准**（`--bench`，Release，4 线程 × 4 窗口，单条约 190 字节）：
  同步+每条 flush `81300 行/秒`（12.3 µs/行）；同步+周期 flush `975609 行/秒`；
  异步(2 线程)+每条 flush `108548 行/秒`；异步+周期 flush `707964 行/秒`
- **手动（非 CMake）集成**：只链接 `qtlogd.lib` → 34 个未解析符号，全部是 `spdlog::...`（所以必须链接 spdlog）；
  加上 `spdlogd.lib` 后编译、链接、运行全部通过（exe 没有 spdlog 相关的动态依赖）
- **Debug 库名带 `d`**：Debug 生成/安装 `qtlogd.lib`，Release 为 `qtlog.lib`；
  用 Release CRT（`/MD`）混链 Debug 库会立刻 `LNK2038`（`RuntimeLibrary`、`_ITERATOR_DEBUG_LEVEL` 不匹配）
- **多 DLL 场景**（`samples/multidll/`：exe + 2 个插件 DLL）：
  - 静态库：`registeredWindows=MainExe`（主程序**看不到**插件登记的窗口），插件日志落到 `<exe>/logs`（另一份默认配置）
  - 动态库：`registeredWindows=MainExe,PluginA,PluginB`，三个模块的日志进同一个 `ALL_<日期>.log`，滚动正常
- **文件被占用时的滚动**：`rename` 失败不再清空文件，改为继续追加并停止反复重试
  （多个模块/进程写同一文件时会遇到，属于设计上的禁止用法）
- **零窗口模式**：`--headless`（不创建任何窗口/视图、连 `initialize()` 都不调）→
  总文件与逻辑窗口文件都正常产出，`createdWindows=0`，专属日志未混入总文件，跨线程日志正常
- `offscreen` 平台与真实 `qwindows` 平台均正常退出（退出码 0）
- **`QTLOG_INSTALL=ON` + `cmake --install` 成功**，并用一个独立的最小工程
  `find_package(qtlog CONFIG REQUIRED)` 编译、运行、按预期产出日志（且该工程**不调用** `hub.shutdown()`
  也能正常退出，验证了"永不析构单例"的健壮性）
