#pragma once

#include <QByteArray>
#include <QStringConverter>
#include <QVariant>

#ifdef Q_OS_WIN
#include <qt_windows.h>
#else
#include <cerrno>
#include <iconv.h>
#endif

namespace HiasmStrings {

inline int ansiPage() {
#ifdef Q_OS_WIN
    return int(GetACP());
#else
    return 1251;
#endif
}

#ifndef Q_OS_WIN
inline QByteArray encodingName(int page) {
    switch (page) {
    case 65001: return "UTF-8";
    case 1200: return "UTF-16LE";
    case 1201: return "UTF-16BE";
    case 20127: return "ASCII";
    case 20866: return "KOI8-R";
    case 21866: return "KOI8-U";
    case 54936: return "GB18030";
    default:
        if (page >= 28591 && page <= 28606) return "ISO-8859-" + QByteArray::number(page - 28590);
        return "CP" + QByteArray::number(page);
    }
}

inline QByteArray transcode(QByteArray input, int from, int to) {
    if (input.isEmpty() || from == to) return input;
    const auto source = encodingName(from), target = encodingName(to);
    const auto converter = iconv_open(target.constData(), source.constData());
    if (converter == (iconv_t)-1) return {};
    QByteArray result;
    char *next = input.data();
    size_t left = size_t(input.size());
    for (;;) {
        char buffer[4096];
        char *out = buffer;
        size_t available = sizeof(buffer);
        const auto status = iconv(converter, left ? &next : nullptr, left ? &left : nullptr, &out, &available);
        result.append(buffer, out - buffer);
        if (status != size_t(-1)) {
            if (!left && next == nullptr) break;
            if (!left) next = nullptr;
        } else if (errno != E2BIG) {
            result.clear();
            break;
        }
    }
    iconv_close(converter);
    return result;
}
#endif

inline QStringConverter::Encoding utf16Encoding(bool bigEndian) {
    return bigEndian ? QStringConverter::Utf16BE : QStringConverter::Utf16LE;
}

inline QString decode(const QByteArray &input, int page) {
    if (page == 65001) return QString::fromUtf8(input);
    if (page == 1200 || page == 1201) return QStringDecoder(utf16Encoding(page == 1201))(input);
#ifdef Q_OS_WIN
    if (input.isEmpty() || input.size() > INT_MAX) return {};
    const int size = int(input.size());
    const int length = MultiByteToWideChar(UINT(page), 0, input.constData(), size, nullptr, 0);
    if (!length) return {};
    QString result(length, Qt::Uninitialized);
    MultiByteToWideChar(UINT(page), 0, input.constData(), size, reinterpret_cast<wchar_t *>(result.data()), length);
    return result;
#else
    return QString::fromUtf8(transcode(input, page, 65001));
#endif
}

inline QByteArray encode(const QString &input, int page) {
    if (page == 65001) return input.toUtf8();
    if (page == 1200 || page == 1201) return QStringEncoder(utf16Encoding(page == 1201))(input);
#ifdef Q_OS_WIN
    if (input.isEmpty() || input.size() > INT_MAX) return {};
    const auto *text = reinterpret_cast<const wchar_t *>(input.utf16());
    const int size = int(input.size());
    const int length = WideCharToMultiByte(UINT(page), 0, text, size, nullptr, 0, nullptr, nullptr);
    if (!length) return {};
    QByteArray result(length, Qt::Uninitialized);
    WideCharToMultiByte(UINT(page), 0, text, size, result.data(), length, nullptr, nullptr);
    return result;
#else
    return transcode(input.toUtf8(), 65001, page);
#endif
}

inline QString readText(const QByteArray &input) {
    if (input.startsWith("\xFF\xFE")) return decode(input, 1200);
    if (input.startsWith("\xFE\xFF")) return decode(input, 1201);
    QStringDecoder utf8(QStringConverter::Utf8, QStringConverter::Flag::Stateless);
    const QString text = utf8(input);
    return utf8.hasError() ? decode(input, 1251) : text;
}

inline QString keyboardLayout(QString text) {
    static const QString english = QStringLiteral("qwertyuiop[]asdfghjkl;'zxcvbnm,./QWERTYUIOP{}ASDFGHJKL:\"ZXCVBNM<>?");
    static const QString russian = QStringLiteral("йцукенгшщзхъфывапролджэячсмитьбю.ЙЦУКЕНГШЩЗХЪФЫВАПРОЛДЖЭЯЧСМИТЬБЮ,");
    for (auto &character : text) {
        const auto index = english.indexOf(character);
        if (index >= 0) character = russian.at(index);
    }
    return text;
}

inline QByteArray formEncode(const QByteArray &bytes, bool full) {
    QByteArray result;
    static constexpr char hex[] = "0123456789ABCDEF";
    for (unsigned char ch : bytes) {
        if (!full && ch == ' ') result += '+';
        else if (!full && ((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
                 (ch >= '0' && ch <= '9') || QByteArrayView("_*-.").contains(char(ch)))) result += char(ch);
        else {
            result += '%';
            result += hex[ch >> 4];
            result += hex[ch & 15];
        }
    }
    return result;
}

inline QVariant charset(const QVariant &input, int mode, int first, int second, int utf16In, int utf16Out, bool fullUrl) {
    const bool binary = input.metaType().id() == QMetaType::QByteArray;
    const auto asText = [&](int page) { return binary ? decode(input.toByteArray(), page) : input.toString(); };
    const auto asBytes = [&](int page) { return binary ? input.toByteArray() : encode(input.toString(), page); };
    const int ansi = ansiPage();
    switch (mode) {
    case 0: return asText(866);
    case 1: return encode(asText(1251), 866);
    case 2: return keyboardLayout(asText(1251));
    case 3: return asText(20866);
    case 4: return QByteArray::fromBase64(asBytes(65001));
    case 5: return QString::fromLatin1(asBytes(65001).toBase64());
    case 6: return asText(ansi).toUtf8();
    case 7: return asText(65001);
    case 8: {
        const auto text = asText(first ? first : ansi);
        if (second == 65001) return text.toUtf8();
        return encode(text, second ? second : ansi);
    }
    case 9: {
        const auto bytes = asBytes(utf16In == 1 ? 1201 : 1200);
        const bool bigEndian = bytes.startsWith("\xFE\xFF") || (!bytes.startsWith("\xFF\xFE") && utf16In == 1);
        return decode(bytes, bigEndian ? 1201 : 1200);
    }
    case 10: {
        QStringEncoder encoder(utf16Encoding(utf16Out % 2 == 1),
            utf16Out >= 2 ? QStringConverter::Flag::WriteBom : QStringConverter::Flag::Default);
        const QByteArray bytes = encoder(asText(ansi));
        return bytes;
    }
    case 11: {
        auto bytes = asBytes(65001);
        bytes.replace('+', ' ');
        return readText(QByteArray::fromPercentEncoding(bytes));
    }
    case 12: return QString::fromLatin1(formEncode(asBytes(65001), fullUrl));
    default: return input;
    }
}

}
