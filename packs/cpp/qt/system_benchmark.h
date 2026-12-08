#pragma once

#include "system_info.h"
#include <QElapsedTimer>
#include <QScopeGuard>
#include <QTemporaryFile>
#include <QThreadPool>
#include <QTimer>
#include <array>
#include <atomic>
#include <cstring>
#include <functional>
#include <memory>
#include <thread>
#include <tuple>
#include <vector>

namespace HiasmSystem {

enum { ramRead, ramWrite, ramCopy, ramFill };
enum { hddRead, hddWrite };

template<class... Values> auto benchmarkArguments(Values &&...values) {
    return std::make_tuple(std::forward<Values>(values)...);
}

class Benchmark final : public QObject {
public:
    explicit Benchmark(QObject *parent) : QObject(parent) {
        poll_.setInterval(10);
        connect(&poll_, &QTimer::timeout, this, [this] {
            if (!result_->done.load(std::memory_order_acquire)) return;
            const auto value = result_->value;
            result_.reset();
            poll_.stop();
            if (completed) completed(value);
        });
    }

    std::function<void(qint64)> completed;
    bool busy() const { return bool(result_); }
    void start(std::function<qint64()> work) {
        if (busy()) return;
        const auto result = std::make_shared<Result>();
        result_ = result;
        QThreadPool::globalInstance()->start([result, work = std::move(work)] {
            try { result->value = work(); } catch (...) { result->value = -1; }
            result->done.store(true, std::memory_order_release);
        });
        poll_.start();
    }

private:
    struct Result { std::atomic<bool> done = false; qint64 value = -1; };
    std::shared_ptr<Result> result_;
    QTimer poll_;
};

inline qint64 cpuBenchmark(int requested, int iterations) {
    const int count = qBound(1, requested, cpuCount());
    const int cycles = iterations > 0 ? iterations : 1000000;
    QElapsedTimer clock;
    clock.start();
    std::vector<std::thread> threads;
    threads.reserve(count);
    const auto join = qScopeGuard([&] { for (auto &worker : threads) worker.join(); });
    for (int i = 0; i < count; ++i) {
        threads.emplace_back([i, cycles] {
            volatile quint64 checksum = quint64(i + 1);
            for (int n = 0; n < cycles; ++n)
                checksum = checksum * 6364136223846793005ULL + 1;
        });
    }
    for (auto &worker : threads) worker.join();
    threads.clear();
    return clock.elapsed();
}

inline qint64 throughput(qint64 bytes, qint64 ns) {
    return qRound64(double(bytes) * 1.0e9 / (1048576.0 * qMax(qint64(1), ns)));
}

inline qint64 ramBenchmark(int mb, int mode) {
    if (mb <= 0 || qint64(mb) * 1048576 > qint64(std::numeric_limits<qsizetype>::max())) return -1;
    const qsizetype size = qsizetype(mb) * 1048576;
    const auto memoryStats = memory();
    const auto available = memoryStats.value("RAM_free").toULongLong();
    const auto required = quint64(size) * (mode == 2 ? 2 : 1);
    if (available && required > available / 2) return -1;
    QByteArray first(size, '\1'), second;
    if (mode == 2) second.resize(size);
    const auto read = reinterpret_cast<const volatile unsigned char *>(first.constData());
    auto *write = reinterpret_cast<volatile unsigned char *>(first.data());
    QElapsedTimer clock;
    clock.start();
    switch (mode) {
    case 0: {
        quint64 sum = 0;
        for (qsizetype i = 0; i < size; ++i) sum += read[i];
        if (sum == 0) return 0;
        break;
    }
    case 1:
        for (qsizetype i = 0; i < size; ++i) write[i] = static_cast<unsigned char>(i);
        break;
    case 2:
        std::memcpy(second.data(), first.constData(), size);
        break;
    default:
        first.fill('\2');
        break;
    }
    return throughput(size, clock.nsecsElapsed());
}

inline qint64 diskBenchmark(const QString &path, int mode, bool cache) {
    const auto directory = volumePath(path);
    const auto storage = QStorageInfo(directory);
    if (!storage.isReady() || storage.isReadOnly()) return -1;
    QTemporaryFile file(QDir(directory).filePath(QStringLiteral(".hiasm-benchmark-XXXXXX")));
    if (!file.open()) return -1;
    QElapsedTimer clock;
    const QByteArray block(1048576, '\x2a');
    constexpr int blocks = 16;
    clock.start();
    for (int i = 0; i < blocks; ++i)
        if (file.write(block) != block.size() || (!cache && !file.flush())) return -1;
    if (!file.flush()) return -1;
    if (mode == 0) {
        if (!file.seek(0)) return -1;
        clock.restart();
        for (int i = 0; i < blocks; ++i)
            if (file.read(block.size()).size() != block.size()) return -1;
    }
    return throughput(qint64(blocks) * block.size(), clock.nsecsElapsed());
}

}
