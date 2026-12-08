#include "legacy_debug.h"

#include <QFile>
#include <QNetworkDatagram>
#include <QtEndian>
#include <utility>

namespace {
constexpr quint32 stepCommand = 1;
constexpr quint32 selectCommand = 3;
}

LegacyDebugSession::LegacyDebugSession(bool pause, int delay, bool flatAssembler) : pause_(pause), flatAssembler_(flatAssembler) {
    animation_.setInterval(delay);
    animation_.setSingleShot(true);
    connect(&socket_, &QUdpSocket::readyRead, this, &LegacyDebugSession::receiveEvents);
    connect(&animation_, &QTimer::timeout, this, [this] { acknowledge(std::exchange(waiting_, 0)); });
}

bool LegacyDebugSession::start() {
    return workspace_.isValid() && socket_.bind(QHostAddress::LocalHost, 0, QAbstractSocket::DontShareAddress);
}

bool LegacyDebugSession::loadPoints() {
    QFile file(mapPath());
    if (!file.open(QIODevice::ReadOnly)) return false;
    while (!file.atEnd()) {
        const auto fields = file.readLine().trimmed().split('\t');
        if (fields.size() != 5) return false;
        bool pointOk, sourceOk, targetOk;
        const auto point = fields.at(0).toUInt(&pointOk);
        const auto source = fields.at(1).toInt(&sourceOk), target = fields.at(3).toInt(&targetOk);
        if (!pointOk || !sourceOk || !targetOk) return false;
        links_.insert(point, {source, QString::fromUtf8(fields.at(2)), target, QString::fromUtf8(fields.at(4))});
    }
    return true;
}

void LegacyDebugSession::resume(bool step) {
    pause_ = step;
    acknowledge(std::exchange(waiting_, 0));
}

void LegacyDebugSession::acknowledge(quint32 point) {
    QByteArray response(flatAssembler_ ? 4 : 8, '\0');
    qToLittleEndian(stepCommand, response.data());
    if (!flatAssembler_) qToLittleEndian(point, response.data() + 4);
    socket_.writeDatagram(response, QHostAddress::LocalHost, peerPort_);
}

void LegacyDebugSession::receiveEvents() {
    while (socket_.hasPendingDatagrams()) {
        const auto datagram = socket_.receiveDatagram(145);
        const auto data = datagram.data();
        if (datagram.senderAddress() != QHostAddress::LocalHost || data.size() < 16 || data.size() > 144 ||
            qFromLittleEndian<quint32>(data.constData()) != selectCommand ||
            (peerPort_ && datagram.senderPort() != peerPort_)) continue;
        peerPort_ = quint16(datagram.senderPort());
        const auto point = qFromLittleEndian<quint32>(data.constData() + 4);
        const auto link = links_.constFind(point);
        if (link == links_.cend() || waiting_) {
            acknowledge(point);
            continue;
        }
        waiting_ = point;
        emit linkReached(link->source, link->sourcePort, link->target, link->targetPort, pause_);
        if (pause_) continue;
        if (animation_.interval() > 0) animation_.start();
        else acknowledge(std::exchange(waiting_, 0));
    }
}
