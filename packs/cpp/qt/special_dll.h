#pragma once

#include "hiasm_dll_abi.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QHash>
#include <QLibrary>
#include <QObject>
#include <QScopedValueRollback>
#include <QTimer>
#include <QVariant>
#include <deque>
#include <functional>
#include <utility>

namespace HiasmSpecial {

class Library final : public QObject {
    struct Value {
        HiasmDllValue wire{};
        int32_t integer = 0;
        double real = 0;
        QByteArray text;

        explicit Value(const QVariant &value) {
            switch (value.typeId()) {
            case QMetaType::UnknownType:
                break;
            case QMetaType::Float:
            case QMetaType::Double:
                real = value.toDouble();
                wire = {HIASM_DLL_REAL, &real};
                break;
            case QMetaType::QString:
            case QMetaType::QByteArray:
                text = value.toString().toUtf8();
                wire = {HIASM_DLL_STRING, text.constData()};
                break;
            default:
                integer = value.toInt();
                wire = {HIASM_DLL_INTEGER, &integer};
                break;
            }
        }

        static QVariant decode(const HiasmDllValue &value) {
            if (!value.data) return {};
            switch (value.type) {
            case HIASM_DLL_INTEGER: return *static_cast<const int32_t *>(value.data);
            case HIASM_DLL_REAL: return *static_cast<const double *>(value.data);
            case HIASM_DLL_STRING: return QString::fromUtf8(static_cast<const char *>(value.data));
            default: return {};
            }
        }
    };

    using Open = void *(*)(void *, HiasmDllCallback, HiasmDllCallback);
    using Close = void (*)(void *);
    using NamedCall = void (*)(void *, const char *, HiasmDllValue *);
    using IndexedCall = void (*)(HiasmDllValue *, uint16_t);
    using IndexedCallback = void (*)(HiasmDllValue *, uint16_t, void *);
    using IndexedInit = void (*)(IndexedCallback, IndexedCallback, void *);

public:
    using QObject::QObject;
    QHash<QByteArray, std::function<void(const QVariant &)>> events;
    QHash<QByteArray, std::function<QVariant(const QVariant &)>> inputs;
    std::function<void(const QString &)> error;

    ~Library() override { close(); }

    void openOnStart(QString path, bool indexed) {
        initial_ = std::move(path);
        indexed_ = indexed;
        if (!initial_.isEmpty()) QTimer::singleShot(0, this, [this] { openInitial(); });
    }

    bool open(const QString &path) {
        if (depth_) return fail(QStringLiteral("Cannot replace a library during a call"));
        close();
        if (path.trimmed().isEmpty()) return fail(QStringLiteral("Library path is empty"));
        QDir directory(QCoreApplication::applicationDirPath());
        const auto localPath = QFileInfo(path).isAbsolute() ? path : directory.absoluteFilePath(path);
#ifndef Q_OS_WIN
        // QLibrary searches the Unix prefix only for a library name with no directory.
        const QFileInfo local(localPath);
        const auto prefixed = local.dir().filePath(QStringLiteral("lib") + local.fileName());
        library_.setFileName(QLibrary::isLibrary(localPath) || QFileInfo::exists(localPath) ? localPath :
                             QFileInfo::exists(localPath + suffix()) ? localPath + suffix() : prefixed + suffix());
#else
        library_.setFileName(localPath);
#endif
        loaded_ = library_.load();
        if (!loaded_) return fail(library_.errorString());

        if (indexed_) {
            indexedWork_ = reinterpret_cast<IndexedCall>(library_.resolve("doWork"));
            indexedRead_ = reinterpret_cast<IndexedCall>(library_.resolve("GetVar"));
            const auto init = reinterpret_cast<IndexedInit>(library_.resolve("DllInit"));
            if (indexedWork_ || indexedRead_) {
                if (init) {
                    const QScopedValueRollback<int> scope(depth_, depth_ + 1);
                    init(indexedEvent, indexedData, this);
                }
                return true;
            }
        } else {
            const auto init = reinterpret_cast<Open>(library_.resolve("hiasm_dll_open_v1"));
            release_ = reinterpret_cast<Close>(library_.resolve("hiasm_dll_close_v1"));
            work_ = reinterpret_cast<NamedCall>(library_.resolve("hiasm_dll_work_v1"));
            read_ = reinterpret_cast<NamedCall>(library_.resolve("hiasm_dll_read_v1"));
            if (init && release_ && (work_ || read_)) {
                const QScopedValueRollback<int> scope(depth_, depth_ + 1);
                instance_ = init(this, namedEvent, namedData);
                if (instance_) return true;
            }
        }
        close();
        return fail(QStringLiteral("Incompatible HiAsm library interface: %1").arg(path));
    }

    bool close() {
        if (depth_) return fail(QStringLiteral("Cannot unload a library during a call"));
        if (instance_) {
            const QScopedValueRollback<int> scope(depth_, depth_ + 1);
            release_(std::exchange(instance_, nullptr));
        }
        work_ = read_ = nullptr;
        indexedWork_ = indexedRead_ = nullptr;
        release_ = nullptr;
        borrowed_.clear();
        if (std::exchange(loaded_, false)) library_.unload();
        return true;
    }

    quintptr handle() const {
        // QLibrary owns the OS handle. Expose a stable opaque identifier while loaded.
        return loaded_ ? reinterpret_cast<quintptr>(this) : 0;
    }

    void work(const QByteArray &point, const QVariant &value) { invoke(point, value, false); }
    QVariant read(const QByteArray &point) { return invoke(point, {}, true); }

private:
#ifndef Q_OS_WIN
    static QString suffix() {
#ifdef Q_OS_MACOS
        return QStringLiteral(".dylib");
#else
        return QStringLiteral(".so");
#endif
    }
#endif

    bool fail(const QString &reason) {
        if (error && !reporting_) {
            const QScopedValueRollback<bool> scope(reporting_, true);
            error(reason);
        }
        return false;
    }

    void openInitial() {
        if (!initial_.isEmpty()) open(std::exchange(initial_, {}));
    }

    QVariant invoke(const QByteArray &point, const QVariant &value, bool reading) {
        openInitial();
        if (depth_ >= 64) {
            fail(QStringLiteral("HiAsm library recursion limit exceeded"));
            return {};
        }
        Value argument(value);
        QVariant result;
        {
            const QScopedValueRollback<int> scope(depth_, depth_ + 1);
            if (indexed_) {
                const auto call = reading ? indexedRead_ : indexedWork_;
                if (call) call(&argument.wire, point.toUShort());
            } else {
                const auto call = reading ? read_ : work_;
                if (call && instance_) call(instance_, point.constData(), &argument.wire);
            }
            if (reading) result = Value::decode(argument.wire);
        }
        if (!depth_) borrowed_.clear();
        return result;
    }

    static void namedEvent(void *host, const char *point, HiasmDllValue *value) {
        auto *self = static_cast<Library *>(host);
        const auto event = self->events.value(point);
        if (self->depth_ && event && value) event(Value::decode(*value));
    }

    static void namedData(void *host, const char *point, HiasmDllValue *value) {
        auto *self = static_cast<Library *>(host);
        if (!value || !self->depth_) return;
        const auto input = self->inputs.value(point);
        const auto data = input ? input(Value::decode(*value)) : QVariant();
        self->borrowed_.emplace_back(data);
        *value = self->borrowed_.back().wire;
    }

    static void indexedEvent(HiasmDllValue *value, uint16_t index, void *host) {
        namedEvent(host, QByteArray::number(index).constData(), value);
    }

    static void indexedData(HiasmDllValue *value, uint16_t index, void *host) {
        namedData(host, QByteArray::number(index).constData(), value);
    }

    QLibrary library_;
    QString initial_;
    void *instance_ = nullptr;
    Close release_ = nullptr;
    NamedCall work_ = nullptr;
    NamedCall read_ = nullptr;
    IndexedCall indexedWork_ = nullptr;
    IndexedCall indexedRead_ = nullptr;
    std::deque<Value> borrowed_;
    int depth_ = 0;
    bool loaded_ = false;
    bool indexed_ = false;
    bool reporting_ = false;
};

}
