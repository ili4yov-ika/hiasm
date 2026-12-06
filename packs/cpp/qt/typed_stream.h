#pragma once

#include "legacy_text.h"
#include "package_utilities.h"
#include <QDataStream>

namespace HiasmFiles {

enum ValueType { dtByte, dtWord, dtCardinal, dtInteger, dtReal, dtPString, dtAnsiString, dtLines };

inline QVariant readValue(const HiasmPackage::Stream &device, int type) {
    if (!device || !device->isReadable()) return {};
    QDataStream stream(device.get());
    stream.setByteOrder(QDataStream::LittleEndian);
    QVariant value;
    switch (type) {
    case 0: { quint8 n = 0; stream >> n; value = int(n); break; }
    case 1: { quint16 n = 0; stream >> n; value = int(n); break; }
    case 2: { quint32 n = 0; stream >> n; value = n; break; }
    case 3: { qint32 n = 0; stream >> n; value = n; break; }
    case 4: { double n = 0; stream >> n; value = n; break; }
    case 5: {
        quint16 length;
        stream >> length;
        if (stream.status() != QDataStream::Ok) return {};
        const auto text = device->read(length);
        return text.size() == length ? QVariant(HiasmText::decode(text)) : QVariant();
    }
    case 6: {
        QByteArray text;
        char ch;
        while (device->getChar(&ch) && ch != '\0') text += ch;
        return HiasmText::decode(text);
    }
    case 7: {
        auto text = device->readLine();
        if (text.endsWith('\n')) text.chop(1);
        if (text.endsWith('\r')) text.chop(1);
        return HiasmText::decode(text);
    }
    }
    return stream.status() == QDataStream::Ok ? value : QVariant();
}

inline void writeValue(const HiasmPackage::Stream &device, int type, const QVariant &value) {
    if (!device || !device->isWritable()) return;
    QDataStream stream(device.get());
    stream.setByteOrder(QDataStream::LittleEndian);
    switch (type) {
    case 0: stream << quint8(value.toLongLong()); break;
    case 1: stream << quint16(value.toLongLong()); break;
    case 2: stream << quint32(value.toLongLong()); break;
    case 3: stream << qint32(value.toLongLong()); break;
    case 4: stream << value.toDouble(); break;
    case 5: {
        const auto text = HiasmText::encodeDelphi(value.toString());
        if (text.size() <= std::numeric_limits<quint16>::max()) {
            stream << quint16(text.size());
            device->write(text);
        }
        break;
    }
    case 6: device->write(HiasmText::encodeDelphi(value.toString()) + '\0'); break;
    case 7: device->write(HiasmText::encodeDelphi(value.toString()) + "\r\n"); break;
    }
}

}
