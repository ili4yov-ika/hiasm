#pragma once

#include "network_ports.h"
#include <QPointer>
#include <QSslSocket>
#include <QTimer>
#include <QXmlStreamReader>
#include <QXmlStreamWriter>

namespace HiasmNet {

class Jabber final : public QObject {
public:
    explicit Jabber(QObject *parent) : QObject(parent) {
        timer_.setSingleShot(true);
        connect(&timer_, &QTimer::timeout, this, [this] { fail(QStringLiteral("XMPP connection timed out")); });
        connect(&socket_, &QSslSocket::connected, this, [this] {
            if (!direct_) restart();
        });
        connect(&socket_, &QSslSocket::encrypted, this, [this] { restart(); });
        connect(&socket_, &QSslSocket::readyRead, this, [this] { parse(); });
        connect(&socket_, &QSslSocket::errorOccurred, this, [this](QAbstractSocket::SocketError) {
            fail(socket_.errorString());
        });
        connect(&socket_, &QSslSocket::disconnected, this, [this] { state_ = Stopped; timer_.stop(); });
    }
    void open(QString host, int port, const QString &jid, QString password, const QString &caFile) {
        close();
        const auto address = jid.section(u'/', 0, 0).split(u'@');
        if (address.size() != 2 || address.first().isEmpty() || address.last().isEmpty() ||
            port < 1 || port > 65535) {
            if (error) error(QStringLiteral("Specify a valid XMPP JID and port"));
            return;
        }
        account_ = address.first();
        domain_ = address.last();
        resource_ = jid.section(u'/', 1);
        if (resource_.isEmpty()) resource_ = QStringLiteral("HiAsm");
        password_ = std::move(password);
        auto ssl = QSslConfiguration::defaultConfiguration();
        ssl.setProtocol(QSsl::TlsV1_2OrLater);
        if (!caFile.isEmpty()) {
            const auto certs = trustFile(caFile);
            if (certs.isEmpty()) { if (error) error(QStringLiteral("Unable to read XMPP CA file")); return; }
            ssl.addCaCertificates(certs);
        }
        socket_.setSslConfiguration(ssl);
        if (host.isEmpty()) host = domain_;
        direct_ = port == 5223;
        state_ = Features;
        authenticated_ = false;
        timer_.start(12000);
        socket_.setPeerVerifyName(domain_);
        if (direct_) socket_.connectToHostEncrypted(host, quint16(port));
        else socket_.connectToHost(host, quint16(port));
    }
    void close() {
        state_ = Stopped;
        timer_.stop();
        socket_.abort();
        reader_.clear();
        password_.clear();
        depth_ = 0;
        writer_.reset();
        stanza_.clear();
    }
    bool sendMessage(const QString &jid, const QString &text) {
        if (state_ != Ready || jid.isEmpty()) return false;
        send("<message type=\"chat\" to=\"" + escape(jid) + "\"><body>" + escape(text) + "</body></message>");
        return true;
    }
    void subscribe(const QString &jid, int value, bool remove) {
        if (state_ != Ready || jid.isEmpty()) return;
        if (remove) {
            send("<iq type=\"set\" id=\"remove\"><query xmlns=\"jabber:iq:roster\"><item jid=\"" + escape(jid) +
                 "\" subscription=\"remove\"/></query></iq>");
        } else {
            const QByteArray modes[] = {"subscribe", "subscribed", "unsubscribe", "unsubscribed"};
            send("<presence to=\"" + escape(jid) + "\" type=\"" + modes[qBound(0, value, 3)] + "\"/>");
        }
    }

    std::function<void()> opened;
    std::function<void(const QString &)> error, outbound, inbound;
    std::function<void(const QVariantList &)> messages, contacts, presence, invitations;

private:
    enum State { Stopped, Features, StartTls, Authenticate, Bind, Ready };
    State state_ = Stopped;
    QSslSocket socket_;
    QTimer timer_;
    QXmlStreamReader reader_;
    QByteArray stanza_;
    std::unique_ptr<QXmlStreamWriter> writer_;
    QString account_, domain_, resource_, password_;
    int depth_ = 0;
    bool direct_ = false, authenticated_ = false;

    static QByteArray escape(const QString &text) { return text.toHtmlEscaped().toUtf8(); }
    void send(const QByteArray &data, bool report = true) {
        socket_.write(data);
        if (report && outbound) outbound(QString::fromUtf8(data));
    }
    void fail(const QString &text) {
        if (state_ == Stopped) return;
        close();
        if (error) error(text);
    }
    void restart() {
        reader_.clear();
        depth_ = 0;
        state_ = Features;
        send("<stream:stream to=\"" + escape(domain_) + "\" version=\"1.0\" "
             "xmlns=\"jabber:client\" xmlns:stream=\"http://etherx.jabber.org/streams\">");
    }
    void parse() {
        reader_.addData(socket_.readAll());
        while (state_ != Stopped && !reader_.atEnd()) {
            const auto token = reader_.readNext();
            if (token == QXmlStreamReader::StartElement) {
                ++depth_;
                if (depth_ < 2) continue;
                if (depth_ == 2) {
                    stanza_.clear();
                    writer_ = std::make_unique<QXmlStreamWriter>(&stanza_);
                }
                writer_->writeStartElement(reader_.name().toString());
                if (!reader_.namespaceUri().isEmpty()) writer_->writeDefaultNamespace(reader_.namespaceUri().toString());
                for (const auto &attribute : reader_.attributes())
                    writer_->writeAttribute(attribute.name().toString(), attribute.value().toString());
            } else if (token == QXmlStreamReader::EndElement) {
                if (depth_ >= 2 && writer_) writer_->writeEndElement();
                if (depth_-- == 2) {
                    writer_.reset();
                    if (!handle(stanza_)) return;
                }
            } else if (token == QXmlStreamReader::Characters && writer_) {
                writer_->writeCharacters(reader_.text().toString());
            }
            if (stanza_.size() > 1024 * 1024 || depth_ > 64) { fail(QStringLiteral("XMPP stanza exceeds limits")); return; }
        }
        if (reader_.hasError() && reader_.error() != QXmlStreamReader::PrematureEndOfDocumentError)
            fail(reader_.errorString());
    }

    bool handle(const QByteArray &raw) {
        QXmlStreamReader node(raw);
        if (!node.readNextStartElement()) return true;
        const auto kind = node.name().toString();
        const auto sender = node.attributes().value(u"from").toString();
        const auto type = node.attributes().value(u"type").toString();
        if (inbound) inbound(QString::fromUtf8(raw));
        if (kind == "error" || kind == "failure") { fail(QStringLiteral("XMPP server rejected the request")); return false; }
        if (state_ == Features && kind == "features") {
            if (!socket_.isEncrypted()) {
                if (!raw.contains("urn:ietf:params:xml:ns:xmpp-tls")) {
                    fail(QStringLiteral("XMPP server does not offer STARTTLS"));
                    return false;
                }
                state_ = StartTls;
                send("<starttls xmlns=\"urn:ietf:params:xml:ns:xmpp-tls\"/>");
            } else if (!authenticated_) {
                bool offered = false;
                while (!node.atEnd()) {
                    if (node.readNext() == QXmlStreamReader::StartElement && node.name() == u"mechanism" &&
                        node.readElementText() == "PLAIN") offered = true;
                }
                if (!offered) {
                    fail(QStringLiteral("XMPP server does not offer SASL PLAIN over TLS"));
                    return false;
                }
                state_ = Authenticate;
                const auto credential = QByteArray(1, '\0') + account_.toUtf8() + '\0' + password_.toUtf8();
                password_.clear();
                send("<auth xmlns=\"urn:ietf:params:xml:ns:xmpp-sasl\" mechanism=\"PLAIN\">" +
                     credential.toBase64() + "</auth>", false);
            } else {
                state_ = Bind;
                send("<iq type=\"set\" id=\"bind\"><bind xmlns=\"urn:ietf:params:xml:ns:xmpp-bind\"><resource>" +
                     escape(resource_) + "</resource></bind></iq>");
            }
        } else if (state_ == StartTls && kind == "proceed") {
            reader_.clear();
            socket_.startClientEncryption();
            return false;
        } else if (state_ == Authenticate && kind == "success") {
            authenticated_ = true;
            restart();
            return false;
        } else if (state_ == Bind && kind == "iq" && node.attributes().value(u"id") == u"bind") {
            if (type != "result") { fail(QStringLiteral("XMPP resource binding failed")); return false; }
            state_ = Ready;
            timer_.stop();
            send("<presence/>");
            send("<iq type=\"get\" id=\"roster\"><query xmlns=\"jabber:iq:roster\"/></iq>");
            if (opened) opened();
        } else if (state_ == Ready) {
            if (kind == "message") {
                while (node.readNextStartElement()) {
                    if (node.name() == u"body") {
                        const auto body = node.readElementText();
                        if (messages) messages({sender, body});
                        break;
                    }
                    node.skipCurrentElement();
                }
            } else if (kind == "presence") {
                if (type == "subscribe" || type == "unsubscribe" || type == "subscribed" || type == "unsubscribed") {
                    if (invitations) invitations({sender, type});
                } else if (presence) presence({sender, type.isEmpty() ? QStringLiteral("available") : type});
            } else if (kind == "iq" && type == "result") {
                while (!node.atEnd()) {
                    if (node.readNext() == QXmlStreamReader::StartElement && node.name() == u"item" && contacts) {
                        contacts({node.attributes().value(u"jid").toString(), node.attributes().value(u"name").toString(),
                                  node.attributes().value(u"subscription").toString()});
                    }
                }
            }
        }
        return true;
    }
};

}
