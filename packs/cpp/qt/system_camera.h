#pragma once

#include "package_utilities.h"
#include <QCamera>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QInputDialog>
#include <QLabel>
#include <QMediaCaptureSession>
#include <QMediaDevices>
#include <QMediaRecorder>
#include <QResizeEvent>
#include <QVideoFrame>
#include <QVideoSink>
#include <QWidget>
#include <functional>

namespace HiasmSystem {

class Camera final : public QObject {
public:
    explicit Camera(QObject *parent) : QObject(parent), camera_(QMediaDevices::defaultVideoInput()) {
        controls_.setCamera(&camera_);
        controls_.setRecorder(&recorder_);
        controls_.setVideoSink(&sink_);
        connect(&camera_, &QCamera::activeChanged, this, [this](bool active) {
            if (active && connected) connected(handle());
        });
        connect(&sink_, &QVideoSink::videoFrameChanged, this, [this](const QVideoFrame &frame) {
            if (clock_.isValid() && clock_.elapsed() < delay) return;
            clock_.start();
            image_ = frame.toImage();
            render();
            if (progress) progress();
        });
    }

    ~Camera() override { close(); delete view_; }
    int delay = 33, style = 1;
    std::function<void(qint64)> connected;
    std::function<void()> progress;

    void start(QWidget &form, qint64 target) {
        QWidget *parent = target ? QWidget::find(WId(target)) : &form;
        if (!parent) return;
        if (view_ && (view_->parentWidget() != parent || view_->isWindow() == bool(target))) delete view_;
        if (!view_) {
            view_ = new QLabel(parent, target ? Qt::Widget : Qt::Window);
            view_->setAlignment(Qt::AlignCenter);
            if (target) parent->installEventFilter(this);
            else {
                view_->setWindowTitle(tr("Camera"));
                view_->resize(480, 360);
            }
        }
        if (target) view_->setGeometry(parent->rect());
        view_->show();
        if (!camera_.cameraDevice().isNull()) camera_.start();
    }
    void close() {
        recorder_.stop();
        camera_.stop();
        if (view_) view_->hide();
    }
    qint64 handle() const { return view_ ? qint64(view_->winId()) : 0; }
    void copy() const { if (!image_.isNull()) QGuiApplication::clipboard()->setImage(image_); }
    bool save(const QString &path) const { return !path.isEmpty() && !image_.isNull() && image_.save(path, "BMP"); }
    void record(const QString &file) {
        if (file.isEmpty() || !camera_.isActive()) return;
        recorder_.setOutputLocation(QUrl::fromLocalFile(QFileInfo(file).absoluteFilePath()));
        recorder_.record();
    }
    void stopRecording() { recorder_.stop(); }
    void chooseDevice(QWidget &form) {
        const auto devices = QMediaDevices::videoInputs();
        QStringList names;
        for (const auto &device : devices) names.append(device.description());
        if (names.isEmpty()) return;
        bool ok = false;
        const auto name = QInputDialog::getItem(&form, tr("Camera"), tr("Device"), names, 0, false, &ok);
        if (ok) camera_.setCameraDevice(devices.at(names.indexOf(name)));
    }
    void chooseFormat(QWidget &form) {
        const auto formats = camera_.cameraDevice().videoFormats();
        QStringList names;
        for (const auto &format : formats) {
            const auto size = format.resolution();
            names.append(QStringLiteral("%1 × %2, %3 fps").arg(size.width()).arg(size.height()).arg(format.maxFrameRate()));
        }
        if (names.isEmpty()) return;
        bool ok = false;
        const auto format = QInputDialog::getItem(&form, tr("Camera"), tr("Resolution"), names, 0, false, &ok);
        if (ok) camera_.setCameraFormat(formats.at(names.indexOf(format)));
    }
    void chooseQuality(QWidget &form) {
        bool ok = false;
        const auto quality = QInputDialog::getInt(&form, tr("Camera"), tr("Video quality"), recorder_.quality(), 0, 4, 1, &ok);
        if (ok) recorder_.setQuality(QMediaRecorder::Quality(quality));
    }
private:
    bool eventFilter(QObject *watched, QEvent *event) override {
        if (view_ && !view_->isWindow() && watched == view_->parentWidget() && event->type() == QEvent::Resize) {
            view_->setGeometry(view_->parentWidget()->rect());
            render();
        }
        return QObject::eventFilter(watched, event);
    }
    void render() {
        if (!view_ || image_.isNull()) return;
        const auto frame = QPixmap::fromImage(image_);
        view_->setPixmap(style ? frame.scaled(view_->size(), Qt::IgnoreAspectRatio, Qt::SmoothTransformation) : frame);
    }
    QMediaCaptureSession controls_;
    QCamera camera_;
    QMediaRecorder recorder_;
    QVideoSink sink_;
    QPointer<QLabel> view_;
    QElapsedTimer clock_;
    QImage image_;
};

}
