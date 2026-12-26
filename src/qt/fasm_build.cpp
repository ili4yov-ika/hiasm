#include "fasm_build.h"
#include "legacy_build.h"
#include "legacy_snapshot.h"
#include "package_paths.h"
#include "property_image_editor.h"
#include "scheme_diagram.h"
#include "scheme_codegen.h"
#include "scheme_build.h"
#include "element_config.h"
#include "package_ports.h"
#include "../RTCG/CGTShare.h"
#include "../RTCG/fasm2_elements.h"

#include <QBuffer>
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLibrary>
#include <QLibraryInfo>
#include <QProcess>
#include <QRegularExpression>
#include <QSaveFile>
#include <QTemporaryDir>
#include <QTextStream>
#include <QtEndian>
#include <algorithm>
#include <deque>
#include <stdexcept>

namespace {
[[noreturn]] void fail(const QString &message) { throw std::runtime_error(message.toStdString()); }

void save(const QString &path, const QByteArray &contents) {
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(contents) != contents.size() || !file.commit())
        fail(path + ": " + file.errorString());
}

QByteArray read(const QString &path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) fail(path + ": " + file.errorString());
    return file.readAll();
}

template<typename Word>
void appendWord(QByteArray &bytes, Word value) {
    value = qToLittleEndian(value);
    bytes.append(reinterpret_cast<const char *>(&value), sizeof(value));
}

class Resources {
public:
    Resources() { append(0, 0, {}); }
    QByteArray bytes;

    int add(int type, const QString &value) {
        if (value.isEmpty()) return 0;
        const auto id = nextId();
        if (type == data_icon) {
            const auto ico = embedded(value);
            if (ico.size() < 6 || qFromLittleEndian<quint32>(ico.constData()) != 0x00010000u)
                fail(QStringLiteral("Invalid embedded FlatAsm icon"));
            const int count = qFromLittleEndian<quint16>(ico.constData() + 4);
            if (!count || ico.size() < 6 + 16 * count) fail(QStringLiteral("Invalid FlatAsm icon directory"));
            QByteArray group = ico.first(6);
            for (int i = 0; i < count; ++i) {
                const auto *entry = ico.constData() + 6 + 16 * i;
                const auto size = qFromLittleEndian<quint32>(entry + 8);
                const auto offset = qFromLittleEndian<quint32>(entry + 12);
                if (quint64(offset) + size > quint64(ico.size())) fail(QStringLiteral("Truncated FlatAsm icon"));
                const auto imageId = nextId();
                append(3, imageId, ico.mid(offset, size));
                group.append(entry, 12);
                appendWord(group, imageId);
            }
            append(14, id, group);
        } else if (type == data_bitmap) {
            const auto image = decodePropertyImage(value);
            QByteArray bmp;
            QBuffer buffer(&bmp);
            if (!buffer.open(QIODevice::WriteOnly) || !image.save(&buffer, "BMP"))
                fail(QStringLiteral("Invalid embedded FlatAsm bitmap"));
            append(2, id, bmp.mid(14));
        } else {
            const auto data = embedded(value);
            if (data.isEmpty()) fail(QStringLiteral("Invalid embedded FlatAsm stream"));
            append(100, id, data);
        }
        return id;
    }

private:
    quint16 count = 0;
    quint16 nextId() {
        if (count == 65535) fail(QStringLiteral("Too many FlatAsm resources"));
        return ++count;
    }

    void append(quint16 type, quint16 id, const QByteArray &data) {
        appendWord(bytes, quint32(data.size()));
        appendWord(bytes, quint32(32));
        appendWord(bytes, quint16(0xffff));
        appendWord(bytes, type);
        appendWord(bytes, quint16(0xffff));
        appendWord(bytes, id);
        appendWord(bytes, quint32(0));
        appendWord(bytes, quint16(type ? 0x1030 : 0));
        appendWord(bytes, quint16(0));
        appendWord(bytes, quint32(0));
        appendWord(bytes, quint32(0));
        bytes += data;
        bytes.append((4 - data.size() % 4) % 4, char(0));
    }

    static QByteArray embedded(const QString &value) {
        if (!value.startsWith("[ZIP") || !value.endsWith(u']')) return QByteArray::fromBase64(value.toLatin1());
        auto compressed = QByteArray::fromHex(value.mid(4, value.size() - 5).toLatin1());
        if (compressed.size() < 5) return {};
        const auto size = qFromLittleEndian<quint32>(compressed.constData());
        if (!size || size > 64 * 1024 * 1024) return {};
        qToBigEndian(size, compressed.data());
        const auto data = qUncompress(compressed);
        return data.size() == size ? data : QByteArray();
    }
};

struct Property {
    QByteArray name, text, dataText;
    int integer = 0, dataType = 0, dataInt = 0, type = 0;
};

struct Node;
struct Point {
    QByteArray name;
    int type = 0;
    Node *node = nullptr;
    Point *link = nullptr;
};
struct Node {
    QByteArray name;
    int flags = 0;
    QList<Property> properties;
    QList<Point> points;
    QList<Node *> *child = nullptr;
};
using Sdk = QList<Node *>;

Property readProperty(const QJsonObject &object, Resources &resources) {
    Property result;
    result.name = object.value("name").toString().toLatin1();
    result.text = object.value("str").toString().toUtf8();
    result.type = object.value("type").toInt();
    result.integer = object.value("int").toInt();
    const auto data = object.value("data").toObject();
    result.dataType = data.value("type").toInt();
    result.dataInt = data.value("int").toInt();
    result.dataText = data.value("str").toString().toUtf8();
    if (result.dataType == data_real)
        result.dataText = QByteArray::number(data.value("real").toDouble(), 'g', 15);
    if (result.type == data_icon || result.type == data_bitmap || result.type == data_stream ||
        result.type == data_wave || result.type == data_jpeg)
        result.integer = resources.add(result.type, object.value("resource").toString());
    return result;
}

struct Model {
    Resources resources;
    std::deque<Node> nodes;
    std::deque<Sdk> layers;
    QStringList errors;
    QByteArray translationMessages;
    explicit Model(const QJsonObject &snapshot) {
        const auto elements = snapshot.value("elements").toArray();
        const auto sdks = snapshot.value("sdks").toArray();
        nodes.resize(elements.size());
        layers.resize(sdks.size());
        static const QRegularExpression symbol(QStringLiteral(R"(^(?:##)?[A-Za-z_][A-Za-z0-9_]*$)"));
        const auto checked = [&](const QString &name) {
            if (!symbol.match(name).hasMatch()) fail(QStringLiteral("Invalid FASM2 identifier: %1").arg(name));
            return name.toLatin1();
        };
        for (qsizetype i = 0; i < elements.size(); ++i) {
            const auto object = elements.at(i).toObject();
            auto &node = nodes[i];
            node.name = checked(object.value("class").toString());
            node.flags = object.value("flags").toInt() & ELEMENT_FLG_IS_SYSTEM;
            const auto inner = object.value("inner").toInt(-1);
            if (inner >= 0) node.child = &layers.at(inner);
            if (node.flags & ELEMENT_FLG_IS_SYSTEM) continue;
            for (const auto &value : object.value("props").toArray()) {
                const auto property = value.toObject();
                node.properties.append(readProperty(property, resources));
                if (property.value("translate").toBool())
                    node.properties.append({"__translate_" + property.value("name").toString().toUtf8(), {}, {}, 1});
                if (property.value("relativePath").toBool())
                    node.properties.append({"__relative_" + property.value("name").toString().toUtf8(), {}, {}, 1});
                if (property.value("explicitFont").toBool()) {
                    const auto font = property.value("font").toObject();
                    node.properties.append({"__fontFamily", font.value("name").toString().toUtf8(), {}});
                    node.properties.append({"__fontPoints", {}, {}, font.value("size").toInt()});
                    node.properties.append({"__fontStyle", {}, {}, font.value("style").toInt()});
                    node.properties.append({"__fontCharset", {}, {}, font.value("charset").toInt()});
                }
            }
            const auto points = object.value("points").toArray();
            for (const auto &value : points) {
                const auto point = value.toObject();
                node.points.append({checked(point.value("name").toString()), point.value("type").toInt(), &node});
            }
        }
        for (qsizetype i = 0; i < elements.size(); ++i) {
            auto &node = nodes[i];
            if (node.flags & ELEMENT_FLG_IS_SYSTEM) continue;
            const auto points = elements.at(i).toObject().value("points").toArray();
            for (qsizetype p = 0; p < points.size(); ++p) {
                const auto link = points.at(p).toObject().value("rlink").toArray();
                if (link.size() != 2) continue;
                auto &target = nodes.at(link.at(0).toInt());
                if (!(target.flags & ELEMENT_FLG_IS_SYSTEM)) node.points[p].link = &target.points[link.at(1).toInt()];
            }
        }
        for (qsizetype i = 0; i < sdks.size(); ++i)
            for (const auto &member : sdks.at(i).toObject().value("elements").toArray())
                layers[i].append(&nodes.at(member.toInt()));
    }
};

thread_local Model *active = nullptr;
TCodeGenTools callbacks() {
    TCodeGenTools api{};
    api.GetParam = [](short param, void *value) {
        if (param == PARAM_FASM_TS_MESSAGES) {
            *static_cast<const char **>(value) = active->translationMessages.constData();
            return 0;
        }
        if (param != PARAM_FASM_BACKEND) return 1;
        *static_cast<int *>(value) = 1;
        return 0;
    };
    api._Debug = [](const char *message, int) { active->errors.append(QString::fromUtf8(message)); return 0; };
    api.sdkGetCount = [](id_sdk sdk) { return sdk ? int(static_cast<Sdk *>(sdk)->size()) : 0; };
    api.sdkGetElement = [](id_sdk sdk, int i) -> id_element { return static_cast<Sdk *>(sdk)->at(i); };
    api.elGetClassName = [](id_element e) { return static_cast<Node *>(e)->name.data(); };
    api.elGetFlag = [](id_element e) { return static_cast<Node *>(e)->flags; };
    api.elGetSDK = [](id_element e) -> id_sdk { return static_cast<Node *>(e)->child; };
    api.elGetPropCount = [](id_element e) { return int(static_cast<Node *>(e)->properties.size()); };
    api.elGetProperty = [](id_element e, int i) -> id_prop { return &static_cast<Node *>(e)->properties[i]; };
    api.elGetPtCount = [](id_element e) { return int(static_cast<Node *>(e)->points.size()); };
    api.elGetPt = [](id_element e, int i) -> id_point { return &static_cast<Node *>(e)->points[i]; };
    api.ptGetType = [](id_point p) { return static_cast<Point *>(p)->type; };
    api.ptGetName = [](id_point p) { return static_cast<Point *>(p)->name.data(); };
    api.ptGetParent = [](id_point p) -> id_element { return static_cast<Point *>(p)->node; };
    api.ptGetRLinkPoint = [](id_point p) -> id_point { return static_cast<Point *>(p)->link; };
    api.propGetName = [](id_prop p) { return static_cast<Property *>(p)->name.data(); };
    api.propGetType = [](id_prop p) { return static_cast<Property *>(p)->type; };
    api.propToInteger = [](id_prop p) { return static_cast<Property *>(p)->integer; };
    api.propToString = [](id_prop p) { return static_cast<Property *>(p)->text.data(); };
    api.dtType = [](id_data p) { return static_cast<unsigned char>(static_cast<Property *>(p)->dataType); };
    api.dtInt = [](id_data p) { return static_cast<Property *>(p)->dataInt; };
    api.dtStr = [](id_data p) { return static_cast<Property *>(p)->dataText.data(); };
    return api;
}

QString rtcgLibrary(const QDir &package) {
#if defined(Q_OS_WIN)
    const QString file = "CodeGen.dll";
#elif defined(Q_OS_MACOS)
    const QString file = "libCodeGen.dylib";
#else
    const QString file = "libCodeGen.so";
#endif
    const QDir application(QCoreApplication::applicationDirPath());
    for (const auto &candidate : {application.filePath("packs/fasm2/compiler/" + file),
             application.filePath("packs/cpp/compiler/" + file), package.filePath("compiler/" + file)})
        if (QFileInfo::exists(candidate)) return candidate;
    fail(QStringLiteral("RTCG is missing for the FASM2 package"));
}

bool needsCppComponents(const SchemeDiagram &diagram) {
    const auto cpp = nativePackagePath("cpp");
    if (cpp.isEmpty()) return false;
    for (const auto &layer : diagram.layers)
        for (const auto &element : layer.elements) {
            const auto name = element.name.compare("Ini", Qt::CaseInsensitive) == 0 ? QStringLiteral("Ini") : element.name;
            if (name != "PlatformFlagFrame" && name != "EditMulti" && !supportsFasm2Element(name.toStdString()) &&
                QFileInfo::exists(cpp + "/conf/" + name + ".ini")) return true;
        }
    return false;
}

QString componentScheme(QString source, const SchemeDiagram &diagram, const QString &packs) {
    QList<QPair<SchemeTextSpan, QString>> edits;
    for (const auto &layer : diagram.layers) {
        for (const auto &element : layer.elements) {
            if (!fasm2ThemedControl(element.name.toStdString())) continue;
            QString additions;
            const auto add = [&](const QString &key, const QString &value) {
                if (!value.isEmpty() && element.propertyIndex(key) < 0) additions += " " + key + "=" + value + "\n";
            };
            const auto config = elementConfig(packs, "fasm2", element.name);
            for (const auto &property : config.properties)
                if (property.name == "Width" || property.name == "Height")
                    add(QString::fromUtf8(property.name), QString::fromUtf8(property.initial));
            if (element.name == "MainForm") {
                edits.append({element.nameText, element.name});
                add("ClientSize", "0");
            } else if (element.name == "Memo") {
                add("Strings", element.value("Text"));
                if (element.translatedProperties.contains("Text", Qt::CaseInsensitive))
                    additions += " MakeTrans(Strings)\n";
            } else if (element.name == "ComboBox" &&
                       (element.value("Style") == "2" || element.value("Style") == "DropdownList")) {
                // CBS_DROPDOWNLIST has no editable field.
                const int readOnly = element.propertyIndex("ReadOnly");
                if (readOnly < 0) add("ReadOnly", "0");
                else edits.append({element.propertyValues.at(readOnly), QStringLiteral("0")});
            }
            if (!additions.isEmpty()) edits.append({{element.bodyEnd, 0}, additions});
        }
    }
    std::sort(edits.begin(), edits.end(), [](const auto &a, const auto &b) { return a.first.start > b.first.start; });
    for (const auto &[span, text] : edits) source.replace(span.start, span.length, text);
    static const QRegularExpression make(R"rx(^\s*Make\((?:FASM2|FASM)\)[ \t]*$)rx",
        QRegularExpression::MultilineOption | QRegularExpression::CaseInsensitiveOption);
    return source.replace(make, QStringLiteral("Make(cpp)"));
}

QByteArray componentEntry(const QByteArray &library) {
    return "include 'fasm2.inc'\nformat PE64 GUI 6.0\nentry start\ninclude 'win64w.inc'\n"
           "section '.code' code readable executable\n"
           "proc start\n invoke HiasmRunComponents\n invoke ExitProcess,eax\nendp\n"
           "section '.idata' import data readable writeable\n"
           "library kernel32,'KERNEL32.DLL',components,'" + library + "'\n"
           "import kernel32,ExitProcess,'ExitProcess'\n"
           "import components,HiasmRunComponents,'HiasmRunComponents'\n";
}

QPair<QByteArray, QByteArray> nativeAssembly(SchemeDiagram &diagram, const QString &directory,
                                             const QString &projectName) {
    expandSchemeLinks(diagram, false);
    routeCoreHelpers(diagram, false);
    LegacyProject project;
    project.directory = directory;
    project.entry = "MainForm";
    Model model(legacySnapshot(project, diagram, projectName, {}, true));
    for (const auto &layer : diagram.layers) {
        if (std::none_of(layer.elements.cbegin(), layer.elements.cend(),
                         [](const auto &element) { return element.name == "TsExport"; })) continue;
        model.translationMessages = QJsonDocument(collectLinguistMessages(diagram, QFileInfo(directory).absolutePath(), "fasm2"))
            .toJson(QJsonDocument::Compact);
        break;
    }
    QLibrary compiler(rtcgLibrary(QDir(directory)));
    using Build = int (*)(TBuildProcessRec *);
    const auto build = reinterpret_cast<Build>(compiler.resolve("buildProcessProc"));
    if (!build) fail(compiler.errorString());
    auto api = callbacks();
    TBuildProcessRec request{&api, &model.layers.front(), nullptr};
    active = &model;
    const int status = build(&request);
    active = nullptr;
    if (status || !request.result) fail(QStringLiteral("FASM2 RTCG: %1").arg(model.errors.join(u'\n')));
    QByteArray assembly(static_cast<const char *>(request.result));
    for (const QByteArray name : {"theme", "layout", "text"}) {
        const auto directive = "include 'hiasm_" + name + ".inc'\n";
        if (assembly.contains(directive))
            assembly.replace(directive, read(":/hiasm/fasm2/" + QString::fromLatin1(name) + ".inc") + '\n');
    }

    return {assembly, model.resources.bytes};
}
}

bool buildFasmScheme(const QString &source, const QString &name, const QString &output, bool generateOnly, bool debug) {
    const auto directory = nativeFasm2Package();
    if (directory.isEmpty()) return false;
    if (debug) fail(QStringLiteral("The FASM2 RTCG backend does not support scheme tracing yet."));
    const QDir package(directory);
    auto diagram = readSchemeDiagram(source, "fasm2");
    if (diagram.errorLine) fail(QStringLiteral("Invalid scheme at line %1").arg(diagram.errorLine));
    auto activeDiagram = diagram;
    PackagePorts::pruneInactivePlatformSchemes(activeDiagram, true);
    const bool components = needsCppComponents(activeDiagram);
    const QFileInfo target(output);
    const auto identifier = QCryptographicHash::hash(target.completeBaseName().toUtf8(), QCryptographicHash::Sha256).toHex().first(16);
    const auto stem = QByteArray("hiasm_components_") + identifier;
    const auto moduleName = stem + ".dll";
    QByteArray assembly, resources;
    QString componentSource;
    if (components) {
        componentSource = componentScheme(source, diagram, QFileInfo(directory).absolutePath());
        assembly = componentEntry(moduleName);
        if (generateOnly) buildFasm2ComponentModule(componentSource, name,
            target.absoluteDir().filePath(QString::fromLatin1(stem) + ".cpp"), true);
    } else {
        const auto generated = nativeAssembly(diagram, directory, name);
        assembly = generated.first;
        resources = generated.second;
    }
    const bool hasResources = resources.size() > 32;
    if (generateOnly) {
        if (hasResources) {
            const auto resourceName = QByteArray("hiasm_") + identifier + ".res";
            assembly += "section '.rsrc' data readable resource from '" + resourceName + "'\n";
            save(target.absoluteDir().filePath(QString::fromLatin1(resourceName)), resources);
        }
        save(output, assembly);
        return true;
    }
#ifndef Q_OS_WIN
    fail(QStringLiteral("FASM2 executable builds are currently supported on Windows; use --generate to get assembly."));
#else
    QTemporaryDir work;
    if (!work.isValid()) fail(work.errorString());
    const auto assembler = package.filePath("compiler/windows-x64/fasmg.exe");
    const auto includes = package.filePath("compiler/windows-x64/include");
    auto env = QProcessEnvironment::systemEnvironment();
    env.insert("INCLUDE", QDir::toNativeSeparators(includes));
    if (hasResources) {
        save(work.filePath("allres.res"), resources);
        assembly += "section '.rsrc' data readable resource from 'allres.res'\n";
    }
    save(work.filePath("project.asm"), assembly);
    QProcess process;
    process.setWorkingDirectory(work.path());
    process.setProcessEnvironment(env);
    process.setProcessChannelMode(QProcess::ForwardedChannels);
    process.start(assembler, {"project.asm", "program.exe"});
    if (!process.waitForStarted() || !process.waitForFinished(60000))
        fail(QStringLiteral("FASM2: %1").arg(process.errorString()));
    if (process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0)
        fail(QStringLiteral("FASM2 exited with code %1").arg(process.exitCode()));
    if (components)
        buildFasm2ComponentModule(componentSource, name, target.absoluteDir().filePath(QString::fromLatin1(moduleName)), false);
    if (assembly.contains(",'hiasm-fasm2-runtime.dll'")) {
        const QDir application(QCoreApplication::applicationDirPath());
        const auto destination = QFileInfo(output).absoluteDir();
        const auto suffix = QLibraryInfo::isDebugBuild() ? "d.dll" : ".dll";
        const QStringList libraries{"hiasm-fasm2-runtime.dll", QString("Qt6Core") + suffix,
                                    QString("Qt6Xml") + suffix, QString("Qt6SerialPort") + suffix,
                                    "libc++.dll", "libunwind.dll"};
        for (const auto &library : libraries) {
            const auto from = application.filePath(library);
            const auto to = destination.filePath(library);
            if (QFileInfo(from) == QFileInfo(to)) continue;
            if (!QFileInfo(from).exists() && (library == "libc++.dll" || library == "libunwind.dll")) continue;
            const auto content = read(from);
            if (QFileInfo(to).size() == content.size() && QFileInfo(to).exists() && read(to) == content) continue;
            save(to, content);
        }
    }
    save(output, read(work.filePath("program.exe")));
    QTextStream(stdout) << output << Qt::endl;
    return true;
#endif
}
