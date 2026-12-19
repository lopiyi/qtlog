#pragma once

#include <memory>
#include <mutex>

#include <QDate>
#include <QString>

#include <spdlog/details/file_helper.h>
#include <spdlog/sinks/base_sink.h>

#include "DisplayNameMap.h"

namespace qtlog {
namespace detail {

/// 日志文件 sink，在 spdlog 的 file sink 之上补齐这几件事：
///
///  * **续写**：默认追加到已有内容（可选启动时清空）
///  * **文件名带日期**：`<基础名>_yyyy-MM-dd.log`，跨天自动切到新日期的文件
///  * **滚动**：超过大小上限（字节）或行数上限时，把当前文件滚成历史文件
///    `<基础名>_yyyy-MM-dd.1.log`（数字越小越新），并只保留 maxHistory 个
///  * 每条日志 flush（由调用方的 flush_on(trace) 触发 flush_()）
class RollingFileSink : public spdlog::sinks::base_sink<std::mutex> {
public:
    struct Options {
        QString directory;                 ///< 日志目录（必须已存在）
        QString baseName;                  ///< 基础名，例如 "W1" / "ALL"
        bool truncate = false;             ///< true = 启动时清空，false = 续写
        bool dateInName = true;            ///< 文件名是否带日期
        qint64 maxBytes = 0;               ///< 单文件大小上限（字节），0 = 不限
        int maxLines = 0;                  ///< 单文件行数上限，0 = 不限
        int maxHistory = 5;                ///< 保留的历史文件个数（不含当前文件）
    };

    explicit RollingFileSink(Options options,
                             const QString &pattern = QString(),
                             std::shared_ptr<DisplayNameMap> displayNames = {});
    ~RollingFileSink() override;

    /// 当前正在写入的文件（滚动/跨天/改名后会变化）
    QString currentFilePath() const;

    /// 运行时改文件名的基础名：把当前最新文件改名到新基础名，历史滚动文件保持原名。
    /// 改名失败（目标存在/文件被占用）时保留旧文件，新日志写入新基础名文件，不丢日志。
    void setBaseName(const QString &baseName);

    /// 严格改名（稳定 ID 通道使用）：当前活动文件改名到新基础名，历史滚动文件保持原名。
    /// 目标基础名已有任何日志文件（当前/历史/滚动）时拒绝，不覆盖、不混写；
    /// 改名或打开失败时回退到旧文件继续追加，baseName 与 currentFilePath 保持旧值。
    /// 成功后新日志写入新基础名文件；失败返回 false 且 error 给出原因。
    bool trySetBaseName(const QString &baseName, QString *error = nullptr);

    /// 当前文件已写入的字节数（不含滚动出来的历史文件）
    qint64 bytesInCurrentFile();

    /// 未被创建时的预测路径（按给定日期 + 序号）
    static QString predictFilePath(const Options &options, const QDate &date, int index = 0);

protected:
    void sink_it_(const spdlog::details::log_msg &msg) override;
    void flush_() override;

private:
    void openLocked(bool truncate, bool checkExistingLimit); ///< 打开“今天的当前文件”，必要时先滚动
    void rollLocked();      ///< 把当前文件滚成历史文件，并重开新文件
    void switchDateLocked();///< 跨天：切到新日期的文件
    bool needsRollLocked(qint64 incomingBytes) const;
    bool existingFileOverLimitLocked() const;
    QString pathForLocked(const QDate &date, int index) const;
    QString pathForBaseLocked(const QString &baseName, const QDate &date, int index) const;
    bool hasConflictingLogFilesLocked(const QString &baseName) const;

    const Options options_;
    QString baseName_; ///< 可运行时修改（显示名），options_.baseName 是初始值
    std::shared_ptr<DisplayNameMap> displayNames_;
    std::unique_ptr<spdlog::details::file_helper> file_;
    QDate currentDate_;
    qint64 currentBytes_ = 0;
    int currentLines_ = 0;
    bool rollBlocked_ = false; ///< 滚动失败过（文件被别的进程/模块占用），别再反复重试
    bool needsReopen_ = false; ///< 严格改名失败且旧文件暂时打不开：下次写入前重试打开旧路径

    mutable std::mutex pathMutex_;
    QString currentPath_;
};

} // namespace detail
} // namespace qtlog
