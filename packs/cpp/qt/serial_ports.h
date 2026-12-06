#pragma once

#include <QSerialPort>
#include <QSerialPortInfo>
#include <QStringList>

namespace HiasmSerial {

class Port final : public QSerialPort {
public:
    using QSerialPort::QSerialPort;

    static QStringList portNames() {
        QStringList ports;
        for (const auto &port : QSerialPortInfo::availablePorts()) ports.append(port.portName());
        ports.sort(Qt::CaseInsensitive);
        return ports;
    }

    static QString selectPort(const QString &name) {
        bool number = false;
        const auto index = name.toInt(&number);
        if (!number) return name;
        if (index < 1) return {};
#ifdef Q_OS_WIN
        return QStringLiteral("COM%1").arg(index);
#else
        return portNames().value(index - 1);
#endif
    }

    bool configure(int rate, int bits, int parity, int stop) {
        constexpr Parity parities[]{NoParity, OddParity, EvenParity, MarkParity, SpaceParity};
        return setBaudRate(rate) && setDataBits(bits ? Data8 : Data7) &&
            setParity(parities[qBound(0, parity, 4)]) && setStopBits(stop ? TwoStop : OneStop);
    }

    bool connectPort(const QString &name, int rate, int bits, int parity, int stop) {
        if (isOpen()) close();
        const auto selected = selectPort(name);
        if (selected.isEmpty() || !configure(rate, bits, parity, stop)) return false;
        setPortName(selected);
        return open(QIODevice::ReadWrite);
    }

    QByteArray readCount(qint64 count, int timeout) {
        if (!isOpen() || count <= 0) return {};
        if (!bytesAvailable() && !waitForReadyRead(qMax(0, timeout))) return {};
        return read(qMin(count, bytesAvailable()));
    }
};

}
