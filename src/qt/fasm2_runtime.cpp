#include "../RTCG/fasm2_runtime_abi.h"
#include "../../packs/cpp/qt/linguist_translations.h"
#include "../../packs/cpp/qt/serial_ports.h"

#include <qt_windows.h>
#include <commdlg.h>

namespace {
using namespace Fasm2;

QString text(const wchar_t *value) {
    return value ? QString::fromWCharArray(value) : QString{};
}

wchar_t *ownedText(const QString &value) {
    auto *result = static_cast<wchar_t *>(LocalAlloc(LMEM_FIXED, (value.size() + 1) * sizeof(wchar_t)));
    if (result) {
        value.toWCharArray(result);
        result[value.size()] = 0;
    }
    return result;
}

void emitText(Event event, const QString &value) {
    if (event) event(reinterpret_cast<std::uintptr_t>(value.utf16()), Text, 0);
}

void emitInteger(Event event, qint64 value) {
    if (event) event(static_cast<std::uintptr_t>(value), Integer, 0);
}

class SerialPort final : public QObject {
public:
    SerialPort(SerialEvents events, int rate, int bits, int parity, int stop, int ending)
        : events(events), rate(rate), bits(bits), parity(parity), stop(stop), ending(ending) {
        port.writeComplete = [this](qint64 size) { emitInteger(this->events.written, size); };
        port.disconnected = [this] { emitInteger(this->events.closed, 1); };
        connect(&port, &QSerialPort::readyRead, this, [this] {
            const auto payload = port.readAll();
            const auto decoded = port.decodeText(payload);
            if (this->events.bytes)
                this->events.bytes(reinterpret_cast<std::uintptr_t>(payload.constData()), Bytes, payload.size());
            emitText(this->events.text, decoded);
        });
        connect(&port, &QSerialPort::errorOccurred, this, [this](QSerialPort::SerialPortError error) {
            if (opening || error == QSerialPort::NoError) return;
            const auto message = port.errorString();
            if (error == QSerialPort::ResourceError && port.isOpen()) port.close();
            emitText(this->events.error, message);
        });
    }

    void command(SerialCommand action, std::uintptr_t value, ValueKind kind, std::size_t size) {
        switch (action) {
        case Enumerate:
            emitText(events.ports, HiasmSerial::Port::portNames().join(QStringLiteral("\r\n")));
            return;
        case Toggle:
            if (port.isOpen()) { port.close(); return; }
            [[fallthrough]];
        case Open: {
            const auto name = text(reinterpret_cast<const wchar_t *>(value)).trimmed();
            opening = true;
            const bool connected = !name.isEmpty() && port.connectPort(name, rate, bits, parity, stop);
            opening = false;
            if (connected) emitText(events.opened, port.portName());
            else emitText(events.error, name.isEmpty() ? QStringLiteral("Choose a serial port.") : port.errorString());
            return;
        }
        case Close:
            port.close();
            return;
        case SendBytes:
            if (kind == Bytes) {
                port.transmit(QByteArray(reinterpret_cast<const char *>(value), qsizetype(size)));
                return;
            }
            [[fallthrough]];
        case SendText: {
            auto payload = (kind == Text ? text(reinterpret_cast<const wchar_t *>(value)) : QString()).toUtf8();
            if (action == SendText && ending == 1) payload += '\n';
            if (action == SendText && ending == 2) payload += "\r\n";
            port.transmit(payload);
            return;
        }
        }
    }

    HiasmSerial::Port port;

private:
    SerialEvents events;
    int rate, bits, parity, stop, ending;
    bool opening = false;
};
}

#define FASM_EXPORT extern "C" __declspec(dllexport)

FASM_EXPORT void FasmInit() {
    static int argc = 1;
    static char name[] = "HiAsm FASM2";
    static char *argv[] = {name, nullptr};
    static QCoreApplication application(argc, argv);
}

FASM_EXPORT void FasmProcessEvents() { QCoreApplication::processEvents(); }

FASM_EXPORT void FasmLoad(const wchar_t *path, Event loaded, Event failed) {
    const auto error = HiasmLinguist::catalog().load(text(path).trimmed());
    if (error.isEmpty()) emitText(loaded, HiasmLinguist::catalog().language());
    else emitText(failed, error);
}

FASM_EXPORT void FasmImportTs(const wchar_t *path, Event imported, Event failed) {
    const auto error = HiasmLinguist::catalog().importTs(text(path).trimmed());
    if (error.isEmpty()) emitText(imported, HiasmLinguist::catalog().language());
    else emitText(failed, error);
}

FASM_EXPORT const wchar_t *FasmPathArgument(std::uintptr_t value, ValueKind kind, const wchar_t *fallback) {
    const auto *path = reinterpret_cast<const wchar_t *>(value);
    return kind == Text && !text(path).trimmed().isEmpty() ? path : fallback;
}

FASM_EXPORT wchar_t *FasmResolveSchemePath(const wchar_t *path) {
    return ownedText(QDir::current().absoluteFilePath(text(path)));
}

FASM_EXPORT void FasmClear() { HiasmLinguist::catalog().clear(); }

FASM_EXPORT wchar_t *FasmLanguage() { return ownedText(HiasmLinguist::catalog().language()); }
FASM_EXPORT wchar_t *FasmLocale() { return ownedText(QLocale::system().name()); }

FASM_EXPORT void FasmExport(const wchar_t *path, const wchar_t *language, const wchar_t *sourceLanguage,
                            const wchar_t *json, Event exported, Event failed) {
    const auto file = text(path).trimmed();
    const auto messages = QJsonDocument::fromJson(text(json).toUtf8()).array();
    const auto error = HiasmLinguist::exportTs(file, text(language).trimmed(), text(sourceLanguage).trimmed(), messages);
    if (error.isEmpty()) emitText(exported, HiasmLinguist::tsPath(file));
    else emitText(failed, error);
}

FASM_EXPORT wchar_t *FasmTranslate(const wchar_t *context, const wchar_t *source, const wchar_t *comment, int count) {
    return ownedText(HiasmLinguist::catalog().text(text(context), text(source), text(comment), count));
}

FASM_EXPORT wchar_t *FasmTranslateUi(const wchar_t *source, int multiline) {
    auto key = text(source);
    if (multiline) key.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    auto translated = HiasmLinguist::catalog().text(QStringLiteral("HiAsmProject"), key, {}, -1);
    if (multiline) {
        translated.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
        translated.replace(QStringLiteral("\n"), QStringLiteral("\r\n"));
    }
    return ownedText(translated);
}

FASM_EXPORT wchar_t *FasmWindowText(HWND window) {
    QString value(GetWindowTextLengthW(window) + 1, Qt::Uninitialized);
    value.resize(GetWindowTextW(window, reinterpret_cast<wchar_t *>(value.data()), int(value.size())));
    return ownedText(value);
}

FASM_EXPORT void FasmComboItems(HWND window, const wchar_t *lines) {
    auto content = text(lines);
    content.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    SendMessageW(window, CB_RESETCONTENT, 0, 0);
    for (const auto &item : content.split(u'\n', Qt::SkipEmptyParts))
        SendMessageW(window, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(item.utf16()));
    if (SendMessageW(window, CB_GETCOUNT, 0, 0) > 0) SendMessageW(window, CB_SETCURSEL, 0, 0);
}

FASM_EXPORT void FasmWrite(std::uintptr_t value, ValueKind kind, std::size_t size) {
    auto line = kind == Integer ? QString::number(static_cast<qint64>(value)) :
                kind == Text ? text(reinterpret_cast<const wchar_t *>(value)) :
                kind == Bytes ? QString::fromUtf8(reinterpret_cast<const char *>(value), qsizetype(size)) : QString();
    line += QStringLiteral("\r\n");
    auto output = GetStdHandle(STD_OUTPUT_HANDLE);
    if (!output || output == INVALID_HANDLE_VALUE) {
        if (!AttachConsole(ATTACH_PARENT_PROCESS) && !AllocConsole()) return;
        output = GetStdHandle(STD_OUTPUT_HANDLE);
    }
    DWORD mode, written;
    if (GetConsoleMode(output, &mode))
        WriteConsoleW(output, line.utf16(), DWORD(line.size()), &written, nullptr);
    else {
        const auto bytes = line.toUtf8();
        WriteFile(output, bytes.constData(), DWORD(bytes.size()), &written, nullptr);
    }
}

FASM_EXPORT void FasmDialog(HWND parent, int save, const wchar_t *title, const wchar_t *pattern,
                            const wchar_t *initial, const wchar_t *directory, Event selected, Event cancelled) {
    auto filter = text(pattern);
    if (filter.startsWith(u'"') && filter.endsWith(u'"')) filter = filter.mid(1, filter.size() - 2);
    if (filter.isEmpty()) filter = QStringLiteral("All files||*.*");
    filter.replace(QStringLiteral("||"), QString(QChar(0)));
    filter.replace(QStringLiteral("\r\n"), QString(QChar(0)));
    filter.replace(u'|', QChar(0));
    auto fields = filter.split(QChar(0), Qt::SkipEmptyParts);
    auto &catalog = HiasmLinguist::catalog();
    const auto context = QStringLiteral("HiAsmProject");
    for (qsizetype i = 0; i + 1 < fields.size(); i += 2) {
        fields[i] = catalog.text(context, fields[i], {}, -1);
        fields[i + 1].replace(u' ', u';');
    }
    filter = fields.join(QChar(0)) + QChar(0);
    filter += QChar(0);
    const auto translatedTitle = catalog.text(context, text(title), {}, -1);
    const auto file = text(initial);
    std::wstring name(32768, 0);
    file.left(qsizetype(name.size()) - 1).toWCharArray(name.data());
    OPENFILENAMEW dialog{};
    dialog.lStructSize = sizeof(dialog);
    dialog.hwndOwner = parent;
    dialog.lpstrTitle = reinterpret_cast<const wchar_t *>(translatedTitle.utf16());
    dialog.lpstrFilter = reinterpret_cast<const wchar_t *>(filter.utf16());
    dialog.lpstrFile = name.data();
    dialog.lpstrInitialDir = directory;
    dialog.nMaxFile = DWORD(name.size());
    dialog.Flags = OFN_EXPLORER | OFN_NOCHANGEDIR | OFN_PATHMUSTEXIST |
                   (save ? OFN_OVERWRITEPROMPT : OFN_FILEMUSTEXIST);
    if (save ? GetSaveFileNameW(&dialog) : GetOpenFileNameW(&dialog))
        emitText(selected, text(name.c_str()));
    else if (cancelled)
        cancelled(0, Empty, 0);
}

FASM_EXPORT SerialPort *FasmSerialCreate(const SerialEvents *events, int rate, int bits, int parity, int stop, int ending) {
    auto *port = new SerialPort(*events, rate, bits, parity, stop, ending);
    port->setParent(QCoreApplication::instance());
    return port;
}

FASM_EXPORT void FasmSerialCommand(SerialPort *port, SerialCommand command, std::uintptr_t value,
                                   ValueKind kind, std::size_t size) {
    port->command(command, value, kind, size);
}

FASM_EXPORT int FasmSerialConnected(SerialPort *port) { return port->port.isOpen(); }
