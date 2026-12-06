#pragma once

#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QHostInfo>
#include <QNetworkAccessManager>
#include <QNetworkInterface>
#include <QNetworkProxy>
#include <QNetworkReply>
#include <QProcess>
#include <QSaveFile>
#include <QSslCertificate>
#include <QSslConfiguration>
#include <QTemporaryFile>
#include <QStandardPaths>
#include <QUrl>
#include <QUrlQuery>
#include <functional>
#include <limits>
#include <memory>

namespace HiasmNet {

inline QString hostAddress(const QString &name) {
    if (name.isEmpty()) return QStringLiteral("127.0.0.1");
    const auto addresses = QHostInfo::fromName(name).addresses();
    for (const auto &address : addresses)
        if (address.protocol() == QAbstractSocket::IPv4Protocol) return address.toString();
    return addresses.isEmpty() ? QString() : addresses.first().toString();
}

inline QString hostName(const QString &address) {
    if (address.isEmpty()) return QStringLiteral("localhost");
    const auto host = QHostInfo::fromName(address);
    return host.error() == QHostInfo::NoError ? host.hostName() : address;
}

inline qint64 interfaceSpeed(const QNetworkInterface &interface) {
#ifdef Q_OS_LINUX
    QFile speed(QStringLiteral("/sys/class/net/") + interface.name() + QStringLiteral("/speed"));
    if (speed.open(QIODevice::ReadOnly)) return qMax(qint64(0), speed.readLine().trimmed().toLongLong()) * 1'000'000;
#else
    Q_UNUSED(interface);
#endif
    return 0;
}

inline QByteArray postRequest(const QString &target, const QString &host, const QString &referer,
                              const QString &userAgent, const QString &session, const QString &cookies,
                              const QString &content) {
    const auto field = [](QString value) { return value.remove(u'\r').remove(u'\n').toUtf8(); };
    const auto path = QUrl(target.isEmpty() ? QStringLiteral("/") : target).toEncoded();
    const auto payload = content.toUtf8();
    QByteArray request = "POST " + path + " HTTP/1.1\r\nHost: " + field(host) +
        "\r\nUser-Agent: " + field(userAgent) + "\r\nContent-Type: application/x-www-form-urlencoded\r\n";
    if (!referer.isEmpty()) request += "Referer: " + field(referer) + "\r\n";
    if (!cookies.isEmpty() || !session.isEmpty()) {
        request += "Cookie: " + field(cookies);
        if (!session.isEmpty()) request += (cookies.isEmpty() ? QByteArray() : QByteArray("; ")) + field(session);
        request += "\r\n";
    }
    return request + "Content-Length: " + QByteArray::number(payload.size()) + "\r\n\r\n" + payload;
}

inline QList<QSslCertificate> trustFile(const QString &path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) return {};
    return QSslCertificate::fromData(file.readAll());
}

class Http final : public QObject {
public:
    using QObject::QObject;
    struct Request {
        QUrl url;
        QString file, proxy, username, password, agent, caFile;
        QByteArray payload, serverAuth;
        qint64 offset = 0, length = 0;
        bool post = false, head = false, tlsOnly = false, wait = false;
    };
    using Completion = std::function<void(bool, const QByteArray &, qint64)>;

    bool busy() const { return reply_ != nullptr; }
    void stop() { if (reply_) reply_->abort(); }
    QString error;
    int status = 0;

    void start(const Request &args, std::function<void(qint64)> progress, Completion done) {
        if (busy()) return;
        status = 0;
        error.clear();
        const auto scheme = args.url.scheme();
        if (!args.url.isValid() || args.url.host().isEmpty() ||
            (scheme != QStringLiteral("https") && (args.tlsOnly || scheme != QStringLiteral("http")))) {
            error = tr("Invalid HTTP URL or required TLS scheme");
            done(false, {}, -1);
            return;
        }
        QNetworkRequest request(args.url);
        request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
        request.setTransferTimeout(30000);
        if (!args.agent.isEmpty()) request.setRawHeader("User-Agent", args.agent.toUtf8());
        if (!args.serverAuth.isEmpty() && scheme == QStringLiteral("https")) {
            request.setRawHeader("Authorization", "Basic " + args.serverAuth.toBase64());
            request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::SameOriginRedirectPolicy);
        }
        if (args.offset > 0 || args.length > 0) {
            QByteArray range = "bytes=" + QByteArray::number(qMax(qint64(0), args.offset)) + '-';
            if (args.length > 0 && args.offset <= std::numeric_limits<qint64>::max() - args.length)
                range += QByteArray::number(qMax(qint64(0), args.offset) + args.length - 1);
            request.setRawHeader("Range", range);
        }
        if (scheme == QStringLiteral("https")) {
            auto ssl = request.sslConfiguration();
            ssl.setProtocol(QSsl::TlsV1_2OrLater);
            request.setSslConfiguration(ssl);
        }
        if (!args.caFile.isEmpty()) {
            const auto certs = trustFile(args.caFile);
            if (certs.isEmpty()) {
                error = tr("The CA certificate file could not be read");
                done(false, {}, -1);
                return;
            }
            auto ssl = request.sslConfiguration();
            ssl.addCaCertificates(certs);
            request.setSslConfiguration(ssl);
        }
        if (args.proxy.isEmpty()) manager_.setProxy(QNetworkProxy::DefaultProxy);
        else {
            const QUrl proxy(args.proxy.contains("://") ? args.proxy : QStringLiteral("http://") + args.proxy);
            manager_.setProxy(QNetworkProxy(QNetworkProxy::HttpProxy, proxy.host(), proxy.port(8080),
                                            args.username, args.password));
        }
        auto transfer = std::make_shared<Transfer>();
        if (!args.head && !args.file.isEmpty()) {
            transfer->file = std::make_unique<QSaveFile>(args.file);
            if (!transfer->file->open(QIODevice::WriteOnly)) {
                error = transfer->file->errorString();
                done(false, {}, -1);
                return;
            }
        }
        if (args.head) reply_ = manager_.head(request);
        else if (args.post) {
            request.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/x-www-form-urlencoded"));
            reply_ = manager_.post(request, args.payload);
        } else reply_ = manager_.get(request);
        auto *reply = reply_;
        connect(reply, &QNetworkReply::readyRead, this, [reply, transfer] { transfer->consume(reply); });
        connect(reply, &QNetworkReply::downloadProgress, this, [progress](qint64 received, qint64) {
            if (progress) progress(received);
        });
        connect(reply, &QNetworkReply::finished, this, [this, reply, transfer, done] {
            transfer->consume(reply);
            status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            bool ok = reply->error() == QNetworkReply::NoError && transfer->error.isEmpty();
            if (ok && transfer->file && !transfer->file->commit()) {
                transfer->error = transfer->file->errorString();
                ok = false;
            }
            if (!ok) error = transfer->error.isEmpty() ? reply->errorString() : transfer->error;
            const auto length = reply->header(QNetworkRequest::ContentLengthHeader);
            reply_ = nullptr;
            reply->deleteLater();
            done(ok, transfer->body, length.isValid() ? length.toLongLong() : -1);
        });
        if (args.wait && !reply->isFinished()) {
            QEventLoop loop;
            connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
            loop.exec();
        }
    }

private:
    struct Transfer {
        QByteArray body;
        std::unique_ptr<QSaveFile> file;
        QString error;
        void consume(QIODevice *input) {
            const auto data = input->readAll();
            if (file) {
                if (error.isEmpty() && file->write(data) != data.size()) error = file->errorString();
            } else body += data;
        }
    };
    QNetworkAccessManager manager_;
    QNetworkReply *reply_ = nullptr;
};

inline QByteArray curlValue(QByteArray value) {
    return '"' + value.replace("\\", "\\\\").replace("\"", "\\\"").replace("\n", "\\n").replace("\r", "\\r") + '"';
}

class Ftp final : public QObject {
public:
    using QObject::QObject;
    enum Operation { Probe, List, Download, Upload, Details, MakeDirectory, RemoveRemoteDirectory, Rename, RemoveFile };
    using Completion = std::function<void(int, const QByteArray &)>;
    using Progress = std::function<void(qint64)>;

    void configure(QString host, int port, QString username, QString password,
                   bool secure, bool implicit, QString caFile) {
        base_ = QUrl(host.contains("://") ? host : QStringLiteral("ftp://") + host);
        base_.setScheme(secure && implicit ? QStringLiteral("ftps") : QStringLiteral("ftp"));
        base_.setUserInfo(QString());
        base_.setQuery(QString());
        base_.setFragment(QString());
        base_.setPath(QStringLiteral("/"));
        if (port > 0) base_.setPort(port);
        username_ = std::move(username);
        password_ = std::move(password);
        caFile_ = std::move(caFile);
        secure_ = secure;
    }

    bool busy() const { return process_ != nullptr; }
    void stop() { if (process_) process_->kill(); }
    QString error, directory = QStringLiteral("/");
    std::function<void(const QString &)> globalError;
    bool opened = false;

    QString fullPath(const QString &path) const {
        return path.startsWith(u'/') ? path : directory + (directory.endsWith(u'/') ? QString() : QStringLiteral("/")) + path;
    }

    void run(Operation operation, const QString &remote, const QString &local, Completion done,
             Progress progress = {}, const QByteArray *upload = nullptr) {
        if (busy()) {
            error = tr("An FTP operation is already running");
            done(1, {});
            return;
        }
        error.clear();
        auto url = base_;
        auto path = remote.isEmpty() ? QStringLiteral("/") : remote;
        if (!path.startsWith(u'/')) path.prepend(u'/');
        const bool quote = operation == MakeDirectory || operation == RemoveRemoteDirectory || operation == Rename || operation == RemoveFile;
        if ((operation == Probe || operation == List || operation == Details) && !path.endsWith(u'/')) path.append(u'/');
        const auto invalidCommandPath = [](const QString &value) {
            return value.contains(u'\n') || value.contains(u'\r');
        };
        if (quote && (invalidCommandPath(path) || (operation == Rename && invalidCommandPath(local)))) {
            error = tr("Invalid FTP command path");
            done(1, {});
            return;
        }
        url.setPath(quote ? QStringLiteral("/") : path);
        const auto executable = QStandardPaths::findExecutable(QStringLiteral("curl"));
        if (executable.isEmpty() || !url.isValid() || url.host().isEmpty()) {
            error = executable.isEmpty() ? tr("curl is unavailable") : tr("Invalid FTP host");
            done(1, {});
            return;
        }
        auto transfer = std::make_shared<Transfer>();
        if (operation == Download && !local.isEmpty()) {
            transfer->file = std::make_unique<QSaveFile>(local);
            if (!transfer->file->open(QIODevice::WriteOnly)) {
                error = transfer->file->errorString();
                done(23, {});
                return;
            }
        }
        QString uploadPath = local;
        if (operation == Upload && upload) {
            transfer->upload = std::make_unique<QTemporaryFile>();
            if (!transfer->upload->open() || transfer->upload->write(*upload) != upload->size() ||
                !transfer->upload->flush()) {
                error = transfer->upload->errorString();
                done(23, {});
                return;
            }
            uploadPath = transfer->upload->fileName();
            transfer->upload->close();
        }
        QStringList args{"-q", "--config", "-", "--proto", "=ftp,ftps", "--silent", "--show-error",
                         "--connect-timeout", "15", "--max-time", "120"};
        if (secure_) args << "--ssl-reqd" << "--tlsv1.2";
        if (!caFile_.isEmpty()) args << "--cacert" << caFile_;
        if (operation == Probe || quote) args << "--head";
        if (operation == MakeDirectory) args << "--quote" << (QStringLiteral("MKD ") + path);
        if (operation == RemoveRemoteDirectory) args << "--quote" << (QStringLiteral("RMD ") + path);
        if (operation == RemoveFile) args << "--quote" << (QStringLiteral("DELE ") + path);
        if (operation == Rename)
            args << "--quote" << (QStringLiteral("RNFR ") + path) << "--quote" << (QStringLiteral("RNTO ") + local);
        if (operation == List) args << "--list-only";
        if (operation == Upload) args << "--upload-file" << QFileInfo(uploadPath).absoluteFilePath();
        args << "--url" << url.toString(QUrl::FullyEncoded);
        auto *process = new QProcess(this);
        process_ = process;
        const auto finish = [this, process, transfer, done](int code) {
            if (process_ != process) return;
            transfer->consume(process);
            if (!code && transfer->file && !transfer->failed && !transfer->file->commit()) transfer->failed = true;
            if (!code && transfer->failed) code = 23;
            if (code && error.isEmpty()) error = QString::fromUtf8(process->readAllStandardError()).trimmed();
            process_ = nullptr;
            process->deleteLater();
            done(code, transfer->data);
        };
        connect(process, &QProcess::started, this, [this, process] {
            if (!username_.isEmpty() || !password_.isEmpty())
                process->write("user = " + curlValue((username_ + u':' + password_).toUtf8()) + '\n');
            process->closeWriteChannel();
        });
        connect(process, &QProcess::readyReadStandardOutput, this,
                [process, transfer, progress] {
                    const auto bytes = transfer->consume(process);
                    if (progress && bytes > 0) progress(bytes);
                    if (transfer->failed) process->kill();
                });
        connect(process, &QProcess::finished, this, [finish](int code, QProcess::ExitStatus exit) {
            finish(exit == QProcess::NormalExit ? code : 1);
        });
        connect(process, &QProcess::errorOccurred, this, [this, process, finish](QProcess::ProcessError reason) {
            if (reason == QProcess::FailedToStart) {
                error = process->errorString();
                finish(1);
            }
        });
        process->start(executable, args);
    }

private:
    struct Transfer {
        QByteArray data;
        std::unique_ptr<QSaveFile> file;
        std::unique_ptr<QTemporaryFile> upload;
        bool failed = false;
        qint64 consume(QProcess *process) {
            const auto bytes = process->readAllStandardOutput();
            if (file) { if (!failed && file->write(bytes) != bytes.size()) failed = true; }
            else if (bytes.size() > 64 * 1024 * 1024 - data.size()) failed = true;
            else data += bytes;
            return bytes.size();
        }
    };
    QUrl base_;
    QString username_, password_, caFile_;
    bool secure_ = false;
    QProcess *process_ = nullptr;
};

}
