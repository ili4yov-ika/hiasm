#pragma once

#include <QCoreApplication>
#include <QDeadlineTimer>
#include <QDir>
#include <QFileInfo>
#include <QProcess>
#include <QScopedValueRollback>
#include <QStandardPaths>
#include "tool_script.h"

namespace HiasmTools {

class ToolGentee : public ScriptPorts {
public:
    using ScriptPorts::ScriptPorts;

    ~ToolGentee() override { stop(); }

    void load(const QString &source) {
        if (busy) return;
        stop();
        errors.clear();
        const auto directory = QDir(QCoreApplication::applicationDirPath());
        const auto host = QFileInfo(qEnvironmentVariable("HIASM_GENTEE_HOST",
            directory.filePath(QStringLiteral("hiasm-gentee-host.exe"))));
        const auto dll = QFileInfo(qEnvironmentVariable("HIASM_GENTEE_DLL", directory.filePath(QStringLiteral("gentee.dll"))));
        if (!dll.isFile() || !host.isFile()) {
            errors = QStringLiteral("Gentee requires exe/gentee.dll from Gentee 3.6.3 and the x86 HiAsm host");
        } else {
#ifdef Q_OS_WIN
            process.start(host.absoluteFilePath(), {dll.absoluteFilePath()});
#else
            const auto wine = QStandardPaths::findExecutable(QStringLiteral("wine"));
            const auto winepath = QStandardPaths::findExecutable(QStringLiteral("winepath"));
            if (!wine.isEmpty() && !winepath.isEmpty()) {
                QProcess translate;
                translate.start(winepath, {QStringLiteral("-w"), dll.absoluteFilePath()});
                if (translate.waitForFinished(5000) && translate.exitCode() == 0) {
                    const auto path = QString::fromUtf8(translate.readAllStandardOutput()).trimmed();
                    process.start(wine, {host.absoluteFilePath(), path});
                }
            }
#endif
            if (process.waitForStarted(5000)) {
                exchange("L\t" + source.toUtf8().toHex() + '\t' + events.join(u'\n').toUtf8().toHex()
                         + '\t' + inputs.join(u'\n').toUtf8().toHex());
            } else errors = QStringLiteral("Cannot start the x86 Gentee host. On Unix use Wine with 32-bit support.");
        }
        publishErrors();
    }

    QVariant invoke(const QString &name, const QVariant &value, bool reading) {
        if (reading && name.compare(QStringLiteral("##Errors"), Qt::CaseInsensitive) == 0) return errors;
        if (!reading && name.compare(QStringLiteral("##SetCode"), Qt::CaseInsensitive) == 0) {
            load(value.toString());
            return {};
        }
        if (busy || process.state() != QProcess::Running) return {};
        errors.clear();
        const auto result = exchange("C\t" + name.toUtf8().toHex() + (reading ? "\t1\t" : "\t0\t") + encode(value));
        publishErrors();
        return result;
    }

    QString errorMask, promptMask;

private:
    static QByteArray encode(const QVariant &value) {
        switch (value.typeId()) {
        case QMetaType::UnknownType: return "N";
        case QMetaType::Float: case QMetaType::Double: return "D" + QByteArray::number(value.toDouble(), 'g', 17);
        case QMetaType::Bool: case QMetaType::Int: case QMetaType::UInt:
        case QMetaType::LongLong: case QMetaType::ULongLong: return "I" + QByteArray::number(value.toInt());
        default: return "S" + value.toString().toUtf8().toHex();
        }
    }

    static QVariant decode(const QByteArray &value) {
        switch (value.isEmpty() ? 'N' : value.front()) {
        case 'I': return value.sliced(1).toInt();
        case 'D': return value.sliced(1).toDouble();
        case 'S': return QString::fromUtf8(QByteArray::fromHex(value.sliced(1)));
        default: return {};
        }
    }

    QByteArray nextLine(QDeadlineTimer deadline) {
        while (!process.canReadLine() && process.state() == QProcess::Running && !deadline.hasExpired())
            process.waitForReadyRead(int(deadline.remainingTime()));
        return process.readLine().trimmed();
    }

    QVariant exchange(const QByteArray &command) {
        const QScopedValueRollback guard(busy, true);
        process.write(command + '\n');
        QDeadlineTimer deadline(25000);
        for (;;) {
            const auto line = nextLine(deadline);
            if (line.isEmpty()) {
                if (!errors.isEmpty()) errors += u'\n';
                errors += QStringLiteral("The Gentee host stopped or failed to respond");
                stop();
                return {};
            }
            const auto fields = line.split('\t');
            if (fields[0] == "R") return decode(fields.value(1));
            if (fields[0] == "D") {
                process.write("A\t" + encode(getData(fields.value(1).toInt())) + '\n');
            } else if (fields[0] == "E") {
                onEvent(fields.value(1).toInt(), decode(fields.value(2)));
                process.write("A\tN\n");
            } else if (fields[0] == "M" && fields.size() == 6) {
                auto text = fields[1] == "1" ? errorMask : promptMask;
                const auto message = QString::fromUtf8(QByteArray::fromHex(fields[5]));
                if (text.isEmpty()) text = QStringLiteral("%m");
                text.replace(QStringLiteral("%l"), QString::fromLatin1(fields[2]));
                text.replace(QStringLiteral("%p"), QString::fromLatin1(fields[3]));
                text.replace(QStringLiteral("%c"), QString::fromLatin1(fields[4]));
                text.replace(QStringLiteral("%m"), message);
                if (!errors.isEmpty()) errors += u'\n';
                errors += text;
            }
        }
    }

    void publishErrors() {
        if (!errors.isEmpty()) onEvent(QStringLiteral("##onError"), errors);
    }
    void stop() {
        if (process.state() == QProcess::NotRunning) return;
        process.write("Q\n");
        process.closeWriteChannel();
        if (!process.waitForFinished(300)) {
            process.kill();
            process.waitForFinished(1000);
        }
    }

    QProcess process;
    QString errors;
    bool busy = false;
};

} // namespace HiasmTools
