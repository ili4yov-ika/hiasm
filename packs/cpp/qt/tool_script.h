#pragma once

#include <QHash>
#include <QJSEngine>
#include <QStringList>
#include <QVariant>
#include <functional>
#include <memory>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <activscp.h>
#include "tool_vbscript.h"
#endif

namespace HiasmTools {

class ScriptPorts : public QObject {
    Q_OBJECT
public:
    using QObject::QObject;
    QStringList events, inputs, works, variables;
    QHash<QString, std::function<void(QVariant)>> outputs;
    QHash<QString, std::function<QVariant()>> readers;

    static QString pointName(const QStringList &names, const QVariant &id) {
        const auto text = id.toString();
        for (const auto &name : names)
            if (name.compare(text, Qt::CaseInsensitive) == 0) return name;
        bool valid;
        const int index = text.toInt(&valid);
        return valid ? names.value(index) : QString();
    }

    Q_INVOKABLE void onEvent(const QVariant &id, const QVariant &data) {
        const auto output = outputs.value(pointName(events, id));
        if (output) output(data);
    }
    Q_INVOKABLE QVariant getData(const QVariant &id) {
        const auto reader = readers.value(pointName(inputs, id));
        return reader ? reader() : QVariant();
    }
};

class ToolScript : public ScriptPorts {
public:
    using ScriptPorts::ScriptPorts;

    void load(const QString &source) {
        error.clear();
        js.reset();
#ifdef _WIN32
        vb.reset();
#endif
        if (javascript) {
            auto engine = std::make_shared<QJSEngine>();
            QJSEngine::setObjectOwnership(this, QJSEngine::CppOwnership);
            auto global = engine->globalObject();
            global.setProperty(QStringLiteral("nativePorts"), engine->newQObject(this));
            global.setProperty(QStringLiteral("nativeEvents"), engine->toScriptValue(events));
            global.setProperty(QStringLiteral("nativeInputs"), engine->toScriptValue(inputs));
            engine->evaluate(QStringLiteral(R"JS(
                var sys = (function (ports, events, inputs) {
                    var api = {
                        onEvent: function (id, value) { ports.onEvent(id, value); },
                        GetData: function (id) { return ports.getData(id); }
                    };
                    api.getData = api.GetData;
                    for (var i = 0; i < events.length; ++i) (function (name) {
                        if (!(name in api)) api[name] = function (value) { api.onEvent(name, value); };
                    })(events[i]);
                    for (var i = 0; i < inputs.length; ++i) (function (name) {
                        if (!(name in api)) Object.defineProperty(api, name, {
                            get: function () { return api.GetData(name); }
                        });
                    })(inputs[i]);
                    return api;
                })(nativePorts, nativeEvents, nativeInputs);
                var onEvent = sys.onEvent;
                var GetData = sys.GetData;
            )JS"));
            js = engine;
            const auto result = engine->evaluate(source, QStringLiteral("HiAsm JScript"));
            if (result.isError() && js == engine) error = jsError(result);
            return;
        }
#ifdef _WIN32
        auto engine = std::make_shared<VBScriptEngine>(
            [this](const QVariant &id, const QVariant &data) { onEvent(id, data); },
            [this](const QVariant &id) { return getData(id); }, events, inputs);
        vb = engine;
        engine->load(source);
        if (vb == engine) error = engine->error;
#else
        error = QStringLiteral("VBScript requires the Windows Active Scripting engine");
#endif
    }

    QVariant invoke(const QString &name, const QVariant &data, bool read) {
        if (inlineHandler) return inlineHandler(name, data, read);
        if (read && name.compare(QStringLiteral("##Errors"), Qt::CaseInsensitive) == 0) return error;
        if (!read && name.compare(QStringLiteral("##SetScript"), Qt::CaseInsensitive) == 0) {
            load(data.toString());
            return {};
        }
        const QVariant id = useName ? QVariant(name) : QVariant((read ? variables : works).indexOf(name));
        const auto method = read ? QStringLiteral("GetVar") : QStringLiteral("doWork");
        if (auto engine = js) {
            auto handler = engine->globalObject().property(method);
            if (!handler.isCallable()) return {};
            const auto result = handler.call({engine->toScriptValue(data), engine->toScriptValue(id)});
            if (result.isError()) {
                if (js == engine) error = jsError(result);
                return {};
            }
            return result.toVariant();
        }
#ifdef _WIN32
        if (auto engine = vb) {
            const auto result = engine->invoke(method, data, id);
            if (vb == engine && !engine->error.isEmpty()) error = engine->error;
            return result;
        }
#endif
        return {};
    }

    std::function<QVariant(const QString &, const QVariant &, bool)> inlineHandler;
    bool javascript = false, useName = false;

private:
    static QString jsError(const QJSValue &result) {
        return QStringLiteral("%1: %2").arg(result.property(QStringLiteral("lineNumber")).toInt()).arg(result.toString());
    }
    QString error;
    std::shared_ptr<QJSEngine> js;
#ifdef _WIN32
    std::shared_ptr<VBScriptEngine> vb;
#endif
};

} // namespace HiasmTools
