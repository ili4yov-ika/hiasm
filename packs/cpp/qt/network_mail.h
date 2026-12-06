#pragma once

#include "network_ports.h"
#include "package_utilities.h"
#include <QDeadlineTimer>
#include <QRegularExpression>
#include <QSslSocket>
#include <QStringConverter>
#include <QUuid>
#include <algorithm>

namespace HiasmNet {

class MailSocket {
public:
    QSslSocket socket;
    QString error;

    bool open(const QString &host, int port, int tls, const QString &caFile) {
        socket.abort();
        buffered_.clear();
        error.clear();
        if (host.isEmpty() || port < 1 || port > 65535) return fail("Invalid mail host or port");
        auto ssl = QSslConfiguration::defaultConfiguration();
        ssl.setProtocol(QSsl::TlsV1_2OrLater);
        if (!caFile.isEmpty()) {
            const auto files = trustFile(caFile);
            if (files.isEmpty()) return fail("Unable to read the mail CA file");
            ssl.addCaCertificates(files);
        }
        socket.setSslConfiguration(ssl);
        if (tls == 1) {
            socket.connectToHostEncrypted(host, quint16(port));
            return encrypted();
        }
        socket.connectToHost(host, quint16(port));
        return socket.waitForConnected(5000) || fail(socket.errorString());
    }

    bool encrypted() { return socket.waitForEncrypted(8000) || fail(socket.errorString()); }
    bool upgrade() {
        if (!buffered_.isEmpty() || socket.bytesAvailable()) return fail("Unexpected data before mail TLS");
        socket.startClientEncryption();
        return encrypted();
    }

    bool write(const QByteArray &data) {
        if (socket.state() != QAbstractSocket::ConnectedState || socket.write(data) != data.size())
            return fail(socket.errorString());
        QDeadlineTimer deadline(8000);
        while (socket.bytesToWrite() > 0) {
            if (deadline.hasExpired() || !socket.waitForBytesWritten(int(deadline.remainingTime())))
                return fail(socket.errorString());
        }
        return true;
    }

    QByteArray line() {
        QDeadlineTimer deadline(8000);
        for (;;) {
            const auto end = buffered_.indexOf('\n');
            if (end >= 0) {
                auto result = buffered_.left(end);
                buffered_.remove(0, end + 1);
                if (result.endsWith('\r')) result.chop(1);
                return result;
            }
            if (buffered_.size() > 1024 * 1024) { fail("Mail response line is too large"); return {}; }
            if (!socket.bytesAvailable() && (deadline.hasExpired() || !socket.waitForReadyRead(int(deadline.remainingTime())))) {
                fail(socket.errorString());
                return {};
            }
            buffered_ += socket.readAll();
        }
    }

    bool fail(QString message) {
        error = std::move(message);
        socket.abort();
        return false;
    }

private:
    QByteArray buffered_;
};

inline QByteArray mailField(QString text) {
    return text.remove(u'\r').remove(u'\n').toUtf8();
}

inline QByteArray encodedHeader(const QString &text) {
    const auto value = mailField(text);
    for (auto ch : value)
        if (uchar(ch) >= 128) return "=?UTF-8?B?" + value.toBase64() + "?=";
    return value;
}

inline bool mailbox(const QByteArray &value) {
    return !value.isEmpty() && value.contains('@') && std::none_of(value.cbegin(), value.cend(), [](char c) {
        return uchar(c) < 33 || c == '<' || c == '>';
    });
}

inline QByteArray mimeLines(QByteArray payload) {
    payload.replace("\r\n", "\n").replace('\r', '\n').replace("\n", "\r\n");
    return payload;
}

inline QByteArray foldBase64(const QByteArray &data) {
    const auto encoded = data.toBase64();
    QByteArray result;
    result.reserve(encoded.size() + encoded.size() / 30 + 2);
    for (qsizetype i = 0; i < encoded.size(); i += 76) result += encoded.mid(i, 76) + "\r\n";
    return result;
}

class Smtp final : public QObject {
public:
    using QObject::QObject;
    QString error;
    bool send(const QString &server, int port, int transport, const QString &caFile, const QString &hello,
              const QString &from, const QString &destinations, const QString &subject, const QString &body,
              const QString &login, const QString &password, bool plain, const QStringList &attachments) {
        if (busy_) return false;
        busy_ = true;
        const auto result = sendMessage(server, port, transport, caFile, hello, from, destinations, subject, body,
                                        login, password, plain, attachments);
        error = result ? QString() : channel_.error;
        channel_.socket.abort();
        busy_ = false;
        return result;
    }

private:
    MailSocket channel_;
    bool busy_ = false;

    bool reply(int expected) {
        for (int i = 0; i < 128; ++i) {
            const auto item = channel_.line();
            if (item.size() < 3) break;
            if (item.left(3).toInt() != expected) return channel_.fail(QString::fromUtf8(item));
            if (item.size() <= 3 || item[3] != '-') return true;
        }
        return channel_.fail(channel_.error.isEmpty() ? QStringLiteral("Invalid SMTP reply") : channel_.error);
    }

    bool command(const QByteArray &message, int expected) {
        return channel_.write(message + "\r\n") && reply(expected);
    }

    bool sendMessage(const QString &server, int port, int transport, const QString &caFile, const QString &hello,
                     const QString &origin, const QString &destination, const QString &subject, const QString &body,
                     const QString &login, const QString &password, bool plain, const QStringList &attachments) {
        const auto from = mailField(origin.trimmed());
        const auto recipients = destination.split(QRegularExpression(QStringLiteral("[,;]")), Qt::SkipEmptyParts);
        if (!mailbox(from) || recipients.isEmpty()) return channel_.fail("Invalid SMTP addresses");
        for (const auto &recipient : recipients)
            if (!mailbox(mailField(recipient.trimmed()))) return channel_.fail("Invalid SMTP recipient");
        const int mode = transport ? transport : (port == 465 ? 1 : 2);
        if (mode == 3 && !login.isEmpty()) return channel_.fail("SMTP authentication requires TLS");
        QByteArray payload = "From: " + from + "\r\nTo: " + mailField(recipients.join(QStringLiteral(", "))) +
                             "\r\nSubject: " + encodedHeader(subject) + "\r\nMIME-Version: 1.0\r\n";
        const QByteArray textHeaders = "Content-Type: text/plain; charset=UTF-8\r\nContent-Transfer-Encoding: base64\r\n\r\n";
        if (attachments.isEmpty()) {
            payload += textHeaders + foldBase64(body.toUtf8());
        } else {
            const auto boundary = QUuid::createUuid().toByteArray(QUuid::WithoutBraces);
            payload += "Content-Type: multipart/mixed; boundary=\"" + boundary + "\"\r\n\r\n";
            payload += "--" + boundary + "\r\n" + textHeaders + foldBase64(body.toUtf8());
            for (const auto &name : attachments) {
                QFile input(name);
                if (input.size() > 16 * 1024 * 1024 || payload.size() > 48 * 1024 * 1024 || !input.open(QIODevice::ReadOnly))
                    return channel_.fail("Unable to read an SMTP attachment");
                payload += "--" + boundary + "\r\nContent-Type: application/octet-stream\r\n"
                           "Content-Disposition: attachment; filename=\"" + mailField(QFileInfo(name).fileName()).replace('"', '_') +
                           "\"\r\nContent-Transfer-Encoding: base64\r\n\r\n" + foldBase64(input.readAll());
            }
            payload += "--" + boundary + "--\r\n";
        }
        const auto greet = "EHLO " + mailField(hello.isEmpty() ? QStringLiteral("localhost") : hello);
        if (!channel_.open(server, port, mode, caFile) || !reply(220) || !command(greet, 250)) return false;
        if (mode == 2 && (!command("STARTTLS", 220) || !channel_.upgrade() || !command(greet, 250))) return false;
        if (!login.isEmpty()) {
            if (plain) {
                const auto credentials = QByteArray(1, '\0') + login.toUtf8() + '\0' + password.toUtf8();
                if (!command("AUTH PLAIN " + credentials.toBase64(), 235)) return false;
            } else if (!command("AUTH LOGIN", 334) || !command(login.toUtf8().toBase64(), 334) ||
                       !command(password.toUtf8().toBase64(), 235)) return false;
        }
        if (!command("MAIL FROM:<" + from + '>', 250)) return false;
        for (const auto &recipient : recipients)
            if (!command("RCPT TO:<" + mailField(recipient.trimmed()) + '>', 250)) return false;
        if (!command("DATA", 354)) return false;
        if (!payload.endsWith("\r\n")) payload += "\r\n";
        payload.replace("\r\n.", "\r\n..");
        if (!channel_.write(payload + ".\r\n") || !reply(250)) return false;
        channel_.write("QUIT\r\n");
        return true;
    }
};

class Pop3 final : public QObject {
public:
    using QObject::QObject;
    int count = 0;
    QString error;

    bool connectTo(const QString &host, int port, int transport, const QString &caFile,
                   const QString &login, const QString &password) {
        channel_.socket.abort();
        count = 0;
        const int mode = transport ? transport : (port == 995 ? 1 : 2);
        if (mode == 3 && (!login.isEmpty() || !password.isEmpty())) {
            error = QStringLiteral("POP3 authentication requires TLS");
            return false;
        }
        if (!channel_.open(host, port, mode, caFile) || !reply() ||
            (mode == 2 && (!command("STLS") || !channel_.upgrade())) ||
            (!login.isEmpty() && (!command("USER " + mailField(login)) || !command("PASS " + mailField(password)))) ||
            !command("STAT")) {
            error = channel_.error;
            return false;
        }
        count = response_.simplified().split(' ').value(1).toInt();
        error.clear();
        return true;
    }

    bool read(int index, int lines, QByteArray &message) {
        if (index < 1 || index > count) { error = QStringLiteral("Invalid POP3 message number"); return false; }
        auto request = (lines < 0 ? QByteArray("RETR ") : QByteArray("TOP ")) + QByteArray::number(index);
        if (lines >= 0) request += ' ' + QByteArray::number(lines);
        if (!command(request)) { error = channel_.error; return false; }
        QDeadlineTimer deadline(30000);
        for (auto line = channel_.line(); !deadline.hasExpired() && channel_.error.isEmpty(); line = channel_.line()) {
            if (line == ".") return true;
            if (line.startsWith("..")) line.remove(0, 1);
            if (message.size() > 64 * 1024 * 1024) break;
            message += line + "\r\n";
        }
        error = channel_.error.isEmpty() ? QStringLiteral("POP3 message limit exceeded") : channel_.error;
        channel_.socket.abort();
        return false;
    }

    bool remove(int index) {
        if (index > 0 && index <= count && command("DELE " + QByteArray::number(index))) return true;
        error = channel_.error.isEmpty() ? QStringLiteral("Invalid POP3 message number") : channel_.error;
        return false;
    }
    void close() {
        if (channel_.socket.state() == QAbstractSocket::ConnectedState) command("QUIT");
        channel_.socket.abort();
        count = 0;
    }

private:
    MailSocket channel_;
    QByteArray response_;
    bool reply() {
        response_ = channel_.line();
        return response_.startsWith("+OK") ||
               channel_.fail(response_.isEmpty() ? channel_.error : QString::fromUtf8(response_));
    }
    bool command(const QByteArray &request) { return channel_.write(request + "\r\n") && reply(); }
};

inline QByteArray unquoteMail(QByteArrayView text) {
    QByteArray output;
    for (qsizetype i = 0; i < text.size(); ++i) {
        if (text[i] == '=' && i + 1 < text.size()) {
            if (text[i + 1] == '\r' && text.size() > i + 2 && text[i + 2] == '\n') { i += 2; continue; }
            if (text[i + 1] == '\n') { ++i; continue; }
            if (text.size() > i + 2) {
                bool ok = false;
                const auto value = text.sliced(i + 1, 2).toByteArray().toUInt(&ok, 16);
                if (ok) { output += char(value); i += 2; continue; }
            }
        }
        output += text[i];
    }
    return output;
}

inline QString decodeMail(const QByteArray &text, const QByteArray &charset) {
    const auto encoding = QStringConverter::encodingForName(charset);
    if (!encoding) return QString::fromUtf8(text);
    QStringDecoder decoder(*encoding, QStringConverter::Flag::Stateless);
    return decoder(text);
}

inline QString headerText(const QByteArray &raw) {
    static const QRegularExpression embedded(QStringLiteral(R"(=\?([^?]+)\?([BQbq])\?([^?]*)\?=)"));
    const auto input = QString::fromUtf8(raw);
    QString decoded;
    auto matches = embedded.globalMatch(input);
    qsizetype start = 0;
    while (matches.hasNext()) {
        const auto match = matches.next();
        auto value = match.captured(3).toLatin1();
        if (match.captured(2).compare(QStringLiteral("B"), Qt::CaseInsensitive) == 0) value = QByteArray::fromBase64(value);
        else value = unquoteMail(value.replace('_', ' '));
        const auto between = input.sliced(start, match.capturedStart() - start);
        if (!start || !between.trimmed().isEmpty()) decoded += between;
        decoded += decodeMail(value, match.captured(1).toLatin1());
        start = match.capturedEnd();
    }
    return decoded + input.sliced(start);
}

class MailMessage final : public QObject {
public:
    using QObject::QObject;
    QString from, to, date, subject, text, html;
    HiasmPackage::Stream attachment;

    bool parse(const QByteArray &data) {
        from.clear(); to.clear(); date.clear(); subject.clear(); text.clear(); html.clear();
        attachment.reset();
        if (data.size() > 64 * 1024 * 1024) return false;
        const auto message = split(data);
        if (message.first.isEmpty()) return false;
        from = headerText(message.first.value("from"));
        to = headerText(message.first.value("to"));
        date = headerText(message.first.value("date"));
        subject = headerText(message.first.value("subject"));
        part(message.first, message.second, 0);
        return true;
    }

private:
    using Headers = QHash<QByteArray, QByteArray>;

    static QPair<Headers, QByteArray> split(const QByteArray &data) {
        auto divider = data.indexOf("\r\n\r\n");
        int length = 4;
        if (divider < 0) { divider = data.indexOf("\n\n"); length = 2; }
        if (divider < 0) return {};
        Headers headers;
        QByteArray key;
        for (auto line : data.left(divider).split('\n')) {
            if (line.startsWith(' ') || line.startsWith('\t')) headers[key] += ' ' + line.trimmed();
            else {
                const auto colon = line.indexOf(':');
                if (colon < 1) { key.clear(); continue; }
                key = line.left(colon).trimmed().toLower();
                headers.insert(key, line.mid(colon + 1).trimmed());
            }
        }
        headers.remove(QByteArray());
        return {headers, data.mid(divider + length)};
    }

    static QByteArray parameter(const QByteArray &field, const QString &name) {
        const QRegularExpression expression(QStringLiteral("(?:^|;)\\s*") + name +
            QStringLiteral("\\s*=\\s*(?:\"([^\"]*)\"|([^;\\s]+))"), QRegularExpression::CaseInsensitiveOption);
        const auto match = expression.match(QString::fromLatin1(field));
        return (match.captured(1).isEmpty() ? match.captured(2) : match.captured(1)).toLatin1();
    }

    void part(const Headers &headers, QByteArray content, int level) {
        if (level > 12) return;
        const auto header = headers.value("content-type", QByteArray("text/plain"));
        const auto type = header.split(';').value(0).trimmed().toLower();
        if (type.startsWith("multipart/")) {
            const auto boundary = parameter(header, QStringLiteral("boundary"));
            if (boundary.isEmpty()) return;
            const auto line = "--" + boundary;
            const auto close = line + "--";
            QByteArray sub;
            bool pending = false;
            const auto dispatch = [&] {
                const auto message = split(sub);
                if (!message.first.isEmpty()) part(message.first, message.second, level + 1);
                sub.clear();
            };
            for (const auto &segment : content.split('\n')) {
                const auto marker = segment.endsWith('\r') ? segment.chopped(1) : segment;
                if (marker == line || marker == close) {
                    if (pending) dispatch();
                    if (marker == close) break;
                    pending = true;
                } else if (pending) sub += segment + '\n';
            }
            return;
        }
        const auto encoding = headers.value("content-transfer-encoding").toLower();
        if (encoding == "base64") content = QByteArray::fromBase64(content);
        else if (encoding == "quoted-printable") content = unquoteMail(content);
        const auto disposition = headers.value("content-disposition").toLower();
        if (!disposition.startsWith("attachment") && (type == "text/plain" || type == "text/html")) {
            const auto result = decodeMail(content, parameter(header, QStringLiteral("charset")));
            if (type == "text/plain") text += result;
            else html += result;
        } else if (!attachment) {
            auto buffer = std::make_shared<QBuffer>();
            buffer->setData(content);
            buffer->open(QIODevice::ReadOnly);
            attachment = buffer;
        }
    }
};

}
