#include "RollingFileSink.h"

#include <exception>
#include <string>

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>

#include "PathUtil.h"
#include "LogClock.h"

namespace qtlog {
namespace detail {

namespace {

/// 统计文件行数（按 '\n'，分块读取，避免把大文件读进内存）
qint64 countNewlines(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        return 0;
    }
    qint64 lines = 0;
    QByteArray chunk(64 * 1024, Qt::Uninitialized);
    for (;;) {
        const qint64 read = file.read(chunk.data(), chunk.size());
        if (read <= 0) {
            break;
        }
        const char *data = chunk.constData();
        for (qint64 i = 0; i < read; ++i) {
            if (data[i] == '\n') {
                ++lines;
            }
        }
    }
    return lines;
}

} // namespace

RollingFileSink::RollingFileSink(Options options,
                                 const QString &pattern,
                                 std::shared_ptr<DisplayNameMap> displayNames)
    : options_(std::move(options))
    , baseName_(options_.baseName)
    , displayNames_(std::move(displayNames))
    , file_(std::make_unique<spdlog::details::file_helper>())
{
    if (!pattern.isEmpty()) {
        set_pattern(pattern.toStdString());
    }
    // 首次打开：按配置决定清空还是续写；续写时若已有文件已超额，先滚动
    openLocked(options_.truncate, true);
}

RollingFileSink::~RollingFileSink()
{
    std::lock_guard<std::mutex> lock(mutex_);
    if (file_) {
        file_->flush();
        file_->close();
    }
}

QString RollingFileSink::predictFilePath(const Options &options, const QDate &date, int index)
{
    QString name = options.baseName;
    if (options.dateInName) {
        name += QLatin1Char('_') + date.toString(QStringLiteral("yyyy-MM-dd"));
    }
    if (index > 0) {
        name += QStringLiteral(".%1").arg(index);
    }
    name += QStringLiteral(".log");
    return options.directory + QLatin1Char('/') + name;
}

QString RollingFileSink::pathForLocked(const QDate &date, int index) const
{
    return pathForBaseLocked(baseName_, date, index);
}

QString RollingFileSink::pathForBaseLocked(const QString &baseName,
                                           const QDate &date,
                                           int index) const
{
    Options options = options_;
    options.baseName = baseName;
    return predictFilePath(options, date, index);
}

bool RollingFileSink::hasConflictingLogFilesLocked(const QString &baseName) const
{
    // 匹配该基础名可能产生的所有文件：<base>.log、<base>_yyyy-MM-dd.log、
    // <base>_yyyy-MM-dd.N.log（不区分大小写，移植 Windows 文件系统语义）。
    const QString pattern = QStringLiteral("^%1(?:_[0-9]{4}-[0-9]{2}-[0-9]{2}(?:\\.[0-9]+)?)?\\.log$")
                                .arg(QRegularExpression::escape(baseName));
    const QRegularExpression re(pattern, QRegularExpression::CaseInsensitiveOption);

    const QDir dir(options_.directory);
    const QStringList files =
        dir.entryList(QStringList() << QStringLiteral("*.log"), QDir::Files | QDir::Hidden | QDir::System);
    for (const QString &file : files) {
        if (re.match(file).hasMatch()) {
            return true;
        }
    }
    return false;
}

QString RollingFileSink::currentFilePath() const
{
    std::lock_guard<std::mutex> lock(pathMutex_);
    return currentPath_;
}

qint64 RollingFileSink::bytesInCurrentFile()
{
    std::lock_guard<std::mutex> lock(mutex_);
    return currentBytes_;
}

void RollingFileSink::setBaseName(const QString &baseName)
{
    const QString newBase = baseName.isEmpty() ? options_.baseName : baseName;

    std::lock_guard<std::mutex> lock(mutex_);
    if (newBase == baseName_) {
        return;
    }

    file_->flush();
    file_->close();

    currentDate_ = detail::currentDate();
    const QString oldBase = baseName_;
    const QString oldPath = pathForLocked(currentDate_, 0);
    baseName_ = newBase;
    const QString newPath = pathForLocked(currentDate_, 0);

    // 只把“当前最新文件”改名到新基础名；滚动历史文件保留原名。
    // 目标已存在时直接续写目标，旧文件保留（空的旧文件直接删掉），不覆盖、不丢日志。
    if (oldPath != newPath && QFile::exists(oldPath)) {
        if (!QFile::exists(newPath)) {
            QFile::rename(oldPath, newPath);
        } else if (QFileInfo(oldPath).size() == 0) {
            QFile::remove(oldPath);
        }
    }

    currentBytes_ = QFileInfo(newPath).size();
    currentLines_ = options_.maxLines > 0 ? countNewlines(newPath) : 0;
    rollBlocked_ = false;

    try {
        file_->open(toSpdlogPath(newPath), false);
    } catch (...) {
        // 打开新文件失败（目录权限等）：尽量回退到旧名字，避免日志线程写空
        baseName_ = oldBase;
        if (oldPath != newPath && !QFile::exists(oldPath) && QFile::exists(newPath)) {
            QFile::rename(newPath, oldPath);
        }
        currentBytes_ = QFileInfo(oldPath).size();
        currentLines_ = options_.maxLines > 0 ? countNewlines(oldPath) : 0;
        try {
            file_->open(toSpdlogPath(oldPath), false);
        } catch (...) {
        }
        std::lock_guard<std::mutex> pathLock(pathMutex_);
        currentPath_ = oldPath;
        return;
    }

    {
        std::lock_guard<std::mutex> pathLock(pathMutex_);
        currentPath_ = newPath;
    }
}

bool RollingFileSink::trySetBaseName(const QString &baseName, QString *error)
{
    if (error) {
        error->clear();
    }
    if (baseName.isEmpty()) {
        if (error) {
            *error = QStringLiteral("日志文件基础名不能为空");
        }
        return false;
    }

    std::lock_guard<std::mutex> lock(mutex_);
    if (baseName == baseName_) {
        return true;
    }

    // 目标基础名已有任何文件（可能属于其它通道/其它进程/历史归档）：归属不明，拒绝。
    if (hasConflictingLogFilesLocked(baseName)) {
        if (error) {
            *error = QStringLiteral("目标文件名已被占用或归属不明：%1").arg(baseName);
        }
        return false;
    }

    if (file_) {
        file_->flush();
        file_->close();
    }

    const QString oldBase = baseName_;
    const QString oldPath = pathForBaseLocked(oldBase, currentDate_, 0);
    const QString newPath = pathForBaseLocked(baseName, currentDate_, 0);

    bool renamed = false;
    if (QFile::exists(oldPath)) {
        if (QFile::exists(newPath)) {
            // 上面的冲突检查已覆盖；这里再兜底一次，绝不覆盖。
            if (error) {
                *error = QStringLiteral("目标日志文件已存在：%1").arg(newPath);
            }
            try {
                file_->open(toSpdlogPath(oldPath), false);
            } catch (...) {
            }
            return false;
        }
        if (!QFile::rename(oldPath, newPath)) {
            if (error) {
                *error = QStringLiteral("重命名日志文件失败（可能被占用）：%1 -> %2")
                             .arg(oldPath, newPath);
            }
            // 回退：继续追加写旧文件。
            needsReopen_ = false;
            try {
                file_->open(toSpdlogPath(oldPath), false);
            } catch (...) {
                needsReopen_ = true;
            }
            return false;
        }
        renamed = true;
    }

    try {
        file_->open(toSpdlogPath(newPath), false);
    } catch (const std::exception &ex) {
        // 打开新文件失败：尽量把文件改回旧名并重新打开，保证旧路径继续可写。
        if (renamed && !QFile::exists(oldPath) && QFile::exists(newPath)) {
            QFile::rename(newPath, oldPath);
        }
        try {
            file_->open(toSpdlogPath(oldPath), false);
        } catch (...) {
            needsReopen_ = true;
        }
        currentBytes_ = QFileInfo(oldPath).size();
        currentLines_ = options_.maxLines > 0 ? countNewlines(oldPath) : 0;
        {
            std::lock_guard<std::mutex> pathLock(pathMutex_);
            currentPath_ = oldPath;
        }
        if (error) {
            *error = QStringLiteral("打开新的日志文件失败：%1").arg(QString::fromUtf8(ex.what()));
        }
        return false;
    }

    baseName_ = baseName;
    needsReopen_ = false;
    currentBytes_ = QFileInfo(newPath).size();
    currentLines_ = options_.maxLines > 0 ? countNewlines(newPath) : 0;
    rollBlocked_ = false;
    {
        std::lock_guard<std::mutex> pathLock(pathMutex_);
        currentPath_ = newPath;
    }
    return true;
}

// ---------------------------------------------------------------- 打开 / 滚动

void RollingFileSink::openLocked(bool truncate, bool checkExistingLimit)
{
    currentDate_ = detail::currentDate();
    const QString path = pathForLocked(currentDate_, 0);

    // 续写模式下，如果今天的文件已经超过限制，先把它滚成历史文件
    if (checkExistingLimit && !truncate && QFile::exists(path) && existingFileOverLimitLocked()) {
        rollLocked();
        return;
    }

    currentBytes_ = truncate ? 0 : QFileInfo(path).size();
    currentLines_ = (!truncate && options_.maxLines > 0) ? countNewlines(path) : 0;
    file_->open(toSpdlogPath(path), truncate);

    {
        std::lock_guard<std::mutex> lock(pathMutex_);
        currentPath_ = path;
    }
}

bool RollingFileSink::existingFileOverLimitLocked() const
{
    const QString path = pathForLocked(currentDate_, 0);
    if (options_.maxBytes > 0 && QFileInfo(path).size() >= options_.maxBytes) {
        return true;
    }
    if (options_.maxLines > 0 && countNewlines(path) >= options_.maxLines) {
        return true;
    }
    return false;
}

bool RollingFileSink::needsRollLocked(qint64 incomingBytes) const
{
    if (rollBlocked_) {
        return false; // 之前滚动失败（文件被别的进程占用）：继续追加写，别反复重试
    }
    if (currentBytes_ == 0 && currentLines_ == 0) {
        return false; // 空文件不滚动（否则单条超长日志会无限滚）
    }
    if (options_.maxBytes > 0 && currentBytes_ + incomingBytes > options_.maxBytes) {
        return true;
    }
    if (options_.maxLines > 0 && currentLines_ + 1 > options_.maxLines) {
        return true;
    }
    return false;
}

void RollingFileSink::rollLocked()
{
    if (file_) {
        file_->flush();
        file_->close();
    }

    const QString current = pathForLocked(currentDate_, 0);

    if (options_.maxHistory > 0) {
        QFile::remove(pathForLocked(currentDate_, options_.maxHistory)); // 丢掉最旧的
        for (int i = options_.maxHistory - 1; i >= 1; --i) {
            const QString from = pathForLocked(currentDate_, i);
            if (QFile::exists(from)) {
                const QString to = pathForLocked(currentDate_, i + 1);
                QFile::remove(to);
                QFile::rename(from, to);
            }
        }
        if (QFile::exists(current)) {
            const QString to = pathForLocked(currentDate_, 1);
            QFile::remove(to);
            if (!QFile::rename(current, to)) {
                // 改名失败：多半是文件被别的进程/模块（或杀软、编辑器）占用。
                // 此时绝不能继续往下走 —— 否则会以 truncate 重开，把已有日志清空。
                // 退化成“继续追加写同一个文件”，并停止反复尝试滚动。
                rollBlocked_ = true;
                currentBytes_ = QFileInfo(current).size();
                file_->open(toSpdlogPath(current), false);
                return;
            }
        }
    } else {
        QFile::remove(current); // 不留历史
    }

    currentBytes_ = 0;
    currentLines_ = 0;
    openLocked(true, false);
}

void RollingFileSink::switchDateLocked()
{
    if (file_) {
        file_->flush();
        file_->close();
    }
    rollBlocked_ = false;   // 换到新日期的文件，重新允许滚动
    openLocked(false, true); // 新日期的文件若已存在则继续追加
}

// ---------------------------------------------------------------- sink 接口

void RollingFileSink::sink_it_(const spdlog::details::log_msg &msg)
{
    if (!file_) {
        return;
    }

    if (needsReopen_) {
        // 上次严格改名失败后旧文件被临时占用；在真正写之前重试打开旧路径。
        const QString path = pathForLocked(currentDate_, 0);
        try {
            file_->open(toSpdlogPath(path), false);
            currentBytes_ = QFileInfo(path).size();
            currentLines_ = options_.maxLines > 0 ? countNewlines(path) : 0;
            needsReopen_ = false;
            {
                std::lock_guard<std::mutex> pathLock(pathMutex_);
                currentPath_ = path;
            }
        } catch (...) {
            return; // 仍被占用：本条写不进去，保持可重试状态
        }
    }

    if (detail::currentDate() != currentDate_) {
        switchDateLocked();
    }

    spdlog::memory_buf_t buf;
    bool replaced = false;
    if (displayNames_) {
        // 文件里的 %n 用显示名（专属日志保留 .local 后缀）
        const QString loggerName = QString::fromUtf8(msg.logger_name.data(),
                                                     static_cast<int>(msg.logger_name.size()));
        QString baseId = loggerName;
        const bool localOnly = baseId.endsWith(QLatin1String(".local"));
        if (localOnly) {
            baseId.chop(QLatin1String(".local").size());
        }
        const QString displayName = displayNames_->nameFor(baseId);
        if (!baseId.isEmpty() && displayName != baseId) {
            const QString target = displayName + (localOnly ? QStringLiteral(".local") : QString());
            const QByteArray utf8 = target.toUtf8();
            std::string name(utf8.constData(), static_cast<size_t>(utf8.size()));
            spdlog::details::log_msg copy = msg;
            copy.logger_name = spdlog::string_view_t(name.data(), name.size());
            formatter_->format(copy, buf);
            replaced = true;
        }
    }
    if (!replaced) {
        formatter_->format(msg, buf);
    }
    const auto bytes = static_cast<qint64>(buf.size());

    if (needsRollLocked(bytes)) {
        rollLocked();
    }

    file_->write(buf);
    currentBytes_ += bytes;
    ++currentLines_;
}

void RollingFileSink::flush_()
{
    if (file_) {
        file_->flush();
    }
}

} // namespace detail
} // namespace qtlog
