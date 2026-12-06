#pragma once

#include <QRegularExpression>
#include <QVariant>
#include <climits>
#include <cmath>

class HiasmLegacyFormula {
public:
    HiasmLegacyFormula(const QString &source, const QVariantList &values, bool degrees = false)
        : source(source), values(values), degrees(degrees) {}

    QVariant evaluate(bool integer) {
        const auto result = sum();
        skipSpaces();
        if (position != source.size()) syntaxError = true;
        if (syntaxError || !std::isfinite(result)) return {};
        if (!integer) return result;
        if (result < INT_MIN || result > INT_MAX) return {};
        return int(result);
    }

    bool syntaxError = false;
    qsizetype errorPosition() const { return syntaxError ? position + 1 : -1; }

private:
    const QString &source;
    const QVariantList &values;
    bool degrees;
    qsizetype position = 0;
    int depth = 0;

    void skipSpaces() {
        while (position < source.size() && source.at(position).isSpace()) ++position;
    }

    bool take(QChar expected) {
        skipSpaces();
        if (position >= source.size() || source.at(position) != expected) return false;
        ++position;
        return true;
    }

    double sum() {
        double value = product();
        while (!syntaxError) {
            if (take(u'+')) value += product();
            else if (take(u'-')) value -= product();
            else break;
        }
        return value;
    }

    double product() {
        double value = factor();
        while (!syntaxError) {
            if (take(u'*')) value *= factor();
            else if (take(u'/')) value /= factor();
            else if (take(u'%')) value = std::fmod(value, factor());
            else break;
        }
        return value;
    }

    double function() {
        const auto start = position;
        while (position < source.size() && source.at(position).isLetter()) ++position;
        const auto name = source.mid(start, position - start).toLower();
        if (!take(u'(')) { syntaxError = true; return 0; }
        const double value = sum();
        if (!take(u')')) { syntaxError = true; return 0; }
        constexpr double radiansPerDegree = 0.017453292519943295;
        const auto angle = degrees ? value * radiansPerDegree : value;
        if (name == QStringLiteral("sin")) return std::sin(angle);
        if (name == QStringLiteral("cos")) return std::cos(angle);
        if (name == QStringLiteral("tan") || name == QStringLiteral("tg")) return std::tan(angle);
        if (name == QStringLiteral("sqrt")) return std::sqrt(value);
        if (name == QStringLiteral("abs")) return std::abs(value);
        if (name == QStringLiteral("exp")) return std::exp(value);
        if (name == QStringLiteral("ln")) return std::log(value);
        if (name == QStringLiteral("log")) return std::log10(value);
        if (name == QStringLiteral("round")) return std::round(value);
        if (name == QStringLiteral("trunc")) return std::trunc(value);
        syntaxError = true;
        return 0;
    }

    double factor() {
        if (depth >= 64) { syntaxError = true; return 0; }
        ++depth;
        double result;
        if (take(u'-')) result = -factor();
        else if (take(u'+')) result = factor();
        else if (take(u'(')) {
            result = sum();
            if (!take(u')')) syntaxError = true;
        } else if (take(u'%')) {
            const auto start = position;
            while (position < source.size() && source.at(position).isDigit()) ++position;
            bool valid = false;
            const auto index = source.mid(start, position - start).toInt(&valid);
            syntaxError |= !valid || index < 0 || index >= values.size();
            result = values.value(index).toDouble();
        } else if (position < source.size() && source.at(position).isLetter()) {
            result = function();
        } else {
            static const QRegularExpression pattern(QStringLiteral(R"((?:[0-9]+(?:\.[0-9]*)?|\.[0-9]+)(?:[eE][+-]?[0-9]+)?)"));
            const auto match = pattern.match(source, position, QRegularExpression::NormalMatch, QRegularExpression::AnchorAtOffsetMatchOption);
            if (!match.hasMatch()) { syntaxError = true; result = 0; }
            else { position = match.capturedEnd(); result = match.captured().toDouble(); }
        }
        if (!syntaxError && take(u'^')) result = std::pow(result, factor());
        --depth;
        return result;
    }
};
