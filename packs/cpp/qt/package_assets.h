#pragma once

#include <QByteArray>
#include <QString>
#include <QtEndian>

namespace HiasmAssets {

inline QByteArray embedded(const QString &text) {
    if (!text.startsWith("[ZIP") || !text.endsWith(u']')) return {};
    auto encoded = QByteArray::fromHex(text.mid(4, text.size() - 5).toLatin1());
    if (encoded.size() < 5) return {};
    const auto size = qFromLittleEndian<quint32>(encoded.constData());
    if (size > 64 * 1024 * 1024) return {};
    qToBigEndian(size, encoded.data());
    auto decoded = qUncompress(encoded);
    return decoded.size() == size ? decoded : QByteArray();
}

}
