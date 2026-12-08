#pragma once

#include <QElapsedTimer>
#include <QSerialPort>
#include <QSerialPortInfo>
#include <QStringList>
#include <QStringDecoder>
#include <QQueue>
#include <QTimer>
#include <QSignalBlocker>
#include <functional>
#include <utility>

namespace HiasmSerial {

class Port final : public QSerialPort {
public:
    explicit Port(QObject *parent = nullptr) : QSerialPort(parent) {
        connect(this, &QSerialPort::bytesWritten, this, [this](qint64 size) {
            while (size > 0 && !writes_.isEmpty()) {
                auto &pending = writes_.head();
                const auto sent = qMin(size, pending.remaining);
                pending.remaining -= sent;
                size -= sent;
                if (pending.remaining > 0) break;
                const auto count = writes_.dequeue().total;
                if (writeComplete) writeComplete(count);
            }
        });
        connect(this, &QSerialPort::errorOccurred, this, [this](SerialPortError error) {
            if (error != WriteError && error != ResourceError) return;
            const auto writes = std::exchange(writes_, {});
            for (qsizetype i = 0; i < writes.size(); ++i)
                if (writeComplete) writeComplete(0);
        });
    }

    int bits = 1;
    int parityMode = 0;
    int stop = 0;
    std::function<void(qint64)> writeComplete;
    std::function<void()> disconnected;

    void setFraming(int dataBits, int parity, int stopBits) {
        bits = dataBits;
        parityMode = parity;
        stop = stopBits;
    }

    void transmit(const QByteArray &data) {
        const auto count = isOpen() && !data.isEmpty() ? write(data) : 0;
        if (count > 0) writes_.enqueue({count, count});
        else if (writeComplete) writeComplete(0);
    }

    void close() override {
        const auto wasOpen = isOpen();
        writes_.clear();
        pins_ = {};
        utf8_.resetState();
        QSerialPort::close();
        if (wasOpen && disconnected) disconnected();
    }

    QString decodeText(QByteArrayView data) { return utf8_(data); }

    void watchPins(std::function<void(PinoutSignals, PinoutSignals)> changed) {
        auto *timer = new QTimer(this);
        connect(timer, &QTimer::timeout, timer, [this, changed = std::move(changed)] {
            if (!isOpen()) return;
            // Many virtual ports do not support modem-status ioctls.
            QSignalBlocker blocker(this);
            const auto current = pinoutSignals();
            if (error() != NoError) { clearError(); return; }
            const auto difference = current ^ pins_;
            pins_ = current;
            if (difference) {
                blocker.unblock();
                changed(difference, current);
            }
        });
        timer->start(30);
    }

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
        return connectNamedPort(selectPort(name), rate, bits, parity, stop);
    }

    bool connectNamedPort(const QString &name, int rate, int bits, int parity, int stop) {
        if (isOpen()) close();
        if (!configure(rate, bits, parity, stop)) return false;
        setPortName(name);
        return open(QIODevice::ReadWrite);
    }

    qint64 writeCount(const QByteArray &data, int timeout) {
        if (!isOpen() || data.isEmpty()) return 0;
        const auto queued = write(data);
        if (queued <= 0) return 0;
        QElapsedTimer elapsed;
        elapsed.start();
        while (bytesToWrite() > 0) {
            const auto timeLeft = qMax<qint64>(0, timeout - elapsed.elapsed());
            if (!waitForBytesWritten(int(timeLeft)) || !timeLeft) break;
        }
        return qMax<qint64>(0, queued - bytesToWrite());
    }

    QByteArray readCount(qint64 count, int timeout) {
        if (!isOpen() || count <= 0) return {};
        if (!bytesAvailable() && !waitForReadyRead(qMax(0, timeout))) return {};
        return read(qMin(count, bytesAvailable()));
    }

private:
    struct PendingWrite { qint64 total; qint64 remaining; };
    QQueue<PendingWrite> writes_;
    QStringDecoder utf8_{QStringDecoder::Utf8};
    PinoutSignals pins_;
};

}
