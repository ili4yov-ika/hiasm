#pragma once

#include <QByteArray>
#include <QStringDecoder>

namespace HiasmText {

// Qt builds without ICU still need to read text written by Delphi HiAsm.
inline constexpr char16_t windows1251Extended[] =
    u"ЂЃ‚ѓ„…†‡€‰Љ‹ЊЌЋЏђ‘’“”•–—\uFFFD™љ›њќћџ"
    u"\u00A0ЎўЈ¤Ґ¦§Ё©Є«¬\u00AD®Ї°±Ііґµ¶·ё№є»јЅѕї";

inline QString decode(const QByteArray &bytes) {
    QStringDecoder utf8(QStringDecoder::Utf8, QStringConverter::Flag::Stateless);
    QString text = utf8(bytes);
    if (!utf8.hasError()) return text;

    text.clear();
    for (unsigned char ch : bytes)
        text.append(QChar(ch < 0x80 ? ch : ch >= 0xc0 ? u'А' + ch - 0xc0 : windows1251Extended[ch - 0x80]));
    return text;
}

// Keep Delphi's Windows-1251 format when lossless. Use a BOM to make the
// Unicode fallback distinguishable when it is later appended or reloaded.
inline QByteArray encodeDelphi(const QString &text) {
    QByteArray bytes;
    bytes.reserve(text.size());
    for (const QChar character : text) {
        const auto code = character.unicode();
        if (code < 0x80) bytes.append(char(code));
        else if (code >= u'А' && code <= u'я') bytes.append(char(0xc0 + code - u'А'));
        else {
            const auto position = QStringView(windows1251Extended).indexOf(character);
            if (position < 0 || code == 0xfffd) return QByteArray::fromHex("efbbbf") + text.toUtf8();
            bytes.append(char(0x80 + position));
        }
    }
    return bytes;
}

}
