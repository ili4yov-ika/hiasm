#pragma once

#include <QHash>
#include <QTemporaryDir>
#include <QTimer>
#include <QUdpSocket>

class LegacyDebugSession final : public QObject {
    Q_OBJECT
public:
    LegacyDebugSession(bool pause, int delay, bool flatAssembler);
    bool start();
    quint16 port() const { return socket_.localPort(); }
    QString mapPath() const { return workspace_.filePath("points.tsv"); }
    bool loadPoints();
    void resume(bool step);

signals:
    void linkReached(int source, const QString &sourcePort, int target, const QString &targetPort, bool paused);

private:
    struct Link {
        int source;
        QString sourcePort;
        int target;
        QString targetPort;
    };
    void receiveEvents();
    void acknowledge(quint32 point);

    QTemporaryDir workspace_;
    QUdpSocket socket_;
    QHash<quint32, Link> links_;
    QTimer animation_;
    quint16 peerPort_ = 0;
    quint32 waiting_ = 0;
    bool pause_;
    const bool flatAssembler_;
};
