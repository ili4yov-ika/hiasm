#include "core_editor_script.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QHash>
#include <QRegularExpression>
#include <stdexcept>

namespace {
class Script {
public:
    Script(int self, CoreScriptProperty property) : property_(std::move(property)) {
        variables_.insert("this.id", self);
        variables_.insert("curver", QCoreApplication::applicationVersion());
        variables_.insert("true", true);
        variables_.insert("false", false);
    }

    CoreScriptResult run(const QStringList &lines, const QString &event, const QString &argument) {
        static const QRegularExpression function(R"(^function\s+(\w+)\s*\(\s*(\w*)\s*\)\s*$)",
                                                  QRegularExpression::CaseInsensitiveOption);
        qsizetype start = 0;
        for (; start < lines.size(); ++start) {
            const auto signature = function.match(lines.at(start).trimmed());
            if (!signature.hasMatch() || signature.captured(1).compare(event, Qt::CaseInsensitive) != 0) continue;
            if (!signature.captured(2).isEmpty()) variables_.insert(signature.captured(2).toLower(), argument);
            break;
        }
        if (start == lines.size()) return {};

        struct Branch { bool active, condition, alternative = false; };
        QList<Branch> branches;
        for (qsizetype i = start + 1; i < lines.size(); ++i) {
            try {
                tokenize(lines.at(i).trimmed());
                if (tokens_.isEmpty()) continue;
                const bool enabled = branches.isEmpty() || branches.last().active;
                if (keyword("if")) {
                    if (branches.size() >= 64) error("If nesting is too deep");
                    if (enabled) {
                        const bool condition = expression().toBool();
                        expect("then");
                        expectEnd();
                        branches.append({condition, condition});
                    } else branches.append({false, false});
                    continue;
                }
                if (keyword("else")) {
                    if (branches.isEmpty() || branches.last().alternative) error("Unexpected Else");
                    expectEnd();
                    auto &branch = branches.last();
                    const bool parent = branches.size() == 1 || branches.at(branches.size() - 2).active;
                    branch.active = parent && !branch.condition;
                    branch.alternative = true;
                    continue;
                }
                if (keyword("end")) {
                    if (keyword("if")) {
                        if (branches.isEmpty()) error("Unexpected End If");
                        expectEnd();
                        branches.removeLast();
                        continue;
                    }
                    keyword("function");
                    expectEnd();
                    if (!branches.isEmpty()) error("Missing End If");
                    return result_;
                }
                if (!enabled) continue;
                statement();
                expectEnd();
            } catch (const std::runtime_error &e) {
                return {{}, {}, QStringLiteral("%1, %2: %3").arg(event).arg(i + 1).arg(QString::fromUtf8(e.what()))};
            }
        }
        return {{}, {}, QStringLiteral("%1: missing End").arg(event)};
    }

private:
    enum Kind { Identifier, Number, String, Symbol };
    struct Token { Kind kind; QString value; };

    [[noreturn]] static void error(const char *text) { throw std::runtime_error(text); }

    void tokenize(const QString &line) {
        static const QRegularExpression token(R"script(\s*(?:(\w[\w.]*)|("(?:[^"]|"")*")|(<>|<=|>=|[()+,=*/<>-])))script");
        tokens_.clear();
        offset_ = 0;
        for (qsizetype i = 0; i < line.size();) {
            if (line.at(i).isSpace()) { ++i; continue; }
            if (line.at(i) == u'\'') break;
            const auto match = token.match(line, i, QRegularExpression::NormalMatch,
                                           QRegularExpression::AnchorAtOffsetMatchOption);
            if (!match.hasMatch()) error("Invalid script token");
            if (tokens_.size() >= 512) error("Script statement is too long");
            i = match.capturedEnd();
            if (match.capturedStart(2) >= 0)
                tokens_.append({String, match.captured(2).mid(1, match.capturedLength(2) - 2).replace("\"\"", "\"")});
            else if (match.capturedStart(3) >= 0) tokens_.append({Symbol, match.captured(3)});
            else {
                auto word = match.captured(1).toLower();
                bool numeric = false;
                word.toDouble(&numeric);
                tokens_.append({numeric ? Number : Identifier, word});
            }
        }
    }

    bool keyword(const QString &value) {
        if (offset_ >= tokens_.size() || tokens_.at(offset_).kind == String || tokens_.at(offset_).value != value)
            return false;
        ++offset_;
        return true;
    }

    void expect(const QString &value) {
        if (!keyword(value)) error("Unexpected expression or statement");
    }

    void expectEnd() const {
        if (offset_ != tokens_.size()) error("Unexpected text at end of statement");
    }

    Token next() {
        if (offset_ >= tokens_.size()) error("Incomplete expression");
        return tokens_.at(offset_++);
    }

    QVariant expression() {
        const auto lhs = sum();
        for (const auto &op : {QStringLiteral("="), QStringLiteral("<>"), QStringLiteral("<"),
                               QStringLiteral(">"), QStringLiteral("<="), QStringLiteral(">=")}) {
            if (!keyword(op)) continue;
            const auto rhs = sum();
            const int comparison = lhs.typeId() == QMetaType::QString || rhs.typeId() == QMetaType::QString ?
                lhs.toString().compare(rhs.toString()) : (lhs.toDouble() > rhs.toDouble()) - (lhs.toDouble() < rhs.toDouble());
            if (op == "=") return comparison == 0;
            if (op == "<>") return comparison != 0;
            if (op == "<") return comparison < 0;
            if (op == ">") return comparison > 0;
            return op == "<=" ? comparison <= 0 : comparison >= 0;
        }
        return lhs;
    }

    QVariant sum() {
        auto value = product();
        while (offset_ < tokens_.size()) {
            if (keyword("+")) {
                const auto rhs = product();
                if (value.typeId() == QMetaType::QString || rhs.typeId() == QMetaType::QString)
                    value = value.toString() + rhs.toString();
                else value = value.toDouble() + rhs.toDouble();
            } else if (keyword("-")) value = value.toDouble() - product().toDouble();
            else break;
        }
        return value;
    }

    QVariant product() {
        auto value = term();
        while (offset_ < tokens_.size()) {
            if (keyword("*")) value = value.toDouble() * term().toDouble();
            else if (keyword("/")) {
                const double divisor = term().toDouble();
                if (divisor == 0) error("Division by zero");
                value = value.toDouble() / divisor;
            } else break;
        }
        return value;
    }

    QVariant term() {
        if (keyword("-")) return -term().toDouble();
        if (keyword("(")) {
            const auto value = expression();
            expect(")");
            return value;
        }
        const auto token = next();
        if (token.kind == String) return token.value;
        if (token.kind == Number) return token.value.toDouble();
        if (token.kind != Identifier) error("Expected value");
        if (keyword("(")) return call(token.value, arguments());
        if (!variables_.contains(token.value)) error("Unknown variable");
        return variables_.value(token.value);
    }

    QList<QVariant> arguments() {
        QList<QVariant> values;
        if (keyword(")")) return values;
        do { values.append(expression()); } while (keyword(","));
        expect(")");
        return values;
    }

    QVariant call(const QString &name, const QList<QVariant> &args) {
        if (name == "sdk.getprop" && args.size() == 2) {
            const auto property = args.at(1).toString();
            const int id = args.first().toInt();
            for (auto it = result_.edits.crbegin(); it != result_.edits.crend(); ++it)
                if (it->element == id && it->property.compare(property, Qt::CaseInsensitive) == 0) return it->value;
            return property_(id, property);
        }
        if (name == "delete" && args.size() == 3) {
            auto text = args.first().toString();
            return text.remove(qMax(0, args.at(1).toInt() - 1), qMax(0, args.at(2).toInt()));
        }
        if (args.size() == 1) {
            const auto &value = args.first();
            if (name == "real") return value.toDouble();
            if (name == "int") return value.toInt();
            if (name == "str") return value.toString();
            if (name == "len") return int(value.toString().size());
            if (name == "time") {
                auto format = value.toString();
                format.replace(u'D', QStringLiteral("dd")).replace(u'M', QStringLiteral("MM"))
                    .replace(u'Y', QStringLiteral("yyyy")).replace(u'h', QStringLiteral("hh"))
                    .replace(u'm', QStringLiteral("mm")).replace(u's', QStringLiteral("ss"));
                return QDateTime::currentDateTime().toString(format);
            }
        }
        error("Unsupported script function");
    }

    void statement() {
        if (keyword("dim")) {
            const auto name = next();
            if (name.kind != Identifier) error("Expected variable name");
            expect("as");
            const auto type = next();
            variables_.insert(name.value, type.value == "string" ? QVariant(QString()) : QVariant(0));
        } else if (keyword("message")) {
            result_.messages.append(expression().toString());
        } else if (keyword("sdk.setprop")) {
            expect("(");
            const auto args = arguments();
            if (args.size() != 3 || args.at(1).toString().isEmpty()) error("Expected ID, property and value");
            result_.edits.append({args.first().toInt(), args.at(1).toString(), args.at(2)});
        } else {
            const auto name = next();
            if (name.kind != Identifier) error("Expected statement");
            expect("=");
            variables_.insert(name.value, expression());
        }
    }

    QList<Token> tokens_;
    qsizetype offset_ = 0;
    QHash<QString, QVariant> variables_;
    CoreScriptProperty property_;
    CoreScriptResult result_;
};
}

CoreScriptResult runCoreEditorScript(const QStringList &lines, const QString &event, int self,
                                     const QString &argument, const CoreScriptProperty &property) {
    return Script(self, property).run(lines, event, argument);
}
