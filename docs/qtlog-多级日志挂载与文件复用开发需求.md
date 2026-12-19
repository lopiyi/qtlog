# qtlog 多级日志挂载与文件复用开发需求

版本 1.0 · 2026-12-19 · 面向 qtlog 库维护者

## 1. 交付目标

请在现有 qtlog 上实现通用的单父级日志通道树。业务方只在源通道调用一次日志接口，消息自动进入本通道和符合广播条件的各级祖先。每个通道有自己的文件、视图缓冲和零个或多个视图。相同业务对象反复打开、加载工程或重启程序时，按稳定身份续写已有文件。

本次交付包括 qtlog 代码、公开头文件、可执行示例、QTest、使用说明和兼容性说明。只改日志库及其示例和测试。不要在库里硬编码 Flow、流程、配方、相机等业务概念。不要修改 BV、流程执行引擎、节点 SDK 或实现业务工作区。

### 1.1 目标场景

```text
ALL  总日志
├─ system                 系统
├─ camera                 相机
└─ flow                   流程总日志
   ├─ flow.<稳定ID-A>      定位项目 / Dry在线检出
   └─ flow.<稳定ID-B>      定位项目 / Tray模板示教
```

流程 A 写一条日志，A、flow、ALL 三份文件及其各自视图都能看到一次，流程 B 和 camera 看不到。总日志仍能识别原始来源 A。flow 也可直接记录项目加载等公共消息。支持继续在 A 下挂子通道，不能写死三级。

### 1.2 现状和改动入口

下列路径相对 qtlog 仓库根目录，基线来自 TensunVisionStudio/internal/qtlog。实现前核对当前分支。

| 位置 | 现状和改动重点 |
|---|---|
| qtlog/include/qtlog/LogHub.h | 公开 createWindowLogger(view) 自动分配递增数字 ID。已有视图增删、显示名、路径查询和创建销毁信号。增加显式 ID、父级和复用能力。 |
| qtlog/src/LogHub.cpp | createWindowLoggerLocked 遇到重复 ID 会先销毁旧记录，广播目标固定为本通道、ALL 和控制台。新接口不能直接沿用这两条行为。 |
| qtlog/src/WindowLogger.cpp | 值语义句柄可复制，普通写入和 local() 已分开。保持已有调用方式。 |
| qtlog/src/QtLogSink.cpp | 从原始 logger_name 识别来源，支持 .local 后缀。保留来源识别、环形缓冲和视图回放。 |
| qtlog/src/RollingFileSink.cpp | 已支持追加、日期、滚动和 setBaseName。审核目标文件已存在、重命名失败及异步排队中的行为。 |
| qtlog/include/qtlog/LogConfig.h | 保留全局级别、文件和视图级别、控制台、日期、滚动、刷新、异步等配置。 |

## 2. 广播行为与级别

### 2.1 默认投递矩阵

假定所有级别放行、控制台开启。表中 1 表示对应文件写一条，且每个已绑定视图接收一条。0 表示未收到。控制台列为输出次数。

| 操作 | A | B | flow | ALL | 控制台 |
|---|---:|---:|---:|---:|---:|
| A.info | 1 | 0 | 1 | 1 | 1 |
| B.info | 0 | 1 | 1 | 1 | 1 |
| A.local().info | 1 | 0 | 0 | 0 | 0 |
| B.local().info | 0 | 1 | 0 | 0 | 0 |
| flow.info | 0 | 0 | 1 | 1 | 1 |
| flow.local().info | 0 | 0 | 1 | 0 | 0 |
| allLogger().info | 0 | 0 | 0 | 1 | 1 |
| 上述各写一次合计 | 2 | 2 | 4 | 4 | 4 |

- 只向祖先传播。禁止向子级、兄弟或无关分支投递。ALL 是唯一根，控制台只在到达 ALL 后按其开关和级别输出一次。
- 时间戳、原始通道 ID、原始线程、级别、正文、调用点文件名、行号和函数名均保留。祖先文件的 %n 和视图来源应能识别最初写入者。允许沿用现有显示名映射，每个接收通道可使用自己的回放序号。
- 相同正文连续调用两次必须保留两条。去重针对重复投递路径，禁止按消息文本或时间戳删重。
- 视图有无、过滤、解绑和回放不得影响文件或其他祖先。回放只填充新视图，不再次触发广播或文件写入。

### 2.2 父级广播门槛

支持在创建时指定 parentMinLevel，含义为从当前通道向直接父级传播的最低级别，默认 LogLevel::Trace，保持现有全部广播习惯。LogLevel::Off 禁止继续向上，本级仍可记录。实际枚举为 Trace、Debug、Info、Warn、Error、Critical、Off。

1. 先应用已有全局和源 logger 级别规则。源消息被拒绝时整条链无输出。
2. 到达某一级后，各自应用 fileLevel、viewLevel 等输出过滤。某一级的视图过滤或落盘过滤只影响对应输出，不能代替父级广播门槛。祖先自身主动写日志时的 logger 级别不重复过滤下游来信。
3. 通过当前边的 parentMinLevel 才能到达父级，沿路径依次检查。未通过立即停止上行。到达祖先的有效门槛取沿途所有边门槛的最大值。
4. local() 永远不向上广播。首版要求创建时可配置门槛，运行时动态改门槛可后续扩展。

示例采用 A → flow 为 Info，flow → ALL 为 Warn，其他过滤放行。

| A 的消息 | A | flow | ALL |
|---|---|---|---|
| Trace / Debug | 收到 | 无 | 无 |
| Info | 收到 | 收到 | 无 |
| Warn / Error / Critical | 收到 | 收到 | 收到 |

B 可对同一个 flow 使用其他门槛，不得通过修改共享父级 Sink 的 set_level 实现单个子通道的限制。

## 3. 公开接口建议

接口名可按现有库风格微调，提交时给出最终签名和可编译调用示例。保持 Qt 公共接口，不要求调用者依赖 spdlog 头文件。

```cpp
namespace qtlog {
struct LoggerOptions {
    QString id;                          // 持久身份，由调用方提供
    QString displayName;                 // 人类可读名称
    QString parentId = QStringLiteral("ALL");
    LogLevel parentMinLevel = LogLevel::Trace;
    ILogView* view = nullptr;            // 可无窗口创建
};

// 建议作为 LogHub 的新增成员
// WindowLogger getOrCreateLogger(const LoggerOptions&, QString* error = nullptr);
// WindowLogger logger(const QString& id) const;
// QString parentId(const QString& id) const;
// QStringList children(const QString& id) const;
// bool tryDestroyWindowLogger(const QString& id, QString* error = nullptr);
}
```

### 3.1 身份与复用

- id 在单个 LogHub 内唯一且稳定。禁止空白值、保留根 ALL、可能与内部 .local 后缀冲突的 ID。与旧数字通道共用命名空间，不允许覆盖已有对象。点号仅为命名习惯，实际父级由 parentId 指定。
- 创建时父级必须存在。拒绝空父级、自挂载、循环、重复挂载到另一父级。检查失败返回无效句柄及可定位原因，禁止静默改挂到 ALL。根使用现有 allLogger() 获取。
- 相同 ID、相同配置重复获取必须返回同一逻辑通道的有效句柄，复用写入器、文件和缓冲，原句柄继续可用。只发一次 windowLoggerCreated，不得触发销毁。相同视图重复绑定不重复投递，新视图按 addWindowView 语义追加，传空不解绑已有视图。
- 相同 ID 但父级或门槛不一致时拒绝，旧配置保持不变。建议同 ID 改名显式走重命名接口，重复获取不隐式改名。首版不提供运行时换父。
- logger(id) 查询未创建通道返回无效句柄，不分配资源。children 只返回直接子级，parentId 可查直属父级。明确根、未知 ID 的返回约定，可配合 hasWindowLogger 区分。
- 保留 createWindowLogger(view)、allLogger()、local()、set/add/removeWindowView、logFilePath、已有级别配置及信号。旧调用默认挂 ALL。保留原 void 销毁入口，新加可诊断失败的接口或等效能力。兼容现有源码调用，说明 DLL 是否需要配套重编。

### 3.2 文件命名与续写

调用方可用“项目名 + 流程名 + 稳定短 ID”生成可读名称。示例文件如下。

```text
logs/
  ALL_2026-12-19.log
  流程总日志_2026-12-19.log
  流程_定位项目_Dry在线检出_8a32bc16_2026-12-19.log
  流程_定位项目_Tray模板示教_f610302a_2026-12-19.log
```

- 通道身份使用完整稳定 ID，文件基名使用首次创建时指定的显示名并进行文件名清洗。空显示名可回退到稳定 ID。首次打开文件前即确定基名，禁止先创建数字或 UUID 临时文件再改名。不得将会话号、轮次、标签序号、加载计数或随机时间戳作为文件身份。
- 默认 truncateOnStart=false。同一日志目录、日期、稳定身份、名称及配置下，重复获取、重复运行、关闭重开视图、重新加载同一项目、软件重启均续写原文件。不得清空、增加同名编号副本或创建孤立临时文件。显式截断选项仅按现有启动约定生效，项目重载不能被视为进程重新启动。
- 保持 dateInFileName、maxFileSize、maxFileLines、maxHistoryFiles 的既有规则。跨日、达到滚动阈值、新流程首次写入允许新增文件。关闭日期后按同一基名持续追加。重载验收需排除正常轮转。
- 正确处理中文、非法路径字符、大小写、末尾点和空格、Windows 设备保留名、清洗后空名和与 ALL 同名。禁止目录穿越。对不同活动 ID 的基名冲突明确报错，不得共用同一文件。跨进程重启的同名区分由调用方提供稳定后缀保证，若短 ID 碰撞应确定性加长，避免依赖加载顺序。
- 重命名保留通道 ID、父级、已有句柄与视图。当前活动文件同步改名，已滚动历史不改名。重命名到被其他通道使用或归属不明的已有文件时，建议拒绝并提示，禁止覆盖或混写。改名失败时旧路径继续可写，显示名、注册信息和 logFilePath 与实际文件一致。保留旧接口的必要兼容行为时，新增安全改名接口用于稳定 ID 通道，说明差异。
- 日志文件不因流程删除自动删除。重启后的文件续写不等于恢复上次进程的内存回放缓冲，本期不要求从磁盘重建视图。

## 4. 生命周期与线程安全

| 时机 | 责任和行为 |
|---|---|
| 初始化 | 先有 ALL，业务创建 flow。流程通道建议由业务方在首次写入或首次查看时按需创建。仅加载项目清单不建所有流程文件。 |
| 视图切换 | 可同时有多个视图，也可无视图。解绑旧视图、绑定新视图，按现有缓冲大小回放，不能改变通道或文件寿命。销毁 QWidget 后排队中的事件不得访问悬空指针。 |
| 重载同一项目 | 业务方按稳定 ID 复用并仅清理不再需要的通道，或完成释放后按相同配置重建。两条路径都要能续写。 |
| 销毁单通道 | 有子通道时拒绝，保留整棵树。叶子销毁时停止接收新写入，安全处理已接收的异步消息、解绑视图、清理注册表和父子索引，销毁信号只发一次。 |
| 退出 | 先停止业务生产者，按叶到根释放，最后释放 ALL、控制台和异步资源。不得丢弃已接收且未被现有溢出策略淘汰的消息。 |

管理接口沿用 GUI 线程约定。WindowLogger 可复制并由工作线程并发写入。创建失败不得留下半注册通道、错误父子关系或失效的同名占位。禁止持有中枢锁调用用户槽函数、等待 GUI 回调或执行会造成自锁的阻塞操作。

现有 WindowLogger 内部持有 shared_ptr。仅从注册表删除 logger 不能保证旧副本停止写盘。对新增稳定 ID 通道，销毁后旧副本不得继续投递到旧文件或新通道。可采用共享有效标记、代次检查或延迟安全回收。明确 isValid 与失效写入语义。异步模式下单次 flush 请求不能直接视为完成屏障。销毁后立即以同一 ID 重新创建时，避免两个写入器同时操作同一路径。

## 5. 推荐实现方式

1. 为 WindowEntry 增加父 ID 和向上门槛，维护 ID 索引和直接子级关系。ALL 可保留现有特殊存储。所有模块继续共享同一 qtlog 动态库中的 LogHub。
2. 注册时沿父链检查并计算投递目标。以 A 为例，普通日志的目标依次为 A 文件和视图、flow 文件和视图、ALL 文件和视图、控制台各一个。local 只有 A 文件和视图。
3. 可在注册期构建只读目标列表或轻量转发 Sink，复用各通道已有文件与视图 Sink。每个目标保存到该级的累计门槛。保留下层 Sink 自身的 should_log、flush 和异步语义。避免给每个子通道新开一份父文件。
4. 热路径不逐条查询整个 LogHub，不重新调用父 logger.info()，不反复入异步队列。通过原始 log_msg 保留来源信息，避免经过多个父级重复格式化或产生多个控制台输出。若需要保存异步数据，确保其所有权完整。
5. 共享父级 Sink 的生命周期必须覆盖所有有效子通道及已入队消息。仅向上持有必要资源，避免父子强引用环。兼容运行时调整全局及各输出级别。

实现方式可以变化，验收以第 2～4 节的行为为准。

## 6. Flow 接入示例与责任边界

以下为拟议 API，开发者交付时请用真实接口更新示例。假定 hub 已初始化，以下管理操作都在 GUI 线程执行。

```cpp
qtlog::LoggerOptions group;
group.id = QStringLiteral("flow");
group.displayName = QStringLiteral("流程总日志");
// 默认 parentId 为 ALL，默认向上放行全部级别
QString error;
auto flow = hub.getOrCreateLogger(group, &error);
if (!flow.isValid()) {
    qWarning() << error;
    return;
}

qtlog::LoggerOptions item;
item.id = QStringLiteral("flow.") + stableFlowId;
item.displayName = QStringLiteral("流程_定位项目_Dry在线检出_8a32bc16");
item.parentId = group.id;
auto process = hub.getOrCreateLogger(item, &error);
if (!process.isValid()) {
    qWarning() << error;
    return;
}

process.info(QStringLiteral("模板匹配得分 0.965"));       // 本流程、flow、ALL
process.local().debug(QStringLiteral("中间计算结果"));   // 仅本流程
flow.info(QStringLiteral("项目加载完成"));              // flow、ALL
hub.addWindowView(process.windowId(), view);
hub.removeWindowView(process.windowId(), view);
```

**后续 Flow 插件负责的工作**

- FlowLogRouter 对每条 BV 日志只写一个源通道。普通日志取 entry，私有调试优先取 ownerFlow。A 调用 B 时归 A，B 独立运行才归 B。左右投影通过路径区别。私有日志附所属节点和用途，默认不为每个私有调试实例单独建文件。
- 完整稳定 ID 由业务层提供。如跨配方可能复制相同流程 ID，再加稳定配方 ID。项目和流程名称用于可读文件名，排序、会话和轮次不改变身份。FlowLog 的 Warning 映射为 qtlog::LogLevel::Warn。
- 流程公共事件直接写 flow，禁止业务方再手工补写 flow 或 ALL。后续可用一个可切换的日志窗口查看流程总览或具体流程，按需绑定、解绑。qtlog 仅需提供通用能力，不需理解 BV 的数据结构。

## 7. 验收与交付清单

使用 QTest、独立临时目录和唯一消息标记。按标记检查文件内容、接收次数、来源和级别。异步测试用完成通知或有界等待，不能仅靠固定延时推测写盘完成。常规用例关闭截断、避免跨日和触发滚动，轮转单独测试。

| 编号 | 操作 | 必须满足 |
|---|---|---|
| T01 | 旧 createWindowLogger(view) 及 local() | 原有调用可编译，普通写本级和 ALL，专属仅本级，原示例可运行 |
| T02 | 创建 ALL、flow、A、B、camera，逐一发送第 2.1 节七条消息 | 逐行核对矩阵。A/B 各 2 条，flow/ALL 各 4 条，控制台 4 条，camera 0 条 |
| T03 | A 下再挂 C，C 连续写两条相同正文 | C、A、flow、ALL 各 2 条，无兄弟串入，所有祖先标识 C，保留时间和源码位置 |
| T04 | A→flow 为 Info，flow→ALL 为 Warn，B→flow 为 Trace，再测 Off | 符合第 2.2 节，A 不影响 B。单独提高视图门槛时文件仍按文件级别记录 |
| T05 | 连续获取同一 ID 100 次，保留旧句柄并交替写入 | 单次创建信号，无销毁信号，只有一个写入器，无数字临时文件，无重复行 |
| T06 | 无视图写入，再绑定两个视图，重复绑定同一视图，解绑并重开 | 每个视图按缓冲容量回放一次，回放不落盘，不重复上行，关闭后可继续记录 |
| T07 | 重载同一项目 10 次，再用第二个进程顺序打开相同目录和相同稳定 ID | 非轮转条件下文件名集合不增加，旧标记和新标记都在，日志追加，中文可读 |
| T08 | 改名、重名、非法字符、大小写碰撞、保留名、目标文件已存在、无权限 | 成功时旧句柄仍可用，历史归档保留。失败时不覆盖、不混写，路径和显示名一致 |
| T09 | 非法 ID、父级不存在、自挂载、同 ID 改挂后代、先删除父级 | 明确失败，无半注册状态，无接口隐式销毁旧记录。按叶到根可正常释放 |
| T10 | 模拟多线程持有副本，停止生产后销毁 A，立即同 ID 重建，再用旧副本写标记 | 旧副本不能污染新通道，已接收消息正确收尾，B 和 flow 可继续使用，无死锁或崩溃 |
| T11 | 小文件及小行数触发滚动，验证日期开关、跨日和历史保留 | 每级独立轮转，默认追加，重载不额外产生未触发规则的归档文件 |
| T12 | 同步和异步各跑一轮，多生产者同时向不同流程写入并切换视图 | 在不触发队列丢弃的配置下按唯一标记核对无漏写、无重复，无 UI 跨线程访问，退出可靠 |

交付时提供以下材料。

- 修改文件和最终接口清单，注明旧调用兼容性及重编要求。
- 可执行的分层示例，至少有 flow、两个子通道、一个无关通道和可切换的日志视图。
- QTest 源码、构建与运行命令、同步和异步结果、一次跨进程续写前后的文件清单。对未实际执行的测试单独标注。
- 更新 README，统一说明显示名、实际文件名、改名、回放、级别过滤与销毁规则。回报已知限制，供 Flow 接入方使用。

首版不要求热换父级、多父级、多进程同时写同一文件、跨进程恢复视图历史、专用流程管理界面或修改业务节点。
