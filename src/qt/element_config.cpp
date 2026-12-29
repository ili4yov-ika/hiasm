#include "element_config.h"
#include "appearance.h"
#include "scheme_diagram.h"
#include "package_ports.h"
#include "package_paths.h"
#include "../RTCG/fasm2_elements.h"
#include <QCoreApplication>
#include <QCursor>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QPainter>
#include <QPalette>
#include <QRegularExpression>
#include <QSet>
#include <QStringDecoder>
#include <algorithm>

namespace {
template<typename T>
T &entryFor(QList<T> &entries, const QByteArray &key) {
    for (auto &entry : entries)
        if (entry.name.compare(key, Qt::CaseInsensitive) == 0) return entry;
    return entries.emplaceBack(T{key});
}

void load(ElementConfig &config, const QDir &packs, const QString &pack, const QString &name, QSet<QString> &visited,
          bool legacy = false, const QString &language = {}) {
    static const QRegularExpression identifier(QStringLiteral("^[A-Za-z0-9_]+$"));
    if (!identifier.match(name).hasMatch() || !identifier.match(pack).hasMatch()) {
        config.error = QStringLiteral("Invalid element or package name");
        return;
    }
    if (visited.contains(name.toLower()) || !config.error.isEmpty()) return;
    auto directory = packageDirectory(packs.path(), pack);
    const auto backend = legacy ? QString{} : rtcgPackageBackend(pack);
    if (directory.isEmpty() && !backend.isEmpty()) directory = nativePackagePath(pack);
    auto fileStem = name;
    if (pack == "cpp" || pack == "fasm2")
        for (const auto *canonical : {"MemFifo", "Ini"})
            if (name.compare(canonical, Qt::CaseInsensitive) == 0) fileStem = QString::fromLatin1(canonical);
    QFile file(directory + "/conf/" + fileStem + ".ini");
    if (pack == "fasm2" && !legacy &&
        (!file.exists() || (name != "PlatformFlagFrame" && !supportsFasm2Element(name.toStdString())))) {
        const auto cpp = nativePackagePath("cpp");
        if (!cpp.isEmpty() && QFileInfo::exists(cpp + "/conf/" + fileStem + ".ini")) {
            load(config, QFileInfo(cpp).absoluteDir(), "cpp", name, visited, false, language);
            return;
        }
    }
    bool authored = false;
    if (!file.exists() && !backend.isEmpty()) {
        const auto definition = packageExtensionFile(pack, name, "element.ini");
        if (!definition.isEmpty()) {
            file.setFileName(definition);
            authored = true;
        }
    }
    if (!file.exists() && !backend.isEmpty() && backend != pack) {
        const auto inherited = nativePackagePath(backend);
        if (!inherited.isEmpty()) {
            load(config, QFileInfo(inherited).absoluteDir(), backend, name, visited, false, language);
            return;
        }
    }
    visited.insert(name.toLower());
    if (authored && visited.size() == 1) config.custom = true;
    if (!file.exists() && pack == "cpp" && !legacy) {
        const auto custom = directory + "/user-elements/" + name + ".ini";
        if (QFileInfo::exists(custom)) {
            file.setFileName(custom);
            if (visited.size() == 1) config.custom = true;
        }
    }
    if (!file.exists()) file.setFileName(packs.filePath("_base/conf/" + name + ".ini"));
    if (!file.open(QIODevice::ReadOnly)) {
        config.error = file.fileName() + ": " + file.errorString();
        return;
    }
    if (visited.size() == 1) config.defined = true;
    const QString contents = decodePackageText(file.readAll());
    QHash<QByteArray, QByteArray> messages;
    if (language == "ru") {
        const auto owner = QFileInfo(file).dir().absoluteFilePath("..");
        const auto suffix = "/lang/ru/conf/" + fileStem + ".lang";
        const auto read = [&](const QString &base) {
            if (base.isEmpty()) return;
            QFile translation(base + suffix);
            if (!translation.open(QIODevice::ReadOnly)) return;
            for (const auto &line : decodePackageText(translation.readAll()).toUtf8().split('\n')) {
                const int split = line.indexOf('=');
                if (split > 0) messages.insert(line.left(split).trimmed(), line.mid(split + 1).trimmed());
            }
        };
        read(owner);
        if (QDir::cleanPath(owner) != directory) read(directory);
    }
    const auto description = [&](const QByteArray &source) { return messages.value(source.trimmed(), source); };
    QByteArray section, ownClass, ownInterfaces, ownInherit, group;
    for (const auto &line : contents.toUtf8().split('\n')) {
        auto entry = line.trimmed();
        if (entry.startsWith('[')) { section = entry.toLower(); continue; }
        if (section == "[property]" && entry.startsWith("##")) {
            group = entry.mid(2);
            continue;
        }
        int equals = entry.indexOf('=');
        if (equals <= 0 || entry.startsWith(';') || entry.startsWith('#')) continue;
        auto key = entry.left(equals).trimmed();
        const auto value = entry.mid(equals + 1);
        if (section == "[about]" && key.toLower() == "version" && visited.size() == 1) config.version = value.trimmed();
        else if (section == "[type]" && key.toLower() == "class") ownClass = value.trimmed();
        else if (section == "[type]" && key.toLower() == "info" && visited.size() == 1)
            config.description = QString::fromUtf8(description(value.trimmed()));
        else if (section == "[edit]") {
            if (key.compare("Class", Qt::CaseInsensitive) == 0) config.editClass = value.trimmed();
            else {
                auto it = std::find_if(config.editProperties.begin(), config.editProperties.end(), [&](const auto &mapping) {
                    return mapping.first.compare(key, Qt::CaseInsensitive) == 0;
                });
                if (it == config.editProperties.end()) config.editProperties.append({key, value.trimmed()});
                else it->second = value.trimmed();
            }
        }
        else if (section == "[type]" && key.toLower() == "sub") config.sub = value.trimmed();
        else if (section == "[type]" && key.toLower() == "interfaces") ownInterfaces = value.trimmed();
        else if (section == "[type]" && key.toLower() == "inherit") {
            ownInherit = value.trimmed();
            for (const auto &parent : value.split(','))
                load(config, packs, pack, QString::fromUtf8(parent.trimmed()), visited, legacy, language);
        } else if (section == "[property]" || section == "[methods]") {
            const bool optional = key.startsWith('*');
            bool setter = false;
            bool primary = false;
            while (key.startsWith('+') || key.startsWith('@') || key.startsWith('*')) {
                setter = setter || key.startsWith('@');
                primary = primary || key.startsWith('+');
                key.remove(0, 1);
            }
            const auto fields = value.split('|');
            if (section == "[property]") {
                // Delphi appends a display alias in brackets. The scheme stores the base key.
                const auto alias = key.indexOf('[');
                if (alias > 0 && key.endsWith(']')) key.truncate(alias);
                if (setter) {
                    auto &port = entryFor(config.ports, "do" + key);
                    port.kind = 1;
                    port.optional = true;
                    port.description = description(fields.value(0));
                }
                auto &p = entryFor(config.properties, key);
                p.description = description(fields.value(0));
                p.group = group;
                p.setter = p.setter || setter;
                p.primary = p.primary || primary;
                if (int type = fields.value(1).trimmed().toInt()) p.type = type;
                if (fields.size() >= 3) p.initial = fields.at(2).trimmed();
                if (fields.size() >= 4) p.choices = fields.at(3).trimmed().split(',');
            } else {
                // %Property% is displayed next to the port; schemes store its base name.
                const auto suffix = key.indexOf('%');
                const auto property = suffix > 0 ? key.mid(suffix + 1).split('%').value(0) : QByteArray();
                if (suffix > 0) key.truncate(suffix);
                auto &p = entryFor(config.ports, key);
                p.optional = optional;
                p.kind = fields.value(1).toInt();
                p.type = fields.value(2).toInt();
                p.propertySuffix = property;
                p.description = description(fields.value(0));
            }
        }
    }
    if (!ownClass.isEmpty()) config.className = ownClass;
    config.interfaces = ownInterfaces;
    config.inherit = ownInherit;
}
}

ElementConfig elementConfig(const QString &packs, const QString &pack, const QString &element) {
    ElementConfig result;
    QSet<QString> visited;
    if (packs.isEmpty()) result.error = QStringLiteral("Package not found");
    else load(result, QDir(packs), pack, element, visited);
    return result;
}

ElementConfig legacyElementConfig(const QString &packs, const QString &pack, const QString &element) {
    ElementConfig result;
    QSet<QString> visited;
    load(result, QDir(packs), pack, element, visited, true);
    return result;
}

ElementConfig localizedElementConfig(const QString &packs, const QString &pack, const QString &element, const QString &language) {
    if (packs.isEmpty() || language == "en") return elementConfig(packs, pack, element);
    ElementConfig result;
    QSet<QString> visited;
    load(result, QDir(packs), pack, element, visited, false, language);
    return result;
}

bool interfaceTextProperty(const QString &element, const ElementConfig &config, const QByteArray &property) {
    static const QSet<QByteArray> widgetText{"caption", "text", "hint", "title", "description", "placeholdertext",
        "tooltip", "statustip", "whatsthis", "accessiblename", "accessibledescription", "emptylabel", "label",
        "strings", "items", "lines", "columns", "headers", "tabs", "html", "stringsstrlst", "autocompstrings"};
    const auto name = property.toLower();
    if (!config.editClass.isEmpty() && widgetText.contains(name)) return true;

    // These elements display text without a representation in the form designer.
    static const QHash<QString, QSet<QByteArray>> displayText{
        {"Message", {"caption", "message"}}, {"RT_Message", {"caption", "message"}},
        {"hcMessage", {"caption", "message"}}, {"InputBox", {"caption", "prompt", "text"}},
        {"ODialog", {"title"}}, {"SDialog", {"title"}}, {"Browse", {"title"}},
        {"hcOpenDialog", {"title"}}, {"hcSaveDialog", {"title"}}, {"Printer", {"title"}},
        {"BaloonToolTips", {"title"}}, {"TrayIcon", {"title", "text", "hint"}},
        {"StatusBar", {"text", "strings"}}, {"StatusBarEx", {"text", "strings", "hintpbar"}},
        {"Menu", {"menu"}}, {"MenuEx", {"menu"}}, {"XPMenu", {"menu"}},
        {"PopupMenu", {"menu"}}, {"PopupMenuEx", {"menu"}},
        {"Img_Text", {"text"}}, {"Img_TextInRect", {"text"}}, {"Gl_Text", {"text"}},
        {"PlotMarker", {"text"}}, {"PlotSeriesMarker", {"textlist"}}, {"MST_HTML", {"titletext", "notetext"}},
        {"Print_Text", {"text"}}};
    const auto found = displayText.constFind(element);
    return found != displayText.constEnd() && found->contains(name);
}

PackagePalette::PackagePalette(const QString &directory, const QString &language)
    : languageIndex_(language == "ru" ? 1 : 0) {
    if (directory.isEmpty()) return;
    QFile file(QDir(directory).filePath("lang/palette.json"));
    if (file.open(QIODevice::ReadOnly)) entries_ = QJsonDocument::fromJson(file.readAll()).object();
}

QString PackagePalette::text(const QString &category, const QString &key, const QString &fallback) const {
    const auto values = entries_.value(category).toObject().value(key).toArray();
    const auto translated = values.size() > languageIndex_ ? values.at(languageIndex_).toString() : QString();
    return translated.isEmpty() ? fallback : translated;
}

namespace {
bool asciiDigit(QChar c) { return c >= u'0' && c <= u'9'; }

bool scanSchemeLines(QStringView text, qsizetype &pos, QStringList *lines) {
    ++pos; // #
    while (pos < text.size() && asciiDigit(text[pos])) {
        qsizetype count = 0;
        do {
            const int number = text[pos++].digitValue();
            if (number > text.size() || count > (text.size() - number) / 10) return false;
            count = count * 10 + number;
        } while (pos < text.size() && asciiDigit(text[pos]));
        if (pos == text.size() || text[pos++] != u':') return false;
        const auto start = pos;
        // The file records Unicode code points, including non-BMP characters.
        for (qsizetype i = 0; i < count; ++i) {
            if (pos == text.size()) return false;
            if (text[pos++].isHighSurrogate() && pos < text.size() && text[pos].isLowSurrogate()) ++pos;
        }
        if (pos == text.size() || text[pos] != u'|') return false;
        if (lines) lines->append(text.sliced(start, pos - start).toString());
        ++pos;
    }
    return true;
}
}

bool decodeSchemeLines(const QString &source, QStringList &lines) {
    qsizetype pos = 0;
    if (!source.startsWith(u'#')) return false;
    QStringList decoded;
    if (!scanSchemeLines(source, pos, &decoded) || pos != source.size()) return false;
    lines.append(decoded);
    return true;
}

QString encodeSchemeLines(const QStringList &lines) {
    QString result = QStringLiteral("#");
    for (const auto &line : lines)
        result += QString::number(line.toUcs4().size()) + u':' + line + u'|';
    return result;
}

std::optional<QList<SchemeArrayItem>> decodeSchemeArray(QStringView source) {
    if (source.size() < 2 || source.front() != u'[' || source.back() != u']') return std::nullopt;
    const auto body = source.sliced(1, source.size() - 2);
    QList<SchemeArrayItem> items;
    qsizetype pos = 0;
    while (pos < body.size()) {
        if (body[pos++] != u'\'') return std::nullopt;
        const auto quote = body.indexOf(u'\'', pos);
        if (quote < 0 || quote + 1 >= body.size() || body[quote + 1] != u'=') return std::nullopt;
        const auto name = body.sliced(pos, quote - pos);
        pos = quote + 2;
        const auto start = pos;
        if (pos < body.size() && body[pos] == u'#') {
            auto digits = pos + 1;
            while (digits < body.size() && asciiDigit(body[digits])) ++digits;
            if (digits > pos + 1 && digits < body.size() && body[digits] == u':' &&
                !scanSchemeLines(body, pos, nullptr)) return std::nullopt;
        }
        QList<QChar> closing;
        bool quoted = false;
        for (; pos < body.size(); ++pos) {
            const auto ch = body[pos];
            if (ch == u'"') quoted = !quoted;
            if (quoted) continue;
            if (ch == u',' && closing.isEmpty()) break;
            if (ch == u'[') closing.append(u']');
            if (ch == u'(') closing.append(u')');
            if (ch == u']' || ch == u')') {
                if (closing.isEmpty() || closing.takeLast() != ch) return std::nullopt;
            }
        }
        if (quoted || !closing.isEmpty()) return std::nullopt;
        items.append({name.toString(), body.sliced(start, pos - start).toString()});
        if (pos < body.size() && ++pos == body.size()) return std::nullopt;
    }
    return items;
}

QString encodeSchemeArray(const QList<SchemeArrayItem> &items) {
    QString result = QStringLiteral("[");
    for (const auto &item : items) {
        if (result.size() > 1) result += u',';
        result += u'\'' + item.name + QStringLiteral("'=") + item.value;
    }
    return result + u']';
}

QList<ConfigPort> elementPorts(const ElementConfig &config, const QList<QPair<QString,QString>> &values) {
    auto ports = config.ports;
    auto add = [&](QByteArray prefix, int kind, int count) {
        for (int n = 1; n <= count; ++n) ports.append({prefix + QByteArray::number(n), kind, 0});
    };
    if (config.className == "HubEx") { add("doWork", 1, 3); ports.append({"onEvent", 2, 0}); }
    if (config.className == "GetDataEx") { add("Var", 3, 3); ports.append({"Data", 4, 0}); }
    if (config.className == "LineBreak" || config.className == "LineBreakEx") {
        int type = 0;
        for (const auto &[key, value] : values)
            if (key.compare("Type", Qt::CaseInsensitive) == 0) type = value.toInt();
        if (config.className == "LineBreak") {
            if (type == 1) ports.append({{"Var", 3, 0}, {"Data", 4, 0}});
            else ports.append({{"In", 1, 0}, {"Out", 2, 0}});
        } else {
            static const QList<QByteArray> names{"doWork", "OnEvent", "getVar", "_Data"};
            if (type >= 0 && type < names.size()) ports.append({names.at(type), type + 1, 0});
        }
    }
    const bool hub = config.className == "Hub" || config.className == "HCHub" || config.className == "DPElement";
    const bool format = config.className == "HCFormatStr";
    const bool namedFrame = config.className == "EditMultiEx" || config.className == "EditPoliMulti";
    const bool namedPoints = (config.className == "UseHiDLL" && !config.sub.isEmpty()) ||
                             config.className == "DPLElement" || config.className == "InlineCode";
    if (hub || format || namedFrame || namedPoints || config.className == "EditMulti" || config.className == "HCEditMulti") {
        if (namedFrame) ports.clear(); // Runtime instance commands belong to Dynamic mode.
        const auto names = hub || format || namedPoints ? config.sub.split(',') :
            QList<QByteArray>{"EventCount|onEvent","WorkCount|doWork","DataCount|Data","VarCount|Var"};
        for (int i = 0; i < names.size() && i < 4; ++i) {
            const auto field = names[i].split('|');
            if (field[0].isEmpty()) continue;
            if (namedFrame || namedPoints) {
                QStringList lines;
                for (const auto &p : config.properties)
                    if (p.name == field[0]) lines = QString::fromUtf8(p.initial).split(QStringLiteral("#13#10"));
                for (const auto &[key,value] : values) {
                    if (key.toUtf8() != field[0]) continue;
                    lines.clear();
                    if (!value.isEmpty() && !decodeSchemeLines(value, lines)) {
                        lines.clear();
                        // HiAsm 4 also writes a one-line point list in single quotes.
                        if (config.className == "UseHiDLL" && value.size() >= 2 &&
                            value.startsWith(QLatin1Char(39)) && value.endsWith(QLatin1Char(39)))
                            lines.append(value.mid(1, value.size() - 2));
                    }
                }
                for (const auto &line : lines) {
                    const auto name = line.section('=', 0, 0).trimmed().toUtf8();
                    if (!name.isEmpty()) ports.append({name, i + 1, 0});
                }
                continue;
            }
            if (field.size() != 2) continue;
            int count = 0;
            int legacyCount = 0;
            for (const auto &p : config.properties) if (p.name == field[0]) count = p.initial.toInt();
            for (const auto &p : values) {
                if (p.first.toUtf8() == field[0]) count = p.second.toInt();
                if (format && p.first == "DataCount") legacyCount = p.second.toInt();
            }
            if (legacyCount > 0) count = legacyCount;
            if (count >= 0 && count <= 65535) add(field[1], i + 1, count);
        }
    }
    return ports;
}

QList<ConfigPort> schemeElementPorts(const QString &packs, const QString &pack, const SchemeDiagram &diagram,
                                     const SchemeElement &element) {
    if (element.child >= 0) {
        const auto owner = elementConfig(packs, pack, element.name);
        const bool usesBase = element.name == "PageControl" || owner.className == "PoliMultiElement";
        const int layer = usesBase ? element.childLayers.value(0, element.child) : element.child;
        for (const auto &frame : diagram.layers.at(layer).elements) {
            const auto config = elementConfig(packs, pack, frame.name);
            if (!config.isSdkFrame()) continue;
            auto ports = elementPorts(config, frame.properties);
            const bool polymorphic = config.className == "EditPoliMulti";
            for (auto &p : ports)
                if (!polymorphic || !p.name.startsWith("##")) p.kind = p.kind % 2 ? p.kind + 1 : p.kind - 1;
            if ((pack == "cpp" && element.name == "DockWidget") || PackagePorts::nestedPanel(pack, element.name)) {
                auto native = elementPorts(owner, element.properties);
                for (const auto &port : ports)
                    if (std::none_of(native.cbegin(), native.cend(), [&](const ConfigPort &p) {
                        return p.name.compare(port.name, Qt::CaseInsensitive) == 0;
                    })) native.append(port);
                return native;
            }
            return ports;
        }
    }
    return elementPorts(elementConfig(packs, pack, element.name), element.properties);
}

QIcon elementIcon(const QString &packs, const QString &pack, const QString &name) {
    static const QRegularExpression identifier(QStringLiteral("^[A-Za-z0-9_]+$"));
    if (packs.isEmpty() || !identifier.match(pack).hasMatch() || !identifier.match(name).hasMatch()) return {};
    for (const auto &package : {pack, QStringLiteral("_base")}) {
        const auto directory = packageDirectory(packs, package);
        if (directory.isEmpty()) continue;
        const auto base = directory + "/icon/" + name;
        for (const auto *suffix : {".ico", ".png"})
            if (QFileInfo::exists(base + suffix)) return QIcon(base + suffix);
    }
    if (pack == "fasm2") {
        const auto cpp = nativePackagePath("cpp");
        if (!cpp.isEmpty()) return elementIcon(QFileInfo(cpp).absolutePath(), "cpp", name);
    }
    return {};
}

QCursor elementPlacementCursor(const QIcon &icon, const QPalette &palette) {
    QPixmap cursor(QStringLiteral(":/hiasm/cursors/insert-element.png"));
    if (cursor.isNull()) return QCursor(Qt::CrossCursor);

    QPainter painter(&cursor);
    painter.setCompositionMode(QPainter::CompositionMode_SourceIn);
    painter.fillRect(cursor.rect(), palette.color(QPalette::Text));
    painter.setCompositionMode(QPainter::CompositionMode_SourceOver);
    const QIcon image = icon.isNull() ? QIcon(studioLogoPath()) : icon;
    image.paint(&painter, QRect(6, 6, 16, 16));
    painter.end();
    return QCursor(cursor, 3, 3);
}

QString editorPackRoot(const QString &pack) {
    static const QRegularExpression id(QStringLiteral("^[a-z0-9_]+$"));
    if (!id.match(pack).hasMatch()) return {};
    if (const auto directory = nativePackagePath(pack); !directory.isEmpty()) return QFileInfo(directory).absolutePath();
    for (const auto &dir : legacyPackDirectories())
        if (!dir.fileName().compare(pack, Qt::CaseInsensitive)) return dir.absolutePath();
    return {};
}

QString editorPackageDatabase(const QString &pack) {
    const auto backend = rtcgPackageBackend(pack);
    if (!backend.isEmpty() && backend != pack) return editorPackageDatabase(backend);
    if (pack == "fasm2") {
        const auto staged = packageDatabase(QCoreApplication::applicationDirPath() + "/packs/fasm2");
        if (!staged.isEmpty()) return staged;
    }
    for (const auto &root : nativePackRoots()) {
        const auto database = packageDatabase(packageDirectory(root, pack));
        if (!database.isEmpty()) return database;
    }
    return packageDatabase(packageDirectory(editorPackRoot(pack), pack));
}
