#include "RollingFileSink.h"

#include <QFile>
#include <QFileInfo>

#include "PathUtil.h"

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

RollingFileSink::RollingFileSink(Options options, const QString &pattern)
    : options_(std::move(options))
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
    return predictFilePath(options_, date, index);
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

// ---------------------------------------------------------------- 打开 / 滚动

void RollingFileSink::openLocked(bool truncate, bool checkExistingLimit)
{
    currentDate_ = QDate::currentDate();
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

    if (QDate::currentDate() != currentDate_) {
        switchDateLocked();
    }

    spdlog::memory_buf_t buf;
    formatter_->format(msg, buf);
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
