#pragma once

#include <QDeadlineTimer>
#include <QFileInfo>
#include <QHash>
#include <QLockFile>
#include <QMutex>
#include <QObject>
#include <QStandardPaths>
#include <QScopeGuard>
#include <QCryptographicHash>
#include <QDir>
#include <QTimer>
#include <QWaitCondition>
#include <functional>
#include <memory>
#include <utility>

#ifdef Q_OS_WIN
#include <windows.h>
#endif

namespace HiasmSystem {

class Event;

#ifndef Q_OS_WIN
struct Signal {
    explicit Signal(bool manual) : manual(manual) {}
    QMutex mutex;
    QWaitCondition changed;
    bool manual, set = false;
};

inline QMutex signalsMutex;
inline QHash<QString, std::weak_ptr<Signal>> namedSignals;
inline QHash<qint64, std::weak_ptr<Signal>> signalHandles;
#endif

class Event final : public QObject {
public:
    using QObject::QObject;
    ~Event() override { close(); }
    bool create(const QString &name, bool manual) {
        close();
#ifdef Q_OS_WIN
        handle_ = CreateEventW(nullptr, manual, FALSE, name.isEmpty() ? nullptr
            : reinterpret_cast<LPCWSTR>(name.utf16()));
        return handle_;
#else
        QMutexLocker lock(&signalsMutex);
        name_ = name;
        if (!name.isEmpty()) signal_ = namedSignals.value(name).lock();
        if (!signal_) {
            signal_ = std::make_shared<Signal>(manual);
            if (!name.isEmpty()) namedSignals.insert(name, signal_);
        }
        signalHandles.insert(handle(), signal_);
        return true;
#endif
    }

    qint64 handle() const {
#ifdef Q_OS_WIN
        return qint64(quintptr(handle_));
#else
        return signal_ ? qint64(quintptr(this)) : 0;
#endif
    }
    void set() {
#ifdef Q_OS_WIN
        if (handle_) SetEvent(handle_);
#else
        if (!signal_) return;
        QMutexLocker lock(&signal_->mutex);
        signal_->set = true;
        if (signal_->manual) signal_->changed.wakeAll();
        else signal_->changed.wakeOne();
#endif
    }
    void reset() {
#ifdef Q_OS_WIN
        if (handle_) ResetEvent(handle_);
#else
        if (!signal_) return;
        QMutexLocker lock(&signal_->mutex);
        signal_->set = false;
#endif
    }
    void close() {
#ifdef Q_OS_WIN
        if (handle_) CloseHandle(handle_);
        handle_ = nullptr;
#else
        if (!signal_) return;
        QMutexLocker lock(&signalsMutex);
        signalHandles.remove(handle());
        signal_.reset();
        if (!name_.isEmpty() && namedSignals.value(name_).expired()) namedSignals.remove(name_);
        name_.clear();
#endif
    }
private:
#ifdef Q_OS_WIN
    HANDLE handle_ = nullptr;
#else
    QString name_;
    std::shared_ptr<Signal> signal_;
#endif
};

inline void wait(qint64 handle, int timeout) {
    if (!handle) return;
#ifdef Q_OS_WIN
    WaitForSingleObject(reinterpret_cast<HANDLE>(quintptr(handle)), timeout < 0 ? INFINITE : DWORD(timeout));
#else
    std::shared_ptr<Signal> signal;
    {
        QMutexLocker lock(&signalsMutex);
        signal = signalHandles.value(handle).lock();
    }
    if (!signal) return;
    const auto deadline = timeout < 0 ? QDeadlineTimer(QDeadlineTimer::Forever) : QDeadlineTimer(timeout);
    QMutexLocker lock(&signal->mutex);
    while (!signal->set)
        if (!signal->changed.wait(&signal->mutex, deadline)) return;
    if (!signal->manual) signal->set = false;
#endif
}

inline QString lockPath(const QString &name) {
    return QDir(QDir::tempPath()).filePath(QStringLiteral("hiasm-") +
        QString::fromLatin1(QCryptographicHash::hash(name.toUtf8(), QCryptographicHash::Sha256).toHex()) +
        QStringLiteral(".lock"));
}

class Mutex final : public QObject {
public:
    using QObject::QObject;
    ~Mutex() override { close(); }
    enum Result { Error, Created, Exists };
    int error = 0;

    Result open(const QString &name, bool create) {
        close();
#ifdef Q_OS_WIN
        const auto text = name.isEmpty() ? nullptr : reinterpret_cast<LPCWSTR>(name.utf16());
        handle_ = create ? CreateMutexW(nullptr, TRUE, text) : OpenMutexW(MUTEX_MODIFY_STATE | SYNCHRONIZE, FALSE, text);
        error = int(GetLastError());
        if (!handle_) return Error;
        owned_ = create && error != ERROR_ALREADY_EXISTS;
        return create && !owned_ ? Exists : Created;
#else
        const auto path = lockPath(name.isEmpty() ? QString::number(quintptr(this)) : name);
        if (!create) {
            error = QFileInfo::exists(path) ? 0 : 2;
            return error == 0 ? Created : Error;
        }
        lock_ = std::make_unique<QLockFile>(path);
        lock_->setStaleLockTime(0);
        if (lock_->tryLock(0)) return Created;
        error = lock_->error();
        return lock_->error() == QLockFile::LockFailedError ? Exists : Error;
#endif
    }

    bool release() {
#ifdef Q_OS_WIN
        if (!handle_ || !ReleaseMutex(handle_)) { error = int(GetLastError()); return false; }
        owned_ = false;
        return true;
#else
        if (!lock_ || !lock_->isLocked()) { error = 1; return false; }
        lock_->unlock();
        return true;
#endif
    }
    qint64 handle() const {
#ifdef Q_OS_WIN
        return qint64(quintptr(handle_));
#else
        return 0;
#endif
    }
private:
    void close() {
#ifdef Q_OS_WIN
        if (owned_) ReleaseMutex(handle_);
        if (handle_) CloseHandle(handle_);
        handle_ = nullptr;
        owned_ = false;
#else
        lock_.reset();
#endif
    }
#ifdef Q_OS_WIN
    HANDLE handle_ = nullptr;
    bool owned_ = false;
#else
    std::unique_ptr<QLockFile> lock_;
#endif
};

inline QRecursiveMutex localSafeMutex;

template<class Work> void safe(const QString &name, bool shared, bool noWait, Work work) {
    if (!shared) {
        if (noWait && !localSafeMutex.tryLock()) return;
        if (!noWait) localSafeMutex.lock();
        const auto unlock = qScopeGuard([] { localSafeMutex.unlock(); });
        work();
        return;
    }
    QLockFile lock(lockPath(name));
    lock.setStaleLockTime(0);
    if (lock.tryLock(noWait ? 0 : -1)) work();
}

class Repeater final : public QObject {
public:
    explicit Repeater(QObject *parent) : QObject(parent) {
        connect(&timer, &QTimer::timeout, this, [this] {
            if (inTick_) return;
            inTick_ = true;
            const auto finish = qScopeGuard([&] { inTick_ = false; });
            if (locked) {
                QLockFile lock(lockPath(QStringLiteral("MutexThread/") + name));
                lock.setStaleLockTime(0);
                if (!lock.tryLock(0)) {
                    const bool entered = !std::exchange(waiting_, true);
                    if (entered && waitQueue) waitQueue();
                    if (busy() && (entered || !oneWait) && waitTick) waitTick();
                    return;
                }
                dispatch();
            } else {
                dispatch();
            }
        });
    }
    QTimer timer;
    std::function<void()> tick, waitQueue, waitTick;
    QString name;
    int delay = 1000;
    bool suspended = false, once = false, locked = false, oneWait = false;
    void start(bool restart) {
        if ((timer.isActive() || suspended) && !restart) return;
        suspended = false;
        timer.start(qMax(0, delay));
    }
    void stop() { suspended = false; waiting_ = false; timer.stop(); }
    void setDelay(int value) {
        delay = qMax(0, value);
        if (timer.isActive()) timer.start(delay);
    }
    bool pause() {
        if (!timer.isActive()) return false;
        timer.stop();
        suspended = true;
        return true;
    }
    bool resume() {
        if (!suspended) return false;
        start(true);
        return true;
    }
    bool busy() const { return suspended || timer.isActive(); }
private:
    void dispatch() {
        waiting_ = false;
        const auto id = timer.timerId();
        if (tick) tick();
        if (once && timer.isActive() && timer.timerId() == id) stop();
    }

    bool waiting_ = false, inTick_ = false;
};

}
