#include "scheme_editor.h"
#include "element_config.h"
#include "form_canvas.h"
#include "legacy_build.h"
#include "package_paths.h"
#include "../RTCG/CGTShare.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QMap>
#include <QProcess>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTimer>
#include <QtEndian>
#include <algorithm>

namespace {
enum Command : qint32 { Add = 1, SetInt, SetString, Begin, End, Select, Delete };
constexpr quint16 formEditPort = 4588;
constexpr auto valueOffset = 76;
constexpr auto idOffset = 72;
constexpr auto intPacketSize = 80;
constexpr auto stringPacketSize = 144;
constexpr auto idPacketSize = 8;

QString formText(const char *text) { return QCoreApplication::translate("SchemeEditor", text); }

bool integerProperty(int type) { return type == data_int || type == data_combo || type == data_comboEx; }

void number(QByteArray &packet, qsizetype offset, qint32 value) {
    qToLittleEndian(value, packet.data() + offset);
}

void field(QByteArray &packet, qsizetype offset, QByteArray value) {
    value.truncate(64);
    while (!value.isValidUtf8()) value.chop(1);
    std::copy(value.cbegin(), value.cend(), packet.begin() + offset);
}

QByteArray packet(Command command, qsizetype size = 4) {
    QByteArray bytes(size, '\0');
    number(bytes, 0, command);
    return bytes;
}

QByteArray idPacket(Command command, int id) {
    auto bytes = packet(command, idPacketSize);
    number(bytes, 4, id);
    return bytes;
}

QString helperPath() {
    const auto override = qEnvironmentVariable("HIASM4_FORMEDIT");
    if (!override.isEmpty()) return QFileInfo(override).isFile() ? QFileInfo(override).absoluteFilePath() : QString{};
    for (const auto &pack : legacyPackDirectories()) {
        if (pack.fileName().compare("delphi", Qt::CaseInsensitive) != 0) continue;
#ifndef Q_OS_WIN
        const QFileInfo native(QDir(pack.filePath()).filePath("make/formedit"));
        if (native.isExecutable()) return native.absoluteFilePath();
#endif
        const QFileInfo helper(QDir(pack.filePath()).filePath("make/formedit.exe"));
        if (helper.isFile()) return helper.absoluteFilePath();
    }
    return {};
}
}

class ExternalFormEditor final : public QObject {
public:
    explicit ExternalFormEditor(SchemeEditor &editor) : QObject(&editor), editor_(editor) {}
    ~ExternalFormEditor() override {
        helper_.disconnect(this);
        if (peer_) peer_->disconnect(this);
    }

    void start(const QString &helper) {
        if (!server_.listen(QHostAddress::LocalHost, formEditPort)) {
            end(server_.errorString());
            return;
        }
        connect(&server_, &QTcpServer::newConnection, this, [this] {
            peer_ = server_.nextPendingConnection();
            server_.close();
            connect(peer_, &QTcpSocket::readyRead, this, [this] { receive(); });
            connect(peer_, &QTcpSocket::disconnected, this, [this] {
                receive();
                end();
            });
            sync();
        });
        connect(&helper_, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
            if (error == QProcess::FailedToStart) end(helper_.errorString());
        });
        connect(&helper_, &QProcess::finished, this, [this](int code, QProcess::ExitStatus status) {
            // Once connected, the socket can still deliver a final edit after the process exits.
            if (!peer_)
                end(code || status != QProcess::NormalExit ? formText("The external form editor exited unexpectedly.")
                                                          : formText("The external form editor did not connect."));
        });
        connect(&editor_, &SchemeEditor::selectionChanged, this, [this] { sync(); }, Qt::QueuedConnection);
        connect(editor_.document(), &QTextDocument::contentsChanged, this, [this] { sync(); }, Qt::QueuedConnection);
        QTimer::singleShot(10000, this, [this] {
            if (!peer_) end(formText("The external form editor did not connect."));
        });
        helper_.setWorkingDirectory(QFileInfo(helper).absolutePath());
        // The helper uses this loopback protocol for edits. Its output channels are unused.
        helper_.setStandardOutputFile(QProcess::nullDevice());
        helper_.setStandardErrorFile(QProcess::nullDevice());
#ifndef Q_OS_WIN
        if (helper.endsWith(".exe", Qt::CaseInsensitive)) {
            const auto wine = legacyWineProgram();
            if (wine.isEmpty()) {
                end(formText("Wine is required to start this external form editor."));
                return;
            }
            helper_.start(wine, {helper});
            return;
        }
#endif
        helper_.start(helper, {});
    }

private:
    using Properties = QMap<QByteArray, QByteArray>;

    void end(const QString &reason = {}) {
        if (closed_) return;
        closed_ = true;
        server_.close();
        if (peer_) peer_->abort();
        if (helper_.state() != QProcess::NotRunning) helper_.kill();
        if (!reason.isEmpty()) emit editor_.externalFormError(reason);
        deleteLater();
    }

    void sync() {
        if (closed_ || !peer_ || editor_.diagramDirty_) return;
        if (!editor_.hasEditableForm() || editor_.currentLayerIndex() != layer_) {
            end();
            return;
        }
        const auto &layer = editor_.diagram_.layers.at(layer_);
        const int host = editor_.form_->hostElement();
        if (host < 0 || (hostId_ && layer.elements.at(host).id != hostId_)) {
            end();
            return;
        }
        const bool initializing = !hostId_;
        hostId_ = layer.elements.at(host).id;
        QByteArray changes = initializing ? packet(Begin) : QByteArray{};
        QMap<int, Properties> current;
        const auto packRoot = editorPackRoot("delphi");
        const auto addOrUpdate = [&](const SchemeElement &element) {
            const auto config = elementConfig(packRoot, "delphi", element.name);
            if (config.editClass.isEmpty() && element.id != hostId_) return;
            const auto *original = linkedOriginal(layer, element);
            auto values = original ? linkedProperties(element, *original) : element.properties;
            QMap<QByteArray, QString> effective;
            for (const auto &property : config.properties) {
                const auto name = QString::fromUtf8(property.name);
                const auto it = std::find_if(values.cbegin(), values.cend(), [&](const auto &value) { return value.first == name; });
                effective.insert(property.name, it == values.cend() ? QString::fromUtf8(property.initial) : it->second);
            }
            if (!sent_.contains(element.id)) {
                auto add = packet(Add, 92);
                field(add, 4, element.name.toUtf8());
                number(add, idOffset, element.id);
                number(add, valueOffset, effective.value("Left").toInt());
                number(add, valueOffset + 4, effective.value("Top").toInt());
                number(add, valueOffset + 8, effective.value("Width").toInt());
                number(add, valueOffset + 12, effective.value("Height").toInt());
                changes.append(add);
            }
            auto &properties = current[element.id];
            for (const auto &property : config.properties) {
                const bool integer = integerProperty(property.type);
                if (!integer && property.type != data_str && property.type != data_list) continue;
                auto value = effective.value(property.name);
                auto bytes = integer ? packet(SetInt, intPacketSize) : packet(SetString, stringPacketSize);
                field(bytes, 4, property.name);
                number(bytes, idOffset, element.id);
                if (integer) number(bytes, valueOffset, value.toInt());
                else {
                    if (value.size() >= 2 && value.startsWith(u'"') && value.endsWith(u'"')) value = value.sliced(1, value.size() - 2);
                    QStringList lines;
                    if (property.type == data_list && decodeSchemeLines(value, lines)) value = lines.join(u'\n');
                    field(bytes, valueOffset, value.toUtf8());
                }
                if (sent_.value(element.id).value(property.name) != bytes) changes.append(bytes);
                properties.insert(property.name, bytes);
            }
        };
        addOrUpdate(layer.elements.at(host));
        for (const auto &element : layer.elements) if (element.id != hostId_) addOrUpdate(element);
        for (auto it = sent_.cbegin(); it != sent_.cend(); ++it)
            if (!current.contains(it.key())) changes.append(idPacket(Delete, it.key()));
        sent_.swap(current);
        if (initializing) changes.append(packet(End));
        const auto selected = editor_.selectionIds();
        if (selected != selection_) {
            changes.append(idPacket(Select, 0));
            for (const auto id : selected) if (sent_.contains(id)) changes.append(idPacket(Select, id));
            selection_ = selected;
        }
        if (peer_->bytesToWrite() + changes.size() > 4 * 1024 * 1024)
            end(formText("The external form editor stopped reading updates."));
        else if (!changes.isEmpty()) peer_->write(changes);
    }

    void receive() {
        while (!closed_ && peer_->bytesAvailable() >= 4) {
            const auto command = qFromLittleEndian<qint32>(peer_->peek(4).constData());
            const auto size = command == SetInt ? intPacketSize : command == Select || command == Delete ? idPacketSize : 0;
            if (!size) {
                end(formText("Invalid command from the external form editor."));
                return;
            }
            if (peer_->bytesAvailable() < size) return;
            const auto bytes = peer_->read(size);
            if (!editor_.hasEditableForm() || editor_.diagramDirty_ || editor_.currentLayerIndex() != layer_) continue;
            const auto id = qFromLittleEndian<qint32>(bytes.constData() + (command == SetInt ? idOffset : 4));
            auto selected = editor_.selectionIds();
            if (command == Select) {
                if (id == 0) selected.clear();
                else if (sent_.contains(id)) selected.insert(id);
                selection_ = selected;
                editor_.selectIds(selected);
                continue;
            }
            if (!sent_.contains(id)) continue;
            const auto &elements = editor_.diagram_.layers.at(layer_).elements;
            const auto element = std::find_if(elements.cbegin(), elements.cend(), [&](const auto &item) { return item.id == id; });
            if (element == elements.cend() || element->value("@Freeze") == "1") continue;
            if (command == SetInt) {
                const auto name = bytes.mid(4, 65);
                const auto nul = name.indexOf('\0');
                if (nul < 0) continue;
                const auto key = name.left(nul);
                auto &properties = sent_[id];
                if (properties.value(key).size() != intPacketSize || properties.value(key) == bytes) continue;
                editor_.selectIds({id});
                const auto value = qFromLittleEndian<qint32>(bytes.constData() + valueOffset);
                if (editor_.changeSelectedProperty(QString::fromUtf8(key), QString::number(value))) properties[key] = bytes;
            } else if (!editor_.protectedElement(int(element - elements.cbegin()))) {
                editor_.selectIds({id});
                if (editor_.selectionIds() == QSet<int>{id} && editor_.editState().remove) {
                    editor_.deleteSelection();
                    sent_.remove(id);
                    selected.remove(id);
                }
            }
            editor_.selectIds(selected);
        }
    }

    SchemeEditor &editor_;
    const int layer_ = editor_.currentLayerIndex();
    QTcpServer server_;
    QTcpSocket *peer_ = nullptr;
    QProcess helper_;
    QMap<int, Properties> sent_;
    QSet<int> selection_;
    int hostId_ = 0;
    bool closed_ = false;
};

bool SchemeEditor::externalFormAvailable() const {
    return packName() == "delphi" && !helperPath().isEmpty();
}

void SchemeEditor::openExternalForm() {
    if (externalForm_ || !externalFormAvailable()) return;
    setFormView(true);
    if (!hasEditableForm()) {
        emit externalFormError(formText("This scheme has no editable form."));
        return;
    }
    externalForm_ = new ExternalFormEditor(*this);
    externalForm_->start(helperPath());
}
