#pragma once

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QImage>
#include <QLibrary>
#include <QMutex>
#include <QPainter>
#include <QTimer>
#include <QUrl>
#include <QWidget>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <functional>
#include <limits>
#include <memory>
#include <new>
#include <utility>

struct libvlc_instance_t;
struct libvlc_media_t;
struct libvlc_media_player_t;
struct libvlc_media_player_cbs;

namespace HiasmVlc {

// LibVLC 3 and the VLC 4 API in packs/cpp/thirdparty/vlc have different player and
// media constructors, seek signatures, and time units. Resolve by ABI at runtime.
class Library {
public:
    using Instance = libvlc_instance_t;
    using Media = libvlc_media_t;
    using Player = libvlc_media_player_t;
    using Lock = void *(*)(void *, void **);
    using Unlock = void (*)(void *, void *, void *const *);
    using Display = void (*)(void *, void *);
    using Format = unsigned (*)(void **, char *, unsigned *, unsigned *, unsigned *, unsigned *);
    using Cleanup = void (*)(void *);

    Library() = default;
    Library(const Library &) = delete;
    Library &operator=(const Library &) = delete;
    ~Library() {
#ifdef Q_OS_WIN
        if (handle_) FreeLibrary(handle_);
#endif
    }

    bool load() {
        if (loaded_) return true;
        const auto directory = qEnvironmentVariable("HIASM_LIBVLC_DIR");
        if (!directory.isEmpty()) return loadDirectory(directory);

        const QDir application(QCoreApplication::applicationDirPath());
        if (loadDirectory(application.filePath("vlc")) || loadDirectory(application.path())) return true;
#if defined(Q_OS_WIN)
        const auto programFiles = qEnvironmentVariable("ProgramFiles");
        return !programFiles.isEmpty() && loadDirectory(QDir(programFiles).filePath("VideoLAN/VLC"));
#elif defined(Q_OS_MACOS)
        return loadDirectory("/Applications/VLC.app/Contents/MacOS/lib") ||
            loadDirectory(QDir::home().filePath("Applications/VLC.app/Contents/MacOS/lib"));
#else
        return loadFile("vlc", 12) || loadFile("vlc", 5);
#endif
    }

    QString diagnostic() const { return diagnostic_; }

    Player *makePlayer(Instance *instance) const {
        return isV4_ ? newPlayer4_(instance, nullptr, nullptr) : newPlayer3_(instance);
    }

    Media *makeMedia(Instance *instance, const QByteArray &source, bool local) const {
        if (isV4_) return (local ? newPath4_ : newLocation4_)(source.constData());
        return (local ? newPath3_ : newLocation3_)(instance, source.constData());
    }

    qint64 milliseconds(std::int64_t value) const {
        return std::max<qint64>(0, isV4_ ? value / 1000 : value);
    }

    void seek(Player *player, qint64 time) const {
        time = std::max<qint64>(time, 0);
        if (isV4_) seek4_(player, std::min<qint64>(time, std::numeric_limits<std::int64_t>::max() / 1000) * 1000, false);
        else seek3_(player, time);
    }

    enum class State { Other, Ready, Stopped, Ended, Failed };

    State state(Player *player) const {
        // VLC 4 reports natural completion as Stopped. This wrapper handles
        // explicit stops by releasing the player before polling it again.
        const auto state = getState_(player);
        if (isV4_) {
            if (state == 2 || state == 3) return State::Ready;
            if (state == 4) return State::Stopped;
            if (state == 6) return State::Failed;
        } else {
            if (state == 3 || state == 4) return State::Ready;
            if (state == 5) return State::Stopped;
            if (state == 6) return State::Ended;
            if (state == 7) return State::Failed;
        }
        return State::Other;
    }

    Instance *(*create)(int, const char *const *) = nullptr;
    void (*release)(Instance *) = nullptr;
    void (*releasePlayer)(Player *) = nullptr;
    void (*releaseMedia)(Media *) = nullptr;
    void (*setMedia)(Player *, Media *) = nullptr;
    int (*play)(Player *) = nullptr;
    void (*setPause)(Player *, int) = nullptr;
    std::int64_t (*position)(Player *) = nullptr;
    std::int64_t (*length)(Player *) = nullptr;
    int (*setVolume)(Player *, int) = nullptr;
    const char *(*errorMessage)() = nullptr;
    void (*setCallbacks)(Player *, Lock, Unlock, Display, void *) = nullptr;
    void (*setFormat)(Player *, Format, Cleanup) = nullptr;

private:
    bool loadDirectory(const QString &directory) {
        const QDir dir(directory);
#if defined(Q_OS_WIN)
        return QFileInfo(dir.filePath("libvlc.dll")).isFile() && loadFile(dir.filePath("libvlc.dll"));
#elif defined(Q_OS_MACOS)
        return QFileInfo(dir.filePath("libvlc.dylib")).isFile() && loadFile(dir.filePath("libvlc.dylib"));
#else
        for (const auto *name : {"libvlc.so.12", "libvlc.so.5", "libvlc.so"})
            if (QFileInfo(dir.filePath(name)).isFile() && loadFile(dir.filePath(name))) return true;
        return false;
#endif
    }

    bool loadFile(const QString &file, [[maybe_unused]] int version = -1) {
        diagnostic_.clear();
#ifdef Q_OS_WIN
        const auto nativePath = QDir::toNativeSeparators(file).toStdWString();
        handle_ = LoadLibraryExW(nativePath.c_str(), nullptr,
                                 LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
        if (!handle_) {
            diagnostic_ = QStringLiteral("%1 (Windows error %2)").arg(file).arg(GetLastError());
            return false;
        }
#else
        if (version < 0) library_.setFileName(file);
        else library_.setFileNameAndVersion(file, version);
        if (!library_.load()) {
            diagnostic_ = library_.errorString();
            return false;
        }
#endif
        loaded_ = resolveApi();
        if (loaded_) return true;
        if (diagnostic_.isEmpty()) diagnostic_ = file;
#ifdef Q_OS_WIN
        FreeLibrary(std::exchange(handle_, nullptr));
#else
        library_.unload();
#endif
        return false;
    }

    template <class Function>
    bool resolve(Function &function, const char *symbol) {
#ifdef Q_OS_WIN
        function = reinterpret_cast<Function>(GetProcAddress(handle_, symbol));
        if (!function) diagnostic_ = QString::fromLatin1(symbol);
#else
        function = reinterpret_cast<Function>(library_.resolve(symbol));
        if (!function) diagnostic_ = library_.errorString();
#endif
        return function != nullptr;
    }

    bool resolveApi() {
        const char *(*version)() = nullptr;
        if (!resolve(version, "libvlc_get_version")) return false;
        const auto tag = QByteArrayView(version());
        isV4_ = tag.startsWith("4.");
        if (!isV4_ && !tag.startsWith("3.")) return false;
        if (!(resolve(create, "libvlc_new") && resolve(release, "libvlc_release") &&
              resolve(releasePlayer, "libvlc_media_player_release") && resolve(releaseMedia, "libvlc_media_release") &&
              resolve(setMedia, "libvlc_media_player_set_media") && resolve(play, "libvlc_media_player_play") &&
              resolve(setPause, "libvlc_media_player_set_pause") && resolve(getState_, "libvlc_media_player_get_state") &&
              resolve(position, "libvlc_media_player_get_time") && resolve(length, "libvlc_media_player_get_length") &&
              resolve(setVolume, "libvlc_audio_set_volume") && resolve(errorMessage, "libvlc_errmsg") &&
              resolve(setCallbacks, "libvlc_video_set_callbacks") && resolve(setFormat, "libvlc_video_set_format_callbacks")))
            return false;
        if (isV4_)
            return resolve(newPlayer4_, "libvlc_media_player_new") && resolve(newPath4_, "libvlc_media_new_path") &&
                resolve(newLocation4_, "libvlc_media_new_location") && resolve(seek4_, "libvlc_media_player_set_time");
        return resolve(newPlayer3_, "libvlc_media_player_new") && resolve(newPath3_, "libvlc_media_new_path") &&
            resolve(newLocation3_, "libvlc_media_new_location") && resolve(seek3_, "libvlc_media_player_set_time");
    }

#ifdef Q_OS_WIN
    HMODULE handle_ = nullptr;
#else
    QLibrary library_;
#endif
    QString diagnostic_;
    bool loaded_ = false;
    bool isV4_ = false;
    unsigned (*getState_)(Player *) = nullptr;
    Player *(*newPlayer3_)(Instance *) = nullptr;
    Player *(*newPlayer4_)(Instance *, const libvlc_media_player_cbs *, void *) = nullptr;
    Media *(*newPath3_)(Instance *, const char *) = nullptr;
    Media *(*newLocation3_)(Instance *, const char *) = nullptr;
    Media *(*newPath4_)(const char *) = nullptr;
    Media *(*newLocation4_)(const char *) = nullptr;
    void (*seek3_)(Player *, std::int64_t) = nullptr;
    int (*seek4_)(Player *, std::int64_t, bool) = nullptr;
};

class VideoPlayer final : public QWidget {
public:
    explicit VideoPlayer(QWidget *parent) : QWidget(parent) {
        setAttribute(Qt::WA_OpaquePaintEvent);
        connect(&timer_, &QTimer::timeout, this, [this] { updatePlayback(); });
        timer_.setInterval(33);
    }

    ~VideoPlayer() override {
        if (player_) library_.releasePlayer(player_);
        if (instance_) library_.release(instance_);
    }

    std::function<void(qint64)> ready;
    std::function<void(qint64)> positionChanged;
    std::function<void()> ended;
    std::function<void(const QString &)> error;

    void play(const QString &source) {
        if (active_ && source_ == source) {
            pause(false);
            return;
        }
        stop();
        if (source.isEmpty()) {
            report("Choose a video file or URL.");
            return;
        }
        if (!instance_) {
            if (!library_.load()) {
                report("LibVLC is unavailable. Install VLC or set HIASM_LIBVLC_DIR to its runtime directory.",
                       library_.diagnostic());
                return;
            }
            const char *args[]{"--ignore-config", "--no-video-title-show"};
            instance_ = library_.create(2, args);
            if (!instance_) {
                report("Could not initialize LibVLC. Check the VLC plugins directory.", errorDetails());
                return;
            }
        }

        const QUrl url(source);
        const bool local = url.isLocalFile() || QDir::isAbsolutePath(source) || url.scheme().isEmpty();
        const auto path = local ? QDir::toNativeSeparators(
            QFileInfo(url.isLocalFile() ? url.toLocalFile() : source).absoluteFilePath()).toUtf8() : url.toEncoded();
        auto *media = library_.makeMedia(instance_, path, local);
        if (!media) {
            report("Could not open the video source.", errorDetails());
            return;
        }
        player_ = library_.makePlayer(instance_);
        if (!player_) {
            const auto details = errorDetails();
            library_.releaseMedia(media);
            report("Could not create the video player.", details);
            return;
        }

        library_.setCallbacks(player_, lockFrame, nullptr, displayFrame, this);
        library_.setFormat(player_, setupFrame, cleanupFrame);
        library_.setMedia(player_, media);
        library_.releaseMedia(media);
        if (library_.play(player_) != 0) {
            const auto details = errorDetails();
            stop();
            report("Could not start video playback.", details);
            return;
        }
        source_ = source;
        active_ = true;
        timer_.start();
    }

    void stop() {
        ++revision_;
        timer_.stop();
        active_ = false;
        ready_ = false;
        position_ = duration_ = 0;
        if (auto *player = std::exchange(player_, nullptr)) library_.releasePlayer(player);
        {
            const QMutexLocker lock(&frames_);
            pending_ = {};
        }
        frame_ = {};
        update();
    }

    void pause(bool paused) { if (active_) library_.setPause(player_, paused ? 1 : 0); }
    void seek(qint64 time) { if (active_) library_.seek(player_, time); }

    void setVolume(qint64 volume) {
        volume_ = static_cast<int>(std::clamp<qint64>(volume, 0, 100));
        if (active_) library_.setVolume(player_, volume_);
    }

    qint64 position() const { return position_; }
    qint64 duration() const { return duration_; }

protected:
    void paintEvent(QPaintEvent *) override {
        QPainter painter(this);
        painter.fillRect(rect(), Qt::black);
        if (frame_.isNull()) return;
        QRect target(QPoint(), frame_.size().scaled(size(), Qt::KeepAspectRatio));
        target.moveCenter(rect().center());
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        painter.drawImage(target, frame_);
    }

private:
    struct FrameBuffer {
        VideoPlayer *owner = nullptr;
        std::unique_ptr<uchar[]> storage;
        uchar *pixels = nullptr;
        unsigned width = 0;
        unsigned height = 0;
        unsigned pitch = 0;
    };

    static unsigned setupFrame(void **opaque, char *chroma, unsigned *width, unsigned *height,
                               unsigned *pitches, unsigned *lines) {
        if (*width == 0 || *height == 0 || *width > 8192 || *height > 8192) return 0;
        auto buffer = std::unique_ptr<FrameBuffer>(new (std::nothrow) FrameBuffer);
        if (!buffer) return 0;
        buffer->owner = static_cast<VideoPlayer *>(*opaque);
        buffer->width = *width;
        buffer->height = *height;
        buffer->pitch = (*width * 4 + 31) & ~31u;
        lines[0] = (*height + 31) & ~31u;
        pitches[0] = buffer->pitch;
        const auto bytes = static_cast<size_t>(lines[0]) * pitches[0];
        auto space = bytes + 31;
        buffer->storage.reset(new (std::nothrow) uchar[space]);
        if (!buffer->storage) return 0;
        void *base = buffer->storage.get();
        buffer->pixels = static_cast<uchar *>(std::align(32, bytes, base, space));
        std::memcpy(chroma, "RGBA", 4);
        *opaque = buffer.release();
        return 1;
    }

    static void *lockFrame(void *opaque, void **planes) {
        auto *buffer = static_cast<FrameBuffer *>(opaque);
        planes[0] = buffer->pixels;
        return buffer;
    }

    static void displayFrame(void *, void *picture) {
        auto *buffer = static_cast<FrameBuffer *>(picture);
        if (!buffer) return;
        // Copy at the display callback, when VLC's playback clock presents the frame.
        const QImage view(buffer->pixels, buffer->width, buffer->height, buffer->pitch, QImage::Format_RGBX8888);
        auto image = view.copy();
        const QMutexLocker lock(&buffer->owner->frames_);
        buffer->owner->pending_ = std::move(image);
    }

    static void cleanupFrame(void *opaque) { delete static_cast<FrameBuffer *>(opaque); }

    QString errorDetails() const { return QString::fromUtf8(library_.errorMessage()); }

    void report(const char *text, const QString &detail = {}) {
        if (!error) return;
        const auto message = QCoreApplication::translate("VideoPlayer", text);
        error(detail.isEmpty() ? message : message + '\n' + detail);
    }

    void updatePlayback() {
        if (!active_) return;
        {
            const QMutexLocker lock(&frames_);
            if (!pending_.isNull()) {
                frame_ = std::exchange(pending_, QImage{});
                update();
            }
        }
        const auto state = library_.state(player_);
        if (state == Library::State::Failed || (state == Library::State::Stopped && !ready_)) {
            stop();
            report("Video playback failed. Check the source and VLC codecs.");
            return;
        }
        if (state == Library::State::Ended || state == Library::State::Stopped) {
            active_ = false;
            timer_.stop();
            if (ended) ended();
            return;
        }
        duration_ = library_.milliseconds(library_.length(player_));
        if (state == Library::State::Ready && !ready_) {
            ready_ = true;
            library_.setVolume(player_, volume_);
            const auto revision = revision_;
            if (ready) ready(duration_);
            if (revision_ != revision) return;
        }
        const auto position = library_.milliseconds(library_.position(player_));
        if (position_ != position) {
            position_ = position;
            if (positionChanged) positionChanged(position_);
        }
    }

    Library library_;
    Library::Instance *instance_ = nullptr;
    Library::Player *player_ = nullptr;
    QTimer timer_;
    QMutex frames_;
    QImage pending_;
    QImage frame_;
    QString source_;
    qint64 position_ = 0;
    qint64 duration_ = 0;
    quint64 revision_ = 0;
    int volume_ = 100;
    bool active_ = false;
    bool ready_ = false;
};

} // namespace HiasmVlc
