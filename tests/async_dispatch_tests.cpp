#include <QTest>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <thread>
#include <vector>

#include "../qtlog/src/AsyncDispatch.h"

using qtlog::detail::AsyncDispatchService;

namespace {

/// 独立 QTest 进程里的看门狗：任何队列死锁都会让本测试进程以退出码 9 结束，
/// 而不是让整个回归长时间卡住。
class Watchdog {
public:
    explicit Watchdog(int timeoutMs)
        : thread_([this, timeoutMs]() {
              const auto start = std::chrono::steady_clock::now();
              while (!stop_.load(std::memory_order_acquire)) {
                  std::this_thread::sleep_for(std::chrono::milliseconds(20));
                  if (std::chrono::duration_cast<std::chrono::milliseconds>(
                          std::chrono::steady_clock::now() - start).count() > timeoutMs) {
                      std::fprintf(stderr, "qtlog async dispatch watchdog timeout\n");
                      std::fflush(stderr);
                      std::_Exit(9);
                  }
              }
          })
    {
    }

    ~Watchdog()
    {
        stop_.store(true, std::memory_order_release);
        if (thread_.joinable()) {
            thread_.join();
        }
    }

private:
    std::atomic<bool> stop_{false};
    std::thread thread_;
};

/// 多个生产者向小容量队列投递唯一编号任务；返回后所有任务必须完成且不重不漏。
QString runSaturationCase(int capacity, int consumers, int producers, int itemsPerProducer)
{
    AsyncDispatchService service(capacity, consumers);
    const int total = producers * itemsPerProducer;
    std::atomic<int> done{0};
    std::atomic<long long> sum{0};
    std::atomic<int> ready{0};
    std::atomic<bool> go{false};

    std::vector<std::thread> threads;
    threads.reserve(static_cast<std::size_t>(producers));
    for (int producer = 0; producer < producers; ++producer) {
        threads.emplace_back([&, producer]() {
            ready.fetch_add(1, std::memory_order_release);
            while (!go.load(std::memory_order_acquire)) {
                std::this_thread::yield();
            }
            for (int i = 0; i < itemsPerProducer; ++i) {
                const int id = producer * itemsPerProducer + i;
                service.post([&done, &sum, id]() {
                    done.fetch_add(1, std::memory_order_relaxed);
                    sum.fetch_add(id, std::memory_order_relaxed);
                });
            }
        });
    }

    while (ready.load(std::memory_order_acquire) < producers) {
        std::this_thread::yield();
    }
    go.store(true, std::memory_order_release);
    for (std::thread &thread : threads) {
        thread.join();
    }
    service.stop(); // 排空并 join 消费者

    if (done.load() != total) {
        return QStringLiteral("capacity=%1 consumers=%2 done=%3 expected=%4")
            .arg(capacity).arg(consumers).arg(done.load()).arg(total);
    }
    const long long expectedSum = static_cast<long long>(total - 1) * total / 2;
    if (sum.load() != expectedSum) {
        return QStringLiteral("capacity=%1 consumers=%2 sum=%3 expected=%4")
            .arg(capacity).arg(consumers).arg(sum.load()).arg(expectedSum);
    }
    return QString();
}

} // namespace

class AsyncDispatchTests : public QObject {
    Q_OBJECT

private slots:
    void saturationProgressAndDrain()
    {
        Watchdog watchdog(20000);
        for (int capacity : {1, 2, 64}) {
            for (int consumers : {1, 2}) {
                const QString error = runSaturationCase(capacity, consumers, 6, 500);
                QVERIFY2(error.isEmpty(), qPrintable(error));
            }
        }
    }

    void stopWhilePostsArePending()
    {
        Watchdog watchdog(20000);
        for (int consumers : {1, 2}) {
            for (int round = 0; round < 10; ++round) {
                AsyncDispatchService service(1, consumers);
                constexpr int producers = 4;
                constexpr int itemsPerProducer = 200;
                constexpr int total = producers * itemsPerProducer;
                std::atomic<int> done{0};
                std::atomic<long long> sum{0};
                std::atomic<int> ready{0};
                std::atomic<bool> go{false};

                std::vector<std::thread> threads;
                for (int producer = 0; producer < producers; ++producer) {
                    threads.emplace_back([&, producer]() {
                        ready.fetch_add(1, std::memory_order_release);
                        while (!go.load(std::memory_order_acquire)) {
                            std::this_thread::yield();
                        }
                        for (int i = 0; i < itemsPerProducer; ++i) {
                            const int id = producer * itemsPerProducer + i;
                            service.post([&done, &sum, id]() {
                                done.fetch_add(1, std::memory_order_relaxed);
                                sum.fetch_add(id, std::memory_order_relaxed);
                            });
                        }
                    });
                }
                while (ready.load(std::memory_order_acquire) < producers) {
                    std::this_thread::yield();
                }
                go.store(true, std::memory_order_release);
                // 队列在生产者仍在投递时被停止/收尾：等待中的 post 和已入队任务都必须完成。
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
                service.stop();
                for (std::thread &thread : threads) {
                    thread.join();
                }
                service.stop(); // 幂等

                QCOMPARE(done.load(), total);
                QCOMPARE(sum.load(), static_cast<long long>(total - 1) * total / 2);
            }
        }
    }
};

QTEST_GUILESS_MAIN(AsyncDispatchTests)
#include "async_dispatch_tests.moc"
