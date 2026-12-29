#include "main_window.h"
#include "mcp_server.h"
#include "project_manager_dialog.h"
#include "studio_tools.h"

#include <QApplication>
#include <QBuffer>
#include <QCheckBox>
#include <QComboBox>
#include <QElapsedTimer>
#include <QFile>
#include <QToolButton>
#include <QTimer>
#include <QMessageBox>
#include <QLabel>
#include <QDialog>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLineEdit>
#include <QListWidget>
#include <QLocalServer>
#include <QLocalSocket>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSettings>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QThread>
#include <algorithm>
#include <cstdio>

#define CHECK(condition) do { if (!(condition)) { std::fprintf(stderr, "%d: %s\n", __LINE__, #condition); return 1; } } while (false)

namespace {
bool waitFor(const std::function<bool()> &condition, int timeout = 5000) {
    QElapsedTimer timer;
    timer.start();
    while (!condition() && timer.elapsed() < timeout) {
        QApplication::processEvents();
        QThread::msleep(5);
    }
    return condition();
}

QJsonObject call(const QString &server, const QString &tool, const QJsonObject &args = {}) {
    QLocalSocket client;
    client.connectToServer(server);
    if (!client.waitForConnected(500)) return {};
    client.write(QJsonDocument(QJsonObject{{"tool", tool}, {"arguments", args}})
        .toJson(QJsonDocument::Compact) + '\n');
    client.flush();
    QByteArray response;
    waitFor([&] {
        response += client.readAll();
        return response.endsWith('\n');
    });
    return QJsonDocument::fromJson(response).object();
}

QJsonObject mcpRequest(const QString &workspace, const QString &method, const QJsonObject &params = {}) {
    const QJsonObject init{{"jsonrpc", "2.0"}, {"id", 1}, {"method", "initialize"},
        {"params", QJsonObject{{"protocolVersion", "2025-11-25"}}}};
    const QJsonObject request{{"jsonrpc", "2.0"}, {"id", 2}, {"method", method}, {"params", params}};
    QByteArray bytes = QJsonDocument(init).toJson(QJsonDocument::Compact) + '\n' +
        QJsonDocument(request).toJson(QJsonDocument::Compact) + '\n';
    QBuffer input(&bytes), output;
    if (!input.open(QIODevice::ReadOnly) || !output.open(QIODevice::WriteOnly) ||
        runMcpSession(input, output, workspace, true) != 0) return {};
    return QJsonDocument::fromJson(output.data().split('\n').value(1)).object().value("result").toObject();
}

int exerciseAuthoring(const QString &workspace) {
    const auto settings = [] { return studioSettings(); };
    qputenv("HIASM_USER_PACKS_DIR", (workspace + "/user-packs").toUtf8());
    const auto compile = [&](const QString &mode, const QString &input, const QString &output) {
        QProcess process;
#ifdef Q_OS_WIN
        const auto builder = QCoreApplication::applicationDirPath() + "/hiasm.exe";
#else
        const auto builder = QCoreApplication::applicationDirPath() + "/hiasm";
#endif
        process.setWorkingDirectory(workspace);
        process.start(builder, {mode, input, output});
        if (process.waitForFinished(45000) && process.exitCode() == 0 && QFileInfo(workspace + '/' + output).isFile())
            return true;
        std::fprintf(stderr, "%s\n%s\n", process.readAllStandardError().constData(), process.readAllStandardOutput().constData());
        return false;
    };
    const auto tool = [&](const QString &name, const QJsonObject &arguments, bool error = false) {
        const auto result = mcpRequest(workspace, "tools/call", {{"name", name}, {"arguments", arguments}});
        if (result.value("isError") != error) {
            std::fprintf(stderr, "%s: %s\n", qPrintable(name), QJsonDocument(result).toJson(QJsonDocument::Compact).constData());
            return QJsonObject{};
        }
        return result.value("structuredContent").toObject();
    };
    const auto advertisesAuthoring = [&] {
        const auto list = mcpRequest(workspace, "tools/list").value("tools").toArray();
        return std::any_of(list.cbegin(), list.cend(),
            [](const auto &item) { return item.toObject().value("name") == "package_create"; });
    };
    const QJsonObject package{{"id", "mcp_demo"}, {"title", "Проекты MCP"}};
    CHECK(!advertisesAuthoring());
    CHECK(tool("package_create", package, true).value("error").toString().contains("disabled"));
    CHECK(tool("element_create", {{"package", "cpp"}, {"name", "McpRelay"}}, true).contains("error"));
    CHECK(!QFileInfo::exists(workspace + "/user-packs"));
    settings().setValue("mcp/packageAuthoring", true);
    CHECK(advertisesAuthoring());
    CHECK(tool("package_create", package).value("package") == "mcp_demo");
    CHECK(tool("package_create", package, true).contains("error"));
    CHECK(tool("package_create", {{"id", "../outside"}}, true).contains("error"));
    CHECK(tool("element_create", {{"package", "cpp"}, {"name", "McpRelay"}}).value("name") == "McpRelay");
    CHECK(tool("element_create", {{"package", "mcp_demo"}, {"name", "Print"}}, true).contains("error"));
    const auto custom = tool("element_create", {{"package", "mcp_demo"}, {"name", "DemoRelay"}, {"description", "Перенаправляет событие"}});
    CHECK(custom.value("definition").toString().contains("/mcp_demo/user-elements/DemoRelay/"));
    CHECK(tool("element_create", {{"package", "mcp_demo"}, {"name", "DemoRelay"}}, true).contains("error"));
    CHECK(tool("element_info", {{"package", "mcp_demo"}, {"element", "McpRelay"}}).value("points").toArray().size() == 2);
    CHECK(tool("element_info", {{"package", "mcp_demo"}, {"element", "DemoRelay"}}).value("description") == "Перенаправляет событие");
    const auto discovered = mcpRequest(workspace, "tools/call", {{"name", "packages"}})
        .value("structuredContent").toObject().value("packages").toArray();
    CHECK(std::any_of(discovered.cbegin(), discovered.cend(), [](const auto &item) {
        return item.toObject().value("id") == "mcp_demo" && item.toObject().value("base") == "cpp";
    }));
    const auto created = tool("scheme_create", {{"path", "project.sha"}, {"package", "mcp_demo"}, {"template", "Entry"}});
    CHECK(created.value("package") == "mcp_demo");
    const auto scheme = tool("scheme_read", {{"path", "project.sha"}});
    CHECK(scheme.value("package") == "mcp_demo");
    const auto entry = scheme.value("layers").toArray().first().toObject().value("elements").toArray().first().toObject().value("id");
    const QJsonArray operations{
        QJsonObject{{"op", "add"}, {"element", "McpRelay"}, {"id", 10}},
        QJsonObject{{"op", "add"}, {"element", "DemoRelay"}, {"id", 11}},
        QJsonObject{{"op", "add"}, {"element", "Print"}, {"id", 12}},
        QJsonObject{{"op", "set"}, {"property", "Text"}, {"value", "\"MCP package works\""}, {"id", 12}},
        QJsonObject{{"op", "connect"}, {"id", entry}, {"fromPoint", "onStart"}, {"to", 10}, {"toPoint", "doWork"}},
        QJsonObject{{"op", "connect"}, {"id", 10}, {"fromPoint", "onEvent"}, {"to", 11}, {"toPoint", "doWork"}},
        QJsonObject{{"op", "connect"}, {"id", 11}, {"fromPoint", "onEvent"}, {"to", 12}, {"toPoint", "doPrint"}}
    };
    CHECK(tool("scheme_edit", {{"path", "project.sha"}, {"revision", scheme.value("revision")}, {"operations", operations}}).contains("revision"));
#ifdef Q_OS_WIN
    const QString executable = "project.exe";
#else
    const QString executable = "project";
#endif
    CHECK(compile("--build", "project.sha", executable));
    QProcess program;
    program.start(workspace + '/' + executable, QStringList{});
    CHECK(program.waitForFinished(10000) && program.exitCode() == 0 &&
        program.readAllStandardOutput().trimmed() == "MCP package works");
    {
        HiasmQtMainWindow window;
        CHECK(window.openScheme(workspace + "/project.sha"));
        const auto *palette = window.findChild<QDockWidget *>("paletteDock");
        CHECK(palette);
        const auto grids = palette->findChildren<QListWidget *>();
        CHECK(std::any_of(grids.cbegin(), grids.cend(), [](const auto *grid) {
            return !grid->findItems("DemoRelay", Qt::MatchExactly).isEmpty();
        }));
    }

    for (const auto &base : {QStringLiteral("web"), QStringLiteral("modules")}) {
        const auto id = "mcp_" + base;
        const auto path = id + ".sha", output = id + ".txt";
        const auto info = tool("package_create", {{"id", id}, {"base", base}});
        CHECK(info.value("base") == base);
        CHECK(tool("scheme_create", {{"path", path}, {"package", id}, {"template", info.value("template")}}).value("package") == id);
        const auto emitter = base == "web" ? "Echo" : "Message";
        const auto property = base == "web" ? "Message" : "Text";
        const auto work = base == "web" ? "doEcho" : "doMessage";
        const auto state = tool("scheme_read", {{"path", path}});
        const auto entry = state.value("layers").toArray().first().toObject().value("elements").toArray().first().toObject().value("id");
        CHECK(tool("element_create", {{"package", id}, {"name", "DemoRelay"}}).value("name") == "DemoRelay");
        const QJsonArray wiring{
            QJsonObject{{"op", "add"}, {"element", "DemoRelay"}, {"id", 1}},
            QJsonObject{{"op", "add"}, {"element", emitter}, {"id", 2}},
            QJsonObject{{"op", "set"}, {"property", property}, {"value", "\"MCP generated text\""}, {"id", 2}},
            QJsonObject{{"op", "connect"}, {"id", entry}, {"fromPoint", "onStart"}, {"to", 1}, {"toPoint", "doWork"}},
            QJsonObject{{"op", "connect"}, {"id", 1}, {"fromPoint", "onEvent"}, {"to", 2}, {"toPoint", work}}
        };
        CHECK(tool("scheme_edit", {{"path", path}, {"revision", state.value("revision")}, {"operations", wiring}}).contains("revision"));
        CHECK(compile("--generate", path, output));
        QFile generated(workspace + '/' + output);
        CHECK(generated.open(QIODevice::ReadOnly));
        const auto code = generated.readAll();
        if (!code.contains("MCP generated text")) {
            std::fprintf(stderr, "%s: %s\n", qPrintable(base), code.constData());
            return 1;
        }
    }
    settings().setValue("mcp/packageAuthoring", false);
    CHECK(!advertisesAuthoring() && tool("package_create", {{"id", "disabled"}}, true).contains("error"));
    return 0;
}
}

int main(int argc, char **argv) {
    QApplication app(argc, argv);
    QTemporaryDir temp;
    CHECK(temp.isValid());
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, temp.path());
    if (app.arguments().contains("--authoring")) return exerciseAuthoring(temp.path());
    {
        HiasmQtMainWindow off;
        CHECK(!off.findChild<QLocalServer *>());
    }
    studioSettings().setValue("mcp/ideEnabled", true);
    HiasmQtMainWindow window;
    window.show();
    const auto *bridge = window.findChild<QLocalServer *>();
    CHECK(bridge && bridge->isListening());
    const auto address = bridge->serverName();
    const auto initial = call(address, "ide_current");
    CHECK(initial.value("package") == "cpp" && !initial.value("document").toString().isEmpty());
    const QJsonObject edits{{"document", initial.value("document")}, {"revision", initial.value("revision")},
        {"operations", QJsonArray{QJsonObject{{"op", "add"}, {"id", 100}, {"element", "Button"}}}}};
    CHECK(call(address, "ide_edit", edits).value("unsaved") == true);
    CHECK(call(address, "ide_edit", edits).contains("error"));
    window.findChild<QAction *>("actionUndo")->trigger();
    CHECK(call(address, "ide_current", {{"includeSource", true}}).value("source").toString().indexOf("Add(Button,100") == -1);

    QFile file(temp.filePath("trace.sha"));
    CHECK(file.open(QIODevice::WriteOnly));
    file.write("Make(cpp)\nAdd(Entry,1,20,20)\n{\n link(onStart,2:doPrint,[])\n}\n"
               "Add(Print,2,170,20)\n{\n Text=\"MCP trace\"\n}\n");
    file.close();
    CHECK(call(address, "ide_open", {{"path", file.fileName()}}).contains("path"));
    CHECK(call(address, "ide_run", {{"path", file.fileName()}, {"mode", "debug"}}).value("accepted") == true);
    QJsonObject trace;
    CHECK(waitFor([&] {
        trace = call(address, "ide_trace");
        return trace.value("paused") == true;
    }, 35000));
    CHECK(trace.value("records").toArray().first().toObject().value("from") == "Entry1.onStart");
    CHECK(call(address, "ide_debug_control", {{"action", "continue"}}).value("accepted") == true);
    CHECK(waitFor([&] { return call(address, "ide_trace").value("running") == false; }));
    const auto target = temp.filePath("chat-target.sha");
    CHECK(file.copy(target));

    QTcpServer endpoint;
    CHECK(endpoint.listen(QHostAddress::LocalHost));
    QList<QJsonObject> requests;
    const auto tool = [](const QString &name, const QJsonObject &args = {}) {
        return QJsonObject{{"id", name}, {"type", "function"}, {"function",
            QJsonObject{{"name", name}, {"arguments", QString::fromUtf8(QJsonDocument(args).toJson(QJsonDocument::Compact))}}}};
    };
    const auto toolReply = [](const QJsonArray &calls) {
        const QJsonObject message{{"tool_calls", calls}};
        return QJsonDocument(QJsonObject{{"choices", QJsonArray{QJsonObject{{"message", message}}}}})
            .toJson(QJsonDocument::Compact);
    };
    QObject::connect(&endpoint, &QTcpServer::newConnection, &endpoint, [&] {
        auto *client = endpoint.nextPendingConnection();
        QObject::connect(client, &QTcpSocket::disconnected, client, &QObject::deleteLater);
        const auto serve = [&, client] {
            auto bytes = client->property("request").toByteArray() + client->readAll();
            client->setProperty("request", bytes);
            const auto headerEnd = bytes.indexOf("\r\n\r\n");
            if (headerEnd < 0) return;
            QByteArray body = "{}";
            const auto path = bytes.split(' ').value(1);
            if (bytes.startsWith("GET ") && path.endsWith("/v1/models")) {
                body = "{\"data\":[{\"id\":\"" + path.split('/').value(1) + "-detected\"}]}";
            } else if (bytes.startsWith("POST /ollama/v1/chat/completions ")) {
                const auto lengthHeader = bytes.toLower().indexOf("content-length:");
                if (lengthHeader < 0) return;
                const auto start = lengthHeader + 15;
                const auto size = bytes.mid(start, bytes.indexOf("\r\n", start) - start).trimmed().toInt();
                if (bytes.size() < headerEnd + 4 + size) return;
                requests.append(QJsonDocument::fromJson(bytes.mid(headerEnd + 4, size)).object());
                if (requests.size() == 1) {
                    body = toolReply({tool("hiasm_info"), tool("ide_new", {{"package", "cpp"}, {"template", "MainForm"}})});
                } else if (requests.size() == 2) {
                    const auto content = requests.last().value("messages").toArray().last().toObject().value("content").toString();
                    const auto draft = QJsonDocument::fromJson(content.toUtf8()).object();
                    body = toolReply({tool("ide_edit", {{"document", draft.value("document")}, {"revision", draft.value("revision")},
                        {"operations", QJsonArray{QJsonObject{{"op", "add"}, {"id", 100}, {"element", "Button"}}}}}),
                        tool("ide_open", {{"path", "chat-target.sha"}})});
                } else if (requests.size() == 4) {
                    body = toolReply({tool("ide_open", {{"path", "chat-target.sha"}})});
                } else if (requests.size() == 5) {
                    body = R"({"choices":[{"message":{"content":"Full access reply"}}]})";
                } else {
                    body = R"({"choices":[{"message":{"content":"Mock reply"}}]})";
                }
            }
            client->write("HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nConnection: close\r\nContent-Length: " +
                QByteArray::number(body.size()) + "\r\n\r\n" + body);
            client->disconnectFromHost();
        };
        QObject::connect(client, &QTcpSocket::readyRead, client, serve);
        serve();
    });

    studioSettings().setValue("mcp/ideEnabled", false);
    const auto snapshot = qEnvironmentVariable("HIASM_CHAT_SNAPSHOT");
    if (!snapshot.isEmpty()) studioSettings().setValue("appearance/theme", "dark");
    const auto modelAddress = [&](const QString &provider) {
        return QStringLiteral("http://127.0.0.1:%1/%2/v1").arg(endpoint.serverPort()).arg(provider);
    };
    studioSettings().setValue("chat/models", QVariantList{
        QVariantMap{{"provider", "Ollama"}, {"model", "manual"}, {"address", modelAddress("ollama")}},
        QVariantMap{{"provider", "LM Studio"}, {"model", "manual"}, {"address", modelAddress("lm-studio")}},
        QVariantMap{{"provider", "Strata"}, {"model", "manual"}, {"address", modelAddress("strata")}}
    });
    HiasmQtMainWindow chatWindow;
    chatWindow.show();
    CHECK(!chatWindow.findChild<QLocalServer *>());
    auto *dock = chatWindow.findChild<QDockWidget *>("chatbotDock");
    CHECK(dock && dock->isVisible() && chatWindow.dockWidgetArea(dock) == Qt::RightDockWidgetArea);
    CHECK(chatWindow.findChild<QAction *>("actionChatbot") == dock->toggleViewAction());
    auto *panel = dock->widget();
    auto *model = panel->findChild<QComboBox *>("chatModel");
    CHECK(model);
    const auto indexOf = [&](const QString &name) { return model->findText(name); };
    CHECK(waitFor([&] {
        return indexOf("ollama-detected") >= 0 && indexOf("lm-studio-detected") >= 0 && indexOf("strata-detected") >= 0;
    }));

    auto *settingsButton = panel->findChild<QToolButton *>("chatSettings");
    CHECK(settingsButton);
    bool added = false;
    QTimer::singleShot(0, &chatWindow, [&] {
        auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
        if (!dialog || dialog->objectName() != "chatModelSettings") {
            if (dialog) dialog->reject();
            return;
        }
        dialog->findChild<QLineEdit *>("chatApiUrl")->setText(modelAddress("ollama"));
        dialog->findChild<QLineEdit *>("chatModelId")->setText("extra-model");
        dialog->findChild<QPushButton *>("chatAddModel")->click();
        added = indexOf("extra-model") >= 0;
        dialog->accept();
    });
    settingsButton->click();
    CHECK(added);
    CHECK(studioSettings().value("chat/models").toList().size() == 4);

    CHECK(chatWindow.openScheme(file.fileName()));
    auto *projectTabs = chatWindow.findChild<QTabWidget *>("tabs");
    CHECK(projectTabs && projectTabs->currentWidget());
    auto *savedEditor = projectTabs->currentWidget();
    const int tabs = chatWindow.editorCount();
    QTimer approval;
    QStringList prompts;
    QObject::connect(&approval, &QTimer::timeout, &approval, [&] {
        auto *confirm = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
        if (!confirm) return;
        prompts.append(confirm->text());
        confirm->done(QMessageBox::No);
    });
    approval.start(30);
    model->setCurrentIndex(indexOf("ollama-detected"));
    model->activated(model->currentIndex());
    auto *prompt = panel->findChild<QPlainTextEdit *>("chatPrompt");
    auto *send = panel->findChild<QPushButton *>("chatSend");
    const auto answer = [&] {
        const auto labels = panel->findChildren<QLabel *>("chatAssistantMessage");
        return labels.isEmpty() ? QString() : labels.last()->text();
    };
    prompt->setPlainText("Create a new form");
    send->click();
    CHECK(waitFor([&] { return answer() == "Mock reply"; }));
    CHECK(prompts.size() == 1 && prompts.first().contains("ide_open") && chatWindow.editorCount() == tabs + 1);
    CHECK(requests.size() == 3 && requests.first().value("model") == "ollama-detected");
    const auto sent = requests.first().value("messages").toArray();
    CHECK(sent.first().toObject().value("content").toString().contains("HiAsm Studio"));
    CHECK(sent.last().toObject().value("content") == "Create a new form");
    const auto tools = requests.first().value("tools").toArray();
    CHECK(std::any_of(tools.cbegin(), tools.cend(), [](const auto &value) {
        return value.toObject().value("function").toObject().value("name") == "ide_edit";
    }));
    const auto followup = requests.at(1).value("messages").toArray();
    const auto info = followup.at(followup.size() - 2).toObject();
    CHECK(info.value("tool_call_id") == "hiasm_info" &&
        QJsonDocument::fromJson(info.value("content").toString().toUtf8()).object().contains("mcpVersion"));
    const auto created = followup.last().toObject();
    CHECK(created.value("tool_call_id") == "ide_new" &&
        QJsonDocument::fromJson(created.value("content").toString().toUtf8()).object().value("package") == "cpp");
    const auto editedTurn = requests.last().value("messages").toArray();
    const auto edited = editedTurn.at(editedTurn.size() - 2).toObject();
    CHECK(edited.value("tool_call_id") == "ide_edit" &&
        QJsonDocument::fromJson(edited.value("content").toString().toUtf8()).object().value("unsaved") == true);
    CHECK(editedTurn.last().toObject().value("content").toString().contains("declined"));
    const auto users = panel->findChildren<QLabel *>("chatUserMessage");
    CHECK(users.size() == 1 && users.first()->text() == "Create a new form" && !users.first()->styleSheet().isEmpty());

    bool enabledInSettings = false;
    QTimer::singleShot(0, &chatWindow, [&] {
        auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
        if (!dialog) return;
        auto *access = dialog->findChild<QCheckBox *>(chatbotFullAccessSetting);
        if (access && !access->isChecked()) {
            access->click();
            enabledInSettings = true;
        }
        dialog->accept();
    });
    settingsButton->click();
    CHECK(enabledInSettings && studioSettings().value(chatbotFullAccessSetting).toBool());
    projectTabs->setCurrentWidget(savedEditor);
    prompt->setPlainText("Open the saved project");
    send->click();
    CHECK(waitFor([&] { return answer() == "Full access reply"; }));
    approval.stop();
    CHECK(prompts.size() == 1 && chatWindow.editorCount() == tabs + 2 && requests.size() == 5);
    const auto opened = requests.last().value("messages").toArray().last().toObject();
    CHECK(opened.value("tool_call_id") == "ide_open" &&
        QJsonDocument::fromJson(opened.value("content").toString().toUtf8()).object().value("path").toString()
            .endsWith("/chat-target.sha"));

    const auto args = app.arguments();
    if (args.size() == 3 && args.at(1) == "--ollama") {
        const auto localModel = args.at(2);
        CHECK(waitFor([&] { return indexOf(localModel) >= 0; }));
        model->setCurrentIndex(indexOf(localModel));
        model->activated(model->currentIndex());
        prompt->setPlainText("Reply with just the word hello.");
        send->click();
        CHECK(waitFor([&] { return answer().contains("hello", Qt::CaseInsensitive); }, 60000));
    }
    if (!snapshot.isEmpty()) {
        QApplication::processEvents();
        CHECK(dock->grab().save(snapshot));
    }
    return 0;
}
