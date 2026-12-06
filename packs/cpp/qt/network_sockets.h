#pragma once

#include "package_utilities.h"
#include <QHostInfo>
#include <QNetworkDatagram>
#include <QPointer>
#include <QTcpServer>
#include <QTcpSocket>
#include <QUdpSocket>
#include <cstring>
#include <utility>

namespace HiasmNet {

inline const qsizetype maxFrame = 32 * 1024 * 1024;

inline QByteArray wire(const QVariant &value, int mode) {
    if (mode == 3) {
        const auto body = HiasmPackage::bytes(value);
        if (body.size() > maxFrame) return {};
        QByteArray result(4, '\0');
        qToLittleEndian(quint32(body.size()), result.data());
        return result + body;
    }
    if (mode == 0) {
        QByteArray result(4, '\0');
        qToLittleEndian(qint32(value.toInt()), result.data());
        return result;
    }
    if (mode == 2) {
        const double number = value.toDouble();
        quint64 bits;
        static_assert(sizeof(bits) == sizeof(number));
        std::memcpy(&bits, &number, sizeof(bits));
        QByteArray result(8, '\0');
        qToLittleEndian(bits, result.data());
        return result;
    }
    return HiasmPackage::bytes(value);
}

class TcpEvents : public QObject {
public:
    using QObject::QObject;
    int dataType = 1;
    std::function<void(const QString &)> connected, disconnected, failed;
    std::function<void(const QVariant &, const QString &)> received;
    std::function<void(qint64)> progress;

    void watch(QTcpSocket *socket) {
        const QString peer = socket->peerAddress().toString();
        socket->setReadBufferSize(maxFrame + 8);
        connect(socket, &QTcpSocket::connected, this, [this, socket] {
            if (connected) connected(socket->peerAddress().toString());
        });
        connect(socket, &QTcpSocket::disconnected, this, [this, socket, peer] {
            buffers_.remove(socket);
            if (disconnected) disconnected(peer.isEmpty() ? socket->peerAddress().toString() : peer);
        });
        connect(socket, &QTcpSocket::errorOccurred, this, [this, socket](auto error) {
            if (error != QAbstractSocket::RemoteHostClosedError && failed) failed(socket->errorString());
        });
        connect(socket, &QTcpSocket::bytesWritten, this, [this](qint64 length) { if (progress) progress(length); });
        connect(socket, &QTcpSocket::readyRead, this, [this, socket] {
            const auto payload = socket->readAll();
            if (dataType == 1) {
                if (received) received(QString::fromUtf8(payload), socket->peerAddress().toString());
                return;
            }
            auto &buffer = buffers_[socket];
            buffer.append(payload);
            if (buffer.size() > maxFrame + 4) {
                if (failed) failed(QStringLiteral("TCP frame exceeds the configured limit"));
                socket->abort();
                return;
            }
            QPointer<QTcpSocket> guard(socket);
            while (guard && socket->state() == QAbstractSocket::ConnectedState && buffers_.contains(socket)) {
                auto &pending = buffers_[socket];
                if (dataType == 3 && pending.size() >= 4 &&
                    qFromLittleEndian<quint32>(pending.constData()) > maxFrame) {
                    if (failed) failed(QStringLiteral("TCP frame exceeds the configured limit"));
                    if (guard) guard->abort();
                    break;
                }
                const auto decoded = take(pending);
                if (!decoded.isValid()) break;
                if (received) received(decoded, socket->peerAddress().toString());
            }
        });
        connect(socket, &QObject::destroyed, this, [this, socket] { buffers_.remove(socket); });
    }

private:
    QHash<QTcpSocket *, QByteArray> buffers_;

    QVariant take(QByteArray &buffer) const {
        if (buffer.size() < (dataType == 2 ? 8 : 4)) return {};
        if (dataType == 0) {
            const auto number = qFromLittleEndian<qint32>(buffer.constData());
            buffer.remove(0, 4);
            return number;
        }
        if (dataType == 2) {
            const auto bits = qFromLittleEndian<quint64>(buffer.constData());
            double number;
            std::memcpy(&number, &bits, sizeof(number));
            buffer.remove(0, 8);
            return number;
        }
        const auto count = qFromLittleEndian<quint32>(buffer.constData());
        if (count > maxFrame || buffer.size() < qsizetype(count) + 4) return {};
        auto stream = std::make_shared<QBuffer>();
        stream->setData(buffer.mid(4, count));
        stream->open(QIODevice::ReadOnly);
        buffer.remove(0, count + 4);
        return QVariant::fromValue(HiasmPackage::Stream(stream));
    }
};

inline bool validPort(qint64 port, bool ephemeral = false) { return port >= (ephemeral ? 0 : 1) && port <= 65535; }

class TcpClient final : public TcpEvents {
public:
    explicit TcpClient(QObject *parent) : TcpEvents(parent) {
        connect(&socket, &QTcpSocket::connected, this, [this] {
            if (!pending_.isEmpty()) socket.write(std::exchange(pending_, {}));
        });
        watch(&socket);
    }
    ~TcpClient() override {
        socket.disconnect(this);
        socket.abort();
    }
    void open(const QString &host, qint64 port) {
        if (host.isEmpty() || !validPort(port)) {
            if (failed) failed(QStringLiteral("Invalid TCP address or port"));
            return;
        }
        pending_.clear();
        socket.abort();
        socket.connectToHost(host, quint16(port));
    }
    void close() {
        pending_.clear();
        socket.disconnectFromHost();
    }
    void send(const QByteArray &frame) {
        const auto state = socket.state();
        if (state == QAbstractSocket::ConnectedState) {
            socket.write(frame);
        } else if (state == QAbstractSocket::ConnectingState || state == QAbstractSocket::HostLookupState) {
            if (frame.size() <= maxFrame + 4 - pending_.size()) pending_ += frame;
            else if (failed) failed(QStringLiteral("TCP send queue exceeds the configured limit"));
        }
    }
    bool active() const { return socket.state() == QAbstractSocket::ConnectedState; }
    QTcpSocket socket;

private:
    QByteArray pending_;
};

class TcpServer final : public TcpEvents {
public:
    explicit TcpServer(QObject *parent) : TcpEvents(parent) {
        connect(&server, &QTcpServer::newConnection, this, [this] {
            while (auto *peer = server.nextPendingConnection()) {
                clients.append(peer);
                watch(peer);
                connect(peer, &QTcpSocket::disconnected, this, [this, peer] {
                    clients.removeAll(peer);
                    peer->deleteLater();
                });
                if (connected) connected(peer->peerAddress().toString());
            }
        });
    }
    ~TcpServer() override {
        const auto peers = server.findChildren<QTcpSocket *>();
        for (auto *peer : peers) peer->disconnect(this);
    }
    bool open(const QString &address, qint64 port) {
        server.close();
        const auto ip = address.isEmpty() ? QHostAddress(QHostAddress::AnyIPv4) : QHostAddress(address);
        const auto ok = !ip.isNull() && validPort(port, true) && server.listen(ip, quint16(port));
        if (!ok && failed) failed(server.errorString());
        return ok;
    }
    void closeAll(const QString &address = {}) {
        const auto active = clients;
        for (auto *peer : active)
            if (address.isEmpty() || address == peer->peerAddress().toString()) peer->disconnectFromHost();
    }
    void close() { server.close(); closeAll(); }
    void send(const QByteArray &frame, const QString &address = {}) {
        for (auto *peer : std::as_const(clients))
            if (address.isEmpty() || address == peer->peerAddress().toString()) peer->write(frame);
    }
    QStringList addresses() const {
        QStringList result;
        for (auto *peer : clients) result.append(peer->peerAddress().toString());
        return result;
    }
    QTcpServer server;
    QList<QTcpSocket *> clients;
};

class Datagram final : public QObject {
public:
    explicit Datagram(QObject *parent) : QObject(parent) {
        connect(&socket, &QUdpSocket::readyRead, this, [this] { if (!manual) receive(); });
        connect(&socket, &QUdpSocket::errorOccurred, this, [this](auto) { if (failed) failed(socket.errorString()); });
    }
    bool open(const QString &host, qint64 port) {
        socket.close();
        const auto address = host.isEmpty() ? QHostAddress(QHostAddress::AnyIPv4) : QHostAddress(host);
        if (address.isNull() || !validPort(port, true)) {
            if (failed) failed(QStringLiteral("Invalid UDP local address or port"));
            return false;
        }
        return socket.bind(address, quint16(port));
    }
    void send(const QString &host, qint64 port, const QByteArray &bytes) {
        QHostAddress destination(host);
        if (destination.isNull()) {
            const auto addresses = QHostInfo::fromName(host).addresses();
            if (!addresses.isEmpty()) destination = addresses.first();
        }
        if (destination.isNull() || !validPort(port)) {
            if (failed) failed(QStringLiteral("Invalid UDP destination"));
            return;
        }
        socket.writeDatagram(bytes, destination, quint16(port));
    }
    void receive(const QString &wanted = {}) {
        while (socket.hasPendingDatagrams()) {
            auto item = socket.receiveDatagram();
            const auto ip = item.senderAddress().toString();
            if (!wanted.isEmpty() && wanted != ip) continue;
            receivedIP = ip;
            receivedPort = item.senderPort();
            if (received) received(item.data());
            if (manual) return;
        }
    }
    QUdpSocket socket;
    bool manual = false;
    QString receivedIP;
    int receivedPort = 0;
    std::function<void(const QByteArray &)> received;
    std::function<void(const QString &)> failed;
};

}
