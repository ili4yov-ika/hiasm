#pragma once

#include "package_utilities.h"
#include <QAudioDevice>
#include <QAudioInput>
#include <QCamera>
#include <QMediaCaptureSession>
#include <QMediaDevices>
#include <QMediaFormat>
#include <QMediaRecorder>
#include <QTemporaryDir>
#include <QVideoFrame>
#include <QVideoFrameInput>
#include <QVideoSink>
#if defined(Q_OS_MACOS) && QT_CONFIG(permissions)
#include <QPermissions>
#endif
#include <functional>
#include <utility>

namespace HiasmMedia {

class Capture final : public QObject {
public:
    enum Source { CameraAndMicrophone, CameraOnly, MicrophoneOnly, Frames };

    explicit Capture(QObject *parent) : QObject(parent) {
        session_.setRecorder(&recorder_);
        session_.setVideoSink(&sink_);
        connect(&sink_, &QVideoSink::videoFrameChanged, this, [this](const QVideoFrame &video) {
            if (!frame || !video.isValid()) return;
            const auto image = video.toImage();
            if (!image.isNull()) frame(image);
        });
        connect(&input_, &QVideoFrameInput::readyToSendVideoFrame, this, [this] {
            if (source == Frames && staging_ && !stopping_ && nextFrame) nextFrame();
        }, Qt::QueuedConnection);
        connect(&camera_, &QCamera::errorOccurred, this, [this](QCamera::Error code, const QString &message) {
            if (code != QCamera::NoError) captureFailed(message);
        });
        connect(&recorder_, &QMediaRecorder::errorOccurred, this, [this](QMediaRecorder::Error code, const QString &message) {
            if (code != QMediaRecorder::NoError) captureFailed(message);
        });
        connect(&recorder_, &QMediaRecorder::recorderStateChanged, this, [this](QMediaRecorder::RecorderState state) {
            if (state == QMediaRecorder::StoppedState && staging_)
                QTimer::singleShot(0, this, [this] { completeRecording(); });
        });
    }

    Source source = CameraAndMicrophone;
    int framesPerSecond = 30;
    std::function<void(const QImage &)> frame;
    std::function<void()> nextFrame;
    std::function<void(const QString &)> recorded;
    std::function<void(const QString &)> error;

    static QString cameras() { return deviceNames(QMediaDevices::videoInputs()); }
    static QString microphones() { return deviceNames(QMediaDevices::audioInputs()); }

    HiasmPackage::Stream stream() const {
        if (completedFile_.isEmpty()) return {};
        auto file = std::make_shared<QFile>(completedFile_);
        if (!file->open(QIODevice::ReadOnly)) return {};
        return file;
    }

    void preview(qint64 index) {
        if (busy()) return;
        const auto device = selectDevice(index, QMediaDevices::defaultVideoInput(), QMediaDevices::videoInputs());
        if (device.isNull()) {
            report("The selected camera is unavailable.");
            return;
        }
        authorize(true, false, [this, device] { startCamera(device); });
    }

    void record(const QString &path, qint64 cameraIndex, qint64 audioIndex) {
        if (busy()) return;
        if (path.trimmed().isEmpty()) {
            report("Choose a file for the recording.");
            return;
        }
        const bool video = source == CameraAndMicrophone || source == CameraOnly;
        const bool audio = source == CameraAndMicrophone || source == MicrophoneOnly;
        const QCameraDevice camera = video ? selectDevice(cameraIndex, QMediaDevices::defaultVideoInput(),
            QMediaDevices::videoInputs()) : QCameraDevice{};
        const QAudioDevice microphone = audio ? selectDevice(audioIndex, QMediaDevices::defaultAudioInput(),
            QMediaDevices::audioInputs()) : QAudioDevice{};
        if (video && camera.isNull()) {
            report("The selected camera is unavailable.");
            return;
        }
        if (audio && microphone.isNull()) {
            report("The selected audio input is unavailable.");
            return;
        }
        auto destination = QFileInfo(path);
        if (destination.suffix().isEmpty()) destination.setFile(path + (source == MicrophoneOnly ? ".wav" : ".mp4"));
        const auto container = fileFormat(destination.suffix().toLower());
        if (container == QMediaFormat::UnspecifiedFormat) {
            report("Use MP4, MKV or WebM for video, or WAV or M4A for audio.");
            return;
        }
        const bool audioContainer = container == QMediaFormat::Wave || container == QMediaFormat::Mpeg4Audio;
        if (audioContainer && source != MicrophoneOnly) {
            report("Choose a video container when recording video.");
            return;
        }
        if (!destination.absoluteDir().exists() || destination.exists()) {
            report("Choose a new recording file in an existing directory.");
            return;
        }
        authorize(video, audio, [this, camera, microphone, destination, container] {
            startRecording(camera, microphone, destination, container);
        });
    }

    void sendFrame(const QVariant &value) {
        if (source != Frames || !staging_ || stopping_) return;
        const auto image = value.value<QImage>();
        if (image.isNull()) {
            report("The frame input expects an image.");
            return;
        }
        QVideoFrame packet(image);
        const int rate = qBound(1, framesPerSecond, 120);
        packet.setStartTime(frameIndex_ * 1000000 / rate);
        packet.setEndTime((frameIndex_ + 1) * 1000000 / rate);
        if (input_.sendVideoFrame(packet)) ++frameIndex_;
    }

    void stop() {
        ++action_;
        waitingForPermission_ = false;
        if (!staging_) {
            detachInputs();
            return;
        }
        if (stopping_) return;
        stopping_ = true;
        recorder_.stop();
    }

private:
    template <class Device>
    static QString deviceNames(const QList<Device> &devices) {
        QStringList names;
        for (const auto &device : devices) names.append(device.description());
        return names.join(u'\n');
    }

    template <class Device>
    static Device selectDevice(qint64 index, const Device &defaultDevice, const QList<Device> &devices) {
        if (index == -1) return defaultDevice;
        return index >= 0 && index < devices.size() ? devices.at(index) : Device{};
    }

    static QMediaFormat::FileFormat fileFormat(const QString &extension) {
        if (extension == "mp4") return QMediaFormat::MPEG4;
        if (extension == "mkv") return QMediaFormat::Matroska;
        if (extension == "webm") return QMediaFormat::WebM;
        if (extension == "wav") return QMediaFormat::Wave;
        if (extension == "m4a") return QMediaFormat::Mpeg4Audio;
        return QMediaFormat::UnspecifiedFormat;
    }

    bool busy() const {
        if (!staging_ && !waitingForPermission_) return false;
        report("Stop the current capture before starting another recording or preview.");
        return true;
    }

#if defined(Q_OS_MACOS) && QT_CONFIG(permissions)
    bool allowPermission(const QPermission &permission, const char *denied, std::function<void()> resume) {
        const auto status = qApp->checkPermission(permission);
        if (status == Qt::PermissionStatus::Granted) return true;
        if (status == Qt::PermissionStatus::Denied) {
            waitingForPermission_ = false;
            report(denied);
            return false;
        }
        waitingForPermission_ = true;
        const auto action = action_;
        qApp->requestPermission(permission, this, [this, action, denied, resume = std::move(resume)](const QPermission &result) {
            if (action != action_) return;
            waitingForPermission_ = false;
            if (result.status() == Qt::PermissionStatus::Granted) resume();
            else report(denied);
        });
        return false;
    }
#endif

    void authorize([[maybe_unused]] bool video, [[maybe_unused]] bool audio, const std::function<void()> &task) {
#if defined(Q_OS_MACOS) && QT_CONFIG(permissions)
        const auto resume = [this, video, audio, task] { authorize(video, audio, task); };
        if (video && !allowPermission(QCameraPermission{}, "Camera access was denied.", resume)) return;
        if (audio && !allowPermission(QMicrophonePermission{}, "Microphone access was denied.", resume)) return;
#endif
        task();
    }

    void startCamera(const QCameraDevice &camera) {
        if (camera_.isActive() && camera_.cameraDevice() == camera) return;
        camera_.setCameraDevice(camera);
        session_.setCamera(&camera_);
        camera_.start();
    }

    void startRecording(const QCameraDevice &camera, const QAudioDevice &audio,
                        const QFileInfo &destination, QMediaFormat::FileFormat container) {
        auto staging = std::make_unique<QTemporaryDir>(destination.absoluteDir().filePath(".hiasm-capture-XXXXXX"));
        if (!staging->isValid()) {
            report("Could not create a temporary recording in the output directory.");
            return;
        }
        staging_ = std::move(staging);
        destination_ = destination.absoluteFilePath();
        stagedFile_ = staging_->filePath(destination.fileName());
        frameIndex_ = 0;
        failed_ = false;
        stopping_ = false;
        if (camera.isNull()) {
            camera_.stop();
            session_.setCamera(nullptr);
        } else {
            startCamera(camera);
        }
        if (!staging_ || failed_) return;
        if (!audio.isNull()) audio_.setDevice(audio);
        session_.setAudioInput(audio.isNull() ? nullptr : &audio_);
        session_.setVideoFrameInput(source == Frames ? &input_ : nullptr);
        recorder_.setMediaFormat(QMediaFormat(container));
        recorder_.setVideoFrameRate(source == Frames ? qBound(1, framesPerSecond, 120) : 0);
        recorder_.setOutputLocation(QUrl::fromLocalFile(stagedFile_));
        recorder_.record();
        if (staging_ && recorder_.recorderState() == QMediaRecorder::StoppedState && !failed_)
            captureFailed(trMessage("The recorder could not start."));
    }

    void detachInputs() {
        camera_.stop();
        session_.setCamera(nullptr);
        session_.setAudioInput(nullptr);
        session_.setVideoFrameInput(nullptr);
    }

    void captureFailed(const QString &message) {
        if (staging_ && !failed_) {
            failed_ = true;
            if (recorder_.recorderState() == QMediaRecorder::StoppedState)
                QTimer::singleShot(0, this, [this] { completeRecording(); });
            else stop();
        }
        if (error) error(message.isEmpty() ? trMessage("Capture failed.") : message);
    }

    void completeRecording() {
        if (!staging_ || recorder_.recorderState() != QMediaRecorder::StoppedState) return;
        auto staging = std::move(staging_);
        stopping_ = false;
        detachInputs();
        if (std::exchange(failed_, false)) return;
        const auto actual = recorder_.actualLocation().toLocalFile();
        const auto file = actual.isEmpty() ? stagedFile_ : actual;
        if (QFileInfo(file).size() <= 0 || !QFile::rename(file, destination_)) {
            report("Could not finalize the recording. The output file must be new.");
            return;
        }
        completedFile_ = destination_;
        if (recorded) recorded(completedFile_);
    }

    static QString trMessage(const char *text) { return QCoreApplication::translate("MediaCapture", text); }
    void report(const char *text) const { if (error) error(trMessage(text)); }

    QCamera camera_;
    QAudioInput audio_;
    QVideoSink sink_;
    QVideoFrameInput input_;
    // Keep the staging directory alive until the media backend releases its files.
    std::unique_ptr<QTemporaryDir> staging_;
    QMediaRecorder recorder_;
    QMediaCaptureSession session_;
    QString destination_, stagedFile_, completedFile_;
    qint64 frameIndex_ = 0;
    quint64 action_ = 0;
    bool waitingForPermission_ = false;
    bool stopping_ = false;
    bool failed_ = false;
};

} // namespace HiasmMedia
