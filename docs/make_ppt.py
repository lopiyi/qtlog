"""生成《qtlog 新人教程》PPT。

用法：
    python docs/make_ppt.py

依赖：python-pptx（pip install python-pptx）
输出：docs/qtlog-新人教程.pptx

脚本是数据驱动的：改内容只需改下面的各页函数，版式由 helper 统一处理。
"""

from pathlib import Path

from pptx import Presentation
from pptx.dml.color import RGBColor
from pptx.enum.shapes import MSO_CONNECTOR, MSO_SHAPE
from pptx.enum.text import MSO_ANCHOR, PP_ALIGN
from pptx.oxml.ns import qn
from pptx.util import Inches, Pt

OUT_FILE = Path(__file__).with_name("qtlog-新人教程.pptx")

SLIDE_W = Inches(13.333)
SLIDE_H = Inches(7.5)

# ---------------------------------------------------------------- 配色 / 字体
NAVY = RGBColor(0x14, 0x2A, 0x4C)
BLUE = RGBColor(0x1B, 0x5E, 0xA8)
BLUE_L = RGBColor(0xE8, 0xF0, 0xFA)
GREY = RGBColor(0x4A, 0x55, 0x62)
GREY_L = RGBColor(0x9A, 0xA3, 0xAD)
GREEN = RGBColor(0x1E, 0x7A, 0x3C)
GREEN_L = RGBColor(0xE6, 0xF4, 0xEA)
ORANGE = RGBColor(0xC0, 0x63, 0x00)
ORANGE_L = RGBColor(0xFD, 0xF1, 0xE0)
RED = RGBColor(0xB3, 0x2D, 0x2D)
CODE_BG = RGBColor(0xF4, 0xF6, 0xF8)
LINE = RGBColor(0xD5, 0xDD, 0xE5)
WHITE = RGBColor(0xFF, 0xFF, 0xFF)

EA = "微软雅黑"       # 中文
MONO = "Consolas"     # 代码（注意：Consolas 不含中文，代码里请只用英文注释）

SLIDES = []           # 收集 (slide, 索引)，最后统一加页脚


# ---------------------------------------------------------------- 基础工具
def blank(prs):
    slide = prs.slides.add_slide(prs.slide_layouts[6])
    SLIDES.append(slide)
    return slide


def style_run(run, text, size, bold, color, font):
    run.text = text
    run.font.size = Pt(size)
    run.font.bold = bold
    run.font.color.rgb = color
    run.font.name = font
    rpr = run._r.get_or_add_rPr()
    for tag in ("a:ea", "a:cs"):          # 中日韩字体要单独指定
        el = rpr.find(qn(tag))
        if el is None:
            el = rpr.makeelement(qn(tag), {})
            rpr.append(el)
        el.set("typeface", font)


def textbox(slide, x, y, w, h, anchor=MSO_ANCHOR.TOP):
    box = slide.shapes.add_textbox(Inches(x), Inches(y), Inches(w), Inches(h))
    tf = box.text_frame
    tf.word_wrap = True
    tf.vertical_anchor = anchor
    tf.margin_left = tf.margin_right = Inches(0.06)
    tf.margin_top = tf.margin_bottom = Inches(0.02)
    return tf


def para(tf, text, size=17, bold=False, color=GREY, level=0, first=False,
         font=EA, space_before=5, align=None):
    p = tf.paragraphs[0] if first else tf.add_paragraph()
    p.level = level
    p.space_before = Pt(space_before)
    if align is not None:
        p.alignment = align
    style_run(p.add_run(), text, size, bold, color, font)
    return p


def header(slide, title, sub=None):
    bar = slide.shapes.add_shape(MSO_SHAPE.RECTANGLE, 0, 0, SLIDE_W, Inches(0.14))
    bar.fill.solid()
    bar.fill.fore_color.rgb = BLUE
    bar.line.fill.background()
    bar.shadow.inherit = False

    page = len(SLIDES)          # 页号自动取当前页（封面算第 1 页），避免手写序号与页码脱节
    tf = textbox(slide, 0.6, 0.32, 12.2, 0.75)
    para(tf, f"{page}   {title}", size=26, bold=True, color=NAVY, first=True)
    if sub:
        tf2 = textbox(slide, 0.63, 1.02, 12.2, 0.45)
        para(tf2, sub, size=14, color=GREY_L, first=True)


def bullets(slide, items, top=1.6, left=0.7, width=12.0, height=5.2, size=17):
    tf = textbox(slide, left, top, width, height)
    for i, item in enumerate(items):
        if isinstance(item, tuple):
            text, level = item
        else:
            text, level = item, 0
        color = NAVY if level == 0 else GREY
        para(tf, text, size=size if level == 0 else size - 2, bold=(level == 0),
             color=color, level=level, first=(i == 0),
             space_before=4 if i == 0 else 9)


def code(slide, text, x=0.7, y=1.6, w=12.0, h=5.0, size=13):
    box = slide.shapes.add_shape(MSO_SHAPE.ROUNDED_RECTANGLE, Inches(x), Inches(y),
                                 Inches(w), Inches(h))
    box.fill.solid()
    box.fill.fore_color.rgb = CODE_BG
    box.line.color.rgb = LINE
    box.shadow.inherit = False
    tf = textbox(slide, x + 0.18, y + 0.1, w - 0.36, h - 0.2, anchor=MSO_ANCHOR.TOP)
    lines = text.strip("\n").split("\n")
    # 按可用高度自动缩放字号，避免代码溢出到页脚（每行约占 1.2 倍字号的高度）
    fit = h * 60.0 / max(1, len(lines))
    size = max(8.0, min(size, fit))
    for i, line in enumerate(lines):
        color = RGBColor(0x6B, 0x77, 0x85) if line.strip().startswith("//") else RGBColor(0x1F, 0x2A, 0x37)
        para(tf, line if line.strip() else " ", size=size, color=color, font=MONO,
             first=(i == 0), space_before=1)


def note(slide, text, y=6.55, color=ORANGE, x=0.7, w=12.0, size=13, h=0.6):
    tf = textbox(slide, x, y, w, h)
    para(tf, text, size=size, bold=False, color=color, first=True)


def table(slide, headers, rows, x=0.7, y=1.7, w=12.0, size=12, row_h=0.42, header_h=0.45):
    shape = slide.shapes.add_table(len(rows) + 1, len(headers), Inches(x), Inches(y),
                                   Inches(w), Inches(header_h + row_h * len(rows)))
    tbl = shape.table
    tbl.rows[0].height = Inches(header_h)
    for r in range(1, len(rows) + 1):
        tbl.rows[r].height = Inches(row_h)

    for c, text in enumerate(headers):
        cell = tbl.cell(0, c)
        cell.fill.solid()
        cell.fill.fore_color.rgb = BLUE
        cell.margin_left = cell.margin_right = Inches(0.08)
        tf = cell.text_frame
        tf.word_wrap = True
        para(tf, text, size=size, bold=True, color=WHITE, first=True, align=PP_ALIGN.CENTER)

    for r, row in enumerate(rows, start=1):
        for c, text in enumerate(row):
            cell = tbl.cell(r, c)
            cell.fill.solid()
            cell.fill.fore_color.rgb = WHITE if r % 2 else BLUE_L
            cell.margin_left = cell.margin_right = Inches(0.08)
            cell.vertical_anchor = MSO_ANCHOR.MIDDLE
            tf = cell.text_frame
            tf.word_wrap = True
            color = GREEN if text.startswith("✅") else (RED if text.startswith("❌") else GREY)
            para(tf, text, size=size, color=color, first=True)
    return tbl


def rbox(slide, x, y, w, h, text, fill, text_color=WHITE, size=13, bold=True,
         shape=MSO_SHAPE.ROUNDED_RECTANGLE, line=None):
    s = slide.shapes.add_shape(shape, Inches(x), Inches(y), Inches(w), Inches(h))
    s.fill.solid()
    s.fill.fore_color.rgb = fill
    if line is None:
        s.line.fill.background()
    else:
        s.line.color.rgb = line
        s.line.width = Pt(1)
    s.shadow.inherit = False
    tf = s.text_frame
    tf.word_wrap = True
    tf.vertical_anchor = MSO_ANCHOR.MIDDLE
    tf.margin_left = tf.margin_right = Inches(0.06)
    for i, line_text in enumerate(text.split("\n")):
        p = tf.paragraphs[0] if i == 0 else tf.add_paragraph()
        p.alignment = PP_ALIGN.CENTER
        style_run(p.add_run(), line_text, size if i == 0 else size - 2, bold if i == 0 else False,
                  text_color, EA)
    return s


def label(slide, x, y, w, text, size=12, color=GREY, align=PP_ALIGN.LEFT, h=0.3):
    tf = textbox(slide, x, y, w, h)
    para(tf, text, size=size, color=color, first=True, align=align)


def arrow(slide, x1, y1, x2, y2, color=BLUE, width=1.5):
    conn = slide.shapes.add_connector(MSO_CONNECTOR.STRAIGHT, Inches(x1), Inches(y1),
                                      Inches(x2), Inches(y2))
    conn.line.color.rgb = color
    conn.line.width = Pt(width)
    ln = conn.line._get_or_add_ln()
    tail = ln.makeelement(qn("a:tailEnd"), {"type": "triangle", "w": "med", "len": "med"})
    ln.append(tail)
    return conn


# ---------------------------------------------------------------- 各页
def slide_cover(prs):
    slide = blank(prs)
    bg = slide.shapes.add_shape(MSO_SHAPE.RECTANGLE, 0, 0, SLIDE_W, SLIDE_H)
    bg.fill.solid()
    bg.fill.fore_color.rgb = NAVY
    bg.line.fill.background()
    bg.shadow.inherit = False

    accent = slide.shapes.add_shape(MSO_SHAPE.RECTANGLE, Inches(0.9), Inches(2.5), Inches(1.6), Inches(0.1))
    accent.fill.solid()
    accent.fill.fore_color.rgb = ORANGE
    accent.line.fill.background()
    accent.shadow.inherit = False

    tf = textbox(slide, 0.9, 2.75, 11.5, 1.4)
    para(tf, "qtlog 新人教程", size=52, bold=True, color=WHITE, first=True)

    tf2 = textbox(slide, 0.95, 4.15, 11.5, 1.6)
    para(tf2, "Qt6 + spdlog 的多窗口日志系统", size=22, color=RGBColor(0xBF, 0xD3, 0xEA), first=True)
    para(tf2, "多窗口各写各的 · 总窗口汇总 · 按级别着色 · 实时落盘 · 崩溃不丢日志",
         size=16, color=RGBColor(0x8F, 0xA8, 0xC6), space_before=10)
    para(tf2, "适用对象：第一次接触本库的开发同学", size=14, color=RGBColor(0x76, 0x8F, 0xAD), space_before=10)


def slide_toc(prs):
    slide = blank(prs)
    header(slide, "目录", "建议按顺序看；已经熟悉的部分可以直接跳到第 12 页（落盘与性能）")
    left = [
        "为什么需要它  ·····················  P3",
        "核心思想：一条日志的五个落点 ····· P4",
        "三个核心概念 + 架构图 ············ P5",
        "数据流原理：广播 vs 专属 ········· P6",
        "5 分钟上手 ······················· P7",
        "有界面的完整用法 ················· P8",
        "不需要窗口的用法 ················· P9",
        "日志级别：两级过滤 ··············· P10",
    ]
    right = [
        "级别的颜色对照 ··················· P11",
        "落盘策略：先理解 flush 到哪一层 · P12",
        "四种落盘方式与实测吞吐 ··········· P13",
        "崩溃不丢日志（崩溃兜底） ········· P14",
        "日志文件：日期命名 / 滚动 / 续写 · P15",
        "控制台输出 ······················· P16",
        "跨线程安全与生命周期 ············· P17",
        "集成到自己的项目 ················· P18 - 19",
        "静态库 vs 动态库（多 DLL） ······· P20",
        "性能与选型建议（视觉检测） ······· P21",
        "自检工具箱 / FAQ ················· P22",
    ]
    tf = textbox(slide, 0.8, 1.65, 6.0, 5.0)
    for i, t in enumerate(left):
        para(tf, t, size=15, color=NAVY, first=(i == 0), space_before=11)
    tf2 = textbox(slide, 7.0, 1.65, 5.8, 5.0)
    for i, t in enumerate(right):
        para(tf2, t, size=15, color=NAVY, first=(i == 0), space_before=8)


def slide_pain(prs):
    slide = blank(prs)
    header(slide, "为什么需要它", "直接用 printf / 裸 spdlog 写日志，在“多窗口软件”里会踩这些坑")
    table(slide,
          ["常见做法", "遇到的问题"],
          [["每个窗口自己 printf 到控制台",
            "日志混在一起，分不清是哪个窗口/模块打的"],
           ["每个窗口自己写一个文件",
            "没有一个“总视图”能同时看到全部；排查跨模块问题时来回切文件"],
           ["日志写进界面控件",
            "高频日志把 UI 刷爆、界面卡死；每帧几十条时尤其明显"],
           ["崩溃时日志没了",
            "缓冲没落盘，程序一崩最后一段线索全丢"],
           ["日志文件无限增长",
            "跑一天几十 GB，还得手动清理"],
           ["日志格式/级别各行其是",
            "有的带时间戳有的不带，级别含义还不同意"]],
          y=1.75, row_h=0.62, size=13)
    note(slide, "qtlog 的目标：把这些事一次性做对，业务代码只写一行 wlog.info(\"…\")。", y=6.5)


def slide_core_idea(prs):
    slide = blank(prs)
    header(slide, "核心思想：一条日志，五个落点",
           "业务代码只管“打日志”，往哪里去由中枢（LogHub）决定")
    table(slide,
          ["日志通道", "写法", "本窗口视图", "本窗口文件", "总日志窗口", "总文件", "控制台"],
          [["广播日志", "wlog.info(...)", "✅", "✅ W1_<日期>.log", "✅ 带 [W1] 来源", "✅ ALL_<日期>.log", "✅ 若开关打开"],
           ["专属日志", "wlog.local().info(...)", "✅ 标记 (private)", "✅ W1_<日期>.log", "❌", "❌", "✅ 若开关打开"],
           ["总日志通道", "hub.allLogger().info(...)", "✅", "✅ ALL_<日期>.log", "✅ 只出现一次", "✅", "✅ 若开关打开"]],
          y=1.8, row_h=0.72, size=12.5)
    bullets(slide, [
        "“窗口”在库里是逻辑概念：可以真的是界面窗口，也可以是相机线程、算法模块、后台服务",
        "总日志窗口/总文件是汇总视图；“专属日志”用来放只属于自己模块的细节，不污染总日志",
        "视图里每条日志自动标注来源 [W1]，不用调用方自己拼前缀",
    ], top=4.5, size=15)


def slide_concepts(prs):
    slide = blank(prs)
    header(slide, "三个核心概念 + 架构图", "记住这三个类，就掌握了整套 API")

    rbox(slide, 0.7, 1.7, 3.6, 1.05, "LogHub  日志中枢（单例）\n创建/销毁窗口日志、总日志、级别、控制台开关", BLUE, size=13)
    rbox(slide, 0.7, 2.95, 3.6, 1.05, "WindowLogger  日志句柄（值语义）\nwlog.info(...) / wlog.local().info(...)", GREEN, size=13)
    rbox(slide, 0.7, 4.2, 3.6, 1.05, "LogWindow  日志视图控件\n可直接放进 MDI/Dock/任何布局", ORANGE, size=13)
    rbox(slide, 0.7, 5.45, 3.6, 0.9, "LogConfig  配置结构体\n目录、级别、滚动、flush、异步…", NAVY, size=13)

    label(slide, 4.6, 1.6, 8.0, "一条广播日志的流向：", size=14, color=NAVY)
    rbox(slide, 4.6, 2.0, 2.5, 0.75, "WindowLogger\n(窗口 W1)", GREEN, size=12.5)
    sinks = [
        ("W1 的日志视图", BLUE_L, NAVY),
        ("W1_<日期>.log", BLUE_L, NAVY),
        ("总日志视图", BLUE_L, NAVY),
        ("ALL_<日期>.log", BLUE_L, NAVY),
        ("控制台", BLUE_L, NAVY),
    ]
    y = 2.05
    for text, fill, tc in sinks:
        rbox(slide, 8.2, y, 3.4, 0.5, text, fill, tc, size=12, shape=MSO_SHAPE.ROUNDED_RECTANGLE, line=LINE)
        arrow(slide, 7.1, 2.38, 8.2, y + 0.25)
        y += 0.62
    label(slide, 4.6, 3.1, 3.4, "专属日志（wlog.local()）\n只走前两个落点", size=12, color=ORANGE)


def slide_flow(prs):
    slide = blank(prs)
    header(slide, "数据流原理：广播 vs 专属", "同一个窗口的两条 logger，sink 组合不同")
    label(slide, 0.7, 1.55, 12.0, "广播 logger（名字 = 窗口 id）", size=14, color=NAVY)
    xs = 0.7
    for text in ["本窗口文件\nW1_<日期>.log", "本窗口视图\nLogWindow", "总文件\nALL_<日期>.log", "总视图\nLogWindow", "控制台\nConsoleSink"]:
        rbox(slide, xs, 1.95, 2.3, 0.8, text, BLUE_L, NAVY, size=11.5, line=LINE)
        xs += 2.42
    label(slide, 0.7, 2.95, 12.0, "专属 logger（名字 = <窗口id>.local）", size=14, color=ORANGE)
    xs = 0.7
    for text in ["本窗口文件", "本窗口视图"]:
        rbox(slide, xs, 3.35, 2.3, 0.8, text, ORANGE_L, ORANGE, size=11.5, line=LINE)
        xs += 2.42
    rbox(slide, 5.6, 3.35, 2.3, 0.8, "（不进总日志）", RGBColor(0xF2, 0xF2, 0xF2), GREY_L, size=11.5, line=LINE)

    bullets(slide, [
        "底层是 spdlog 的 logger + sink：一个 logger 挂多个 sink，每条日志按顺序写给每个 sink",
        "公开头文件里不出现 spdlog —— 业务代码只 include <qtlog/qtlog.h>，看不到也不需要懂 spdlog",
        "总文件/总视图的 sink 在所有窗口之间共享，由 spdlog 自身的锁保证并发写不串行错乱",
    ], top=4.5, size=15)


def slide_quickstart(prs):
    slide = blank(prs)
    header(slide, "5 分钟上手", "三步：初始化 → 建视图 → 拿句柄写日志")
    code(slide, """
#include <qtlog/qtlog.h>

qtlog::LogConfig config;
config.directory = "D:/logs";                 // 默认 <exe目录>/logs
config.viewLevel = qtlog::LogLevel::Info;     // 界面只看 info 以上

qtlog::LogHub &hub = qtlog::LogHub::instance();
hub.configure(config);
hub.initialize();                             // 可省略：首次使用会自动初始化
hub.installCrashHandler();                    // 崩溃时尽量不丢日志

qtlog::LogWindow *allView = hub.createAllLogWindow();   // 总日志视图
qtlog::LogWindow *w1View  = hub.createLogWindow();      // 本窗口视图
auto wlog = hub.createWindowLogger("W1", w1View);       // 登记这个窗口的通道

wlog.info("采集线程启动");              // 广播：本窗口 + 总窗口 + W1.log + ALL.log
wlog.warn("曝光时间偏长");              // 广播：警告
wlog.local().info("标定参数已加载");     // 专属：只进本窗口视图 + W1.log
""", h=5.05, size=13.5)


def slide_full_ui(prs):
    slide = blank(prs)
    header(slide, "有界面的完整用法", "以“每个业务窗口一个 MDI 子窗口”为例")
    code(slide, """
// 业务窗口里：视图 + 日志句柄
class ChildWindow : public QWidget {
public:
    explicit ChildWindow(const QString &id, QWidget *parent = nullptr) : QWidget(parent)
    {
        logView_ = qtlog::LogHub::instance().createLogWindow(this);      // 视图自带工具栏
        logger_  = qtlog::LogHub::instance().createWindowLogger(id, logView_);
        logger_.info("窗口创建完成");                                     // 广播
        logger_.local().info("只在本窗口显示的信息");                       // 专属
    }
    ~ChildWindow() override {
        qtlog::LogHub::instance().destroyWindowLogger(id_);              // 注销 + 释放文件
    }
private:
    qtlog::LogWindow *logView_ = nullptr;
    qtlog::WindowLogger logger_;
};

// 主窗口里：总日志视图（任何 QWidget 位置都行，MDI / Dock / 独立窗口）
qtlog::LogWindow *allView = hub.createAllLogWindow();
mdiArea->addSubWindow(allView);

// 视图自带的工具栏：级别过滤 / 暂停 / 自动滚动 / 清空 / 另存为
allView->setMaxMessages(5000);        // 超过就丢弃最旧的（也可 <=0 表示不限）
allView->setTimestampFormat("HH:mm:ss.zzz");
""", h=5.05, size=12)


def slide_headless(prs):
    slide = blank(prs)
    header(slide, "不需要窗口的用法", "后台服务 / 算法进程 / 单元测试：一个窗口都不建也能写日志")
    code(slide, """
auto &hub = qtlog::LogHub::instance();
hub.configure(config);              // 连 initialize() 都可以不调

// ① 全局通道：写总文件 ALL_<日期>.log（+控制台，如果开着）
hub.allLogger().info("服务启动");

// ② 需要区分来源时，登记“逻辑窗口”，视图参数传 nullptr（只落盘、不显示）
auto camera = hub.createWindowLogger("Camera1", nullptr);
camera.info("采集线程启动");         // -> ALL 文件 + Camera1_<日期>.log
camera.local().info("曝光参数 ...");  // -> 只进 Camera1_<日期>.log

// ③ 后台线程照样能写（跨线程是库内部处理好的）
std::thread([camera] {
    for (int i = 0; i < 5; ++i) camera.info(QStringLiteral("frame %1").arg(i));
}).join();
""", h=4.0, size=13)
    bullets(slide, [
        "没有视图时，库内部不构造界面消息、也不发信号（QtLogSink 置为 inactive），纯后台没有 UI 开销",
        "事后想加界面：hub.setAllLogWindow(view) / hub.setWindowView(\"Camera1\", view) 随时补上",
        "只想要界面不落盘：把 LogConfig::fileLevel 设为 LogLevel::Off",
    ], top=5.75, size=13, height=1.2)


def slide_levels(prs):
    slide = blank(prs)
    header(slide, "日志级别：两级过滤 + 视图显示过滤",
           "“日志为什么没出来”90% 是这三层里的某一层挡掉了")
    table(slide,
          ["层级", "设置位置", "作用"],
          [["logger 总闸", "LogConfig::level / hub.setLevel()", "低于它的日志，任何通道都拿不到"],
           ["通道级（各自独立）", "fileLevel / viewLevel / consoleLevel\nhub.setFileLevel() / setViewLevel() / setConsoleLevel()",
            "落盘、界面、控制台分别过滤"],
           ["视图显示过滤", "LogWindow::setMinLevel()\nhub.setViewMinLevel()",
            "日志已经送到界面，只是不显示（内存里还留着，可随时切回来看）"]],
          y=1.8, row_h=0.95, size=12.5)

    label(slide, 0.7, 5.2, 12.0, "典型配置：文件全记、界面只看 info 以上、控制台只看 error", size=14, color=NAVY)
    code(slide, """
config.level        = qtlog::LogLevel::Trace;   // 总闸不限
config.fileLevel    = qtlog::LogLevel::Trace;   // 文件全记
config.viewLevel    = qtlog::LogLevel::Info;    // debug/trace 不投递给界面（省 UI 开销）
config.consoleLevel = qtlog::LogLevel::Error;   // 控制台只看 error
""", x=0.7, y=5.55, w=12.0, h=1.4, size=12.5)


def slide_colors(prs):
    slide = blank(prs)
    header(slide, "级别的颜色对照", "颜色只作用于界面与控制台，日志文件里始终是纯文本")
    rows = [
        ["TRACE", "灰  #9E9E9E", "最细的跟踪信息：函数进出、循环细节"],
        ["DEBUG", "青  #007F7F", "调试信息：参数、中间结果"],
        ["INFO", "主题文本色", "正常业务事件（默认级别）"],
        ["WARN", "橙  #B06A00", "可恢复的异常：重试、超时、参数偏界"],
        ["ERROR", "红  #C0392B", "功能失败：需要人介入"],
        ["CRITICAL", "红  #D02020", "致命：进程即将退出 / 数据可能损坏"],
    ]
    table(slide, ["级别", "界面颜色", "典型用途"], rows, y=1.75, row_h=0.52, size=13)
    bullets(slide, [
        "视图里的每一行都会带上 [来源窗口] 前缀，例如 [W1]，总日志窗口因此能分清是谁打的",
        "专属日志额外带 (private) 标记，一眼看出它不会进总日志",
        "想自定义颜色：view->setLevelColor(LogLevel::Warn, QColor(255, 128, 0))",
        "控制台颜色由 LogConfig::colorizeConsole 控制；控制台用 WriteConsoleW(UTF-16)，中文不乱码",
    ], top=5.5, size=13, height=1.5)


def slide_flush_principle(prs):
    slide = blank(prs)
    header(slide, "落盘策略：先理解 flush 到哪一层",
           "“日志丢不丢”取决于数据停在哪儿，而不是取决于库的“性能开关”")
    table(slide,
          ["数据在哪", "进程崩溃（闪退/访问冲突）", "断电 / 蓝屏", "怎么到达这一层"],
          [["应用缓冲（CRT / ostream）", "❌ 丢", "❌ 丢", "默认情况"],
           ["已 flush 到操作系统", "✅ 不丢（内核接管落盘）", "❌ 丢", "本库每条日志默认都做"],
           ["已 fsync 到磁盘", "✅ 不丢", "✅ 不丢", "需要 fsync，性能代价 10~100 倍"]],
          y=1.8, row_h=0.72, size=13)
    bullets(slide, [
        "结论①：想“进程崩溃不丢”，只要 flush 到操作系统就够 —— 这也是本库的默认行为",
        "结论②：异步写入（内存队列）在崩溃时会丢掉队列里还没写出去的部分，队列越深丢得越多",
        "结论③：fsync 只解决断电，工业软件一般不值得付这个代价",
    ], top=4.6, size=15)


def slide_flush_modes(prs):
    slide = blank(prs)
    header(slide, "四种落盘方式与实测吞吐",
           "Release / MSVC 19.51 / 4 线程 x 4 窗口 / SSD / 单条约 190 字节")
    table(slide,
          ["落盘方式", "配置", "吞吐", "每行", "崩溃时"],
          [["同步 + 每条 flush（默认，推荐）", "asyncLogging=false, flushEachMessage=true", "约 8.1 万行/秒", "12.3 us", "✅ 不丢"],
           ["同步 + 周期 flush 1s", "flushEachMessage=false, flushIntervalSeconds=1", "97.6 万行/秒", "1.0 us", "⚠️ 最多丢 1 秒"],
           ["异步 + 每条 flush 请求", "asyncLogging=true, asyncThreads=2", "10.9 万行/秒", "9.2 us", "⚠️ 丢队列内"],
           ["异步 + 周期 flush 1s", "asyncLogging=true, flushIntervalSeconds=1", "70.8 万行/秒", "1.4 us", "❌ 丢队列内"]],
          y=1.75, row_h=0.6, size=12.5)
    bullets(slide, [
        "视觉检测软件典型日志量是几十~几百行/秒，同步每条 flush 只用掉上限的约 1% —— “不丢日志”完全付得起",
        "异步在这里既没快多少（每条 flush 请求照样要排队），又会在崩溃时丢日志，不划算",
        "真的撑不住时的正确顺序：先提高 fileLevel 挡掉 trace/debug → 再考虑日志单独放一块盘",
    ], top=4.78, size=14, height=2.0)


def slide_crash(prs):
    slide = blank(prs)
    header(slide, "崩溃不丢日志（崩溃兜底）", "一行代码安装；崩溃时刷盘 + 写入 !!! CRASH 标记")
    code(slide, """
qtlog::LogHub::instance().installCrashHandler();   // 建议在 initialize() 之后立刻调用

// 原理：Windows 下 SetUnhandledExceptionFilter + std::set_terminate
//   * 未处理异常 / 未捕获的 C++ 异常发生时，先把各窗口日志 flush 出去
//   * 再写一条 critical：!!! CRASH: unhandled exception (访问冲突/异常)
//   * 内部用 tryLock(80ms)：拿不到锁就立刻放弃，绝不会把进程卡死（否则会干扰 WER 生成 dump）
""", y=1.6, h=2.2, size=12.5)
    label(slide, 0.7, 3.95, 12.0, "实测（demo 的 --crash-test 故意触发访问冲突）", size=14, color=NAVY)
    code(slide, """
退出码 0xC0000005

ALL_<日期>.log:
[..] [info]     [CrashTest] crash-test line 0
[..] [info]     [CrashTest] crash-test line 4
[..] [critical] [ALL]        intentional crash right after this line
[..] [critical] [ALL]        !!! CRASH: unhandled exception (访问冲突/异常)
[..] [critical] [CrashTest]  !!! CRASH: unhandled exception (访问冲突/异常)
""", y=4.35, h=1.95, size=12.5)
    note(slide, "自己也可以在任意 crash handler 里调用 hub.flushOnCrash(\"原因\")。", y=6.45)


def slide_files(prs):
    slide = blank(prs)
    header(slide, "日志文件：日期命名 / 滚动 / 续写", "文件不会越滚越大，也不会每次启动被清空")
    rbox(slide, 0.7, 1.75, 3.6, 0.75, "W1_2026-10-16.log\n（当前文件）", BLUE_L, NAVY, size=12.5, line=LINE)
    arrow(slide, 4.35, 2.12, 4.95, 2.12)
    rbox(slide, 5.0, 1.75, 3.6, 0.75, "W1_2026-10-16.1.log\n（最近一次滚动）", BLUE_L, NAVY, size=12.5, line=LINE)
    arrow(slide, 8.65, 2.12, 9.25, 2.12)
    rbox(slide, 9.3, 1.75, 3.3, 0.75, "W1_2026-10-16.2.log\n（更旧）", RGBColor(0xF2, 0xF2, 0xF2), GREY, size=12.5, line=LINE)

    table(slide,
          ["行为", "默认", "说明"],
          [["续写", "truncateOnStart = false", "同一天的日志接着写；显式设 true（或 --truncate）才清空"],
           ["文件名带日期", "dateInFileName = true", "<窗口id>_yyyy-MM-dd.log，跨天自动切到新日期的文件"],
           ["按大小滚动", "maxFileSize = 8MB", "超过就滚成 .1，历史依次后移（数字越小越新）"],
           ["按行数滚动", "maxFileLines = 0（不限）", "按“条”统计，适合用行数控制体积"],
           ["保留历史个数", "maxHistoryFiles = 5", "0 表示不留历史"],
           ["文件被占用时", "自动降级", "rename 失败不会清空文件，改为继续追加并停止反复重试"]],
          y=2.75, row_h=0.5, size=12)
    note(slide, "窗口 id 里的非法文件名字符（\\ / : * ? \" < > | 与空格）会被替换成 _。", y=6.35)


def slide_console(prs):
    slide = blank(prs)
    header(slide, "控制台输出", "GUI 程序默认没有控制台，开关可以运行时切换")
    bullets(slide, [
        "打开时：如果没有控制台，就 AllocConsole 动态创建一个（标题 qtlog console）；关闭时 FreeConsole 释放",
        "进程本来就有控制台（命令行启动 / VS 调试）：只做显示，不接管、不关闭它 —— 不会把别人的终端关掉",
        "实现方式：常驻一个 ConsoleSink，开关只改它自己的状态，不动态增删 logger 的 sink 列表（因此没有切换竞态）",
        "中文用 WriteConsoleW（UTF-16）输出，不乱码；若 stdout 被重定向到文件/管道，则用 WriteFile 直接写",
    ], top=1.65, size=15.5, height=2.6)
    code(slide, """
// 启动时打开：LogConfig::consoleEnabled = true;  或命令行 --console
// 运行时切换（demo 菜单“日志 -> 输出到控制台”，快捷键 Ctrl+K）：
qtlog::LogHub::instance().setConsoleEnabled(true);   // 弹/开控制台
bool on = qtlog::LogHub::instance().isConsoleEnabled();
bool attached = qtlog::LogHub::instance().isConsoleAttached();   // 当前是否已有控制台

// 控制台只看错误（其它级别不写控制台）：
config.consoleLevel = qtlog::LogLevel::Error;

// 重定向也支持：qtlog_demo.exe --console > out.txt
""", y=4.35, h=2.05, size=12.5)


def slide_threads(prs):
    slide = blank(prs)
    header(slide, "跨线程安全与生命周期", "业务线程随便写日志，渲染永远发生在 GUI 线程")
    rbox(slide, 0.9, 1.8, 2.6, 0.8, "工作线程\ncamera.info(...)", GREEN, size=12.5)
    arrow(slide, 3.55, 2.2, 4.75, 2.2)
    rbox(slide, 4.8, 1.8, 2.9, 0.8, "QtLogSink\n只 emit 信号，不碰控件", BLUE, size=12.5)
    arrow(slide, 7.75, 2.2, 8.95, 2.2)
    rbox(slide, 9.0, 1.8, 3.4, 0.8, "GUI 线程\nLogWindow 渲染", ORANGE, size=12.5)
    label(slide, 4.8, 2.65, 5.0, "Qt 队列连接（QueuedConnection）自动完成跨线程投递", size=12, color=GREY_L)

    bullets(slide, [
        "WindowLogger 是值语义（内部 shared_ptr）：可以拷贝、可以存进 static 变量、可以跨线程传递",
        "窗口管理类接口（createWindowLogger / setAllLogWindow / setLevel / setConsoleEnabled）请在 GUI 线程调用",
        "窗口关闭 → destroyWindowLogger() → 文件句柄释放（其它程序可以独占打开该日志文件）；",
        "  但已发出的 WindowLogger 句柄仍可用（拷贝安全），直到最后一个句柄析构才真正释放",
        "LogHub 是“永不析构”的单例：避免静态析构顺序问题；不调用 shutdown() 也不会崩溃（日志已逐条落盘）",
    ], top=3.2, size=14.5, height=3.3)


def slide_integrate1(prs):
    slide = blank(prs)
    header(slide, "集成到自己的项目（1/2）", "CMake 两种方式；公共头只依赖 Qt，不需要 include spdlog")
    label(slide, 0.7, 1.55, 12.0, "方式一：add_subdirectory（推荐，最省事）", size=15, color=NAVY)
    code(slide, """
add_subdirectory(path/to/qtlog)          # 或把 qtlog/ 目录拷进你的仓库
target_link_libraries(your_app PRIVATE qtlog::qtlog)

# spdlog 的解析顺序：find_package(spdlog CONFIG) -> 找不到就用源码
#   cmake -S . -B build -DQTLOG_SPDLOG_DIR=D:/projects/spdlog-1.17.0
# 需要多 DLL 共用一个日志中枢时加：
#   -DQTLOG_BUILD_SHARED=ON
""", y=1.95, h=2.0, size=12.5)

    label(slide, 0.7, 4.1, 12.0, "方式二：install 后 find_package", size=15, color=NAVY)
    code(slide, """
& $cmake -S qtlog -B build-qtlog -G "Visual Studio 18 2026" -A x64 `
    -DCMAKE_PREFIX_PATH='C:/Qt/6.11.1/msvc2022_64' `
    -Dspdlog_DIR='<spdlog前缀>/lib/cmake/spdlog' `
    -DQTLOG_INSTALL=ON -DCMAKE_INSTALL_PREFIX='C:/libs/qtlog'
& $cmake --build build-qtlog --config Release --target INSTALL

# 下游工程：
find_package(qtlog CONFIG REQUIRED)
target_link_libraries(your_app PRIVATE qtlog::qtlog)
""", y=4.5, h=2.1, size=12)


def slide_integrate2(prs):
    slide = blank(prs)
    header(slide, "集成到自己的项目（2/2）", "手写 VS 工程：要链接 spdlog、Debug 带 d、编译选项别漏")
    table(slide,
          ["配置", "qtlog", "spdlog", "Qt 模块", "运行库"],
          [["Debug", "qtlogd.lib", "spdlogd.lib", "Qt6Widgetsd.lib / Qt6Guid.lib / Qt6Cored.lib", "/MDd"],
           ["Release", "qtlog.lib", "spdlog.lib", "Qt6Widgets.lib / Qt6Gui.lib / Qt6Core.lib", "/MD"]],
          y=1.6, row_h=0.55, size=12)
    bullets(slide, [
        "要不要链接 spdlog？源码层面不用（公共头里没有任何 spdlog 头）；用 CMake 不用管；",
        "手写工程则必须链接它 —— 实测只链 qtlogd.lib 会报 34 个未解析符号，全部来自 spdlog",
        "Debug 必须配 Debug、Release 必须配 Release，混用会直接 LNK2038（RuntimeLibrary / _ITERATOR_DEBUG_LEVEL）",
        "编译选项要有 /std:c++20 /Zc:__cplusplus /utf-8（少了 /Zc:__cplusplus 时 Qt 头会直接 #error）",
        "用动态库模式时：链接的是导入库 qtlogd.lib，运行时把 qtlogd.dll 放到 exe 旁，且不用再链 spdlogd.lib",
    ], top=3.35, size=14, height=3.4)


def slide_static_vs_shared(prs):
    slide = blank(prs)
    header(slide, "静态库 vs 动态库（多 DLL 场景）",
           "结论：只要有第二个 DLL/EXE 要用它，就必须 -DQTLOG_BUILD_SHARED=ON")
    table(slide,
          ["观测点", "静态库", "动态库（qtlogd.dll）"],
          [["主程序看到的已登记窗口", "MainExe（只有 1 个）", "MainExe, PluginA, PluginB（3 个）"],
           ["插件日志落在哪", "插件那份 LogHub 用默认目录，日志跑到别的目录", "与主程序同一目录、同一个 ALL_<日期>.log"],
           ["总日志窗口", "收不到插件日志", "三个模块的日志都在，顺序完整"],
           ["文件滚动", "多个模块持有同名文件句柄，rename 失败", "单一写入者，ALL.log + ALL.1.log 正常滚动"],
           ["级别/控制台/崩溃兜底", "各管各的", "全局统一"]],
          y=1.8, row_h=0.62, size=12.5)
    bullets(slide, [
        "原因：LogHub 是单例；静态库会把库代码和数据分别链进 exe 与每个 DLL，于是每个模块各有一份 LogHub",
        "复现：本仓库 samples/multidll（exe + 2 个插件 DLL），切换开关各跑一次，看 multidll-result.txt 的 registeredWindows",
        "静态库适用：只有一个模块用日志；动态库适用：插件架构、多个 DLL 共用一个日志中枢",
    ], top=5.5, size=14, height=1.9)


def slide_perf(prs):
    slide = blank(prs)
    header(slide, "性能与选型建议（视觉检测场景）", "把“该记什么”交给级别去控制，而不是靠关掉 flush")
    code(slide, """
qtlog::LogConfig config;
config.directory        = "D:/vision/logs";        // 独立盘更稳（别和图像写入抢）
config.asyncLogging     = false;                   // (1) 同步写入 -> 进程崩溃不丢日志
config.flushEachMessage = true;                    // (2) 每条落盘（默认）
config.fileLevel        = qtlog::LogLevel::Trace;  // 关键数据全记
config.viewLevel        = qtlog::LogLevel::Info;   // (3) 界面别被 debug/trace 刷爆（实时性关键）
config.consoleLevel     = qtlog::LogLevel::Warn;   // 控制台只看问题
config.maxFileSize      = 64 * 1024 * 1024;
config.maxHistoryFiles  = 20;                      // 按天 + 上限滚动，便于追溯
hub.configure(config);
hub.initialize();
hub.installCrashHandler();                         // (4) 崩溃兜底
""", y=1.6, h=3.5, size=12)
    bullets(slide, [
        "日志量到 10 万行/秒以上：先提高 fileLevel 挡掉 trace/debug；仍不够再把高体积调试细节单独走异步",
        "多进程（相机进程 / 算法进程）：各自用不同目录，或目录里带 pid（config.directory += \"_\" + pid）",
        "想知道自己机器上的真实数字：跑 demo 的 --bench（结果写 bench-result.txt）",
    ], top=5.25, size=14, height=2.0)


def slide_tools(prs):
    slide = blank(prs)
    header(slide, "自检工具箱 / FAQ", "上线前用这几条命令自查；排障先看常见原因")
    table(slide,
          ["命令", "作用"],
          [["--selftest <秒>", "无人值守自检：建窗口、打标记日志、关一个窗口，产出 selftest-views.txt / allview.html"],
           ["--headless", "零窗口模式：验证“不建窗口也能写日志”"],
           ["--bench <每线程条数> --bench-threads 4", "吞吐压测，结果写 bench-result.txt（含 us/行、字节/行）"],
           ["--crash-test", "故意崩溃，验证崩溃兜底（退出码 0xC0000005，但日志与 !!! CRASH 标记齐全）"],
           ["--console / --no-auto-log / --file-level …", "控制台开关、关掉自动测试日志、设置各级别"]],
          y=1.6, row_h=0.55, size=12.5)

    label(slide, 0.7, 4.95, 12.0, "FAQ：日志没出现？按顺序查", size=15, color=NAVY)
    bullets(slide, [
        "① logger 总闸（level）→ ② 通道级别（fileLevel/viewLevel/consoleLevel）→ ③ 视图显示过滤（setMinLevel）",
        "专属日志本来就不进总窗口/总文件 —— 这是设计如此；要进总日志就用广播通道",
        "多个 DLL 时日志“看不见/跑丢”：多半是把库编成了静态库（见 P20）",
        "日志文件被清空/写乱：不要多个模块/进程写同一套日志目录",
        "中文乱码：文件是 UTF-8（用支持 UTF-8 的编辑器打开）；控制台走 UTF-16 不会乱码",
    ], top=5.35, size=13, height=1.6)


def slide_end(prs):
    slide = blank(prs)
    bg = slide.shapes.add_shape(MSO_SHAPE.RECTANGLE, 0, 0, SLIDE_W, SLIDE_H)
    bg.fill.solid()
    bg.fill.fore_color.rgb = NAVY
    bg.line.fill.background()
    bg.shadow.inherit = False

    tf = textbox(slide, 0.9, 2.4, 11.5, 1.2)
    para(tf, "从哪里继续看", size=40, bold=True, color=WHITE, first=True)

    tf2 = textbox(slide, 0.95, 3.7, 11.5, 3.0)
    para(tf2, "README.md —— 行为矩阵、完整 API、集成方式、实测数据（最全）", size=17,
         color=RGBColor(0xBF, 0xD3, 0xEA), first=True, space_before=12)
    para(tf2, "demo/ —— 有界面的完整示例（MDI 多窗口 + 后台线程 + 手动日志输入）", size=17,
         color=RGBColor(0xBF, 0xD3, 0xEA), space_before=12)
    para(tf2, "samples/multidll/ —— 多 DLL 共用日志的模板", size=17,
         color=RGBColor(0xBF, 0xD3, 0xEA), space_before=12)
    para(tf2, "qtlog/include/qtlog/ —— 只有 7 个头文件，半小时能读完", size=17,
         color=RGBColor(0xBF, 0xD3, 0xEA), space_before=12)
    para(tf2, "欢迎直接改 docs/make_ppt.py 重新生成本 PPT", size=15,
         color=RGBColor(0x76, 0x8F, 0xAD), space_before=24)


def add_footers():
    total = len(SLIDES)
    for idx, slide in enumerate(SLIDES, start=1):
        if idx == 1:
            continue                     # 封面不加页脚
        tf = textbox(slide, 10.5, 7.02, 2.5, 0.32)
        para(tf, f"qtlog 新人教程    {idx} / {total}", size=10, color=GREY_L,
             first=True, align=PP_ALIGN.RIGHT)


def main():
    prs = Presentation()
    prs.slide_width = SLIDE_W
    prs.slide_height = SLIDE_H

    slide_cover(prs)
    slide_toc(prs)
    slide_pain(prs)
    slide_core_idea(prs)
    slide_concepts(prs)
    slide_flow(prs)
    slide_quickstart(prs)
    slide_full_ui(prs)
    slide_headless(prs)
    slide_levels(prs)
    slide_colors(prs)
    slide_flush_principle(prs)
    slide_flush_modes(prs)
    slide_crash(prs)
    slide_files(prs)
    slide_console(prs)
    slide_threads(prs)
    slide_integrate1(prs)
    slide_integrate2(prs)
    slide_static_vs_shared(prs)
    slide_perf(prs)
    slide_tools(prs)
    slide_end(prs)

    add_footers()
    prs.save(OUT_FILE)

    print(f"已生成：{OUT_FILE}")
    print(f"共 {len(SLIDES)} 页")


if __name__ == "__main__":
    main()
