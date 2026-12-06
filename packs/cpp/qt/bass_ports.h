#pragma once

#include <QLibrary>
#include <QObject>
#include <QTimer>
#include <QtGlobal>
#include <cmath>
#include <limits>

namespace HiasmBass {

#ifdef Q_OS_WIN
#define HIASM_BASS_CALL __stdcall
#else
#define HIASM_BASS_CALL
#endif

class Api {
public:
    template<class Ret, class ...Args> Ret call(const char *symbol, Args... args) {
        if (!library_.isLoaded()) return Ret{};
        const auto method = reinterpret_cast<Ret(HIASM_BASS_CALL *)(Args...)>(library_.resolve(symbol));
        return method ? method(args...) : Ret{};
    }

    int error() { return library_.isLoaded() ? call<int>("BASS_ErrorGetCode") : -1; }
    quint32 version() { return call<quint32>("BASS_GetVersion"); }
    bool initialized = false;
    ~Api() { if (initialized) call<int>("BASS_Free"); }

    static Api &instance() { static Api value; return value; }

private:
    Api() {
        const auto path = qEnvironmentVariable("HIASM_BASS_LIBRARY", QStringLiteral("bass"));
        library_.setFileName(path);
        library_.load();
    }
    QLibrary library_;
};

#undef HIASM_BASS_CALL

inline bool init(int device, quint32 frequency, quint32 flags, qint64 window) {
    auto &bass = Api::instance();
    const auto ok = bass.call<int>("BASS_Init", device, frequency, flags,
                                   reinterpret_cast<void *>(quintptr(window)), static_cast<const void *>(nullptr));
    if (ok) bass.initialized = true;
    return ok;
}

struct Channel : QObject {
    using QObject::QObject;
    quint32 id = 0;
    ~Channel() override { close(); }
    void close() {
        if (id) Api::instance().call<int>("BASS_StreamFree", id);
        id = 0;
        started = false;
    }
    bool open(const QString &path, quint32 flags) {
        close();
        constexpr quint32 decodeOption = 1u << 9;
        constexpr quint32 bassDecode = 0x200000;
        if (flags & decodeOption) flags = (flags & ~decodeOption) | bassDecode;
#ifdef Q_OS_WIN
        const auto filename = path.utf16();
        flags |= 0x80000000u;
#else
        const auto encoded = path.toUtf8();
        const auto filename = encoded.constData();
#endif
        id = Api::instance().call<quint32>("BASS_StreamCreateFile", 0, static_cast<const void *>(filename),
                                         quint64(0), quint64(0), flags);
        return id != 0;
    }
    int state() const { return id ? Api::instance().call<int>("BASS_ChannelIsActive", id) : 0; }
    bool play(bool restart) {
        started = id && Api::instance().call<int>("BASS_ChannelPlay", id, int(restart));
        return started;
    }
    bool pause() { return id && Api::instance().call<int>("BASS_ChannelPause", id); }
    bool stop() { started = false; return id && Api::instance().call<int>("BASS_ChannelStop", id); }
    double position(int mode, bool length = false) const {
        if (!id) return -1;
        auto &bass = Api::instance();
        const auto bytes = bass.call<quint64>(length ? "BASS_ChannelGetLength" : "BASS_ChannelGetPosition", id,
                                              quint32(mode == 1));
        if (bytes == std::numeric_limits<quint64>::max()) return -1;
        return mode == 2 ? bass.call<double>("BASS_ChannelBytes2Seconds", id, bytes) : double(bytes);
    }
    bool setPosition(int mode, double value) {
        if (!id || !std::isfinite(value) || value < 0 || value >= std::ldexp(1.0, 64)) return false;
        auto &bass = Api::instance();
        const auto bytes = mode == 2 ? bass.call<quint64>("BASS_ChannelSeconds2Bytes", id, value) : quint64(value);
        return bass.call<int>("BASS_ChannelSetPosition", id, bytes, quint32(mode == 1));
    }
    float attribute(quint32 index) const {
        float value = 0;
        if (id) Api::instance().call<int>("BASS_ChannelGetAttribute", id, index, &value);
        return value;
    }
    bool setAttribute(quint32 index, float value) {
        return id && Api::instance().call<int>("BASS_ChannelSetAttribute", id, index, value);
    }
    bool finished() {
        if (!started || state() != 0) return false;
        started = false;
        return true;
    }
private:
    bool started = false;
};

}
