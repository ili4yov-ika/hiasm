#pragma once

#include "sql_result.h"
#include <QDateTime>
#include <QObject>
#include <algorithm>
#include <utility>
#include <vector>

#ifdef Q_OS_WIN
#pragma push_macro("interface")
#include <qt_windows.h>
#include <objbase.h>
#include <oleauto.h>
#pragma pop_macro("interface")

namespace HiasmSql {

class AutomationValue final {
public:
    AutomationValue() { VariantInit(&value); }
    explicit AutomationValue(const QString &text) : AutomationValue() {
        value.vt = VT_BSTR;
        value.bstrVal = SysAllocStringLen(reinterpret_cast<const OLECHAR *>(text.utf16()), UINT(text.size()));
    }
    explicit AutomationValue(long number) : AutomationValue() {
        value.vt = VT_I4;
        value.lVal = number;
    }
    AutomationValue(AutomationValue &&other) noexcept : value(other.value) { VariantInit(&other.value); }
    AutomationValue(const AutomationValue &) = delete;
    AutomationValue &operator=(const AutomationValue &) = delete;
    ~AutomationValue() { VariantClear(&value); }

    IDispatch *object() const { return value.vt == VT_DISPATCH ? value.pdispVal : nullptr; }

    QVariant toVariant() const {
        switch (value.vt) {
        case VT_EMPTY: case VT_NULL: return {};
        case VT_BOOL: return value.boolVal != VARIANT_FALSE;
        case VT_I1: return int(value.cVal);
        case VT_UI1: return uint(value.bVal);
        case VT_I2: return int(value.iVal);
        case VT_UI2: return uint(value.uiVal);
        case VT_I4: return qlonglong(value.lVal);
        case VT_UI4: return qulonglong(value.ulVal);
        case VT_I8: return qlonglong(value.llVal);
        case VT_UI8: return qulonglong(value.ullVal);
        case VT_R4: return double(value.fltVal);
        case VT_R8: return value.dblVal;
        case VT_BSTR: return QString::fromWCharArray(value.bstrVal, SysStringLen(value.bstrVal));
        case VT_DATE: {
            SYSTEMTIME date{};
            if (!VariantTimeToSystemTime(value.date, &date)) return {};
            return QDateTime(QDate(date.wYear, date.wMonth, date.wDay),
                             QTime(date.wHour, date.wMinute, date.wSecond, date.wMilliseconds));
        }
        case VT_ARRAY | VT_UI1:
            return bytes();
        default: {
            AutomationValue text;
            if (FAILED(VariantChangeType(&text.value, const_cast<VARIANT *>(&value), 0, VT_BSTR))) return {};
            return text.toVariant();
        }
        }
    }

    VARIANT value;

private:
    QByteArray bytes() const {
        auto *array = value.parray;
        long first = 0, last = -1;
        if (!array || SafeArrayGetDim(array) != 1 || FAILED(SafeArrayGetLBound(array, 1, &first)) ||
            FAILED(SafeArrayGetUBound(array, 1, &last)) || last < first) return {};
        void *data = nullptr;
        if (FAILED(SafeArrayAccessData(array, &data))) return {};
        const QByteArray result(static_cast<const char *>(data), qsizetype(last) - first + 1);
        SafeArrayUnaccessData(array);
        return result;
    }
};

inline AutomationValue adoCall(IDispatch *object, const wchar_t *method, QString &error,
                               WORD flags = DISPATCH_METHOD,
                               std::initializer_list<const AutomationValue *> values = {}) {
    AutomationValue result;
    if (!object || !error.isEmpty()) return result;
    DISPID id = 0;
    auto *name = const_cast<LPOLESTR>(method);
    auto code = object->GetIDsOfNames(IID_NULL, &name, 1, LOCALE_USER_DEFAULT, &id);
    EXCEPINFO info{};
    if (SUCCEEDED(code)) {
        std::vector<VARIANTARG> args;
        args.reserve(values.size());
        for (auto *argument : values) args.push_back(argument->value);
        std::reverse(args.begin(), args.end());
        DISPPARAMS parameters{args.data(), nullptr, UINT(args.size()), 0};
        code = object->Invoke(id, IID_NULL, LOCALE_USER_DEFAULT, flags, &parameters, &result.value, &info, nullptr);
        if (info.pfnDeferredFillIn) info.pfnDeferredFillIn(&info);
    }
    if (FAILED(code)) {
        error = QString::fromWCharArray(info.bstrDescription, SysStringLen(info.bstrDescription));
        if (error.isEmpty()) error = QObject::tr("OLE DB %1 failed (0x%2)")
            .arg(QString::fromWCharArray(method), QString::number(quint32(code), 16));
    }
    SysFreeString(info.bstrSource);
    SysFreeString(info.bstrDescription);
    SysFreeString(info.bstrHelpFile);
    return result;
}

class OleConnection final {
public:
    OleConnection() = default;
    OleConnection(const OleConnection &) = delete;
    ~OleConnection() {
        if (connection_) {
            if (opened_) {
                QString ignored;
                adoCall(connection_, L"Close", ignored);
            }
            connection_->Release();
        }
        if (initialized_) CoUninitialize();
    }

    bool open(const QString &connectionString, QString &error) {
        const auto init = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        initialized_ = SUCCEEDED(init);
        if (!initialized_ && init != RPC_E_CHANGED_MODE) {
            error = QObject::tr("Cannot initialize COM (0x%1)").arg(QString::number(quint32(init), 16));
            return false;
        }
        CLSID type{};
        auto code = CLSIDFromProgID(L"ADODB.Connection", &type);
        if (SUCCEEDED(code))
            code = CoCreateInstance(type, nullptr, CLSCTX_INPROC_SERVER, IID_IDispatch,
                                    reinterpret_cast<void **>(&connection_));
        if (FAILED(code)) {
            error = QObject::tr("Windows ADO is unavailable (0x%1)").arg(QString::number(quint32(code), 16));
            return false;
        }
        const AutomationValue source(connectionString), empty(QString{}), options(-1L);
        adoCall(connection_, L"Open", error, DISPATCH_METHOD, {&source, &empty, &empty, &options});
        opened_ = error.isEmpty();
        return opened_;
    }

    Result query(const QString &statement, Mode mode) const {
        Result result;
        AutomationValue affected, byReference;
        byReference.value.vt = VT_VARIANT | VT_BYREF;
        byReference.value.pvarVal = &affected.value;
        // adCmdText = 1, adExecuteNoRecords = 128.
        const AutomationValue text(statement), options(mode == Execute ? 129L : 1L);
        const auto recordset = adoCall(connection_, L"Execute", result.error, DISPATCH_METHOD,
                                       {&text, &byReference, &options});
        if (const auto count = affected.toVariant(); count.isValid()) result.affected = count.toLongLong();
        if (mode == Execute || !result.error.isEmpty()) return result;

        auto *records = recordset.object();
        if (!records) {
            result.error = QObject::tr("OLE DB did not return a result set");
            return result;
        }
        const auto state = adoCall(records, L"State", result.error, DISPATCH_PROPERTYGET).toVariant().toInt();
        if (!(state & 1)) return result;

        const auto collection = adoCall(records, L"Fields", result.error, DISPATCH_PROPERTYGET);
        const auto count = adoCall(collection.object(), L"Count", result.error, DISPATCH_PROPERTYGET).toVariant().toInt();
        std::vector<AutomationValue> fields;
        fields.reserve(qMax(0, count));
        for (int i = 0; i < count && result.error.isEmpty(); ++i) {
            const AutomationValue index{long(i)};
            auto field = adoCall(collection.object(), L"Item", result.error, DISPATCH_PROPERTYGET, {&index});
            result.columns.append(adoCall(field.object(), L"Name", result.error, DISPATCH_PROPERTYGET).toVariant());
            fields.push_back(std::move(field));
        }

        while (result.error.isEmpty() && !fields.empty()) {
            const auto atEnd = adoCall(records, L"EOF", result.error, DISPATCH_PROPERTYGET).toVariant().toBool();
            if (atEnd || !result.error.isEmpty()) break;
            QVariantList row;
            row.reserve(count);
            for (const auto &field : fields)
                row.append(adoCall(field.object(), L"Value", result.error, DISPATCH_PROPERTYGET).toVariant());
            if (!result.error.isEmpty()) break;
            result.rows.append(std::move(row));
            if (mode == Scalar) break;
            adoCall(records, L"MoveNext", result.error);
        }
        QString ignored;
        adoCall(records, L"Close", ignored);
        return result;
    }

private:
    IDispatch *connection_ = nullptr;
    bool initialized_ = false, opened_ = false;
};

}
#endif
