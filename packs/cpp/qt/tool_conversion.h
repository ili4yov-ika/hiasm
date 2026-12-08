#pragma once

#include "tool_ports.h"
#include "package_utilities.h"
#include <QDateTime>
#include <QTimeZone>

namespace HiasmTools {

inline QString roman(int number) {
    if (number < 1 || number > 3999) return {};
    static constexpr int values[]{1000,900,500,400,100,90,50,40,10,9,5,4,1};
    static constexpr const char *names[]{"M","CM","D","CD","C","XC","L","XL","X","IX","V","IV","I"};
    QString text;
    for (size_t i = 0; i < std::size(values); ++i) {
        while (number >= values[i]) {
            text += QLatin1StringView(names[i]);
            number -= values[i];
        }
    }
    return text;
}

inline QVariant arabic(QString text) {
    static constexpr int values[]{1000,999,995,990,950,900,500,499,495,490,450,400,100,
                                  99,95,90,50,49,45,40,10,9,5,4,1};
    static constexpr const char *names[]{"M","IM","VM","XM","LM","CM","D","ID","VD","XD","LD","CD","C",
                                         "IC","VC","XC","L","IL","VL","XL","X","IX","V","IV","I"};
    int result = 0;
    for (size_t i = 0; i < std::size(values); ++i) {
        const QLatin1StringView token(names[i]);
        while (text.startsWith(token)) {
            if (result > std::numeric_limits<int>::max() - values[i]) return {};
            result += values[i];
            text.remove(0, token.size());
        }
    }
    return text.isEmpty() ? QVariant(result) : QVariant();
}

inline QString groupDigits(QString text) {
    text.remove(u' ');
    const bool negative = text.startsWith(u'-');
    if (negative) text.remove(0, 1);
    auto end = text.indexOf(u'.');
    if (end < 0) end = text.size();
    for (auto offset = end - 3; offset > 0; offset -= 3) text.insert(offset, u' ');
    return negative ? QStringLiteral("- ") + text : text;
}

inline QString inflect(QString text, const QString &one, const QString &few, const QString &many) {
    if (text.isEmpty()) return {};
    if (text.startsWith(u'-') && !text.startsWith(QStringLiteral("- "))) text.insert(1, u' ');
    if (text.contains(u'.')) return text + u' ' + few;
    const int last = text.back().digitValue();
    if (text.size() > 1 && text[text.size() - 2] == u'1') return text + u' ' + many;
    return text + u' ' + (last == 1 ? one : (last >= 2 && last <= 4 ? few : many));
}

inline QString virtualKeyText(int key) {
#ifdef Q_OS_WIN
    BYTE state[256]{};
    wchar_t text[8]{};
    if (!GetKeyboardState(state)) return {};
    const int count = ToUnicode(UINT(key), MapVirtualKeyW(UINT(key), MAPVK_VK_TO_VSC), state,
                                text, int(std::size(text)), 4);
    return count > 0 ? QString::fromWCharArray(text, count) : QString();
#else
    const auto shifted = QGuiApplication::queryKeyboardModifiers().testFlag(Qt::ShiftModifier);
    if (key >= 'A' && key <= 'Z') return QChar(ushort(shifted ? key : key + ('a' - 'A')));
    if (key >= '0' && key <= '9') return QChar(ushort(key));
    return key == ' ' ? QStringLiteral(" ") : QString();
#endif
}

struct ConvertFormat {
    int digits, width, decimals;
    bool reverse;
    QString fill, one, few, many;
};

inline qint32 radixNumber(QStringView text, int radix) {
    quint32 result = 0;
    for (const auto digit : text) {
        const auto value = digit.isDigit() ? digit.digitValue() : digit.toLower().unicode() - u'a' + 10;
        if (value < 0 || value >= radix) break;
        result = result * quint32(radix) + quint32(value);
    }
    return signedBits(result);
}

inline QVariant convertValue(const QVariant &value, int mode, bool extended, const ConvertFormat &format) {
    const auto text = value.toString();
    const auto digits = qBound(0, format.digits, 65536);
    if (extended && mode >= 11) mode += 2;
    switch (mode) {
    case 0: {
        const auto number = QString::number(integer(value));
        if (format.fill.isEmpty()) return number;
        return format.reverse ? number.leftJustified(digits, format.fill.front())
                              : number.rightJustified(digits, format.fill.front());
    }
    case 1: return text.trimmed().toInt();
    case 2: return integer(QVariant(value.toDouble()));
    case 3: {
        const auto chars = text.toUcs4();
        return chars.isEmpty() ? 0u : chars.front();
    }
    case 4: {
        const auto cp = char32_t(quint32(integer(value)));
        return cp <= 0x10ffff && !(cp >= 0xd800 && cp <= 0xdfff) ? QString::fromUcs4(&cp, 1) : QString();
    }
    case 5: return radixNumber(text, 16);
    case 6: return QString::number(quint32(integer(value)), 16).rightJustified(digits, u'0').toUpper();
    case 7: return radixNumber(text, 2);
    case 8: return QString::number(quint32(integer(value)), 2).rightJustified(digits, u'0');
    case 9: return QString::number(value.toDouble(), 'g', std::numeric_limits<double>::max_digits10);
    case 10: {
        auto number = text;
        if (!number.contains(u'.')) number.replace(u',', u'.');
        return number.toDouble();
    }
    case 11:
        if (const auto stream = value.value<HiasmPackage::Stream>(); stream && stream->isReadable()) {
            if (!stream->isSequential()) stream->seek(0);
            return stream->readAll();
        }
        return {};
    case 12: {
        auto buffer = std::make_shared<QBuffer>();
        buffer->setData(HiasmPackage::bytes(value));
        buffer->open(QIODevice::ReadWrite);
        return QVariant::fromValue(HiasmPackage::Stream(buffer));
    }
    case 13: return roman(integer(value));
    case 14: return arabic(text);
    case 15: return groupDigits(text);
    case 16: return inflect(text, format.one, format.few, format.many);
    case 17:
        return QString::number(value.toDouble(), 'f', qBound(0, format.decimals, 1000))
            .rightJustified(qBound(0, format.width, 65536));
    case 18: return virtualKeyText(integer(value));
    default: return {};
    }
}

struct DateConversion : QObject {
    using QObject::QObject;
    QVariant result;
    QDateTime value;
    static constexpr double KOL0 = 693594.0;
    static constexpr double UnixDay = 25569.0;
    static constexpr qint64 DayMs = 86400000;

    static QDateTime epoch() { return QDateTime(QDate(1899, 12, 30), QTime(0, 0), QTimeZone::UTC); }

    static QDateTime fromSerial(double value) {
        const auto ms = value * DayMs;
        if (!std::isfinite(ms) || ms < -0x1p62 || ms > 0x1p62) return {};
        return epoch().addMSecs(qRound64(ms));
    }

    bool convert(int mode, const QVariant &source, const QVariantList &digits, QString format) {
        format.replace(QStringLiteral("HH"), QStringLiteral("hh"));
        format.replace(QStringLiteral("am/pm"), QStringLiteral("AP"), Qt::CaseInsensitive);
        switch (mode) {
        case 1: case 3: case 5: case 13:
            value = QDateTime(QDate(digits.value(0).toInt(), digits.value(1).toInt(), digits.value(2).toInt()),
                              QTime(digits.value(3).toInt(), digits.value(4).toInt(), digits.value(5).toInt(),
                                    digits.value(6).toInt()), QTimeZone::UTC);
            break;
        case 4: case 8: case 10: case 17:
            value = QDateTime::fromString(source.toString(), format);
            if (value.isValid()) value = QDateTime(value.date(), value.time(), QTimeZone::UTC);
            break;
        case 2: case 7: case 11: case 15:
            value = fromSerial(source.toDouble());
            break;
        case 12: case 14: case 16: case 18:
            value = fromSerial(UnixDay + source.toDouble() / 86400.0);
            break;
        default:
            value = fromSerial(source.toDouble() - KOL0);
            break;
        }
        if (!value.isValid()) { result.clear(); return false; }
        const auto serial = double(epoch().msecsTo(value)) / DayMs;
        switch (mode) {
        case 0: case 2: case 4: case 12:
            result.clear();
            break;
        case 1: case 7: case 8: case 18: result = serial + KOL0; break;
        case 3: case 6: case 10: case 14: result = serial; break;
        case 5: case 9: case 11: case 16: result = value.toString(format); break;
        default: result = value.toSecsSinceEpoch(); break;
        }
        return true;
    }
};

}
