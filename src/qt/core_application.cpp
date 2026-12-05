#include "core_widgets.h"
#include "core_values.h"
#include "scheme_trace.h"

#include <QApplication>
#include <QDir>
#include <QHash>
#include <QIcon>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMap>
#include <QPixmap>
#include <QRegularExpression>
#include <QScopedValueRollback>
#include <QSettings>
#include <QTextStream>
#include <QTimer>
#include <QVariant>
#include <algorithm>

extern "C" const HiasmQtWidgets *hiasm_qt_widgets(unsigned version);

namespace {
QHash<QString, QString> projectTranslations(const QJsonArray &translators) {
    QHash<QString, QString> table;
    const QDir application(QCoreApplication::applicationDirPath());
    for (const auto &entry : translators) {
        const auto definition = entry.toObject();
        const auto baseLanguage = definition.value("Lang").toString();
        const auto key = definition.value("Key").toString();
        const auto section = definition.value("Section").toString();
        const auto value = definition.value("Value").toString();
        QString language = baseLanguage;
        if (definition.value("Place").toString().toInt() == 1 && !key.isEmpty()) {
            QSettings settings(application.filePath(key), QSettings::IniFormat);
            settings.beginGroup(section);
            language = settings.value(value, baseLanguage).toString();
        }
#ifdef Q_OS_WIN
        else if (!key.isEmpty()) {
            QSettings settings(key + u'\\' + section, QSettings::NativeFormat);
            language = settings.value(value, baseLanguage).toString();
        }
#endif
        if (language.compare(baseLanguage, Qt::CaseInsensitive) == 0) {
            const auto words = definition.value("LangWords").toObject();
            for (auto it = words.constBegin(); it != words.constEnd(); ++it) table.insert(it.key(), it.value().toString());
        }
        const auto dir = definition.value("LangsDir").toString();
        static const QRegularExpression languageCode(QStringLiteral("^[a-zA-Z0-9_-]+$"));
        if (dir.isEmpty() || !languageCode.match(language).hasMatch()) continue;
        const QDir languages(application.filePath(dir));
        if (const auto external = CoreValues::loadText(languages.filePath(language + ".lng"))) {
            for (const auto &line : CoreValues::lines(*external)) {
                const auto equals = line.indexOf(u'=');
                if (equals > 0) table.insert(line.left(equals), line.mid(equals + 1));
            }
        }
    }
    return table;
}

struct Node {
    int id = 0;
    QByteArray kind;
    QHash<QByteArray,QByteArray> properties;
    QHash<QByteArray,QPair<int,QByteArray>> links;
    int parent = -1;
    QVariant stored;
    qsizetype arrayIndex = -1;
    bool enumerating = false;
    void *widget = nullptr;
};

struct Runtime {
    const HiasmQtWidgets *api = hiasm_qt_widgets(2);
    QMap<int,Node> nodes;
    bool ready = false;
    bool trace = false;
    int depth = 0;

    QVariant input(const Node &node, const QByteArray &name, const QVariant &incoming) {
        const auto link = node.links.constFind(name);
        if (link != node.links.cend()) {
            const auto &source = *nodes.constFind(link->first);
            if (source.kind == "HCMemory" && link->second == "Value") return source.stored;
            if (source.kind == "HCFormatStr" && link->second == "Result") return source.stored.toString();
            if (source.kind == "HCStrPos" && link->second == "Position") return source.stored.toInt();
            if (source.kind == "HCStrList") {
                const auto list = source.stored.toStringList();
                if (link->second == "Array") return list;
                if (link->second == "Text") return list.join(u'\n');
                if (link->second == "Count") return int(list.size());
            }
            if ((source.kind == "HCArrayRead" || source.kind == "HCArrayEnum") && link->second == "Item")
                return source.stored;
            if (source.kind == "HCArrayEnum" && link->second == "Index") return int(source.arrayIndex);
            const char *text = nullptr;
            double number = 0;
            const int type = source.widget ? api->read(source.widget, link->second.constData(), &text, &number) : 0;
            if (type == 1 || type == 4) return QString::fromUtf8(text);
            if (type == 2) return int(number);
            if (type == 3) return number;
            if (type == 5) return QJsonDocument::fromJson(text).array().toVariantList();
        }
        const auto value = node.properties.value(name);
        return value.isEmpty() ? incoming : QVariant(QString::fromUtf8(value));
    }

    void event(Node &node, const QByteArray &name, QVariant value) {
        if (name == "@close") { QCoreApplication::quit(); return; }
        const auto link = node.links.constFind(name);
        if (!ready || link == node.links.cend()) return;
        if (depth >= 256) {
            QTextStream(stderr) << "Core event recursion limit" << Qt::endl;
            QCoreApplication::exit(1);
            return;
        }
        QScopedValueRollback<int> stack(depth, depth + 1);
        if (name == "onClick" && !value.isValid()) value = input(node, "Data", {});
        auto &target = nodes[link->first];
        const auto &command = link->second;
        if (trace) HiasmTrace::event(node.id, name.constData(), target.id, command.constData());
        if (target.kind == "HCHub" && command.startsWith("doEvent")) {
            const int count = target.properties.value("OutCount").toInt();
            for (int i = 1; i <= count; ++i) event(target, "onEvent" + QByteArray::number(i), value);
            return;
        }
        if (target.kind == "HCFormatStr" && command == "doString") {
            const auto mask = QString::fromUtf8(target.properties.value("Mask"));
            const int legacyCount = target.properties.value("DataCount").toInt();
            const int count = legacyCount > 0 ? legacyCount : target.properties.value("StrCount").toInt();
            static const QRegularExpression placeholder(QStringLiteral("%([1-9][0-9]*)"));
            auto matches = placeholder.globalMatch(mask);
            QString result;
            qsizetype start = 0;
            while (matches.hasNext()) {
                const auto match = matches.next();
                result += mask.mid(start, match.capturedStart() - start);
                const int index = match.captured(1).toInt();
                if (index > 0 && index <= count)
                    result += input(target, "Str" + QByteArray::number(index), index == 1 ? value : QVariant()).toString();
                else result += match.captured();
                start = match.capturedEnd();
            }
            target.stored = result + mask.mid(start);
            event(target, "onFString", target.stored);
            return;
        }
        if (target.kind == "HCStrPos") {
            if (command == "doReset") {
                target.stored = 0;
                return;
            }
            if (command == "doSearch") {
                const auto haystack = input(target, "Str", value).toString();
                const auto needle = input(target, "Target", {}).toString();
                qsizetype start = qMax(0, input(target, "StartPos", {}).toInt() - 1);
                if (target.properties.value("ShortSearch") == "0" && target.stored.toInt() > 0)
                    start = target.stored.toInt();
                const auto position = haystack.indexOf(needle, start) + 1;
                target.stored = int(position);
                if (position || target.properties.value("ZeroPos") == "0") event(target, "onSearch", int(position));
                if (!position) event(target, "onNotFound", {});
                return;
            }
        }
        const auto first = value.typeId() == QMetaType::QVariantList ? value.toList().value(0) : value;
        if (target.kind == "HCStrList") {
            auto list = target.stored.toStringList();
            const auto path = [&] { return input(target, "FileName", first).toString(); };
            const int index = first.toInt();
            if (command == "doAdd") list.append(input(target, "Str", first).toString());
            else if (command == "doText") list = CoreValues::lines(first.toString());
            else if (command == "doClear") list.clear();
            else if (command == "doDelete") {
                if (index >= 0 && index < list.size()) list.removeAt(index);
                else return;
            } else if (command == "doInsert") {
                list.insert(std::clamp<qsizetype>(index, 0, list.size()),
                    input(target, "Str", value.toList().value(1)).toString());
            } else if (command == "doSort") std::stable_sort(list.begin(), list.end());
            else if (command == "doLoad") {
                if (const auto loaded = CoreValues::loadText(path())) list = CoreValues::lines(*loaded);
                else return;
            } else if (command == "doSave") {
                CoreValues::saveText(path(), list.join(u'\n'));
                return;
            } else return;
            target.stored = list;
            event(target, "onChange", {});
            return;
        }
        if (target.kind == "HCArrayRead" && command == "doRead") {
            const auto array = input(target, "Array", {}).toList();
            const auto index = input(target, "Index", first).toInt();
            if (index >= 0 && index < array.size()) {
                target.stored = array.at(index);
                event(target, "onRead", target.stored);
            }
            return;
        }
        if (target.kind == "HCArrayEnum") {
            if (command == "doStop") { target.enumerating = false; return; }
            if (command == "doEnum" && !target.enumerating) {
                const auto array = input(target, "Array", {}).toList();
                target.enumerating = true;
                for (qsizetype i = 0; i < array.size() && target.enumerating; ++i) {
                    target.arrayIndex = i;
                    target.stored = array.at(i);
                    event(target, "onItem", target.stored);
                }
                target.enumerating = false;
                event(target, "onEndEnum", {});
                return;
            }
        }
        if (target.kind == "HCDoData" && command == "doData") {
            event(target, "onEventData", input(target, "Data", value));
            return;
        }
        if (target.kind == "HCMemory" && (command == "doValue" || command == "doClear")) {
            target.stored = command == "doClear" ? QVariant(QString::fromUtf8(target.properties.value("Default"))) :
                                                   input(target, "Data", value);
            event(target, "onData", target.stored);
            return;
        }
        if (target.kind == "HCConsole" && command == "doPrint") {
            QTextStream(stdout) << value.toString() << Qt::endl;
            event(target, "onPrint", value);
            return;
        }
        static const QHash<QByteArray,QByteArray> inputs{
            {"doText","Str"},{"doText2","Str"},{"doCaption","Text"},{"doAdd","Str"},
            {"doAddItem","Text"},{"doPosition","Position"},{"doSelect","Index"},
            {"doSelectByIndex","Index"},{"doValue","Value"},{"doLoad","FileName"},
            {"doSave","FileName"},{"doLoadFromFile","FileName"},{"doLoadFromImage","Bitmap"}
        };
        auto argument = first;
        auto number = first.toDouble();
        if (inputs.contains(command)) {
            argument = input(target, inputs.value(command), first);
            number = argument.toDouble();
        } else if (command == "doInsert") {
            argument = input(target, "Str", value.toList().value(1));
        }
        if (!target.widget || !api->work(target.widget, command.constData(), argument.toString().toUtf8().constData(), number)) {
            QTextStream(stderr) << target.kind << ": unsupported action " << command << Qt::endl;
            QCoreApplication::exit(1);
        }
    }
};

Runtime *active;
}

int runCore(int argc, char **argv, const QByteArray &model) {
    QApplication app(argc,argv);
    app.setQuitOnLastWindowClosed(false);
    Runtime runtime;
    const auto project = QJsonDocument::fromJson(model).object();
    const auto dictionary = projectTranslations(project.value("translators").toArray());
    runtime.trace = project.value("trace").toBool();
    QPixmap icon;
    if (icon.loadFromData(QByteArray::fromBase64(project.value("formIcon").toString().toLatin1())))
        app.setWindowIcon(QIcon(icon));
    QList<int> creationOrder;
    for (const auto &value : project.value("nodes").toArray()) {
        const auto object = value.toObject();
        const int id = object.value("id").toInt();
        creationOrder.append(id);
        auto &node = runtime.nodes[id];
        node.id = id;
        node.parent = object.value("parent").toInt(-1);
        node.kind = object.value("kind").toString().toUtf8();
        const auto properties = object.value("props").toObject();
        const auto translated = object.value("translate").toArray();
        for (auto it = properties.begin(); it != properties.end(); ++it) {
            auto text = it.value().toString();
            if (translated.contains(it.key())) text = dictionary.value(text, text);
            node.properties.insert(it.key().toUtf8(), text.toUtf8());
        }
        if (node.kind == "HCMemory") node.stored = QString::fromUtf8(node.properties.value("Default"));
        if (node.kind == "HCStrList") node.stored = CoreValues::lines(QString::fromUtf8(node.properties.value("Strings")));
    }
    for (const auto &value : project.value("links").toArray()) {
        const auto link = value.toArray();
        runtime.nodes[link.at(0).toInt()].links.insert(link.at(1).toString().toUtf8(),
            {link.at(2).toInt(),link.at(3).toString().toUtf8()});
    }
    const HiasmQtHost host{
        [](void *element,const char *name) -> const char * {
            const auto &properties = static_cast<Node *>(element)->properties;
            const auto it = properties.constFind(name);
            return it == properties.cend() ? "" : it.value().constData();
        },
        [](void *element,const char *point,const char *text,double number,int type) {
            QVariant value;
            if (type == 1) value = QString::fromUtf8(text);
            else if (type == 2) value = int(number);
            else if (type == 3) value = number;
            else if (type == 5) value = QJsonDocument::fromJson(text).array().toVariantList();
            active->event(*static_cast<Node *>(element),point,value);
        }
    };
    active = &runtime;
    if (!runtime.api || !runtime.api->start(&host,"")) return 1;
    auto &root = runtime.nodes[project.value("root").toInt()];
    root.widget = runtime.api->create(&root,root.kind.constData(),nullptr);
    bool valid = root.widget != nullptr;
    for (int id : creationOrder) {
        auto &node = runtime.nodes[id];
        if (!valid || &node == &root || node.kind == "HCDoData" || node.kind == "HCConsole" ||
            node.kind == "HCMemory" || node.kind == "HCHub" || node.kind == "HCFormatStr" || node.kind == "HCStrPos" ||
            node.kind == "HCStrList" || node.kind == "HCArrayRead" || node.kind == "HCArrayEnum") continue;
        node.widget = runtime.api->create(&node,node.kind.constData(),node.parent < 0 ? root.widget : runtime.nodes[node.parent].widget);
        if (!node.widget) {
            QTextStream(stderr) << "Unsupported Core widget: " << node.kind << Qt::endl;
            valid = false;
        }
    }
    int code = 1;
    if (valid) {
        runtime.ready = true;
        QTimer::singleShot(0, &app, [&] {
            runtime.api->show(root.widget);
            runtime.event(root,"onCreate",{});
        });
        code = app.exec();
    }
    runtime.ready = false;
    runtime.api->stop();
    active = nullptr;
    return code;
}
