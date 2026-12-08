#pragma once

#include "media_audio.h"
#include "package_assets.h"

#include <QAudioDevice>
#include <QAudioOutput>
#include <QAudioSource>
#include <QEventLoop>
#include <QMediaDevices>
#include <QMediaPlayer>
#include <QPointer>
#include <QTimer>
#include <QVideoSink>
#include <QVideoWidget>
#include <functional>
#include <utility>

namespace HiasmMedia {

enum ChannelSlot { Digital, Line, Microphone, CD, Telephone, WaveOut, Auxiliary, Analog, Other };

inline int channelSlot(const QString &name) {
    static const QStringList names{"lsDigital", "lsLine", "lsMicrophone", "lsCompactDisk", "lsTelephone",
                                   "lsWaveOut", "lsAuxiliary", "lsAnalog", "lsLast"};
    bool number = false;
    const auto value = name.toInt(&number);
    return number ? qBound(0, value, 8) : qMax(0, int(names.indexOf(name)));
}

class Mixer final : public QObject {
public:
    using QObject::QObject;

    void attach(QAudioOutput *output, int slot) {
        outputs_.append({output, slot});
        apply(output, slot);
    }
    void attach(QAudioSource *source) {
        inputs_.append(source);
        source->setVolume(controls_[Microphone].muted ? 0.0f : gain(Microphone));
    }
    void stereo(int slot, int left, int right) {
        controls_[slot].left = qBound(0, left, 65535);
        controls_[slot].right = qBound(0, right, 65535);
        refresh(slot);
    }
    void mute(int slot, bool state) {
        controls_[slot].muted = state;
        refresh(slot);
    }
    int left(int slot) const { return controls_[slot].left; }
    int right(int slot) const { return controls_[slot].right; }
    template<class Array> Array channelArray(bool muteControl) {
        return {
            [this] { return qsizetype(controls_.size()); },
            [this, muteControl](int slot) -> QVariant {
                return muteControl ? int(controls_[slot].muted) : (left(slot) + right(slot) + 1) / 2;
            },
            [this, muteControl](int slot, const QVariantList &value) {
                if (value.isEmpty()) return;
                if (muteControl) mute(slot, value.constFirst().toBool());
                else {
                    const auto volume = value.constFirst().toInt();
                    stereo(slot, volume, volume);
                }
            },
            {}
        };
    }

private:
    struct Control { int left = 65535, right = 65535; bool muted = false; };
    struct Output { QPointer<QAudioOutput> object; int slot; };
    std::array<Control, 9> controls_;
    QList<Output> outputs_;
    QList<QPointer<QAudioSource>> inputs_;

    float gain(int slot) const { return (left(slot) + right(slot)) / 131070.0f; }
    void apply(QAudioOutput *output, int slot) const {
        output->setMuted(controls_[slot].muted);
        output->setVolume(gain(slot));
    }
    void refresh(int slot) {
        erase_if(outputs_, [](const Output &value) { return !value.object; });
        erase_if(inputs_, [](const auto &input) { return !input; });
        for (const auto &output : outputs_)
            if (output.slot == slot) apply(output.object, slot);
        if (slot == Microphone)
            for (const auto &source : inputs_) source->setVolume(controls_[slot].muted ? 0.0f : gain(slot));
    }
};

inline Mixer &mixer() {
    static QPointer<Mixer> state;
    if (!state) state = new Mixer(QCoreApplication::instance());
    return *state;
}

struct VolumeControl : QObject {
    using QObject::QObject;
    int slot = WaveOut;
};

inline QUrl mediaUrl(const QString &source) {
    const QUrl url(source);
    if (url.scheme() == "http" || url.scheme() == "https" || url.isLocalFile()) return url;
    return QUrl::fromLocalFile(QFileInfo(source).absoluteFilePath());
}

class Player : public QObject {
public:
    explicit Player(QObject *parent) : QObject(parent) {
        player.setAudioOutput(&audio_);
        mixer().attach(&audio_, WaveOut);
        connect(&player, &QMediaPlayer::mediaStatusChanged, this, [this](QMediaPlayer::MediaStatus status) {
            if (status == QMediaPlayer::EndOfMedia && active_) {
                active_ = false;
                result_ = true;
                if (wait_) wait_->quit();
                if (ended) {
                    const auto generation = generation_;
                    QTimer::singleShot(0, this, [this, generation] {
                        if (generation == generation_ && ended) ended();
                    });
                }
            }
            if (status == QMediaPlayer::InvalidMedia) fail(player.errorString());
        });
        connect(&player, &QMediaPlayer::errorOccurred, this, [this](QMediaPlayer::Error, const QString &message) {
            fail(message);
        });
        connect(&player, &QMediaPlayer::durationChanged, this, [this](qint64 duration) {
            if (duration <= 0 || !active_ || !ready || readySent_) return;
            readySent_ = true;
            const auto generation = generation_;
            QTimer::singleShot(0, this, [this, generation, duration] {
                if (generation == generation_ && ready) ready(duration);
            });
        });
        connect(&player, &QMediaPlayer::seekableChanged, this, [this](bool value) {
            if (!value || pending_ < 0) return;
            const auto generation = generation_;
            QTimer::singleShot(0, this, [this, generation] {
                if (generation == generation_ && pending_ >= 0 && player.isSeekable())
                    player.setPosition(std::exchange(pending_, -1));
            });
        });
    }
    ~Player() override {
        close();
        player.setAudioOutput(nullptr);
        player.setVideoOutput(nullptr);
        delete video_;
    }

    QMediaPlayer player;
    std::function<void()> ended;
    std::function<void(qint64)> ready;
    std::function<void(const QString &)> error;
    qint64 midiDuration = 0;

    void attachMixer(int slot) {
        // The extra output uses a distinct bus from WaveOut.
        if (slot == WaveOut || midiAudio_) return;
        midiAudio_ = std::make_unique<QAudioOutput>();
        mixer().attach(midiAudio_.get(), slot);
        player.setAudioOutput(midiAudio_.get());
    }
    void setVideo(QWidget *surface, int scale) {
        if (video_ && video_->parentWidget() != surface) delete video_;
        if (!surface) return;
        if (!video_) {
            video_ = new QVideoWidget(surface);
            surface->installEventFilter(this);
            player.setVideoOutput(video_);
            connect(video_->videoSink(), &QVideoSink::videoSizeChanged, video_, [this] { fit(); });
        }
        scale_ = scale;
        video_->setAspectRatioMode(scale == 2 ? Qt::IgnoreAspectRatio : Qt::KeepAspectRatio);
        fit();
        video_->show();
    }
    void fullScreen() {
        if (!video_) return;
        video_->setFullScreen(!video_->isFullScreen());
        fit();
    }
    void seek(qint64 value) {
        if (player.isSeekable()) player.setPosition(qMax(qint64(0), value));
        else pending_ = qMax(qint64(0), value);
    }
    bool play(const QString &source, const QByteArray &sound, int mode) {
        if (wait_) return false;
        close();
        active_ = true;
        result_ = false;
        readySent_ = false;
        if (source.isEmpty() && sound.isEmpty()) { fail(QStringLiteral("No media source")); return false; }
        player.setLoops(mode == 2 ? QMediaPlayer::Infinite : QMediaPlayer::Once);
        if (!sound.isEmpty()) {
            buffer_.setData(sound);
            buffer_.open(QIODevice::ReadOnly);
            player.setSourceDevice(&buffer_, QUrl(QStringLiteral("file:///audio.wav")));
        } else {
            player.setSource(mediaUrl(source));
        }
        if (!active_) return false;
        if (mode != 0) {
            player.play();
            return active_ || result_;
        }
        QEventLoop loop;
        wait_ = &loop;
        const auto clear = qScopeGuard([&] { wait_ = nullptr; });
        player.play();
        if (active_) loop.exec();
        return result_;
    }
    bool stop() {
        const auto wasActive = std::exchange(active_, false);
        ++generation_;
        player.stop();
        if (wait_) wait_->quit();
        return wasActive;
    }
    void close() {
        stop();
        player.setSource({});
        buffer_.close();
        pending_ = -1;
        if (video_ && video_->isFullScreen()) video_->setFullScreen(false);
    }
    void fail(const QString &message) {
        if (!std::exchange(active_, false)) return;
        if (wait_) wait_->quit();
        if (error) {
            const auto generation = generation_;
            const auto details = message.isEmpty() ? QStringLiteral("Media playback failed") : message;
            QTimer::singleShot(0, this, [this, generation, details] {
                if (generation == generation_ && error) error(details);
            });
        }
    }
    void inputFailure(const QString &message) { if (error) error(message); }

protected:
    bool eventFilter(QObject *watched, QEvent *event) override {
        if (video_ && watched == video_->parentWidget() && event->type() == QEvent::Resize) fit();
        return QObject::eventFilter(watched, event);
    }

private:
    QAudioOutput audio_;
    std::unique_ptr<QAudioOutput> midiAudio_;
    QBuffer buffer_;
    QPointer<QVideoWidget> video_;
    QEventLoop *wait_ = nullptr;
    qint64 pending_ = -1;
    quint64 generation_ = 0;
    int scale_ = 1;
    bool active_ = false, result_ = false, readySent_ = false;

    void fit() {
        if (!video_ || !video_->parentWidget() || video_->isFullScreen()) return;
        auto area = video_->parentWidget()->rect();
        const auto natural = video_->videoSink()->videoSize();
        if (scale_ == 0 && !natural.isEmpty()) area.setSize(natural);
        video_->setGeometry(area);
    }
};

class WaveCollection final : public Player {
public:
    using Player::Player;
    QList<QPair<QString, QString>> items;

    void load(const QString &encoded) {
        static const QRegularExpression entry(QStringLiteral(R"entry('([^']*)'\s*=\s*(?:"([^"]*)"|(\[(?:ZIP[0-9a-fA-F]+)?\]))\s*)entry"));
        auto matches = entry.globalMatch(encoded);
        while (matches.hasNext()) {
            const auto one = matches.next();
            items.append({one.captured(1), one.captured(3).isEmpty() ? one.captured(2) : one.captured(3)});
        }
    }

    bool playItem(const QVariant &identifier, bool names, int mode) {
        bool numeric;
        auto index = identifier.toInt(&numeric);
        if (names && identifier.metaType().id() == QMetaType::QString) {
            const auto key = identifier.toString();
            for (qsizetype i = 0; i < items.size(); ++i)
                if (items.at(i).first == key) { index = int(i); numeric = true; break; }
        }
        if (!numeric || index < 0 || index >= items.size()) {
            inputFailure(QStringLiteral("Wave array item not found"));
            return false;
        }
        const auto &data = items.at(index).second;
        return play(data.startsWith('[') ? QString() : data, HiasmAssets::embedded(data), mode);
    }
};

class CaptureBuffer final : public QIODevice {
public:
    QByteArray data;
    qint64 readData(char *, qint64) override { return -1; }
    qint64 writeData(const char *source, qint64 count) override {
        if (count < 0 || count > 256 * 1024 * 1024 - data.size()) return -1;
        data.append(source, qsizetype(count));
        return count;
    }
};

class Recorder final : public QObject {
public:
    using QObject::QObject;
    ~Recorder() override { close(); }
    int bits = 16, channels = 2, rate = 8000;
    bool autoClose = true;
    std::function<void(const QString &)> error;

    bool isOpen() const { return open_; }
    bool isRun() const { return running_; }

    void start() {
        if (open_) { resume(); return; }
        auto device = QMediaDevices::defaultAudioInput();
        QAudioFormat input;
        input.setChannelCount(channels);
        input.setSampleRate(rate);
        input.setSampleFormat(QAudioFormat::Int16);
        if (device.isNull()) {
            report(QStringLiteral("Audio input is unavailable"));
            return;
        }
        if (!device.isFormatSupported(input)) input = device.preferredFormat();
        if (!input.isValid() || input.channelCount() > 8) {
            report(QStringLiteral("Audio input PCM format is unavailable"));
            return;
        }
        capture_.open(QIODevice::WriteOnly);
        inputFormat_ = input;
        actual_ = {input.sampleRate(), input.channelCount()};
        savedBits_ = bits;
        input_ = std::make_unique<QAudioSource>(device, input);
        mixer().attach(input_.get());
        connect(input_.get(), &QAudioSource::stateChanged, this, [this](QtAudio::State state) {
            if (state == QtAudio::StoppedState && input_->error() != QtAudio::NoError) {
                running_ = false;
                QTimer::singleShot(0, this, [this] {
                    if (input_ && input_->error() != QtAudio::NoError)
                        report(QStringLiteral("Audio capture stopped"));
                });
            }
        });
        open_ = running_ = true;
        input_->start(&capture_);
    }

    void fromStream(const QByteArray &data) {
        const auto samples = readSamples(data);
        if (!samples.valid || samples.pcm.isEmpty()) { report(QStringLiteral("No PCM audio to record")); return; }
        close();
        inputFormat_ = {};
        actual_ = samples.wave ? samples.format : Format{rate, channels};
        savedBits_ = bits;
        capture_.data = samples.pcm;
        open_ = true;
    }

    void pause() {
        if (!running_) return;
        running_ = false;
        if (input_) input_->suspend();
    }
    void resume() {
        if (!open_ || running_ || !input_) return;
        input_->resume();
        running_ = true;
    }
    void close() {
        if (input_) {
            input_->disconnect(this);
            input_->stop();
            input_.reset();
        }
        capture_.close();
        capture_.data.clear();
        open_ = running_ = false;
    }
    void save(const QString &name) {
        if (!open_ || name.isEmpty()) { report(QStringLiteral("No recording or output file selected")); return; }
        const auto data = waveFile(recordedPcm(), actual_, savedBits_);
        QSaveFile file(name);
        if (data.isEmpty() || !file.open(QIODevice::WriteOnly) || file.write(data) != data.size() || !file.commit()) {
            report(QStringLiteral("Unable to save the WAV recording"));
            return;
        }
        if (autoClose) close();
    }

private:
    CaptureBuffer capture_;
    std::unique_ptr<QAudioSource> input_;
    Format actual_;
    QAudioFormat inputFormat_;
    int savedBits_ = 16;
    bool open_ = false, running_ = false;
    void report(const QString &message) { if (error) error(message); }
    QByteArray recordedPcm() const {
        if (!inputFormat_.isValid() || (inputFormat_.sampleFormat() == QAudioFormat::Int16 &&
                                        QSysInfo::ByteOrder == QSysInfo::LittleEndian))
            return capture_.data;
        const auto stride = inputFormat_.bytesPerSample();
        Samples samples{actual_};
        samples.pcm.reserve(capture_.data.size() / stride * 2);
        for (qsizetype i = 0; i + stride <= capture_.data.size(); i += stride) {
            const auto value = inputFormat_.normalizedSampleValue(capture_.data.constData() + i);
            samples.append(std::isfinite(value) ? qRound(qBound(-1.0f, value, 1.0f) * 32767) : 0);
        }
        return samples.pcm;
    }
};

}
