#pragma once

#include <QImage>
#include <QObject>
#include <QProcess>
#include <QProcessEnvironment>
#include <QStandardPaths>
#include <QTemporaryDir>

namespace HiasmSystem {

class Scanner final : public QObject {
public:
    using QObject::QObject;
    QImage image;

    void choose() {
#ifdef Q_OS_WIN
        const auto text = runWindows(QStringLiteral(
            "$dialog=New-Object -ComObject WIA.CommonDialog;"
            "$device=$dialog.ShowSelectDevice(1,$true,$false);"
            "if($device){[Console]::Write($device.DeviceID)}"), {});
        if (!text.isEmpty()) device_ = QString::fromUtf8(text).trimmed();
#endif
    }

    bool capture(bool showUi) {
        image = {};
#ifdef Q_OS_WIN
        QTemporaryDir folder;
        if (!folder.isValid()) return false;
        const auto path = folder.filePath(QStringLiteral("scan.bmp"));
        const auto script = QStringLiteral(
            "$format='{B96B3CAB-0728-11D3-9D7B-0000F81EF32E}';"
            "if ($env:HIASM_SCAN_UI -eq '1') {"
            "$dialog=New-Object -ComObject WIA.CommonDialog;"
            "$image=$dialog.ShowAcquireImage(1,0,0,$format,$false,$true,$false);"
            "} else {"
            "$manager=New-Object -ComObject WIA.DeviceManager;"
            "$info=$manager.DeviceInfos | Where-Object {$_.Type -eq 1 -and "
            "(!$env:HIASM_SCAN_DEVICE -or $_.DeviceID -eq $env:HIASM_SCAN_DEVICE)} | Select-Object -First 1;"
            "if ($info) {$device=$info.Connect(); $image=$device.Items.Item(1).Transfer($format)};"
            "}; if ($image) {$image.SaveFile($env:HIASM_SCAN_OUTPUT)}");
        runWindows(script, path, showUi);
        image.load(path);
#else
        Q_UNUSED(showUi);
        const auto executable = QStandardPaths::findExecutable(QStringLiteral("scanimage"));
        if (executable.isEmpty()) return false;
        QProcess process;
        process.start(executable, {QStringLiteral("--format=png")});
        if (finished(process)) image.loadFromData(process.readAllStandardOutput());
#endif
        return !image.isNull();
    }

private:
    QString device_;
    static bool finished(QProcess &process) {
        if (!process.waitForStarted(5000)) return false;
        if (!process.waitForFinished(120000)) {
            process.kill();
            process.waitForFinished(1000);
            return false;
        }
        return process.exitStatus() == QProcess::NormalExit && process.exitCode() == 0;
    }
#ifdef Q_OS_WIN
    QByteArray runWindows(const QString &command, const QString &path, bool showUi = true) const {
        const auto executable = QStandardPaths::findExecutable(QStringLiteral("powershell.exe"));
        if (executable.isEmpty()) return {};
        QProcess process;
        auto environment = QProcessEnvironment::systemEnvironment();
        environment.insert(QStringLiteral("HIASM_SCAN_OUTPUT"), path);
        environment.insert(QStringLiteral("HIASM_SCAN_DEVICE"), device_);
        environment.insert(QStringLiteral("HIASM_SCAN_UI"), showUi ? QStringLiteral("1") : QStringLiteral("0"));
        process.setProcessEnvironment(environment);
        process.start(executable, {QStringLiteral("-NoProfile"), QStringLiteral("-NonInteractive"), QStringLiteral("-Sta"),
            QStringLiteral("-Command"), QStringLiteral("$ErrorActionPreference='Stop'; "
                "[Console]::OutputEncoding=[Text.UTF8Encoding]::new($false);") + command});
        return finished(process) ? process.readAllStandardOutput() : QByteArray();
    }
#endif
};

}
