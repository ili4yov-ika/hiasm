#pragma once

#include "package_assets.h"

#include <QAudioOutput>
#include <QBuffer>
#include <QEvent>
#include <QEventLoop>
#include <QFileInfo>
#include <QMediaPlayer>
#include <QPointer>
#include <QVideoWidget>
#include <functional>

namespace HiasmMedia {

class Player : public QObject {
public:
    explicit Player(QObject *parent) : QObject(parent) {
        player.setAudioOutput(&audio_);
        connect(&player, &QMediaPlayer::mediaStatusChanged, this, [this](QMediaPlayer::MediaStatus status) {
            if (status == QMediaPlayer::EndOfMedia && ended) ended();
            if ((status == QMediaPlayer::InvalidMedia || status == QMediaPlayer::EndOfMedia) && wait_) wait_->quit();
        });
        connect(&player, &QMediaPlayer::errorOccurred, this, [this] {
            if (wait_) wait_->quit();
        });
    }
    ~Player() override { close(); delete video_; }

    QMediaPlayer player;
    std::function<void()> ended;

    void setVideo(QWidget *surface, int scale) {
        if (video_ && video_->parentWidget() != surface) delete video_;
        if (!surface) return;
        if (!video_) {
            video_ = new QVideoWidget(surface);
            surface->installEventFilter(this);
            player.setVideoOutput(video_);
        }
        video_->setAspectRatioMode(scale == 2 ? Qt::IgnoreAspectRatio : Qt::KeepAspectRatio);
        video_->setGeometry(surface->rect());
        video_->show();
    }
    void play(const QString &source, const QByteArray &sound, int mode) {
        if (source.isEmpty() && sound.isEmpty()) return;
        close();
        player.setLoops(mode == 2 ? QMediaPlayer::Infinite : QMediaPlayer::Once);
        if (!sound.isEmpty()) {
            buffer_.setData(sound);
            buffer_.open(QIODevice::ReadOnly);
            player.setSourceDevice(&buffer_, QUrl(QStringLiteral("file:///audio.wav")));
        } else {
            const QUrl url(source);
            player.setSource(url.scheme().startsWith(QStringLiteral("http")) ? url :
                             QUrl::fromLocalFile(QFileInfo(source).absoluteFilePath()));
        }
        player.play();
        if (mode == 0 && player.error() == QMediaPlayer::NoError &&
            player.mediaStatus() != QMediaPlayer::InvalidMedia && player.mediaStatus() != QMediaPlayer::EndOfMedia) {
            QEventLoop loop;
            wait_ = &loop;
            loop.exec();
            wait_ = nullptr;
        }
    }
    void stop() { player.stop(); if (wait_) wait_->quit(); }
    void close() {
        stop();
        player.setSource({});
        buffer_.close();
    }

protected:
    bool eventFilter(QObject *watched, QEvent *event) override {
        if (video_ && watched == video_->parentWidget() && event->type() == QEvent::Resize)
            video_->setGeometry(video_->parentWidget()->rect());
        return QObject::eventFilter(watched, event);
    }

private:
    QAudioOutput audio_;
    QBuffer buffer_;
    QPointer<QVideoWidget> video_;
    QEventLoop *wait_ = nullptr;
};

}
