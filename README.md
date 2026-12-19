# qtlog —— Qt 6 / Qt 5.15 + spdlog 多窗口日志系统

一个可直接复用的多窗口日志库：**每个窗口有自己的日志视图和日志文件，总日志窗口/总文件汇总所有窗口的日志**，
支持按级别着色、每条日志实时落盘、运行时开关控制台输出、窗口动态创建与销毁。

底层用 [spdlog](https://github.com/gabime/spdlog) 负责落盘与级别/格式化，Qt Widgets（Qt 6 或 Qt 5.15）负责界面与跨线程投递。

## 行为矩阵（先看这张表）

| 日志通道 | 写法 | 本窗口视图 | 本窗口文件 | 总日志窗口 | 总文件 | 控制台 |
|---|---|---|---|---|---|---|
| **广播日志** | `wlog.info(...)` | ✅ | ✅ `W1_<日期>.log` | ✅（带 `[W1]` 来源） | ✅ `ALL_<日期>.log` | ✅ 若开关打开 |
| **专属日志** | `wlog.local().info(...)` | ✅（标记 `(private)`） | ✅ `W1_<日期>.log` | ❌ | ❌ | ❌ |
| **总日志窗口自己的日志** | `hub.allLogger().info(...)` | ✅ | ✅ `ALL_<日期>.log` | ✅（只出现一次，不二次广播） | ✅ | ✅ 若开关打开 |

- 所有日志都会**按级别着色**（视图与控制台）、**每条立即 flush 到磁盘**、**视图里自动标注来源窗口**（`[W1]`）。
- **来源自动识别**：视图里显示的 `[来源]` 不是调用方传入的，而是从 spdlog 的 logger 名推断出来的
  （`W1` = 广播通道，`W1.local` = 专属通道，`ALL` = 总日志），所以总日志窗口能自动区分每条日志来自哪个窗口。
- **文件续写而不是覆盖**：默认追加到同一天的日志文件；只有显式配置 `truncateOnStart = true`（或 `--truncate`）才清空。
- **文件名带日期**：`<窗口id>_yyyy-MM-dd.log`（如 `W1_2026-10-16.log`），跨天会自动切到新日期的文件。
- **自动滚动**：单个文件超过 `maxFileSize`（字节）或 `maxFileLines`（行）时，当前文件被滚成
  `<窗口id>_yyyy-MM-dd.1.log`，历史依次后移（数字越小越新），只保留 `maxHistoryFiles` 个。
- 日志文件名使用窗口显示名（默认等于内部 id）；显示名里的非法文件名字符替换为 `_`。

## 多级日志挂载与文件复用（稳定 ID 通道）

除了旧的 `createWindowLogger(view)` 自动数字通道，库新增了由调用方提供稳定 ID 的父子日志通道树。
业务只在源通道写一次，每个目标只投递/落盘/显示一次：

```text
ALL 总日志
├─ system
├─ camera
└─ flow                     流程总日志
   ├─ flow.<稳定ID-A>
   └─ flow.<稳定ID-B>
      └─ …                   可继续挂任意深度
```

### 创建、获取与查询

```cpp
qtlog::LoggerOptions opts;
opts.id = QStringLiteral("flow");
opts.displayName = QStringLiteral("流程总日志");
opts.parentId = QStringLiteral("ALL");                 // 默认值
opts.parentMinLevel = qtlog::LogLevel::Trace;          // 默认向上放行全部级别
QString error;
auto flow = hub.getOrCreateLogger(opts, &error);

qtlog::LoggerOptions item;
item.id = QStringLiteral("flow.") + stableFlowId;
item.displayName = QStringLiteral("流程_定位项目_Dry在线检出_8a32bc16");
item.parentId = QStringLiteral("flow");
item.parentMinLevel = qtlog::LogLevel::Info;           // 可选：只向父级传播 Info 及以上
auto proc = hub.getOrCreateLogger(item, &error);
```

- `getOrCreateLogger`：相同 ID + 相同父级 + 相同 `parentMinLevel` + 相同当前显示名重复获取，返回同一通道句柄，复用写入器/文件/回放缓冲，只发一次 `windowLoggerCreated`，不发销毁信号；不会隐式改名/改挂。新建时可传初始 `ILogView*`，重复获取时传新视图等价于 `addWindowView`（回放一次），传 `nullptr` 不解绑已有视图。
- 失败（非法/空白 ID、ID 为 `ALL` 或以 `.local` 结尾、父级不存在/为空、自挂载、循环、配置冲突、文件基名冲突、打开文件失败）返回无效句柄和 `error` 原因，不修改旧通道、不留半注册状态。稳定 ID 与旧数字通道共用命名空间，不能覆盖已存在通道。
- 查询：`logger(id)`（不初始化、不分配资源；未知/已销毁返回无效；`ALL` 返回根句柄）、`parentId(id)`（根/未知返回空串）、`children(id)`（只返回直接子级，按创建顺序；`children("ALL")` 返回全部顶层通道）、`hasWindowLogger(id)`（已初始化时 `ALL` 为 true）、`windowIds()`（不含 `ALL`）。

### 广播与级别规则

| 操作 | A | B | flow | ALL | 控制台 |
|---|---:|---:|---:|---:|---:|
| `A.info` | 1 | 0 | 1 | 1 | 1 |
| `B.info` | 0 | 1 | 1 | 1 | 1 |
| `A.local().info` | 1 | 0 | 0 | 0 | 0 |
| `flow.info` | 0 | 0 | 1 | 1 | 1 |
| `flow.local().info` | 0 | 0 | 1 | 0 | 0 |
| `allLogger().info` | 0 | 0 | 0 | 1 | 1 |

- 只向上传播，不向子级/兄弟/无关分支投递；控制台只在日志到达 `ALL` 后按开关和级别输出一次。`allLogger().local()` 不输出控制台。
- 先应用全局级别和源 logger 级别；随后每级用自身 `fileLevel`/`viewLevel`/`consoleLevel` 过滤各自输出。每条边的 `parentMinLevel` 依次检查，到某祖先的累计门槛是沿途所有边的最大值；`Off` 表示本级照记、停止向上。祖先主动写日志时的 logger 级别不会过滤子通道传来的日志；实现不会修改共享父级 sink 的 `set_level` 来做单个子通道限制。
- 时间、原始通道 ID、线程、级别、正文、源码位置（用 `QTLOG_*` 宏时）保留；祖先文件/视图的来源是原始写入通道。相同正文连续写两次会保留两条，去重只针对重复投递路径，不按文本/时间去重。
- 视图有无、视图过滤、解绑、回放都不影响文件或其他祖先；回放只读该通道视图 Sink 的环形缓冲并直接追加，不落盘、不再次广播。

### 显示名、文件名、续写与改名

- 稳定 ID 通道的文件基础名取创建时的 `displayName`（空回退 `id`）并清洗：非法路径字符/控制字符/空白换成 `_`，去结尾点和空格，清洗后为空继续回退，Windows 设备保留名（`CON`/`PRN`/`AUX`/`NUL`/`COM1..9`/`LPT1..9`，含带扩展名形式）前加 `_`，禁止目录穿越；基名不能与 `ALL` 同名，活动通道基名大小写不敏感冲突会明确失败，不共用文件。
- 默认 `truncateOnStart = false`：同一目录/日期/稳定 ID/显示名/配置下，重复获取、关闭重开视图、销毁后同 ID 重建、项目重载都续写原文件，不清空、不产生同名编号副本。稳定通道的 `truncateOnStart = true` 只在本次进程生命周期内该基名首次成功打开时生效，之后重建/重载追加；进程重启按启动配置执行一次。
- 日期文件名、`maxFileSize`、`maxFileLines`、`maxHistoryFiles` 仍按既有规则滚动；滚动/跨日会产生新的归档文件，历史保留旧名。
- `renameWindowLogger(id, displayName, &error)` 是稳定通道的安全改名：保留 ID、父级、旧句柄与视图；当前活动文件同步改名，历史归档不改名；目标被其它活动通道占用、已有同名日志文件/归档或改名失败时拒绝，显示名、注册信息、`logFilePath()` 和实际文件保持旧值。稳定通道调用旧的 `setWindowDisplayName` 也会走严格改名；旧数字通道的 `setWindowDisplayName` 保留旧的兼容行为（目标已存在时新日志写新名字文件），需要严格行为时用 `renameWindowLogger`。`displayName` 为空恢复为 ID。
- 日志文件不因流程删除自动删除；重启续写文件不等于恢复上次进程的内存回放历史。

### 视图回放与销毁规则

- 每个通道独立保存 `replayBufferSize` 条最近消息；`addWindowView` 会先回放该通道最近消息，重复绑定同一视图不重复投递；`setWindowView` 替换视图，`removeWindowView` 只解绑该视图。QObject 视图销毁后自动断开，队列中未处理的投递会被 Qt 丢弃；非 QObject 视图仍需销毁前显式解绑。
- 视图绑定/解绑/回放不改变通道或文件寿命，也不影响文件、祖先、兄弟。
- **稳定 ID 通道**销毁：有子通道时 `tryDestroyWindowLogger` / `destroyWindowLogger` 拒绝并保留整棵树；叶子销毁时先与在途写入互斥并置失效、等待已接收的异步消息全部处理完，再解绑视图、flush、移出注册表/父子索引并释放本通道 logger/sink。销毁后旧 `WindowLogger` 副本 `isValid() == false`，写入被忽略，不会写旧文件，也不会污染立即同 ID 重建的新通道；立即重建只有一个写入器，文件按同一基名续写。
- **旧数字通道 / ALL 根通道**沿用兼容语义：注销后旧副本仍可写自己的旧文件和 ALL，直到最后一个副本释放；`allLogger()` 根通道不能单独 `tryDestroyWindowLogger`，退出统一 `shutdown()`。
- `shutdown()` 按叶到根释放通道，再释放 ALL、控制台和异步资源，并排空稳定通道已接收的异步任务。`flush()`/`flushAll()` 在异步模式下只是刷新请求，不是完成屏障；销毁通道或 `shutdown()` 才是排空屏障。
- 管理接口请在 GUI 线程调用；`WindowLogger` 日志方法可复制并在工作线程并发使用。库不持中枢锁调用用户视图代码或发创建/销毁信号。

### 兼容与重编

旧接口（`createWindowLogger(view)`、`allLogger()`、`local()`、`set/add/removeWindowView`、`logFilePath`、级别/回放/滚动/刷新/异步配置、既有信号）全部保留；`createWindowLogger(view)` 默认挂 `ALL`、门槛 `Trace`。旧 `destroyWindowLogger` 保留 `void` 形式，失败时 `qWarning`，新代码建议用 `tryDestroyWindowLogger`。

`WindowLogger` 内部布局已改为共享通道状态，**公共头变更后必须用新头文件重编所有使用者（包括插件、示例、DLL 调用方）**；动态库模式还需重新生成并随程序发布配套的 `qtlog.dll`。公共头仍不需要 spdlog。

完整接口说明、调用示例、测试编号对照、跨进程文件清单和已知限制见
[docs/qtlog-多级日志接入说明.md](docs/qtlog-多级日志接入说明.md)。分层可执行示例在 `samples/hierarchy/`，自动化测试在 `tests/`。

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
├── samples/hierarchy/    ← 多级日志挂载示例：flow + 两个流程子通道 + 相机 + 可切换视图
├── tests/                ← QTest 自动化测试（T01–T18 + 异步队列饱和专项）
└── docs/                 ← 新人教程 PPT（qtlog-新人教程.pptx / .pdf）与生成脚本 make_ppt.py
```

## 构建与运行（Visual Studio 2026 + Qt 6 / Qt 5.15）

```powershell
# 用 VS2026 自带的 CMake（系统 CMake 4.3.2 还不认识 "Visual Studio 18 2026" 生成器）
$cmake = 'C:\Program Files\Microsoft Visual Studio\18\Professional\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe'

& $cmake -S . -B build -G "Visual Studio 18 2026" -A x64 `
    -DCMAKE_PREFIX_PATH='C:/Qt/6.11.1/msvc2022_64' `
    -DQTLOG_SPDLOG_DIR='D:/projects/spdlog-1.17.0'

& $cmake --build build --config Debug --parallel
```

> **Qt 5.15 构建**：把 `CMAKE_PREFIX_PATH` 指向 Qt5 安装目录，并禁用 Qt6 查找：
>
> ```powershell
> & $cmake -S . -B build-qt5 -G "Visual Studio 18 2026" -A x64 -T v143 `
>     -DCMAKE_PREFIX_PATH='C:/Qt/5.15.2/msvc2019_64' `
>     -DCMAKE_DISABLE_FIND_PACKAGE_Qt6=ON `
>     -DQTLOG_SPDLOG_DIR='D:/projects/spdlog-1.17.0'
> ```
>
> Qt 5.15.2 是 msvc2019 构建的，VS2026 默认的 v145 工具集移除了 `stdext`，直接编译会失败；
> 加 `-T v143` 使用 VS2022 兼容工具集即可（MSVC ABI 兼容）。Qt5 下 `QTextStream` 默认本地编码
> （中文 Windows 为 GBK），库内的 `saveToFile` 与 demo 的文本输出已显式 `setCodec("UTF-8")`。
> Qt5 下库文件名把表格里的 `Qt6*` 换成 `Qt5*` 即可。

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

多级日志分层示例与自动化测试（需要 Qt Test 组件）：

```powershell
# 配置时确保 -DQTLOG_BUILD_TESTS=ON（默认 ON）、-DQTLOG_BUILD_HIERARCHY_SAMPLE=ON（默认 ON）
.\out\build\ml2-debug\samples\hierarchy\Debug\qtlog_hierarchy_sample.exe --selftest D:\tmp\hierarchy-logs
$env:PATH = 'D:\SoftWares\Qt\6.8.3\msvc2022_64\bin;' + $env:PATH
$env:QT_QPA_PLATFORM = 'offscreen'
.\out\build\ml2-debug\tests\Debug\qtlog_multilevel_tests.exe -platform offscreen
.\out\build\ml2-debug\tests\Debug\qtlog_async_dispatch_tests.exe
```

分层示例 `samples/hierarchy` 提供 flow、两个流程子通道、相机（无关通道）以及一个可在 ALL / flow / A / B / camera 间切换的日志视图。测试覆盖 T01–T18（见 `docs/qtlog-多级日志接入说明.md` 第 6 节）；`run-multilevel-tests.cmd` 支持用环境变量 `QTLOG_QT_BIN`、`QTLOG_TEST_EXE`、`QTLOG_ASYNC_TEST_EXE` 覆盖默认路径（便于 Qt 5.14.2/Release 宿主验证）。Unity/CTest 下也可用 `ctest --test-dir out/build/ml2-debug -C Debug --output-on-failure`（需先设置 Qt bin 到 PATH）。

2026-12-19 验收反馈修复：小容量异步队列改用独立 `notEmpty`/`notFull` 条件变量，容量 1/2/常规容量、单/多消费者、满队列停止收尾均已纳入回归；广播闸门和异步 sink 转发均补上 `should_log` 级别检查，文件/视图/控制台过滤不再被转发绕过。共享库下 spdlog 全局线程池由单例持有，避免 DLL 卸载阶段退出卡住。

T17/T18 补充：`qtlog/Testing.h` 提供仅测试用的 `qtlog::testing::setCurrentDate()` 日期覆盖（不修改系统时钟），`t17_crossMidnightRollover` 用它驱动真实的跨日切换分支；`t18_realAclDenial` 用 Windows `icacls /deny` 给当前用户设置真实拒绝权限，验证文件改名失败后恢复可写、日志目录初始化失败后恢复成功。生产代码不要调用测试日期接口。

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

- 菜单/工具栏：新建窗口、关闭当前窗口、为当前窗口再开一个日志视图、显示总日志窗口、总日志窗口显示源码位置、控制台输出开关、**自动测试日志开关**、全局最低级别
- 菜单「日志」里还有：
  - **通道级别**：落盘 ≥ / 界面 ≥ / 控制台 ≥ 各自独立选择；另有「界面显示过滤 ≥」
  - **落盘策略**：每条日志立即落盘（勾选）、周期 flush（关闭/1s/5s/30s）、以及当前写入模式提示
- 每个子窗口：
  - **显示**：`窗口名`、`文件:行`、`函数` 三个复选框，运行时切换视图里的 `[W1]` 前缀和源码位置
  - **窗口显示名**：输入新名字点“应用改名”，视图立即变成 `[相机1]`；文件仍是 `W1_<日期>.log`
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
4. **编译选项**：`/std:c++17 /Zc:__cplusplus /utf-8`（Qt6 需要前者，中文日志需要后者）
5. 程序运行时别忘了 Qt 平台插件（`windeployqt` 或把 `plugins/platforms` 放到 exe 旁）

参考命令行（路径按需替换）：

```bat
cl /nologo /EHsc /std:c++17 /Zc:__cplusplus /utf-8 /MDd ^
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
auto wlog = hub.createWindowLogger(myView);
const QString windowId = wlog.windowId();
hub.setWindowDisplayName(windowId, QStringLiteral("W1"));

wlog.info("广播日志：本窗口 + 总窗口 + W1_<日期>.log + ALL_<日期>.log");
wlog.local().info("专属日志：只有本窗口 + W1_<日期>.log");

// 4) 窗口销毁时注销（释放文件句柄、断开视图连接）
hub.destroyWindowLogger(windowId);
```

## 不需要窗口的用法（后台服务 / 算法进程 / 单元测试）

**不创建任何窗口也能写日志。**

```cpp
auto &hub = qtlog::LogHub::instance();
hub.configure(config);              // 连 initialize() 都可以不调：首次使用时自动初始化

// ① 全局通道：写总文件 ALL_<日期>.log（+ 控制台，如果开着）
hub.allLogger().info("服务启动");

// ② 需要区分来源时，登记“逻辑窗口”，视图传 nullptr（只落盘、不显示）
auto camera = hub.createWindowLogger(nullptr);
hub.setWindowDisplayName(camera.windowId(), QStringLiteral("Camera1"));
camera.info("采集线程启动");
camera.local().info("这条只进 Camera1_<日期>.log，不进总文件");
```

- 没有视图时，库内部**不会**构造界面消息、也不发信号（`QtLogSink` 被置为 inactive），
  纯后台模式没有 UI 开销；
- 事后想加界面，随时 `hub.setAllLogWindow(view)` / `hub.setWindowView(camera.windowId(), view)` 补上即可；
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
| `setFilePattern(QString)` / `setConsolePattern(QString)` | 运行时修改文件/控制台行格式（spdlog pattern），对已有文件 sink 立即生效 |
| `setReplayBufferSize(int)` / `replayBufferSize()` | 每个通道保留的最近条数（环形回放缓冲），`0` = 关闭 |
| `setConsoleEnabled(bool)` / `isConsoleEnabled()` / `isConsoleAttached()` | 运行时开关控制台输出 |
| `setFlushEachMessage(bool)` / `flushEachMessage()` | 是否每条日志立即落盘 |
| `setFlushIntervalSeconds(int)` / `flushIntervalSeconds()` | 周期 flush（秒，`0` = 关闭） |
| `isAsyncLogging()` | 是否异步写入（初始化时决定，运行中不可切换） |
| `installCrashHandler()` / `isCrashHandlerInstalled()` / `flushOnCrash(reason)` | 崩溃兜底：未处理异常时刷盘 + 写 `!!! CRASH` 记录 |
| `logFileBytes()` | 当前所有日志文件已写入字节数合计（不含滚动历史文件） |
| `createLogWindow(parent)` | 按配置创建内置日志视图控件（应用 `maxViewMessages`） |
| `createAllLogWindow(parent)` / `setAllLogWindow(view)` / `allLogWindow()` | 总日志视图（内置 `LogWindow`） |
| `setAllLogView(view)` / `allLogView()` | 总日志视图，接受任意 `ILogView`（见下文“自定义日志视图”） |
| `allLogger()` | 总日志窗口自己的日志通道 |
| `createWindowLogger(view)` | 自动分配数字 id（`1`、`2`…，只递增；销毁后不复用）并创建窗口；`view` 传 `nullptr` 表示只落盘不显示 |
| `addWindowView(id, view)` / `removeWindowView(id, view)` | 给同一窗口通道追加/移除视图（一份日志显示在多个窗口；文件仍只有一份） |
| `setWindowView(id, view)` | 替换该窗口的视图（只保留这一个，任意 `ILogView*`） |
| `destroyWindowLogger(id)` | 旧式销毁入口；有子通道时拒绝并 `qWarning`，成功后断开视图/移出注册表（稳定 ID 通道旧句柄失效；旧数字通道旧句柄仍可写旧文件） |
| `windowIds()` / `hasWindowLogger(id)` | 查询 |
| `getOrCreateLogger(LoggerOptions, error)` | 创建/复用稳定 ID 多级通道；配置冲突或非法挂载返回无效句柄和原因 |
| `logger(id)` / `parentId(id)` / `children(id)` | 查询通道句柄/直属父级/直接子级（不初始化、不分配资源） |
| `tryDestroyWindowLogger(id, error)` | 可诊断销毁；有子通道时拒绝，保留整棵树 |
| `renameWindowLogger(id, displayName, error)` | 安全改名（当前活动文件一起改，历史归档保留；冲突/已有文件拒绝，失败保持旧名与旧路径） |
| `setWindowDisplayName(id, name)` / `windowDisplayName(id)` | 运行时改显示名：视图 `[来源]`、当前窗口日志文件名和文件内容 `%n` 一起改；logger 名/路由 id 不变，空名恢复 id |
| `logDirectory()` / `logFilePath(id)` | 路径查询 |
| `flushAll()` | 手动 flush 全部 |

**`qtlog::WindowLogger`（值语义、可跨线程拷贝）**

`trace/debug/info/warn/error/critical/log(level, msg)` —— 广播；
`local()` —— 取专属日志句柄；`setLevel(level)`、`flush()`、`windowId()`、`isValid()`。

带源码位置：`log(level, msg, SourceLocation)` 与 `QTLOG_INFO(wlog, msg)` 等宏
（宏在调用点自动填 `__FILE__` / `__LINE__` / `__func__`）。

**`qtlog::LogWindow`（日志视图控件）**

`setMaxMessages(n)`、`setMinLevel(level)`、`setAutoScroll(bool)`、`setPaused(bool)`、
`setToolBarVisible(bool)`、`setShowSource(bool)`、`setShowThread(bool)`、
`setShowFileLine(bool)`（显示 `(文件:行)`）、`setShowFunction(bool)`（显示 `[函数名]`）、
`setAlignColumns(bool)`（级别名与来源窗口名是否补到 8 宽，**默认关** = `[INFO] [W1]` 紧凑写法；打开后列对齐）、
`setLevelColor(level, QColor)`、`setTimestampFormat(QString)`、
`clearMessages()`、`saveToFile(path)`、`messages()`、`textEdit()`。

**`qtlog::ILogView`（自定义日志视图）**

不想用自带的 `LogWindow` 时，任何控件实现这个接口就能当日志视图（比如表格、自绘、转发到别处）：

| 方法 | 说明 |
|---|---|
| `appendMessage(const LogMessage&)` | 追加一条日志（只在 GUI 线程调用） |
| `clearView()` | 清空显示 |
| `setViewMinLevel(LogLevel)` | `LogHub::setViewMinLevel()` 的统一入口（只影响显示，不影响落盘） |
| `setMaxViewMessages(int)` | 可选：`createLogWindow()` 用它套用 `maxViewMessages`，不需要可忽略 |

```cpp
// 自己的表格视图，完全不是 LogWindow
class TableLogView : public QTableWidget, public qtlog::ILogView {
public:
    void appendMessage(const qtlog::LogMessage &m) override { /* 自己插一行 */ }
    void clearView() override { setRowCount(0); }
    void setViewMinLevel(qtlog::LogLevel) override {}
};

auto &hub = qtlog::LogHub::instance();
hub.setAllLogView(&table);                                  // 总日志视图
auto wlog = hub.createWindowLogger(&anotherView);           // 创建窗口时就绑定（自动 id）
hub.setWindowView(wlog.windowId(), &table);                 // 替换某个窗口的视图
hub.addWindowView(wlog.windowId(), &thirdView);             // 同一日志追加一个视图
```

- `allLogView()` 取当前总视图；`allLogWindow()` 只在视图确实是 `LogWindow` 时返回指针，否则返回 `nullptr`；
- 视图是 QWidget/QObject 时不用管生命周期：控件销毁后自动解绑，队列里还没处理的日志也一并丢弃；
  **不是 QObject** 的视图（纯 C++ 适配器）必须在销毁前 `setWindowView(id, nullptr)` / `setAllLogView(nullptr)`；
- 换视图不影响落盘、级别过滤、异步写入 —— 这些都在 LogHub/sink 层，与视图无关。

**`qtlog::LogConfig`**

| 字段 | 默认 | 说明 |
|---|---|---|
| `directory` | `""` | 日志目录，空则 `<exe目录>/logs` |
| `filePattern` | `[%Y-%m-%d %H:%M:%S.%e] [%l] [%n] %v` | 文件行格式（spdlog pattern，默认紧凑不对齐）。想让级别/来源列对齐就写成 `[%-8l] [%-8n]` |
| `consolePattern` | `[%H:%M:%S.%e] [%l] [%n] %v` | 控制台行格式 |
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
| `asyncLogging` | `false` | 异步写入；旧通道用 spdlog `async_logger`，稳定 ID 通道用库内按通道排队的分发器。需在 `initialize()` 前配置 |
| `asyncQueueSize` | `8192` | 异步队列容量 |
| `asyncThreadCount` | `1` | 异步后台线程数 |
| `maxViewMessages` | `5000` | 每个视图保留的最大条数（`<=0` 不限） |
| `replayBufferSize` | `2000` | 每个通道保留的最近条数，视图销毁后重新绑定会回放；`0` = 关闭 |

## 源码位置（文件名 / 行号 / 函数名）

用宏记录，位置在调用点展开（`__FILE__` / `__LINE__` / `__func__`）：

```cpp
QTLOG_INFO(wlog, QStringLiteral("采集完成"));
QTLOG_LOG(wlog.local(), qtlog::LogLevel::Warn, text);
QTLOG_DEBUG(hub.allLogger(), QStringLiteral("启动"));
```

`LogMessage` 会带上 `sourceFile` / `sourceLine` / `sourceFunction`。界面显示默认关闭，
可以运行时切换（立即重渲染，不影响落盘）：

```cpp
view->setShowFileLine(true);   // → (ChildWindow.cpp:137)
view->setShowFunction(true);   // → [sendManual]
```

文件/控制台 pattern 里也能用 spdlog 的源码位置格式：`%s`（文件名）、`%g`（完整路径）、
`%#`（行号）、`%!`（函数名）、`%@`（文件:行）。运行时修改：

```cpp
hub.setFilePattern(QStringLiteral("[%Y-%m-%d %H:%M:%S.%e] [%l] [%n] (%s:%#) %v"));
hub.setConsolePattern(QStringLiteral("[%H:%M:%S.%e] [%l] (%s:%#) %v"));
```

注意：不用宏、直接调用 `wlog.info(...)` 时没有源码位置，`%s/%#/%!` 会输出空/0；
宏的 `logger` 参数可以是 `wlog`、`wlog.local()` 或 `hub.allLogger()`。


## 运行时改窗口显示名（文件名 / 内容一起改）

`LogHub::setWindowDisplayName(windowId, displayName)` 会同时改：

- 视图里的 `[来源]`
- 当前正在写的窗口日志文件名（`<displayName>_<日期>.log`）
- 文件内容里的 `%n`

```cpp
auto wlog = hub.createWindowLogger(view);   // 自动分配数字 id，例如 "1"
const QString id = wlog.windowId();         // 固定 id，用于 logger 名/路由
hub.setWindowDisplayName(id, QStringLiteral("相机1")); // 显示名 → [相机1]，文件 相机1_<日期>.log
QTLOG_INFO(wlog, QStringLiteral("开始采集"));

hub.setWindowDisplayName(id, QString());    // 显示名恢复为 id
```

- **id 固定、数字递增**：`createWindowLogger(view)` 自动分配 `1`、`2`…，只递增；窗口销毁后序号也不回收。
  显示名只影响 UI 和文件名，id 始终用于 logger 名、窗口句柄和路由。
- **logger 名（路由 id）不变**：仍是数字 id（例如 `"1"`），窗口句柄、`windowIds()`、`destroyWindowLogger()` 都不受影响。
- **当前文件重命名**：把最新的 `<旧显示名>_<日期>.log` 改名为 `<新显示名>_<日期>.log`；
  历史滚动文件（`.1.log` / `.2.log` …）保留原名，改名后新产生的滚动文件按新名。
- **文件内容 `%n`** 也换成显示名；专属日志是 `<displayName>.local`。
- **总日志文件** `ALL_<日期>.log` 的文件名不变，但内容里的 `%n` 同样使用显示名。
- 目标文件已存在或重命名失败时：旧文件保留，新日志写入新名字文件，不覆盖、不丢日志。
- 显示名不能与 `ALL` 或其它窗口的文件名冲突；冲突时改名被忽略并打 `qWarning`。
- 已绑定的内置 `LogWindow` 会立即刷新历史消息；自定义 `ILogView` 的历史由它自己决定，
  新消息会带新名（`LogMessage::sourceName`）。
- 显示名只保存在当前进程内，重启后恢复为窗口 id；需要持久化就自己保存配置并在启动时重新设置。
- 控制台 pattern 的 `%n` 仍使用 logger 名（控制台不是落盘文件）；需要一致可把 `%n` 从 pattern 去掉。


## 一个日志显示在多个窗口

同一个窗口日志通道可以绑定多个视图；所有视图收到同一份日志，文件仍然只有该窗口的一份：

```cpp
auto log = hub.createWindowLogger(viewA);   // 自动数字 id
const QString id = log.windowId();

auto *viewB = hub.createLogWindow();
hub.addWindowView(id, viewB);               // viewA / viewB 同时显示；viewB 先回放历史

hub.removeWindowView(id, viewB);            // 只解绑 viewB
```

- `setWindowView(id, view)` 是“替换”，`addWindowView` 是“追加”；
- 视图销毁会自动从投递列表移除；非 QObject 视图要在销毁前 `removeWindowView`；
- 多个视图共享同一个窗口文件；如果每个窗口都要独立文件，需要创建独立通道（不同 id）并自己分发日志；
- demo 的「窗口 → 为当前窗口再开一个日志视图」可以直接看到同一份日志同时出现在两个窗口。


## 视图销毁后的日志回放（环形缓冲）

默认每个通道保留最近 `LogConfig::replayBufferSize`（2000）条；**日志视图被销毁后重新绑定**
（`setWindowView` / `setAllLogView`）会先把这些历史回放给新视图：

```cpp
auto log = hub.createWindowLogger(view);            // 自动数字 id
const QString id = log.windowId();
log.info("开始采集");
delete view;                                       // UI 关闭并销毁

auto *view2 = hub.createLogWindow(parent);
hub.setWindowView(id, view2);                      // 最近 2000 条（含专属日志）自动回放
```

- 回放发生在绑定视图时，内部用消息序号去重，不会和实时队列里的消息重复；
- 缓冲按通道保存：总日志通道 + 每个窗口通道；`local()` 专属日志也会回放到本窗口视图；
- `replayBufferSize = 0` 关闭缓冲（不占额外内存）；日志文件始终完整、不受影响；
- `destroyWindowLogger(id)` / `tryDestroyWindowLogger(id)` 会销毁该窗口的通道（连同缓冲）；有子通道时拒绝并保留整棵树；之后重建同 id 只能看到新日志（历史仍在原文件里续写）；
- 视图销毁后 `QtLogSink` 会自动停止投递（不需要手工解绑）；回放只是“尽力恢复最近 N 条”，
  不是从文件重建完整历史。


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
- **异步**在后台线程写盘：旧通道用 spdlog `async_logger`，稳定 ID 通道用库内队列（每条日志只入队一次，支持按通道排空）。此时"每条 flush"/`flushAll` 只是**请求后台尽快写**，调用方不阻塞；销毁通道或 `shutdown()` 才是完成屏障。
- 异步模式下 `fileLevel` / `viewLevel` / `consoleLevel` 在后台处理消息时应用；运行中修改这些级别后，队列里尚未处理的消息可能按新级别过滤。需要严格按批次区分时，先等待此前消息完成（如文件落盘/视图回放确认）或使用同步模式。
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
   需要吞吐量时可把 `flushEachMessage` 关掉，或打开 `asyncLogging`（异步在进程崩溃时会丢队列中未落盘部分，详见下文）。
4. **控制台开关的实现**：常驻一个 `ConsoleSink`，开关只改它自己的状态，**不动态增删 logger 的 sink 列表**，
   因此切换时不存在竞态。控制台文字用 `WriteConsoleW`（UTF-16）输出，中文不会乱码；
   若 stdout 被重定向到文件/管道，则直接 `WriteFile`，同样支持 `app.exe --console > out.txt`。
5. **窗口生命周期**：旧式数字通道 `destroyWindowLogger()` 会 drop logger，已发出的句柄仍可写旧文件（兼容语义，文件句柄保留到最后一个句柄析构）。**新稳定 ID 通道**销毁时会等待已接收的异步消息排空并释放旧句柄持有的 logger/sink：旧副本立即失效、不再写旧文件，立即同 ID 重建只有一个写入器。有子通道时不能销毁父通道。
6. **`LogHub` 的窗口管理接口请在 GUI 线程调用**；只有 `WindowLogger` 的日志方法可以跨线程。
7. **文件命名与滚动**：默认 `<窗口id>_yyyy-MM-dd.log`；超过 `maxFileSize`/`maxFileLines` 时滚成
   `..._yyyy-MM-dd.1.log`（数字越小越新），只保留 `maxHistoryFiles` 个。续写模式下如果启动时
   发现当天的文件已经超限，会先滚动一次再继续写。滚动用 Qt 的文件操作实现（`rename`/`remove`），
   写入仍走 spdlog 的 `file_helper`。
   **若 `rename` 失败**（文件被别的进程/杀软/编辑器占用、或多个模块写同一文件），
   不会清空文件，而是退化成继续追加写并停止反复重试 —— 避免"滚动一下把日志全清掉"。
8. **不要多个模块/进程写同一套日志目录**：静态库 + 多 DLL 会各持一份 `LogHub`（见上文选型章节）；
   多进程则没有跨进程锁。每个进程/模块用自己的目录（或带 pid 的子目录）。
9. **文件名**：窗口显示名（默认等于内部 id）中的 `\ / : * ? " < > |` 与空格会被替换成 `_`。
10. **退出时的行为**：`LogHub` 是"永不析构"的单例（避免 C++ 静态析构顺序问题：spdlog 的 logger 注册表、
   Qt 的全局对象都可能先于它销毁）。推荐在 `main` 结束前显式 `hub.shutdown()`；**不调用也不会崩溃**，
   因为日志是逐条实时落盘的，文件句柄由操作系统回收。
11. **视图控件的生命周期归你**：`createLogWindow(parent)` 建议传 `parent`（或自己 delete），
   否则该 `QWidget` 不会随主窗口销毁。

## 已验证的行为（在本机实测）

- **Qt5 / Qt6 双版本**：Qt6.8.3（共享库与静态库）+ Qt5.15.2（静态库，VS2026 v143 工具集）均 Debug 构建通过；
  三种组合的 `--selftest` 都输出 `sourceLocationOk=true`、`displayNameOk=true`、`displayNameFileOk=true`、`replayAfterRebuild=true`，
  Qt5 的 `selftest-export.txt` 以 UTF-8 读取包含中文（验证 `QTextStream` 编码修复）
- **源码位置**：`QTLOG_INFO` 记录的日志带 `sourceFile/sourceLine/sourceFunction`；视图打开
  `setShowFileLine/setShowFunction` 后显示 `(ChildWindow.cpp:137)` 和 `[sendManual]`；
  W1 视图（勾选“文件:行”）会显示位置；总日志窗口默认不显示，
  勾选“日志 → 总日志窗口显示源码位置”后才会显示 `(MainWindow.cpp:463)`
- **运行时改名**：`setWindowDisplayName("W1", "相机1")` 后 W1 视图的 `[来源]`、
  当前日志文件名 `相机1_2026-...log`、文件行里的 `%n` 都变成 `[相机1]`
  （`displayNameOk=true`、`displayNameFileOk=true`）；恢复空名后文件回到 `W1_...log`；
  历史滚动文件保留原名
- **数字 id / 显示名分离**：`--selftest` 中窗口内部 id 为 `1,2`，关闭 W3 后再建窗口得到 `4`
  （序号只递增、不复用 3）；显示名默认 `W1/W2/W4`，可随时改
- **改名后的滚动**：改名时只重命名当前最新文件；改名后新产生的滚动文件按新显示名，
  改名之前已经产生的 `.1.log` / `.2.log` 保持原名。
  `--max-file-lines 5` 实测：改名期间产生 `相机1_...1.log` / `.2.log`，
  改名前的 `W1_...1.log`～`.4.log` 原样保留（`displayNameRollOk=true`）
- **中文文件名/目录**：`PathUtil` 在 Windows 下用本地代码页打开 spdlog 窄路径，
  避免“相机1”被写成“鐩告満1”
- **环形回放**：销毁 W1 的日志视图再重建、重新 `setWindowView`，新视图立即回放 10~11 条历史
  （`replayAfterRebuild=true`、`replayTimeOk=true`）；总日志窗口也有“重建总日志窗口（验证回放）”菜单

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
  - 静态库：`registeredWindows=1`（主程序**看不到**插件登记的窗口），插件日志落到 `<exe>/logs`（另一份默认配置）
  - 动态库：`registeredWindows=1,2,3`（显示名 `MainExe` / `PluginA` / `PluginB`，顺序不保证），三个模块的日志进同一个 `ALL_<日期>.log`，滚动正常
- **文件被占用时的滚动**：`rename` 失败不再清空文件，改为继续追加并停止反复重试
  （多个模块/进程写同一文件时会遇到，属于设计上的禁止用法）
- **零窗口模式**：`--headless`（不创建任何窗口/视图、连 `initialize()` 都不调）→
  总文件与逻辑窗口文件都正常产出，`createdWindows=0`，专属日志未混入总文件，跨线程日志正常
- `offscreen` 平台与真实 `qwindows` 平台均正常退出（退出码 0）
- **`QTLOG_INSTALL=ON` + `cmake --install` 成功**，并用一个独立的最小工程
  `find_package(qtlog CONFIG REQUIRED)` 编译、运行、按预期产出日志（且该工程**不调用** `hub.shutdown()`
  也能正常退出，验证了"永不析构单例"的健壮性）
