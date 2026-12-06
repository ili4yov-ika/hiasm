#pragma once

#include "network_ports.h"
#include <QPointer>
#include <QSet>
#include <QTcpServer>
#include <QTcpSocket>

namespace HiasmNet {

class Proxy final : public QObject {
public:
    explicit Proxy(QObject *parent) : QObject(parent) {
        network_.setProxy(QNetworkProxy::NoProxy);
        connect(&listener, &QTcpServer::newConnection, this, [this] {
            while (auto *peer = listener.nextPendingConnection()) {
                clients_.insert(peer);
                peer->setReadBufferSize(65536);
                connect(peer, &QTcpSocket::disconnected, this, [this, peer] {
                    clients_.remove(peer);
                    peer->deleteLater();
                });
                connect(peer, &QTcpSocket::readyRead, this, [this, peer] {
                    if (peer->property("forwarded").toBool()) {
                        peer->readAll();
                        return;
                    }
                    const auto data = peer->peek(65536);
                    const auto end = data.indexOf("\r\n\r\n");
                    if (end < 0 && data.size() < 65536) return;
                    peer->setProperty("forwarded", true);
                    peer->readAll();
                    if (end < 0) { respond(peer, "431 Request Header Fields Too Large", {}); return; }
                    forward(peer, data.left(end));
                });
            }
        });
    }
    ~Proxy() override {
        const auto peers = listener.findChildren<QTcpSocket *>();
        for (auto *peer : peers) peer->disconnect(this);
    }
    QTcpServer listener;
    std::function<void(const QString &)> visited, error;

    void open(const QString &ip, int port, int servicePort, bool authorization, QStringList users) {
        close();
        allowedPort_ = servicePort;
        auth_ = authorization;
        users_ = std::move(users);
        const auto address = ip.isEmpty() ? QHostAddress(QHostAddress::LocalHost) : QHostAddress(ip);
        if (address.isNull() || port < 0 || port > 65535 || !listener.listen(address, quint16(port)))
            if (error) error(listener.errorString());
    }
    void close() {
        listener.close();
        const auto peers = clients_;
        for (auto *peer : peers) peer->disconnectFromHost();
    }
    int count() const { return int(clients_.size()); }

private:
    QNetworkAccessManager network_;
    QSet<QTcpSocket *> clients_;
    QStringList users_;
    int allowedPort_ = 80;
    bool auth_ = false;

    static void respond(QTcpSocket *peer, const QByteArray &status, const QByteArray &body, const QByteArray &headers = {}) {
        peer->write("HTTP/1.1 " + status + "\r\nConnection: close\r\nContent-Length: " +
                    QByteArray::number(body.size()) + "\r\n" + headers + "\r\n" + body);
        peer->disconnectFromHost();
    }

    void forward(QTcpSocket *peer, const QByteArray &header) {
        const auto lines = header.split('\n');
        const auto parts = lines.value(0).simplified().split(' ');
        const auto method = parts.value(0);
        const auto url = QUrl::fromEncoded(parts.value(1), QUrl::StrictMode);
        if (parts.size() != 3 || !url.isValid() || url.host().isEmpty() || !url.userInfo().isEmpty()) {
            respond(peer, "400 Bad Request", {});
            return;
        }
        if ((method != "GET" && method != "HEAD") || url.scheme() != "http" || url.port(80) != allowedPort_) {
            respond(peer, "501 Not Implemented", {});
            return;
        }
        if (auth_) {
            QByteArray account;
            for (const auto &line : lines) {
                if (!line.toLower().startsWith("proxy-authorization:")) continue;
                const auto credential = line.mid(line.indexOf(':') + 1).trimmed();
                if (credential.toLower().startsWith("basic ")) account = QByteArray::fromBase64(credential.mid(6));
            }
            if (account.isEmpty() || !users_.contains(QString::fromUtf8(account))) {
                respond(peer, "407 Proxy Authentication Required", {}, "Proxy-Authenticate: Basic realm=\"HiAsm\"\r\n");
                return;
            }
        }
        if (visited) visited(url.toString(QUrl::RemoveUserInfo));
        QNetworkRequest request(url);
        request.setTransferTimeout(15000);
        request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
        auto *reply = method == "HEAD" ? network_.head(request) : network_.get(request);
        QPointer<QTcpSocket> guard(peer);
        connect(peer, &QTcpSocket::disconnected, reply, &QNetworkReply::abort);
        connect(reply, &QNetworkReply::readyRead, this, [reply] {
            if (reply->bytesAvailable() > 32 * 1024 * 1024) reply->abort();
        });
        connect(reply, &QNetworkReply::finished, this, [reply, guard] {
            reply->deleteLater();
            if (!guard || guard->state() != QAbstractSocket::ConnectedState) return;
            const auto code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            if (code < 100 || code > 599 || reply->error() == QNetworkReply::OperationCanceledError) {
                respond(guard, "502 Bad Gateway", {});
                return;
            }
            const auto type = reply->rawHeader("Content-Type");
            QByteArray headers;
            if (!type.contains('\r') && !type.contains('\n') && !type.isEmpty()) headers += "Content-Type: " + type + "\r\n";
            auto reason = reply->attribute(QNetworkRequest::HttpReasonPhraseAttribute).toByteArray();
            reason.replace("\r", "");
            reason.replace("\n", "");
            respond(guard, QByteArray::number(code) + ' ' + reason, reply->readAll(), headers);
        });
    }
};

}
