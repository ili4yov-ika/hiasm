#pragma once

#include <QFile>
#include <QMap>
#include <QPointer>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStringList>
#include <QVariant>
#include <algorithm>
#include <utility>

inline QVariant qt_string_setting(const QObject &owner, const char *key, QVariant fallback) {
    auto setting = owner.property(key);
    return setting.isValid() ? setting : fallback;
}

namespace HiasmStrings {

inline qsizetype characters(QStringView text) {
    qsizetype count = 0;
    for (qsizetype i = 0; i < text.size(); ++i, ++count) {
        if (text[i].isHighSurrogate() && i + 1 < text.size() && text[i + 1].isLowSurrogate()) ++i;
    }
    return count;
}

inline QString firstCharacter(QStringView text) {
    if (text.isEmpty()) return {};
    return text.first(text.size() > 1 && text[0].isHighSurrogate() && text[1].isLowSurrogate() ? 2 : 1).toString();
}

inline qsizetype offset(QStringView text, qsizetype characters) {
    qsizetype index = 0;
    while (characters > 0 && index < text.size()) {
        if (text[index++].isHighSurrogate() && index < text.size() && text[index].isLowSurrogate()) ++index;
        --characters;
    }
    return index;
}

inline QString slice(QString text, int position, int count, bool reverse, bool remove) {
    const auto length = characters(text);
    qsizetype start = reverse ? length - qint64(position) - count + 1 : qint64(position) - 1;
    qint64 size = count;
    if (start < 0 && !remove) {
        size += start;
        start = 0;
    }
    if (start < 0 || start >= length || size <= 0) return remove ? text : QString();
    const auto begin = offset(text, start);
    const auto end = offset(QStringView(text).sliced(begin), qsizetype(qMin(size, qint64(length - start))));
    return remove ? text.remove(begin, end) : text.mid(begin, end);
}

inline QString insert(QString text, const QString &part, int position, bool reverse) {
    const auto length = characters(text);
    const auto index = qBound(qint64(0), reverse ? length - qint64(position) + 1 : qint64(position) - 1, qint64(length));
    return text.insert(offset(text, qsizetype(index)), part);
}

inline QString pad(const QString &text, const QString &padding, int target, int mode) {
    const auto missing = qint64(target) - characters(text);
    if (missing <= 0) return text;
    auto pattern = (padding.isEmpty() ? QStringLiteral(" ") : padding).toUcs4();
    const auto repeat = [&](qsizetype size, bool mirror) {
        QString result;
        for (qsizetype i = 0; i < size; ++i) {
            const char32_t code = pattern.at((mirror ? size - i - 1 : i) % pattern.size());
            result += QString::fromUcs4(&code, 1);
        }
        return result;
    };
    if (mode == 0) return repeat(missing, false) + text;
    if (mode != 2 && mode != 3) return text + repeat(missing, false);
    const auto side = qsizetype((missing + 1) / 2);
    auto tail = repeat(side, mode == 3);
    tail.truncate(offset(tail, qsizetype(missing) - side));
    return repeat(side, false) + text + tail;
}

inline QString changeCase(const QString &text, int mode) {
    if (mode == 0) return text.toLower();
    if (mode == 1) return text.toUpper();
    if (mode == 3) {
        auto result = text.toLower();
        const auto first = firstCharacter(result);
        return result.replace(0, first.size(), first.toUpper());
    }
    QString result;
    bool newWord = true;
    for (const char32_t code : text.toUcs4()) {
        const auto character = QString::fromUcs4(&code, 1);
        if (mode == 2) result += newWord ? character.toUpper() : character.toLower();
        else result += QChar::isLower(code) ? character.toUpper() : character.toLower();
        newWord = QChar::isSpace(code);
    }
    return result;
}

inline QString trim(QString text, const QString &property, int mode) {
    const auto token = mode == 7 || property.isEmpty() ? QStringLiteral(" ")
        : mode < 3 || mode == 6 ? firstCharacter(property) : property;
    if (mode >= 6) {
        if (mode == 7) text = text.trimmed();
        const QRegularExpression repeat(QStringLiteral("(?:%1){2,}%2")
            .arg(QRegularExpression::escape(token), mode == 6 ? QStringLiteral(R"((?!(?:%1)|\z))").arg(QRegularExpression::escape(token)) : QString()));
        return text.replace(repeat, token);
    }
    if (token.isEmpty() || (property.isEmpty() && mode >= 3)) return text;
    QStringView view(text);
    if (mode % 3 != 1) while (view.endsWith(token)) view.chop(token.size());
    if (mode % 3 != 2) while (view.startsWith(token)) view = view.sliced(token.size());
    return view.toString();
}

inline bool maskMatch(const QString &text, const QString &mask, bool sensitive) {
    QString pattern;
    for (const char32_t code : mask.toUcs4()) {
        switch (code) {
        case '*': if (!pattern.endsWith(QStringLiteral(".*"))) pattern += QStringLiteral(".*"); break;
        case '?': pattern += u'.'; break;
        case '#': pattern += QStringLiteral("[0-9]"); break;
        default: pattern += QRegularExpression::escape(QString::fromUcs4(&code, 1)); break;
        }
    }
    QRegularExpression::PatternOptions options = QRegularExpression::DotMatchesEverythingOption;
    if (!sensitive) options |= QRegularExpression::CaseInsensitiveOption;
    return QRegularExpression(QRegularExpression::anchoredPattern(pattern), options).match(text).hasMatch();
}

inline QString takePart(QString &text, const QString &delimiter, bool reverse) {
    const auto at = reverse ? text.lastIndexOf(delimiter) : text.indexOf(delimiter);
    if (at < 0) return std::exchange(text, {});
    if (reverse) {
        auto part = text.mid(at + delimiter.size());
        text.truncate(at);
        return part;
    }
    auto part = text.left(at);
    text.remove(0, at + delimiter.size());
    return part;
}

struct Split : QObject {
    using QObject::QObject;
    QString remaining;
    QStringList parts;

    bool start(const QString &text, const QString &delimiter, int skip, bool reverse) {
        parts.clear();
        remaining = text;
        if (delimiter.isEmpty() || !text.contains(delimiter)) return false;
        for (int i = 0; i < skip && !remaining.isEmpty(); ++i) takePart(remaining, delimiter, reverse);
        return true;
    }
};

struct Enumeration : QObject {
    using QObject::QObject;
    bool stopped = false;
    QString part;
    qsizetype index = 0;

    static QStringList groups(const QString &text, const QString &delimiter, qsizetype step, bool reverse, bool exact) {
        QStringList result;
        if (text.isEmpty()) return result;
        if (!delimiter.isEmpty()) {
            result = text.split(delimiter);
            if (reverse) std::reverse(result.begin(), result.end());
            if (!result.isEmpty() && result.back().isEmpty()) result.removeLast();
            return result;
        }
        const auto codePoints = text.toUcs4();
        const QList<char32_t> chars(codePoints.cbegin(), codePoints.cend());
        for (qsizetype taken = 0; taken < chars.size();) {
            const auto length = qMin(step, chars.size() - taken);
            if (exact && length != step) break;
            const auto start = reverse ? chars.size() - taken - length : taken;
            result.append(QString::fromUcs4(chars.data() + start, length));
            taken += length;
        }
        return result;
    }
};

inline QString tagText(QString tag) {
    if (tag.startsWith(u'\\')) tag.removeFirst();
    else while (!tag.isEmpty() && tag.front().isSpace()) tag.removeFirst();
    if (tag.endsWith(u'\\')) tag.chop(1);
    else while (!tag.isEmpty() && tag.back().isSpace()) tag.chop(1);
    return tag;
}

inline QString multiReplace(QString text, QString rules, const QString &delimiter, const QString &end,
                            const QString &lineMarker, bool independent) {
    if (delimiter.isEmpty() || end.isEmpty()) return text;
    rules.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    rules.replace(end + u'\n', end);
    if (!lineMarker.isEmpty()) rules.replace(u'\n', lineMarker);
    QList<QPair<QString, QString>> entries;
    for (const auto &row : rules.split(end, Qt::SkipEmptyParts)) {
        const auto equal = row.indexOf(delimiter);
        if (equal < 0) continue;
        const auto from = tagText(row.left(equal));
        if (!from.isEmpty()) entries.append({from, tagText(row.mid(equal + delimiter.size()))});
    }
    if (independent) {
        QMap<qsizetype, QPair<qsizetype, QString>> matches;
        for (const auto &[from, to] : entries) {
            for (qsizetype at = 0; (at = text.indexOf(from, at)) >= 0;) {
                const auto next = matches.lowerBound(at);
                if (next != matches.end() && next.key() == at) {
                    at += next.value().first;
                    continue;
                }
                if (next != matches.begin()) {
                    const auto previous = std::prev(next);
                    const auto finish = previous.key() + previous.value().first;
                    if (finish > at) {
                        at = finish;
                        continue;
                    }
                }
                if (next != matches.end() && next.key() < at + from.size()) {
                    at = next.key() + next.value().first;
                    continue;
                }
                matches.insert(at, {from.size(), to});
                at += from.size();
            }
        }
        QString result;
        qsizetype offset = 0;
        for (auto match = matches.cbegin(); match != matches.cend(); ++match) {
            result += QStringView(text).mid(offset, match.key() - offset);
            result += match.value().second;
            offset = match.key() + match.value().first;
        }
        text = result + QStringView(text).mid(offset);
    } else {
        for (const auto &[from, to] : entries) text.replace(from, to);
    }
    if (!lineMarker.isEmpty()) text.replace(lineMarker, QStringLiteral("\r\n"));
    return text;
}

inline QStringList lines(QString text) {
    if (text.isEmpty()) return {};
    text.replace(QStringLiteral("\r\n"), QStringLiteral("\n")).replace(u'\r', u'\n');
    if (text.endsWith(u'\n')) text.chop(1);
    return text.split(u'\n');
}

struct StringList : QObject {
    using QObject::QObject;
    QStringList rows;
    qsizetype index = -1;
    QString selected;

    QString text() const { return rows.join(u'\n'); }
    QByteArray savedText() const {
        return rows.isEmpty() ? QByteArray() : (rows.join(QStringLiteral("\r\n")) + QStringLiteral("\r\n")).toUtf8();
    }
    bool contains(qsizetype at) const { return at >= 0 && at < rows.size(); }
    void select(qsizetype at) {
        index = contains(at) ? at : -1;
        selected = rows.value(index);
    }
    qsizetype find(const QString &text) const {
        const auto entry = std::find_if(rows.cbegin(), rows.cend(),
            [&](const QString &row) { return row.compare(text, Qt::CaseInsensitive) == 0; });
        return entry == rows.cend() ? -1 : entry - rows.cbegin();
    }
    void save(const QString &path, bool append) const {
        if (append) {
            QFile file(path);
            if (file.open(QIODevice::WriteOnly | QIODevice::Append)) file.write(savedText());
        } else {
            QSaveFile file(path);
            const auto bytes = savedText();
            if (file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size()) file.commit();
        }
    }
    template<class Array> Array array() {
        QPointer<StringList> state(this);
        return {
            [state] { return state ? state->rows.size() : qsizetype(0); },
            [state](int at) -> QVariant { return state ? QVariant(state->rows.value(at)) : QVariant(); },
            [state](int at, const QVariantList &args) {
                if (state && state->contains(at) && !args.isEmpty()) state->rows[at] = args.first().toString();
            },
            [state](const QVariantList &args) { if (state && !args.isEmpty()) state->rows.append(args.first().toString()); }
        };
    }
};

struct Position : QObject {
    using QObject::QObject;
    QString source, needle;
    qsizetype next = 0, found = 0;
    void reset() { source.clear(); needle.clear(); next = found = 0; }
    qsizetype search(const QString &text, const QString &target, qsizetype start, bool iterate) {
        if (!iterate || source != text || needle != target || !found) {
            if (start > characters(text)) { reset(); return 0; }
            next = offset(text, start <= 1 ? 0 : start - 1);
        }
        source = text;
        needle = target;
        const auto index = target.isEmpty() ? -1 : source.indexOf(target, next);
        found = index < 0 ? 0 : characters(QStringView(source).first(index)) + 1;
        if (index >= 0) next = index + target.size();
        return found;
    }
};

struct Regex : QObject {
    using QObject::QObject;
    QRegularExpression expression;
    QRegularExpressionMatchIterator iterator;
    QRegularExpressionMatch match;
    QString text;

    void open(const QString &source, const QString &pattern, QRegularExpression::PatternOptions options) {
        text = source;
        expression = QRegularExpression(pattern, options);
        iterator = expression.isValid() ? expression.globalMatch(source) : QRegularExpressionMatchIterator();
        match = {};
    }
    bool next() {
        if (!iterator.hasNext()) { match = {}; return false; }
        match = iterator.next();
        return true;
    }
    QVariantList captures(int index) const {
        const auto start = match.capturedStart(index);
        if (start < 0) return {QString(), 0, 0};
        const auto position = characters(QStringView(text).first(start)) + 1;
        return {match.captured(index), position, characters(match.capturedView(index))};
    }
    template<class Array> Array array() {
        QPointer<Regex> self(this);
        return {
            [self] { return self && self->match.hasMatch() ? qsizetype(self->expression.captureCount()) : qsizetype(0); },
            [self](int index) -> QVariant { return self ? QVariant(self->captures(index + 1)) : QVariant(); },
            {}, {}
        };
    }
};

inline QString regexReplace(const QString &source, const QString &pattern, const QString &replacement) {
    const QRegularExpression expression(pattern, QRegularExpression::UseUnicodePropertiesOption);
    if (!expression.isValid()) return source;
    static const QRegularExpression reference(QStringLiteral(R"(\$(\d+|\$))"));
    QString result;
    qsizetype last = 0;
    auto matches = expression.globalMatch(source);
    while (matches.hasNext()) {
        const auto match = matches.next();
        result += QStringView(source).mid(last, match.capturedStart() - last);
        qsizetype at = 0;
        auto refs = reference.globalMatch(replacement);
        while (refs.hasNext()) {
            const auto part = refs.next();
            result += QStringView(replacement).mid(at, part.capturedStart() - at);
            const auto index = part.captured(1);
            result += index == QStringLiteral("$") ? index : match.captured(index.toInt());
            at = part.capturedEnd();
        }
        result += QStringView(replacement).mid(at);
        last = match.capturedEnd();
    }
    return result + QStringView(source).mid(last);
}

inline QList<QVariantList> findBlocks(const QString &text, QString tags) {
    QList<QVariantList> output;
    static const QRegularExpression comments(QStringLiteral(R"(\{\*\*c.*?c\*\*\})"),
                                             QRegularExpression::DotMatchesEverythingOption);
    tags.remove(comments);
    tags.remove(u'\r').remove(u'\n').remove(QStringLiteral("{**s}"));
    for (const auto &block : tags.split(QStringLiteral("{**e}"), Qt::SkipEmptyParts)) {
        QList<QStringView> scopes{QStringView(text)};
        for (const auto &part : block.split(QStringLiteral("{**n}"))) {
            const auto exclude = part.indexOf(QStringLiteral("{**x}"));
            const auto split = exclude >= 0 ? exclude : part.indexOf(QStringLiteral("{**i}"));
            const auto start = split < 0 ? QString() : tagText(part.left(split));
            const auto end = split < 0 ? QString() : tagText(part.mid(split + 5));
            QList<QStringView> found;
            if (!start.isEmpty() && !end.isEmpty()) {
                for (const auto &source : scopes) {
                    for (qsizetype offset = 0;;) {
                        const auto left = source.indexOf(start, offset);
                        if (left < 0) break;
                        const auto right = source.indexOf(end, left + start.size());
                        if (right < 0) break;
                        offset = right + end.size();
                        const auto begin = exclude >= 0 ? left + start.size() : left;
                        const auto finish = exclude >= 0 ? right : offset;
                        found.append(source.mid(begin, finish - begin));
                    }
                }
            }
            scopes = std::move(found);
            if (scopes.isEmpty()) break;
        }
        QVariantList matches;
        matches.reserve(scopes.size());
        for (const auto &scope : scopes) matches.append(scope.toString());
        output.append(std::move(matches));
    }
    return output;
}


}
