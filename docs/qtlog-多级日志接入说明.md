# qtlog 多级日志挂载与文件复用接入说明

版本 1.0 · 2026-12-19 · 面向 Flow 插件及后续接入方

本说明对应需求文档 `qtlog-多级日志挂载与文件复用开发需求.md`。本次只修改了 qtlog 库、示例、测试与文档，没有修改 BV、流程执行引擎、节点 SDK 或业务工作区；库内不包含 Flow、流程、配方、相机等业务概念。

## 1. 最终公共接口

### 1.1 `LoggerOptions`（新增，`qtlog/LoggerOptions.h`，由 `qtlog/qtlog.h` 一并包含）

```cpp
namespace qtlog {
struct LoggerOptions {
    QString id;                                  // 持久身份，必填
    QString displayName;                         // 可读名称；空则回退 id
    QString parentId = QStringLiteral("ALL");    // 直属父级；默认根 ALL
    LogLevel parentMinLevel = LogLevel::Trace;   // 向直接父级传播的最低级别
    ILogView *view = nullptr;                    // 可选初始视图；nullptr = 不绑定
};
}
```

### 1.2 `LogHub` 新增成员

```cpp
WindowLogger getOrCreateLogger(const LoggerOptions &options, QString *error = nullptr);
WindowLogger logger(const QString &id) const;
QString parentId(const QString &id) const;
QStringList children(const QString &id) const;
bool tryDestroyWindowLogger(const QString &id, QString *error = nullptr);
bool renameWindowLogger(const QString &id, const QString &displayName, QString *error = nullptr);
```

接口约定：

| 接口 | 约定 |
|---|---|
| `getOrCreateLogger` | 首次创建；相同 ID/父级/门槛/当前显示名重复获取复用同一通道、写入器、文件与回放缓冲，只发一次 `windowLoggerCreated`。配置冲突、ID 非法、父级不存在/自挂载/循环、目录/文件冲突或打开失败时返回无效句柄，`error` 给出可定位原因，不修改旧通道、不留半注册状态。 |
| `logger(id)` | 只查询，不初始化、不分配资源。`ALL` 返回根句柄（已初始化时）；未知 ID 或已销毁通道返回无效句柄。旧式数字通道同样可查。 |
| `parentId(id)` | 直属父级；根 `ALL` 与未知 ID 都返回空字符串（用 `hasWindowLogger`/`logger` 区分）。旧式数字通道返回 `ALL`。 |
| `children(id)` | 只返回直接子级（创建顺序）。`children("ALL")` 返回全部顶层通道（含旧式数字通道）；未知 ID 或叶子返回空列表。 |
| `tryDestroyWindowLogger` | 有子通道时拒绝并返回原因，保留整棵树；`ALL` 不能单独销毁（用 `shutdown()`）；成功后稳定 ID 通道的旧句柄失效。 |
| `renameWindowLogger` | 安全改名：保留 ID、父级、旧句柄与视图；当前活动文件同步改名，历史归档不改名；目标被活动通道占用、已有同名日志文件/归档（归属不明）或操作系统改名/打开失败时拒绝，原显示名、注册信息、`logFilePath()` 与实际文件都保持旧值。`displayName` 为空表示恢复为 ID。 |
| `destroyWindowLogger` | 保留原 `void` 入口；内部调用 `tryDestroyWindowLogger`，失败时 `qWarning` 输出原因。 |
| `windowLoggerDestroyed` | 成功销毁/退出释放每个通道时只发一次。有子通道导致拒绝时不发。 |

查询约定补充：`hasWindowLogger("ALL")` 在已初始化时为 `true`（根通道存在）；未初始化或已 `shutdown` 时为 `false`。`windowIds()` 仍只列窗口通道，不含 `ALL`。

### 1.3 兼容性与重编要求

保留原有接口与默认行为：

- `createWindowLogger(view)`：自动数字 ID（`1`、`2`…只递增不复用），默认挂到 `ALL`、`parentMinLevel = Trace`；普通日志仍进本通道、`ALL` 和控制台，`local()` 只进本通道文件与视图。
- `allLogger()`、`local()`、`set/add/removeWindowView`、`logFilePath`、显示名查询、各级别配置、回放缓冲、文件日期/滚动、刷新/异步配置和既有信号均保留。
- 旧式数字通道和 `ALL` 根通道沿用“注销后旧句柄仍可写自己的旧文件/ALL”的兼容生命周期，直到最后一个副本释放。
- 新增稳定 ID 通道使用严格生命周期：销毁后旧副本 `isValid() == false`，写入被忽略，不会写旧文件，也不会污染立即用同 ID 重建的新通道。
- `allLogger().local()` 现在只写 ALL 文件/视图，不输出控制台（`local()` 不向上、也不触发 ALL 的控制台输出）。

**ABI 说明**：`WindowLogger` 的内部成员改为共享通道状态，类布局已变化；所有使用者（包括 `qtlog.dll` 的调用方、示例、测试、插件）都必须用新头文件配套重编，不能只替换 DLL。静态库和动态库（`-DQTLOG_BUILD_SHARED=ON`）都需要重编使用者。公共头文件仍然只依赖 Qt，不需要调用方包含 spdlog。

### 1.4 仅测试接口（`qtlog/Testing.h`，不被 `qtlog/qtlog.h` 包含）

```cpp
namespace qtlog::testing {
QTLOG_API void setCurrentDate(const QDate &date); // 覆盖库内“当前日期”；QDate() 恢复系统日期
QTLOG_API QDate currentDate();                    // 查询当前生效日期（覆盖值或系统日期）
}
```

仅用于自动化测试确定性驱动跨午夜切换；不修改系统时钟，生产代码不要调用。库内 `RollingFileSink` 的跨日判断、日期文件名和 `logFilePath()` 预测统一经由内部日期来源读取。

## 2. 广播、门槛与过滤（行为矩阵）

每个通道在创建时确定自己的源 logger 的只读目标列表：本通道文件/视图 → 各级祖先文件/视图 → 到 `ALL` 时再包含 `ALL` 文件/视图/控制台。源消息只进入源 logger 一次，不调用父 logger，不重复入队、不重复格式化；`local()` 只有本通道文件/视图。

| 操作 | A | B | flow | ALL | 控制台 |
|---|---:|---:|---:|---:|---:|
| `A.info` | 1 | 0 | 1 | 1 | 1 |
| `B.info` | 0 | 1 | 1 | 1 | 1 |
| `A.local().info` | 1 | 0 | 0 | 0 | 0 |
| `B.local().info` | 0 | 1 | 0 | 0 | 0 |
| `flow.info` | 0 | 0 | 1 | 1 | 1 |
| `flow.local().info` | 0 | 0 | 1 | 0 | 0 |
| `allLogger().info` | 0 | 0 | 0 | 1 | 1 |

级别规则：

1. 先应用全局级别和源 logger 级别（`setLevel` / `WindowLogger::setLevel`）；源被拒绝整条链无输出。
2. 每级自己的 `fileLevel` / `viewLevel` / `consoleLevel` 只过滤对应输出，不代替父级广播门槛。
3. 每条边 `parentMinLevel` 依次检查；到某祖先的累计门槛是沿途所有边门槛的最大值。`Off` 意味着本级仍记录、但不再向上。`parentMinLevel` 创建后不可改。
4. 祖先 logger 自己的级别只约束祖先主动写的日志，不会过滤子通道传来的日志；共享父级 sink 的 `set_level` 不会被用来做单个子通道的限制。
5. 视图绑定、过滤、解绑、回放只影响该视图；回放只读视图 Sink 的环形缓冲并直接追加，不落盘、不广播。重复绑定同一视图不重复投递；`view == nullptr` 不解除已有绑定。
6. 控制台只在日志到达 `ALL` 后按 `ALL` 的控制台开关/级别输出一次。

## 3. 文件命名、复用续写与改名

- 日志文件名基础名取首次创建时的 `displayName`（空则回退 ID），并按 Windows/Qt 通用规则清洗：`\ / : * ? " < > |`、控制字符和空白替换为 `_`；去掉结尾的点/空格；清洗后为空继续回退（最终 `log`）；Windows 设备保留名（`CON/PRN/AUX/NUL/COM1..9/LPT1..9`，忽略第一个点之后部分）前加 `_`；不允许目录分隔符，禁止目录穿越。
- 基名不能与 `ALL`（不区分大小写）同名；不同活动通道（含旧式数字通道）基名大小写不敏感冲突时明确失败，不共用文件。跨进程的同名区分由调用方用稳定后缀保证。
- 文件名保持既有规则：`<基名>_yyyy-MM-dd.log`（`dateInFileName = true`）或 `<基名>.log`（关闭日期）；滚动 `_yyyy-MM-dd.N.log` / `.N.log`（数字越小越新），保留 `maxHistoryFiles` 个历史；日期、大小、行数规则仍由 `RollingFileSink` 执行。
- 稳定 ID 通道默认 `truncateOnStart = false` 续写。重复获取、关闭/重开视图、销毁后按相同配置重建、同一进程里的项目重载都续写原文件；`truncateOnStart = true` 在本次进程生命周期内只在某基名首次成功创建时生效，之后重建/重载按追加处理。每次启动进程仍按启动配置执行一次截断（如配置为 true）。
- 改名只重命名“当前活动文件”；已滚动的历史归档不改名。稳定 ID 通道的 `setWindowDisplayName` 也走严格改名，失败不更新显示名；旧式数字通道的 `setWindowDisplayName` 保留旧兼容行为（目标存在时旧文件保留、新日志写新名字文件），新增 `renameWindowLogger` 可用于严格安全改名。
- `logFilePath()` 对已创建通道返回当前实际活动文件路径；改名失败时保持旧路径。日志文件不随流程删除自动删除；重启只续写文件，不从磁盘重建视图历史。

示例文件名：

```text
logs/
  ALL_2026-12-19.log
  流程总日志_2026-12-19.log
  流程_定位项目_Dry在线检出_8a32bc16_2026-12-19.log
  流程_定位项目_Tray模板示教_f610302a_2026-12-19.log
  相机_2026-12-19.log
```

## 4. 生命周期与线程安全

- 管理接口（创建/获取、视图、改名、销毁、级别、configure/initialize/shutdown）沿用 GUI 线程约定；`WindowLogger` 日志方法可复制并在任意工作线程并发调用。
- 稳定 ID 通道销毁：先与在途同步写入互斥并置失效，再等待已接收的异步任务全部处理完，然后解绑视图、flush、从 spdlog 注册表移除并释放本通道 logger/sink 引用。因此销毁后旧副本不再写入，旧文件句柄释放，立即同 ID 重建不会有两个写入器同时操作同一路径。
- 有子通道时不能销毁父通道；退出按“停止业务生产者 → 叶到根释放通道 → 释放 ALL、控制台和异步资源”的顺序执行，`shutdown()` 内部按深度从叶到根处理并排空稳定通道的异步队列。
- 稳定 ID 通道的异步模式由库内按通道路由的队列完成：每条消息在调用线程完整拷贝正文与源码位置后只入队一次，后台只投递一次；队列满时阻塞（与既有 block 策略一致），不丢已接收消息。`WindowLogger::flush()` / `flushAll()` 在异步模式下是刷新请求，不是完成屏障；销毁通道或 `shutdown()` 才是排空/收尾屏障。
- 不持中枢锁调用视图的 `appendMessage` / `setViewMinLevel` / 内置视图刷新，也不持锁发创建/销毁信号。QObject 视图销毁后自动断开；非 QObject 视图仍需在销毁前显式解绑。
- 源码位置（`QTLOG_*` 宏）、原始线程 ID、时间、级别、来源 ID、正文在广播到祖先文件/视图中保留；异步任务拥有这些字符串的所有权。

## 5. 调用示例（Flow 插件真实接口）

```cpp
#include <qtlog/qtlog.h>

qtlog::LogHub &hub = qtlog::LogHub::instance();
// hub.configure(...); hub.initialize();  // 由应用统一完成

qtlog::LoggerOptions group;
group.id = QStringLiteral("flow");
group.displayName = QStringLiteral("流程总日志");
QString error;
qtlog::WindowLogger flow = hub.getOrCreateLogger(group, &error);
if (!flow.isValid()) {
    qWarning() << error;
    return;
}

qtlog::LoggerOptions item;
item.id = QStringLiteral("flow.") + stableFlowId;   // 由业务提供完整稳定 ID
item.displayName = QStringLiteral("流程_定位项目_Dry在线检出_8a32bc16");
item.parentId = group.id;
item.parentMinLevel = qtlog::LogLevel::Info;         // 可选：只向 flow 传播 Info 及以上
qtlog::WindowLogger process = hub.getOrCreateLogger(item, &error);
if (!process.isValid()) {
    qWarning() << error;
    return;
}

process.info(QStringLiteral("模板匹配得分 0.965"));       // 本流程、flow、ALL、控制台（若开启）
process.local().debug(QStringLiteral("中间计算结果"));   // 仅本流程文件/视图
flow.info(QStringLiteral("项目加载完成"));              // flow、ALL、控制台

// 视图切换：一个窗口可在总览/具体流程间切换，回放只影响该视图
hub.setAllLogView(overviewView);
hub.addWindowView(process.windowId(), detailView);
hub.removeWindowView(process.windowId(), detailView);

// 重载同一项目：保留通道续写；或销毁后按相同配置重建
hub.renameWindowLogger(process.windowId(), QStringLiteral("流程_定位项目_Dry在线检出_8a32bc16_v2"), &error);

// 退出/删除流程：只能从叶子到根
hub.tryDestroyWindowLogger(process.windowId(), &error);
hub.tryDestroyWindowLogger(group.id, &error);
hub.shutdown();
```

后续 Flow 插件仍负责：每条 BV 日志只写一个源通道；普通日志取 entry、私有调试优先取 ownerFlow；跨配方复制时由业务层加稳定配方 ID；流程公共事件直接写 `flow`，不要手工补写 `flow`/`ALL`；视图按需绑定/解绑。

## 6. 构建、测试与实测结果

本次实测环境：Windows 11 + MSVC 19.52 + Qt 6.8.3（Widgets/Test）+ spdlog 1.17.0（vcpkg `x64-windows-static-md`）。主测试为 **Debug 静态库**；另外用同一代码验证了 **Debug 共享库（qtlogd.dll）** 和 **Qt 5.15.2（MSVC v143 工具集，Debug 静态库）**，两者也全部通过（结果见下）。

```powershell
$cmake = 'E:\Software\cmake-4.2.1-windows-x86_64\bin\cmake.exe'  # 换成你的 CMake
& $cmake -S . -B out/build/ml2-debug -G "Visual Studio 18 2026" -A x64 `
    -DCMAKE_PREFIX_PATH=D:/SoftWares/Qt/6.8.3/msvc2022_64 `
    -DCMAKE_TOOLCHAIN_FILE=F:/SoftWare/vcpkg/scripts/buildsystems/vcpkg.cmake `
    -DVCPKG_TARGET_TRIPLET=x64-windows-static-md `
    -DQTLOG_BUILD_TESTS=ON
& $cmake --build out/build/ml2-debug --config Debug `
    --target qtlog qtlog_demo qtlog_hierarchy_sample `
             qtlog_multilevel_tests qtlog_async_dispatch_tests --parallel 8

$env:PATH = 'D:\SoftWares\Qt\6.8.3\msvc2022_64\bin;' + $env:PATH
$env:QT_QPA_PLATFORM = 'offscreen'
.\out\build\ml2-debug\tests\Debug\qtlog_multilevel_tests.exe -platform offscreen
.\out\build\ml2-debug\tests\Debug\qtlog_async_dispatch_tests.exe
```

最终测试输出（`out/test-run-p0p1-qt6-static.txt`）：

```text
PASS   : MultiLevelTests::t01_legacyApi()
PASS   : MultiLevelTests::t02_deliveryMatrix()
PASS   : MultiLevelTests::t03_deepHierarchy()
PASS   : MultiLevelTests::t04_parentThresholdsAndFilters()
PASS   : MultiLevelTests::t05_getOrCreateReuse()
PASS   : MultiLevelTests::t06_viewsAndReplay()
PASS   : MultiLevelTests::t07_reloadAndCrossProcessAppend()
PASS   : MultiLevelTests::t08_namesAndSafeRename()
PASS   : MultiLevelTests::t09_invalidOperations()
PASS   : MultiLevelTests::t10_lifecycleConcurrency()
PASS   : MultiLevelTests::t11_rotationAndDateSwitch()
PASS   : MultiLevelTests::t12_concurrentSyncAsync()
PASS   : MultiLevelTests::t13_asyncQueueSaturation()
PASS   : MultiLevelTests::t14_filterForwarding()
PASS   : MultiLevelTests::t15_runtimeFilterChanges()
PASS   : MultiLevelTests::t16_consoleFiltering()
PASS   : MultiLevelTests::t17_crossMidnightRollover()
PASS   : MultiLevelTests::t18_realAclDenial()
Totals: 20 passed, 0 failed, 0 skipped, 0 blacklisted, 2963ms
```

队列专项 QTest（`out/test-run-async-dispatch-qt6-static.txt`）：`4 passed, 0 failed, 406ms`。

同一套测试的其他实测结果：

- Qt 6.8.3 Debug 共享库（`-DQTLOG_BUILD_SHARED=ON`，运行前把 `qtlogd.dll` 所在目录加入 PATH）：多级回归 `20 passed, 0 failed, 3360ms` + 队列专项 `4 passed, 0 failed, 405ms`（`out/test-run-t17t18-qt6-shared.txt`、`out/test-run-async-dispatch-qt6-shared.txt`）。
- Qt 5.15.2 + MSVC v143 + Debug 静态库：多级回归 `20 passed, 0 failed, 2922ms` + 队列专项 `4 passed, 0 failed, 404ms`（`out/test-run-t17t18-qt5.txt`、`out/test-run-async-dispatch-qt5.txt`）；Qt5 分层示例也编译并 `--selftest` 通过。

| 需求编号 | 自动化用例 | 结果 / 说明 |
|---|---|---|
| T01 | `t01_legacyApi`，另运行 `qtlog_demo --selftest 3 --headless` | 通过；旧接口编译、广播/local、demo 退出码 0 |
| T02 | `t02_deliveryMatrix` | 通过；文件逐标记核对；控制台由独立子进程重定向 stdout 核对 4 条 |
| T03 | `t03_deepHierarchy` | 通过；C→A→flow→ALL，同正文两条，来源/时间/源码位置保留 |
| T04 | `t04_parentThresholdsAndFilters` | 通过；Info/Warn 门槛、Trace、Off、视图/文件过滤、祖先 logger 级别不影响下游 |
| T05 | `t05_getOrCreateReuse` | 通过；100 次获取，1 次创建信号、0 次销毁信号、单文件单写入器 |
| T06 | `t06_viewsAndReplay` | 通过；3 条缓冲回放、重复绑定、解绑重开、QObject 视图销毁 |
| T07 | `t07_reloadAndCrossProcessAppend` | 通过；进程内 10 次销毁重建 + 独立子进程追加，文件名集合不增加 |
| T08 | `t08_namesAndSafeRename` | 通过；改名、碰撞、非法字符、大小写、保留名、已有文件、占用失败、历史归档；占用失败用 Windows 独占读锁模拟，真实 ACL 拒绝另见 T18 |
| T09 | `t09_invalidOperations` | 通过；非法 ID、父级不存在、自挂载、改挂后代、有子拒绝销毁、旧数字命名空间 |
| T10 | `t10_lifecycleConcurrency` | 通过；同步和异步各一轮，多线程旧副本、销毁后同 ID 重建、旧副本失效、B/flow 继续使用 |
| T11 | `t11_rotationAndDateSwitch` | 通过；行数滚动、历史淘汰、日期开关、重载不额外归档；真实跨日切换由 T17 覆盖 |
| T12 | `t12_concurrentSyncAsync` | 通过；同步和异步各一轮，4 生产者/两个流程/400 条唯一标记无漏无重，视图切换期间所有追加都在 GUI 线程 |
| T13（验收反馈 P0） | `t13_asyncQueueSaturation` + `qtlog_async_dispatch_tests` | 通过；公开 API 独立子进程 + 20 秒看门狗，容量 1/2/8192 × 消费者 1/2，6 通道 × 500 条，ALL 3000 条无漏无重；直接队列 QTest 覆盖容量 1/2/64、单/多消费者、停止时排空和满队列时 `stop()` 收尾 |
| T14（验收反馈 P1） | `t14_filterForwarding` | 通过；同步/异步 × A→flow 门槛 Trace/Info × 文件/视图级别组合（Warn/Warn、Warn/Trace、Trace/Warn），A/flow/ALL 文件与视图逐标记核对，另含 local 隔离 |
| T15（验收反馈 P1） | `t15_runtimeFilterChanges` | 通过；同步/异步运行中 `setFileLevel` / `setViewLevel` 反复切换，文件与视图独立过滤，不影响允许路径上的传播 |
| T16（验收反馈 P1） | `t16_consoleFiltering` | 通过；同步/异步控制台门槛 Off 静默、运行时改 Warn 后仅 Warn 输出一次、local 不进控制台；异步用文件落盘作为修改门槛前的完成同步 |
| T17（真实跨午夜） | `t17_crossMidnightRollover` | 通过；通过可注入日期驱动真实跨日分支（无需改系统时钟）：A/flow/ALL 各自从 `2027-01-31` 切到 `2027-02-01` 新文件，旧文件保留且不混入次日日志；`dateInFileName=false` 保持同基名追加 |
| T18（真实 ACL） | `t18_realAclDenial` | 通过；Windows `icacls` 真实拒绝当前用户对日志文件的写/删除权限：改名失败、显示名/路径不变、恢复权限后旧句柄继续写；真实拒绝日志目录写/删除权限：`initialize()` 明确失败且无半初始化状态，恢复后重新初始化成功 |

### 验收反馈修复点（2026-12-19）

- **P0 队列死锁风险**：`AsyncDispatchService` 的生产者等待 `notFull_`、消费者等待 `notEmpty_`，入队只通知消费者、出队只通知生产者，停止时同时 `notify_all` 唤醒两组；不再出现 `notify_one` 唤醒到条件不满足的一方而丢失唤醒。满队列仍阻塞等待，不采用丢消息策略。
- **P0 满队列安全收尾**：`stop()` 后等待中的 `post()` 被唤醒并在当前线程执行任务；已入队任务由消费者排空；`qtlog_async_dispatch_tests` 专门覆盖生产仍在进行时停止和重复 `stop()`。
- **P0 共享库退出卡住**：库内 spdlog 全局线程池由永不析构的 `LogHub` 单例额外持有，避免 DLL loader lock 下销毁线程池/join 工作线程造成进程退出卡住。
- **P1 广播转发绕过级别**：`ThresholdSink::sink_it_` 转发父级目标前检查 `target->should_log(msg.level)`；`WindowLogger.cpp` 异步分发遍历 sink 时同样检查 `sink->should_log(msg.level)`。边门槛和源 logger 检查保留，文件/视图/控制台各自过滤不互相代替。
- **后续补充测试**：新增 `T17` 可注入时钟跨午夜和 `T18` 真实 Windows ACL 拒绝（`icacls /deny` + 清理阶段恢复权限），原 T01–T16 保持不变。

其它实测：

- `qtlog_demo --selftest 3 --headless --log-dir out/demo-selftest` 退出码 0（旧接口回归）。
- 分层示例 `samples/hierarchy` 编译通过；`--selftest <dir>` 自检通过（ALL/flow/A/B/camera 建通道、切换视图、回放、local）。
- 同一示例用两个独立进程依次对同一目录执行 `--selftest`，文件清单保持不变、内容追加：

```text
第一次（进程 1）：
ALL_2026-12-19.log                                       302 bytes / 3 lines
流程_定位项目_Dry在线检出_8a32bc16_2026-12-19.log         304 bytes / 3 lines
流程_定位项目_Tray模板示教_f610302a_2026-12-19.log        103 bytes / 1 line
流程总日志_2026-12-19.log                                302 bytes / 3 lines
相机_2026-12-19.log                                        0 bytes / 0 lines

第二次（进程 2）：
ALL_2026-12-19.log                                       604 bytes / 6 lines
流程_定位项目_Dry在线检出_8a32bc16_2026-12-19.log         608 bytes / 6 lines
流程_定位项目_Tray模板示教_f610302a_2026-12-19.log        206 bytes / 2 lines
流程总日志_2026-12-19.log                                604 bytes / 6 lines
相机_2026-12-19.log                                        0 bytes / 0 lines
```

## 7. 修改文件清单

- 公共头：`qtlog/include/qtlog/LoggerOptions.h`（新增）、`qtlog/include/qtlog/Testing.h`（仅测试）、`LogHub.h`、`WindowLogger.h`、`qtlog.h`
- 库实现：`qtlog/src/LogHub.cpp`、`WindowLogger.cpp`、`RollingFileSink.h/.cpp`；新增 `AsyncDispatch.h/.cpp`、`ChannelHandle.h`、`LogClock.h/.cpp`
- 构建：`qtlog/CMakeLists.txt`、根 `CMakeLists.txt`
- 示例：新增 `samples/hierarchy/CMakeLists.txt`、`samples/hierarchy/main.cpp`（未改 demo 业务代码）
- 测试：新增 `tests/CMakeLists.txt`、`tests/test_multilevel.cpp`
- 测试（验收反馈轮追加）：新增 `tests/async_dispatch_tests.cpp`，在 `tests/test_multilevel.cpp` 中加入的子进程模式和 `t13`–`t16`
- 测试（补充轮）：在 `tests/test_multilevel.cpp` 中追加 `t17`（可注入日期跨午夜）和 `t18`（真实 Windows ACL）
- 文档：新增本文件；更新 `README.md`

## 8. 已知限制与未执行项

- 首版不支持运行时热换父级、多父级、跨进程同时写同一文件、从磁盘重建视图历史、专用流程管理界面。
- 每个进程仍只有一个 `LogHub`；多 DLL/EXE 共同使用时必须用共享库构建并配套重编所有模块。
- 本次实测覆盖 Qt 6.8.3（Debug 静态库/共享库）与 Qt 5.15.2（Debug 静态库）；Release 配置未在本次最终运行中重复实测。ABI 变化要求所有使用者配套重编，包括共享库调用方。
- T17 未修改系统时钟，也未实际等待到午夜；它通过库内可注入日期驱动与真实跨日相同的 `switchDateLocked` 路径。默认未覆盖时仍读取系统日期。
- T17/T18 的实测只在 Windows 上进行；T18 使用 `icacls` 拒绝当前用户权限并在测试清理中恢复，不覆盖 FAT/网络共享/非 Windows 文件系统的 ACL 语义。T08 的独占锁占用场景仍保留。
- 日志文件续写不等于恢复上次进程的内存回放缓冲；重启后的视图历史只包含本次进程内已接收的消息。
- 多进程同名区分由调用方提供稳定后缀；qtlog 不根据加载顺序自动生成短 ID 后缀。
- 异步模式下输出级过滤（`fileLevel` / `viewLevel` / `consoleLevel`）在后台处理消息时应用，与 spdlog 异步 sink 的既有语义一致；运行中修改这些级别后，队列中尚未处理的消息可能按新级别过滤。需要严格区分批次时，先确认此前消息已处理完（如 `T15`/`T16` 用文件落盘/界面回放作同步），或使用同步模式。
