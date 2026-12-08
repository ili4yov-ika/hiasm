#pragma once

#include "logical_ports.h"
#include <QHash>
#include <QRegularExpression>
#include <QStringList>
#include <functional>

namespace HiasmLogic {

class FormulaProgram {
public:
    struct Error {
        int type = -1; // 0: syntax, 1: calculation
        qsizetype position = -1;
        qsizetype length = 0;
    };
    struct Binding {
        std::function<QVariant()> scalar;
        std::function<QVariant(const QVariantList &)> call;
        std::function<QVariant(const QVariantList &)> subscript;
    };

    FormulaProgram() = default;
    FormulaProgram(QString source, int arguments, int namedArgument)
        : source(std::move(source)), arguments(arguments),
          namedArgument(namedArgument > 0 && namedArgument <= arguments ? namedArgument : 0) {
        next();
        root = expression();
        if (!token.text.isEmpty()) fail(token);
    }

    const Error &error() const { return syntax; }

    QStringList listing() const {
        QStringList result;
        if (syntax.type >= 0) return result;
        for (const auto &node : instructions) {
            QStringList inputs;
            for (const auto dep : node.inputs) inputs.append(QString::number(dep));
            auto label = node.token.text;
            if (node.kind == Kind::Call) label.append(QStringLiteral("()"));
            if (node.kind == Kind::Subscript) label.append(QStringLiteral("[]"));
            if (node.kind == Kind::Operator && node.operation == Operation::And && label != QStringLiteral("and"))
                label = QStringLiteral("and");
            result.append(QStringLiteral("%1: %2 %3").arg(result.size()).arg(label, inputs.join(u' ')).trimmed());
        }
        return result;
    }

    double evaluate(const QList<Binding> &bindings, const QVariantList &input, double previous,
                    bool degrees, Error &error) const {
        error = syntax;
        if (error.type >= 0 || root < 0) return Invalid;
        QList<double> values;
        values.reserve(instructions.size());
        QHash<int, double> scalarCache;
        qsizetype cursor = 0;
        for (const auto &node : instructions) {
            const Binding *binding = node.argument > 0 && node.argument <= bindings.size()
                ? &bindings[node.argument - 1] : nullptr;
            double value = Invalid;
            switch (node.kind) {
            case Kind::Literal:
                value = node.value;
                break;
            case Kind::Scalar:
                if (node.argument == 0) value = previous;
                else if (const auto cached = scalarCache.constFind(node.argument); cached != scalarCache.cend())
                    value = *cached;
                else {
                    const QVariant data = binding && binding->scalar ? binding->scalar() : input.value(cursor++);
                    value = data.toDouble();
                    scalarCache.insert(node.argument, value);
                }
                break;
            case Kind::Operator:
                value = evaluateOperator(node, values, degrees);
                break;
            case Kind::Call:
            case Kind::Subscript:
            case Kind::Named: {
                const auto handler = binding ? (node.kind == Kind::Subscript ? binding->subscript : binding->call)
                                             : std::function<QVariant(const QVariantList &)>();
                if (!handler) break;
                QVariantList args;
                if (node.kind == Kind::Named) args.append(node.token.text);
                for (const auto dep : node.inputs) args.append(values[dep]);
                const auto data = handler(args);
                if (data.isValid()) value = data.toDouble();
                break;
            }
            }
            if (!std::isfinite(value)) {
                error = {node.kind == Kind::Named ? 0 : 1, node.token.position, node.token.text.size()};
                return Invalid;
            }
            values.append(value);
        }
        return values[root];
    }

private:
    enum class Kind { Literal, Scalar, Operator, Call, Subscript, Named };
    struct Token {
        QString text;
        qsizetype position = 0;
    };
    struct Instruction {
        Token token;
        Kind kind;
        QList<int> inputs = {};
        Operation operation = Operation::Add;
        int argument = 0;
        double value = 0;
    };
    struct Binary {
        int priority = 0;
        Operation operation = Operation::Add;
    };
    struct Function {
        Operation operation;
        int min = 1;
        int max = 1;
    };

    static const QHash<QString, Binary> &operators() {
        using Op = Operation;
        static const QHash<QString, Binary> values = {
            {QStringLiteral("and"), {1, Op::And}}, {QStringLiteral("or"), {1, Op::Or}}, {QStringLiteral("xor"), {1, Op::Xor}},
            {QStringLiteral("="), {2, Op::Equal}}, {QStringLiteral("=="), {2, Op::Equal}},
            {QStringLiteral("<>"), {2, Op::NotEqual}}, {QStringLiteral("!="), {2, Op::NotEqual}},
            {QStringLiteral("<"), {2, Op::Less}}, {QStringLiteral("<="), {2, Op::LessEqual}},
            {QStringLiteral(">"), {2, Op::Greater}}, {QStringLiteral(">="), {2, Op::GreaterEqual}},
            {QStringLiteral("+"), {3, Op::Add}}, {QStringLiteral("-"), {3, Op::Subtract}},
            {QStringLiteral("*"), {4, Op::Multiply}}, {QStringLiteral("/"), {4, Op::Divide}},
            {QStringLiteral("div"), {4, Op::IntDivide}}, {QStringLiteral("mod"), {4, Op::Mod}},
            {QStringLiteral("%"), {4, Op::FractionalMod}}, {QStringLiteral("^"), {5, Op::Power}},
            {QStringLiteral("&"), {6, Op::BitAnd}}, {QStringLiteral("|"), {6, Op::BitOr}},
            {QStringLiteral("!"), {6, Op::BitXor}}, {QStringLiteral("<<"), {6, Op::LeftShift}},
            {QStringLiteral(">>"), {6, Op::RightShift}},
        };
        return values;
    }

    static const QHash<QString, Function> &functions() {
        using Op = Operation;
        static const QHash<QString, Function> values = {
            {QStringLiteral("cos"), {Op::Cos}}, {QStringLiteral("sin"), {Op::Sin}},
            {QStringLiteral("tg"), {Op::Tan}}, {QStringLiteral("tan"), {Op::Tan}}, {QStringLiteral("ctg"), {Op::Cot}},
            {QStringLiteral("arccos"), {Op::Acos}}, {QStringLiteral("acos"), {Op::Acos}},
            {QStringLiteral("arcsin"), {Op::Asin}}, {QStringLiteral("asin"), {Op::Asin}},
            {QStringLiteral("arctg"), {Op::Atan}}, {QStringLiteral("arcctg"), {Op::Acot}},
            {QStringLiteral("ch"), {Op::Cosh}}, {QStringLiteral("sh"), {Op::Sinh}},
            {QStringLiteral("th"), {Op::Tanh}}, {QStringLiteral("cth"), {Op::Coth}},
            {QStringLiteral("arcch"), {Op::Acosh}}, {QStringLiteral("arcsh"), {Op::Asinh}},
            {QStringLiteral("arcth"), {Op::Atanh}}, {QStringLiteral("arccth"), {Op::Acoth}},
            {QStringLiteral("lg"), {Op::Log10}}, {QStringLiteral("ln"), {Op::Ln}},
            {QStringLiteral("exp"), {Op::Exp}}, {QStringLiteral("sqr"), {Op::Square}},
            {QStringLiteral("sqrt"), {Op::Sqrt}}, {QStringLiteral("abs"), {Op::Abs}},
            {QStringLiteral("sign"), {Op::Sign}}, {QStringLiteral("odd"), {Op::Odd}}, {QStringLiteral("even"), {Op::Even}},
            {QStringLiteral("frac"), {Op::Frac, 1, 2}}, {QStringLiteral("trunc"), {Op::Trunc, 1, 2}},
            {QStringLiteral("round"), {Op::Round, 1, 2}}, {QStringLiteral("floor"), {Op::Floor, 1, 2}},
            {QStringLiteral("ceil"), {Op::Ceil, 1, 2}}, {QStringLiteral("log"), {Op::Log, 1, 2}},
            {QStringLiteral("log10"), {Op::Log10}}, {QStringLiteral("atan"), {Op::Atan2, 1, 2}},
            {QStringLiteral("min"), {Op::Min, 2, std::numeric_limits<int>::max()}},
            {QStringLiteral("max"), {Op::Max, 2, std::numeric_limits<int>::max()}},
        };
        return values;
    }

    QString source;
    int arguments = 0, namedArgument = 0;
    QList<Instruction> instructions;
    qsizetype position = 0;
    int root = -1;
    Token token;
    Error syntax;

    void next() {
        static const QRegularExpression lexer(QStringLiteral(
            R"(0[xX][0-9a-fA-F]+|\$[0-9a-fA-F]+|(?:[0-9]+(?:\.[0-9]*)?|\.[0-9]+)(?:[eE][+-]?[0-9]+)?|[\p{L}_][\p{L}\p{N}_]*|<=|>=|<>|!=|==|<<|>>|[^\s])"));
        while (position < source.size() && source[position].isSpace()) ++position;
        token.position = position;
        if (position == source.size()) {
            token.text.clear();
            return;
        }
        const auto match = lexer.match(source, position, QRegularExpression::NormalMatch,
                                       QRegularExpression::AnchorAtOffsetMatchOption);
        token.text = match.hasMatch() ? match.captured() : source.mid(position, 1);
        position += token.text.size();
    }

    bool take(QChar ch) {
        if (token.text != ch) return false;
        next();
        return true;
    }

    int fail(const Token &where) {
        if (syntax.type < 0) syntax = {0, where.position, where.text.size()};
        return -1;
    }

    int emitInstruction(Instruction instruction) {
        if (syntax.type >= 0) return -1;
        if (instructions.size() >= 16384) return fail(instruction.token);
        instructions.append(std::move(instruction));
        return int(instructions.size() - 1);
    }

    int expression(int minPriority = 1, int depth = 0) {
        if (depth > 96) return fail(token);
        auto left = prefix(depth);
        int comparisonRight = -1;
        while (syntax.type < 0) {
            const auto op = operators().value(token.text.toLower());
            if (op.priority < minPriority) break;
            const auto operationToken = token;
            next();
            const auto right = expression(op.priority + 1, depth + 1);
            if (op.priority == 2 && comparisonRight >= 0) {
                const auto cmp = emitInstruction({operationToken, Kind::Operator, {comparisonRight, right}, op.operation});
                left = emitInstruction({operationToken, Kind::Operator, {left, cmp}, Operation::And});
            } else {
                left = emitInstruction({operationToken, Kind::Operator, {left, right}, op.operation});
            }
            comparisonRight = op.priority == 2 ? right : -1;
        }
        return left;
    }

    QList<int> parameters(QChar end, int depth) {
        QList<int> args;
        if (take(end)) return args;
        do {
            args.append(expression(1, depth + 1));
        } while (syntax.type < 0 && take(u','));
        if (syntax.type < 0 && !take(end)) fail(token);
        return args;
    }

    int prefix(int depth) {
        const auto head = token;
        if (head.text.isEmpty()) return fail(head);
        const auto word = head.text.toLower();
        next();
        if (word == QStringLiteral("not")) {
            const auto value = expression(2, depth + 1);
            return emitInstruction({head, Kind::Operator, {value}, Operation::Not});
        }
        if (word == u'+' || word == u'-' || word == u'~') {
            const auto value = expression(word == u'~' ? 7 : 5, depth + 1);
            if (word == u'+') return value;
            return emitInstruction({head, Kind::Operator, {value}, word == u'-' ? Operation::Negate : Operation::BitNot});
        }
        if (word == u'(') {
            const auto value = expression(1, depth + 1);
            return take(u')') ? value : fail(token);
        }
        if (word == u'%') return reference(head, depth);
        if (word == QStringLiteral("pi") || word == u'e')
            return emitInstruction({head, Kind::Literal, {}, Operation::Add, 0,
                                    word == u'e' ? 2.718281828459045 : Pi});
        if (word.front().isLetter() || word.front() == u'_') {
            const auto builtin = functions().constFind(word);
            if (builtin == functions().cend()) {
                if (!namedArgument || operators().contains(word)) return fail(head);
                auto args = take(u'(') ? parameters(u')', depth) : QList<int>();
                return emitInstruction({head, Kind::Named, std::move(args), Operation::Add, namedArgument});
            }
            if (!take(u'(')) return fail(token);
            auto args = parameters(u')', depth);
            if (args.size() < builtin->min || args.size() > builtin->max) return fail(head);
            return emitInstruction({head, Kind::Operator, std::move(args), builtin->operation});
        }
        bool valid;
        double value;
        if (word.startsWith(u'$') || word.startsWith(QStringLiteral("0x")))
            value = double(QStringView(word).sliced(word.front() == u'$' ? 1 : 2).toULongLong(&valid, 16));
        else
            value = word.toDouble(&valid);
        return valid ? emitInstruction({head, Kind::Literal, {}, Operation::Add, 0, value}) : fail(head);
    }

    int reference(Token start, int depth) {
        bool valid;
        const int arg = token.text.toInt(&valid);
        if (!valid || arg < 0 || arg > arguments || (arg > 0 && arg == namedArgument)) return fail(start);
        start.text.append(token.text);
        next();
        if (arg && take(u'[')) {
            auto args = parameters(u']', depth);
            if (args.size() < 1 || args.size() > 2) return fail(start);
            return emitInstruction({start, Kind::Subscript, std::move(args), Operation::Add, arg});
        }
        if (arg && take(u'(')) {
            auto args = parameters(u')', depth);
            return emitInstruction({start, Kind::Call, std::move(args), Operation::Add, arg});
        }
        return emitInstruction({start, Kind::Scalar, {}, Operation::Add, arg});
    }

    static double evaluateOperator(const Instruction &node, const QList<double> &values, bool degrees) {
        const double left = values[node.inputs[0]];
        const double right = node.inputs.size() > 1 ? values[node.inputs[1]] : 1;
        const auto op = node.operation;
        if (op == Operation::Min || op == Operation::Max) {
            double result = left;
            for (const auto input : node.inputs)
                result = op == Operation::Min ? std::min(result, values[input]) : std::max(result, values[input]);
            return result;
        }
        if (right == 0) {
            if (op == Operation::Frac) return 0;
            if (op == Operation::Round || op == Operation::Trunc || op == Operation::Floor || op == Operation::Ceil) return left;
        }
        if (node.inputs.size() == 1) {
            if (op == Operation::Log) return calculate(Operation::Log10, left, 1, degrees);
            if (op == Operation::Atan2) return calculate(Operation::Atan, left, 1, degrees);
        }
        return calculate(op, left, right, degrees);
    }
};

struct FormulaState : QObject {
    using QObject::QObject;

    void initialize(QString text, int count, int external, double initial, bool degreesMode, bool integerResult) {
        count_ = count;
        external_ = external;
        degrees = degreesMode;
        integer = integerResult;
        initialValue = initial;
        compile(std::move(text));
        reset();
    }

    void compile(QString text, bool publishError = false) {
        program = FormulaProgram(std::move(text), count_, external_);
        listingPending = program.error().type < 0;
        if (publishError) {
            error = program.error();
            if (error.type >= 0) {
                result.clear();
                previous = initialValue;
            }
        }
    }

    void reset() {
        previous = initialValue;
        result = mathResult(previous, integer);
        error = {};
    }

    QVariant evaluate(const QList<FormulaProgram::Binding> &bindings, const QVariantList &input) {
        const auto compiled = program;
        FormulaProgram::Error failure;
        const auto value = compiled.evaluate(bindings, input, previous, degrees, failure);
        result = mathResult(value, integer);
        if (!result.isValid() && failure.type < 0) failure = {1, 0, 0};
        previous = result.isValid() ? value : initialValue;
        error = failure;
        return result;
    }

    QStringList takeListing() {
        if (!listingPending) return {};
        listingPending = false;
        return program.listing();
    }

    QString procedure() const { return program.listing().join(u'\n'); }

    double initialValue = 0;
    bool degrees = false;
    QVariant result;
    FormulaProgram::Error error;

private:
    FormulaProgram program;
    int count_ = 0, external_ = 0;
    double previous = 0;
    bool integer = false;
    bool listingPending = false;
};

}
