#pragma once

#include "file_streams.h"
#include <optional>

namespace HiasmFiles {

struct Compression : QObject {
    using QObject::QObject;
    qint64 original = 0, position = 0, destination = 0;
};

inline std::function<void(qint64)> reportAtIntervals(qint64 interval, std::function<void(qint64)> callback) {
    return [interval = qMax(qint64(1), interval), callback = std::move(callback), previous = qint64(0)](qint64 position) mutable {
        if (position - previous < interval) return;
        previous = position;
        callback(position);
    };
}

inline QByteArray zlibCompress(QByteArrayView input) {
    auto output = qCompress(reinterpret_cast<const uchar *>(input.data()), input.size(), 9);
    if (output.size() >= 4) qToLittleEndian(quint32(input.size()), output.data());
    return output;
}

inline std::optional<QByteArray> zlibDecompress(QByteArray input) {
    if (input.size() < 4) return std::nullopt;
    const auto size = qFromLittleEndian<quint32>(input.constData());
    if (size > 512u * 1024 * 1024) return std::nullopt;
    const QByteArrayView data(input);
    // Qt's frame only differs from the Delphi frame in the byte order of its length.
    if (size == 0 && data.size() == 4) return QByteArray();
    qToBigEndian(size, input.data());
    auto output = qUncompress(input);
    return output.size() == size && (size == 0 || !output.isEmpty()) ? std::optional<QByteArray>(output) : std::nullopt;
}

}
