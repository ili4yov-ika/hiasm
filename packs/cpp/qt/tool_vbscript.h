#pragma once

#include <QStringList>
#include <QVariant>
#include <functional>

namespace HiasmTools {

class VBScriptEngine {
    using Output = std::function<void(const QVariant &, const QVariant &)>;
    using Input = std::function<QVariant(const QVariant &)>;

    static QVariant fromOle(const VARIANT &value) {
        VARIANT scalar;
        VariantInit(&scalar);
        if (FAILED(VariantCopyInd(&scalar, const_cast<VARIANT *>(&value)))) return {};
        QVariant result;
        switch (scalar.vt) {
        case VT_EMPTY: case VT_NULL: break;
        case VT_BOOL: result = scalar.boolVal != VARIANT_FALSE; break;
        case VT_I2: result = scalar.iVal; break;
        case VT_I4: result = int(scalar.lVal); break;
        case VT_UI1: result = int(scalar.bVal); break;
        case VT_R4: result = scalar.fltVal; break;
        case VT_R8: case VT_DATE: result = scalar.dblVal; break;
        case VT_BSTR: result = QString::fromWCharArray(scalar.bstrVal, SysStringLen(scalar.bstrVal)); break;
        default: break;
        }
        VariantClear(&scalar);
        return result;
    }

    static VARIANT toOle(const QVariant &value) {
        VARIANT result;
        VariantInit(&result);
        switch (value.typeId()) {
        case QMetaType::UnknownType: break;
        case QMetaType::Bool:
            result.vt = VT_BOOL;
            result.boolVal = value.toBool() ? VARIANT_TRUE : VARIANT_FALSE;
            break;
        case QMetaType::Int:
            result.vt = VT_I4;
            result.lVal = value.toInt();
            break;
        case QMetaType::Double: case QMetaType::Float: case QMetaType::LongLong:
            result.vt = VT_R8;
            result.dblVal = value.toDouble();
            break;
        default: {
            const auto text = value.toString();
            result.vt = VT_BSTR;
            result.bstrVal = SysAllocStringLen(reinterpret_cast<const wchar_t *>(text.utf16()), UINT(text.size()));
        }
        }
        return result;
    }

    static void freeException(EXCEPINFO &info) {
        SysFreeString(info.bstrSource);
        SysFreeString(info.bstrDescription);
        SysFreeString(info.bstrHelpFile);
    }

    class Site final : public IActiveScriptSite, public IDispatch {
    public:
        Site(VBScriptEngine *owner, Output output, Input input, QStringList events, QStringList inputs)
            : owner(owner), output(std::move(output)), input(std::move(input)),
              events(std::move(events)), inputs(std::move(inputs)) {}

        HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void **object) override {
            if (!object) return E_POINTER;
            *object = nullptr;
            if (id == IID_IUnknown || id == IID_IActiveScriptSite) *object = static_cast<IActiveScriptSite *>(this);
            else if (id == IID_IDispatch) *object = static_cast<IDispatch *>(this);
            else return E_NOINTERFACE;
            AddRef();
            return S_OK;
        }
        ULONG STDMETHODCALLTYPE AddRef() override { return ++refs; }
        ULONG STDMETHODCALLTYPE Release() override {
            if (!--refs) { delete this; return 0; }
            return refs;
        }
        HRESULT STDMETHODCALLTYPE GetLCID(LCID *id) override { *id = LOCALE_USER_DEFAULT; return S_OK; }
        HRESULT STDMETHODCALLTYPE GetItemInfo(LPCOLESTR name, DWORD flags, IUnknown **object, ITypeInfo **type) override {
            if (object) *object = nullptr;
            if (type) *type = nullptr;
            if (QString::fromWCharArray(name).compare(QStringLiteral("sys"), Qt::CaseInsensitive) != 0)
                return TYPE_E_ELEMENTNOTFOUND;
            if ((flags & SCRIPTINFO_IUNKNOWN) && object) {
                *object = static_cast<IDispatch *>(this);
                AddRef();
            }
            // The object exposes its dispatch identifiers directly.
            return S_OK;
        }
        HRESULT STDMETHODCALLTYPE GetDocVersionString(BSTR *version) override {
            *version = SysAllocString(L"1");
            return *version ? S_OK : E_OUTOFMEMORY;
        }
        HRESULT STDMETHODCALLTYPE OnScriptTerminate(const VARIANT *, const EXCEPINFO *) override { return S_OK; }
        HRESULT STDMETHODCALLTYPE OnStateChange(SCRIPTSTATE) override { return S_OK; }
        HRESULT STDMETHODCALLTYPE OnEnterScript() override { return S_OK; }
        HRESULT STDMETHODCALLTYPE OnLeaveScript() override { return S_OK; }
        HRESULT STDMETHODCALLTYPE OnScriptError(IActiveScriptError *failure) override {
            EXCEPINFO info{};
            failure->GetExceptionInfo(&info);
            DWORD cookie = 0;
            ULONG line = 0;
            LONG column = 0;
            failure->GetSourcePosition(&cookie, &line, &column);
            const auto description = QString::fromWCharArray(info.bstrDescription, SysStringLen(info.bstrDescription));
            owner->error = QStringLiteral("%1:%2: %3").arg(line + 1).arg(column + 1).arg(description);
            freeException(info);
            return S_OK;
        }
        HRESULT STDMETHODCALLTYPE GetTypeInfoCount(UINT *count) override { *count = 0; return S_OK; }
        HRESULT STDMETHODCALLTYPE GetTypeInfo(UINT, LCID, ITypeInfo **) override { return DISP_E_BADINDEX; }
        HRESULT STDMETHODCALLTYPE GetIDsOfNames(REFIID, LPOLESTR *names, UINT count, LCID, DISPID *ids) override {
            if (count != 1) return DISP_E_UNKNOWNNAME;
            const QString name = QString::fromWCharArray(names[0]);
            if (name.compare(QStringLiteral("onEvent"), Qt::CaseInsensitive) == 0) ids[0] = 1;
            else if (name.compare(QStringLiteral("GetData"), Qt::CaseInsensitive) == 0) ids[0] = 2;
            else {
                for (qsizetype i = 0; i < events.size(); ++i)
                    if (events[i].compare(name, Qt::CaseInsensitive) == 0) {
                        ids[0] = DISPID(3 + i);
                        return S_OK;
                    }
                for (qsizetype i = 0; i < inputs.size(); ++i)
                    if (inputs[i].compare(name, Qt::CaseInsensitive) == 0) {
                        ids[0] = DISPID(3 + events.size() + i);
                        return S_OK;
                    }
                ids[0] = DISPID_UNKNOWN;
                return DISP_E_UNKNOWNNAME;
            }
            return S_OK;
        }
        HRESULT STDMETHODCALLTYPE Invoke(DISPID id, REFIID, LCID, WORD, DISPPARAMS *args,
                                        VARIANT *result, EXCEPINFO *, UINT *) override {
            auto at = [&](UINT index) {
                return index < args->cArgs ? fromOle(args->rgvarg[args->cArgs - index - 1]) : QVariant();
            };
            if (id == 1) output(at(0), at(1));
            else if (id == 2) { if (result) *result = toOle(input(at(0))); }
            else if (id >= 3 && id < 3 + events.size()) output(events[id - 3], at(0));
            else if (id >= 3 + events.size() && id < 3 + events.size() + inputs.size()) {
                if (result) *result = toOle(input(inputs[id - 3 - events.size()]));
            } else return DISP_E_MEMBERNOTFOUND;
            return S_OK;
        }

    private:
        VBScriptEngine *owner;
        Output output;
        Input input;
        QStringList events, inputs;
        ULONG refs = 1;
    };

public:
    VBScriptEngine(Output output, Input input, const QStringList &events, const QStringList &inputs)
        : site(new Site(this, std::move(output), std::move(input), events, inputs)) {}
    ~VBScriptEngine() {
        if (engine) {
            engine->Close();
            engine->Release();
        }
        site->Release();
        if (uninitialize) CoUninitialize();
    }

    void load(const QString &source) {
        const auto com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        uninitialize = SUCCEEDED(com);
        CLSID cls{};
        if ((!uninitialize && com != RPC_E_CHANGED_MODE) || FAILED(CLSIDFromProgID(L"VBScript", &cls)) ||
            FAILED(CoCreateInstance(cls, nullptr, CLSCTX_INPROC_SERVER, IID_IActiveScript,
                                    reinterpret_cast<void **>(&engine)))) {
            error = QStringLiteral("Windows VBScript engine unavailable");
            return;
        }
        IActiveScriptParse *parser = nullptr;
        if (FAILED(engine->SetScriptSite(site)) ||
            FAILED(engine->QueryInterface(__uuidof(IActiveScriptParse), reinterpret_cast<void **>(&parser)))) {
            error = QStringLiteral("Cannot initialize the Windows VBScript parser");
            return;
        }
        const auto script = QStringLiteral(
            "Sub onEvent(id, value)\nCall sys.onEvent(id, value)\nEnd Sub\n"
            "Function GetData(id)\nGetData = sys.GetData(id)\nEnd Function\n") + source;
        EXCEPINFO info{};
        if (FAILED(parser->InitNew()) || FAILED(engine->AddNamedItem(L"sys", SCRIPTITEM_ISVISIBLE)) ||
            FAILED(parser->ParseScriptText(reinterpret_cast<const wchar_t *>(script.utf16()), nullptr,
                                           nullptr, nullptr, 0, 0, SCRIPTTEXT_ISVISIBLE, nullptr, &info)) ||
            FAILED(engine->SetScriptState(SCRIPTSTATE_CONNECTED))) {
            if (error.isEmpty()) error = QStringLiteral("Cannot load VBScript");
        }
        freeException(info);
        parser->Release();
    }

    QVariant invoke(const QString &name, const QVariant &data, const QVariant &id) {
        IDispatch *dispatch = nullptr;
        if (!engine || !error.isEmpty() || FAILED(engine->GetScriptDispatch(nullptr, &dispatch)) || !dispatch) return {};
        auto *method = const_cast<wchar_t *>(reinterpret_cast<const wchar_t *>(name.utf16()));
        DISPID member;
        QVariant result;
        if (SUCCEEDED(dispatch->GetIDsOfNames(IID_NULL, &method, 1, LOCALE_USER_DEFAULT, &member))) {
            VARIANT arguments[] = {toOle(id), toOle(data)};
            DISPPARAMS parameters{arguments, nullptr, 2, 0};
            VARIANT response;
            VariantInit(&response);
            EXCEPINFO info{};
            if (SUCCEEDED(dispatch->Invoke(member, IID_NULL, LOCALE_USER_DEFAULT, DISPATCH_METHOD,
                                           &parameters, &response, &info, nullptr)))
                result = fromOle(response);
            freeException(info);
            VariantClear(&response);
            for (auto &item : arguments) VariantClear(&item);
        }
        dispatch->Release();
        return result;
    }

    QString error;

private:
    Site *site;
    IActiveScript *engine = nullptr;
    bool uninitialize = false;
};

} // namespace HiasmTools
