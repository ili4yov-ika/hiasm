#pragma once

#include <QAbstractNativeEventFilter>
#include <QApplication>
#include <QLabel>
#include <QMetaMethod>
#include <QPointer>
#include <QStyleFactory>
#include <QTimer>
#include <QVariant>
#include <QVBoxLayout>
#include <functional>

#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shobjidl.h>
#endif

#ifdef HIASM_QT_ACTIVEX
#include <QAxWidget>
#endif

namespace HiasmControls {

inline void applyClassicStyle() {
    if (auto *style = QStyleFactory::create(QStringLiteral("Windows"))) qApp->setStyle(style);
}

class WindowLimits final : public QObject, private QAbstractNativeEventFilter {
public:
    explicit WindowLimits(QWidget *owner)
        : QObject(owner), window(owner->window()), originalMin(window->minimumSize()), originalMax(window->maximumSize()) {
#ifdef Q_OS_WIN
        qApp->installNativeEventFilter(this);
#endif
    }

    ~WindowLimits() override {
#ifdef Q_OS_WIN
        qApp->removeNativeEventFilter(this);
#endif
    }

    bool enabled = false, usePosition = false;
    int left = 0, top = 0, minWidth = 0, minHeight = 0, maxWidth = 0, maxHeight = 0;

    void apply() {
        if (!window) return;
        const auto limit = [this](int value, int fallback) { return enabled && value > 0 ? value : fallback; };
        const QSize min(limit(minWidth, originalMin.width()), limit(minHeight, originalMin.height()));
        const QSize max(limit(maxWidth, originalMax.width()), limit(maxHeight, originalMax.height()));
        window->setMaximumSize(QSize(QWIDGETSIZE_MAX, QWIDGETSIZE_MAX));
        window->setMinimumSize(min);
        window->setMaximumSize(max.expandedTo(min));
    }

private:
    bool nativeEventFilter(const QByteArray &type, void *message, qintptr *) override {
#ifdef Q_OS_WIN
        if (type != "windows_generic_MSG" || !enabled || !window) return false;
        const auto *event = static_cast<MSG *>(message);
        if (event->message != WM_GETMINMAXINFO || event->hwnd != reinterpret_cast<HWND>(window->internalWinId()))
            return false;
        auto *limits = reinterpret_cast<MINMAXINFO *>(event->lParam);
        const auto at = usePosition ? window->pos() : QPoint(left, top);
        const auto scale = window->devicePixelRatioF();
        limits->ptMaxPosition = {qRound(at.x() * scale), qRound(at.y() * scale)};
#else
        Q_UNUSED(type);
        Q_UNUSED(message);
#endif
        return false;
    }

    QPointer<QWidget> window;
    QSize originalMin, originalMax;
};

class TaskProgress final : public QObject, private QAbstractNativeEventFilter {
public:
    enum State { Hidden, Indeterminate, Normal, Error, Paused };

    explicit TaskProgress(QWidget *owner) : QObject(owner), window(owner->window()) {
#ifdef Q_OS_WIN
        const auto apartment = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        ownsApartment = SUCCEEDED(apartment);
        if (SUCCEEDED(CoCreateInstance(CLSID_TaskbarList, nullptr, CLSCTX_INPROC_SERVER,
                                       IID_ITaskbarList3, reinterpret_cast<void **>(&taskbar)))) {
            if (FAILED(taskbar->HrInit())) {
                taskbar->Release();
                taskbar = nullptr;
            }
        }
        if (taskbar) {
            taskbarCreated = RegisterWindowMessageW(L"TaskbarButtonCreated");
            qApp->installNativeEventFilter(this);
        }
#endif
    }

    ~TaskProgress() override {
#ifdef Q_OS_WIN
        if (taskbar) {
            qApp->removeNativeEventFilter(this);
            taskbar->Release();
        }
        if (ownsApartment) CoUninitialize();
#endif
    }

    void setMaximum(int value) {
        maximum = qMax(1, value);
        current = qMin(current, maximum);
        apply();
    }
    void setPosition(int value) { current = qBound(0, value, maximum); apply(); }
    void setState(State value) { state = value; apply(); }
    int position() const { return current; }

private:
    void apply() {
#ifdef Q_OS_WIN
        if (!taskbar || !window || !window->internalWinId()) return;
        const auto handle = reinterpret_cast<HWND>(window->internalWinId());
        const TBPFLAG states[]{TBPF_NOPROGRESS, TBPF_INDETERMINATE, TBPF_NORMAL, TBPF_ERROR, TBPF_PAUSED};
        taskbar->SetProgressState(handle, states[state]);
        if (state == Normal || state == Error || state == Paused)
            taskbar->SetProgressValue(handle, current, maximum);
#endif
    }

    bool nativeEventFilter(const QByteArray &type, void *message, qintptr *) override {
#ifdef Q_OS_WIN
        if (type == "windows_generic_MSG" && taskbarCreated && window) {
            const auto *event = static_cast<MSG *>(message);
            if (event->message == taskbarCreated && event->hwnd == reinterpret_cast<HWND>(window->internalWinId()))
                apply();
        }
#else
        Q_UNUSED(type);
        Q_UNUSED(message);
#endif
        return false;
    }

    QPointer<QWidget> window;
    int maximum = 100, current = 0;
    State state = Hidden;
#ifdef Q_OS_WIN
    ITaskbarList3 *taskbar = nullptr;
    UINT taskbarCreated = 0;
    bool ownsApartment = false;
#endif
};

class ActiveControl final : public QWidget {
public:
    explicit ActiveControl(QWidget *owner) : QWidget(owner), layout(new QVBoxLayout(this)) {
        layout->setContentsMargins(0, 0, 0, 0);
    }
    std::function<void(const QString &)> onError;
    std::function<void(const QVariant &)> onValue;
    std::function<void(const QVariantList &)> onEvent;

    void load(const QString &identifier) {
        if (identifier.isEmpty()) return;
#ifdef HIASM_QT_ACTIVEX
        control = new QAxWidget(this);
        if (control->setControl(identifier)) {
            layout->addWidget(control);
            setFocusProxy(control);
            connect(control, &QAxWidget::exception, this, [this](int code, const QString &, const QString &description, const QString &) {
                report(description.isEmpty() ? QStringLiteral("ActiveX error %1").arg(code) : description);
            });
            connect(control, &QAxWidget::signal, this, [this](const QString &name, int argc, void *argv) {
                if (!onEvent) return;
                const auto *args = static_cast<const VARIANTARG *>(argv);
                QVariantList values{name.section(u'(', 0, 0)};
                for (int i = argc - 1; i >= 0; --i) values.append(eventValue(args[i]));
                onEvent(values);
            });
            return;
        }
        delete control;
        control = nullptr;
        const QString error = QStringLiteral("Cannot load ActiveX control %1").arg(identifier);
#else
        const QString error = QStringLiteral("ActiveX support is unavailable for %1").arg(identifier);
#endif
        auto *label = new QLabel(error, this);
        label->setWordWrap(true);
        layout->addWidget(label);
        QTimer::singleShot(0, this, [this, error] { report(error); });
    }

    void execute(QVariantList args) {
        const auto name = args.isEmpty() ? QString() : args.takeFirst().toString();
#ifdef HIASM_QT_ACTIVEX
        if (control && !name.isEmpty()) {
            const auto needle = name.toLatin1();
            const auto *meta = control->metaObject();
            for (int i = QAxWidget::staticMetaObject.methodCount(); i < meta->methodCount(); ++i) {
                const auto method = meta->method(i);
                if (method.methodType() == QMetaMethod::Slot && method.name().compare(needle, Qt::CaseInsensitive) == 0 &&
                    method.parameterCount() == args.size()) {
                    control->dynamicCall(method.methodSignature().constData(), args);
                    return;
                }
            }
        }
#endif
        report(QStringLiteral("ActiveX method unavailable: %1").arg(name));
    }

    void read(const QString &name) {
#ifdef HIASM_QT_ACTIVEX
        if (control) {
            const auto value = control->property(name.toLatin1().constData());
            if (value.isValid()) {
                if (onValue) onValue(value);
                return;
            }
        }
#endif
        report(QStringLiteral("ActiveX property unavailable: %1").arg(name));
    }

    void write(const QVariantList &args) {
        const auto name = args.value(0).toString();
#ifdef HIASM_QT_ACTIVEX
        if (control && args.size() > 1 && control->metaObject()->indexOfProperty(name.toLatin1().constData()) >= 0 &&
            control->setProperty(name.toLatin1().constData(), args.at(1))) return;
#endif
        report(QStringLiteral("Cannot update ActiveX property: %1").arg(name));
    }

private:
    void report(const QString &error) { if (onError) onError(error); }
    QVBoxLayout *layout;
#ifdef HIASM_QT_ACTIVEX
    static QVariant eventValue(const VARIANTARG &arg) {
        switch (arg.vt) {
        case VT_BOOL: return arg.boolVal != VARIANT_FALSE;
        case VT_I2: return int(arg.iVal);
        case VT_UI2: return uint(arg.uiVal);
        case VT_I4: return int(arg.lVal);
        case VT_UI4: return uint(arg.ulVal);
        case VT_I8: return qlonglong(arg.llVal);
        case VT_UI8: return qulonglong(arg.ullVal);
        case VT_R4: return double(arg.fltVal);
        case VT_R8: return arg.dblVal;
        case VT_BSTR: return QString::fromWCharArray(arg.bstrVal, SysStringLen(arg.bstrVal));
        default: return {};
        }
    }
    QAxWidget *control = nullptr;
#endif
};

inline QVariantList tuple(const QVariantList &value) { return value; }
inline QVariantList tuple(const QString &value) { return {value}; }
inline QVariantList tuple(const char *value) { return {QString::fromUtf8(value)}; }
template<class T> QVariantList tuple(const T &value) { return {QVariant::fromValue(value)}; }

} // namespace HiasmControls
