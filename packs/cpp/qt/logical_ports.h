#pragma once

#include <QObject>
#include <QVariant>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <optional>

namespace HiasmLogic {

constexpr double Pi = 3.14159265358979323846;
constexpr double Invalid = std::numeric_limits<double>::quiet_NaN();

inline qint32 signedWord(quint32 value) {
    return value <= quint32(INT32_MAX) ? qint32(value) : qint32(qint64(value) - (qint64(1) << 32));
}

inline QVariant read(const QVariantList &input, qsizetype &cursor, const QVariant &fallback) {
    const auto value = input.value(cursor++);
    return value.isValid() ? value : fallback;
}

struct Counter : QObject {
    using QObject::QObject;
    qint32 count = 0, min = 0, max = 100, step = 1;
    bool descending = false;

    int advance(bool reverse) {
        const bool down = descending != reverse;
        const auto next = qint64(count) + (down ? -qint64(step) : qint64(step));
        if (down && next < min) {
            count = max;
            return -1;
        }
        if (!down && next > max) {
            count = min;
            return 1;
        }
        count = signedWord(quint32(next));
        return 0;
    }
};

inline QVariant numberFromBits(const QVariantList &bits) {
    double number = 0;
    for (qsizetype i = bits.size(); i > 0; --i)
        number = number * 2 + (bits[i - 1].toDouble() != 0);
    if (!std::isfinite(number)) return {};
    if (number <= std::numeric_limits<quint32>::max()) return signedWord(quint32(number));
    return number;
}

inline std::optional<qint64> rounded(double value) {
    const double result = std::nearbyint(value);
    if (!(result >= -0x1p63 && result < 0x1p63)) return std::nullopt;
    return qint64(result);
}

inline QVariant mathResult(double value, bool integer) {
    if (!std::isfinite(value)) return {};
    if (!integer) return value;
    const auto roundedValue = rounded(value);
    return roundedValue ? QVariant(signedWord(quint32(*roundedValue))) : QVariant();
}

// The first 44 operations follow the index stored as Math.OpType in .sha files.
enum class Operation {
    Add, Subtract, Multiply, Divide, BitAnd, BitOr, BitXor, IntDivide, Mod, LeftShift, RightShift, Power,
    Cos, Sin, Tan, Cot, Acos, Asin, Atan2, Cosh, Sinh, Tanh, Coth, Acosh, Asinh, Atanh, Acoth,
    Log, Log10, Ln, Exp, Square, Sqrt, Abs, Sign, Round, Frac, Trunc, Min, Max, Odd, Even, Floor, Ceil,
    Atan, Acot, BitNot, Negate, Not, Equal, NotEqual, Less, LessEqual, Greater, GreaterEqual,
    And, Or, Xor, FractionalMod
};

inline double integerOperation(Operation op, double x, double y) {
    const auto a = rounded(x), b = rounded(y);
    if (!a || !b) return Invalid;
    switch (op) {
    case Operation::BitAnd: return double(*a & *b);
    case Operation::BitOr: return double(*a | *b);
    case Operation::BitXor: return double(*a ^ *b);
    case Operation::BitNot: return double(~*a);
    case Operation::IntDivide:
    case Operation::Mod:
        if (*b == 0) return Invalid;
        if (*a == std::numeric_limits<qint64>::min() && *b == -1)
            return op == Operation::Mod ? 0 : Invalid;
        return double(op == Operation::Mod ? *a % *b : *a / *b);
    case Operation::LeftShift:
    case Operation::RightShift: {
        if (*b < 0 || *b >= 64) return Invalid;
        const quint64 bits = op == Operation::LeftShift ? quint64(*a) << *b : quint64(*a) >> *b;
        return bits < (quint64(1) << 63) ? double(bits) : -double(~bits) - 1;
    }
    case Operation::Odd: return (*a & 1) != 0;
    case Operation::Even: return (*a & 1) == 0;
    default: return Invalid;
    }
}

inline double calculate(Operation op, double x, double y, bool degrees) {
    if (!std::isfinite(x) || !std::isfinite(y)) return Invalid;
    const double angle = degrees ? Pi / 180 : 1;
    switch (op) {
    case Operation::Add: return x + y;
    case Operation::Subtract: return x - y;
    case Operation::Multiply: return x * y;
    case Operation::Divide: return y == 0 ? Invalid : x / y;
    case Operation::Power: return std::pow(x, y);
    case Operation::Negate: return -x;
    case Operation::Not: return x == 0;
    case Operation::Equal: return x == y;
    case Operation::NotEqual: return x != y;
    case Operation::Less: return x < y;
    case Operation::LessEqual: return x <= y;
    case Operation::Greater: return x > y;
    case Operation::GreaterEqual: return x >= y;
    case Operation::And: return x != 0 && y != 0;
    case Operation::Or: return x != 0 || y != 0;
    case Operation::Xor: return (x != 0) != (y != 0);
    case Operation::FractionalMod: return y == 0 ? Invalid : std::fmod(x, y);
    case Operation::Cos: return std::cos(x * angle);
    case Operation::Sin: return std::sin(x * angle);
    case Operation::Tan: return std::tan(x * angle);
    case Operation::Cot: return 1 / std::tan(x * angle);
    case Operation::Acos: return std::acos(x) / angle;
    case Operation::Asin: return std::asin(x) / angle;
    case Operation::Atan2: return std::atan2(x, y) / angle;
    case Operation::Atan: return std::atan(x) / angle;
    case Operation::Acot: return std::atan2(1.0, x) / angle;
    case Operation::Cosh: return std::cosh(x);
    case Operation::Sinh: return std::sinh(x);
    case Operation::Tanh: return std::tanh(x);
    case Operation::Coth: return 1 / std::tanh(x);
    case Operation::Acosh: return std::acosh(x);
    case Operation::Asinh: return std::asinh(x);
    case Operation::Atanh: return std::atanh(x);
    case Operation::Acoth: return std::atanh(1 / x);
    case Operation::Log: return std::log(y) / std::log(x);
    case Operation::Log10: return std::log10(x);
    case Operation::Ln: return std::log(x);
    case Operation::Exp: return std::exp(x);
    case Operation::Square: return x * x;
    case Operation::Sqrt: return std::sqrt(x);
    case Operation::Abs: return std::abs(x);
    case Operation::Sign: return (x > 0) - (x < 0);
    case Operation::Round: return y == 0 ? Invalid : std::nearbyint(x / y) * y;
    case Operation::Frac: return y == 0 ? Invalid : std::fmod(x, y);
    case Operation::Trunc: return y == 0 ? Invalid : std::trunc(x / y) * y;
    case Operation::Min: return std::min(x, y);
    case Operation::Max: return std::max(x, y);
    case Operation::Floor: return y == 0 ? Invalid : std::floor(x / y) * y;
    case Operation::Ceil: return y == 0 ? Invalid : std::ceil(x / y) * y;
    default: return integerOperation(op, x, y);
    }
}

}
