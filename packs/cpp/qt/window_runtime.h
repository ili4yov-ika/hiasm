#pragma once

#include "widget_theme_colors.h"

#include <QImage>
#include <QPainter>
#include <QPainterPath>
#include <QPointer>
#include <QRegion>
#include <QScreen>
#include <QTimer>
#include <QVariantAnimation>
#include <QWindow>
#include <cmath>
#include <functional>

#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace HiasmWindows {

inline qint64 handle(QWidget *widget) {
    return widget ? qint64(widget->winId()) : 0;
}

inline QWidget *widget(qint64 id) {
    return id ? QWidget::find(WId(id)) : nullptr;
}

#ifdef Q_OS_WIN
inline HWND native(qint64 id) { return reinterpret_cast<HWND>(quintptr(id)); }
inline qint64 id(HWND window) { return qint64(reinterpret_cast<quintptr>(window)); }
#endif

inline QString caption(qint64 window) {
    if (const auto *w = widget(window)) return w->windowTitle();
#ifdef Q_OS_WIN
    wchar_t text[1024]{};
    return QString::fromWCharArray(text, GetWindowTextW(native(window), text, 1024));
#else
    return {};
#endif
}

inline QString className(qint64 window) {
#ifdef Q_OS_WIN
    wchar_t text[256]{};
    if (const auto length = GetClassNameW(native(window), text, 256))
        return QString::fromWCharArray(text, length);
#endif
    if (const auto *w = widget(window)) return QString::fromLatin1(w->metaObject()->className());
    return {};
}

inline bool visible(qint64 window) {
    if (const auto *w = widget(window)) return w->isVisible();
#ifdef Q_OS_WIN
    return IsWindowVisible(native(window));
#else
    return false;
#endif
}

inline bool enabled(qint64 window) {
    if (const auto *w = widget(window)) return w->isEnabled();
#ifdef Q_OS_WIN
    return IsWindowEnabled(native(window));
#else
    return false;
#endif
}

inline qint64 foreground() {
#ifdef Q_OS_WIN
    return id(GetForegroundWindow());
#else
    return handle(QApplication::activeWindow());
#endif
}

inline QList<qint64> enumerate(qint64 parent = 0) {
    QList<qint64> result;
#ifdef Q_OS_WIN
    if (QGuiApplication::platformName() == "windows") {
        const auto append = +[](HWND window, LPARAM data) -> BOOL {
            reinterpret_cast<QList<qint64> *>(data)->append(id(window));
            return TRUE;
        };
        if (parent) EnumChildWindows(native(parent), append, reinterpret_cast<LPARAM>(&result));
        else EnumWindows(append, reinterpret_cast<LPARAM>(&result));
        return result;
    }
#endif
    QWidgetList windows;
    if (!parent) windows = QApplication::topLevelWidgets();
    else if (auto *w = widget(parent)) windows = w->findChildren<QWidget *>();
    for (auto *w : windows) result.append(handle(w));
    return result;
}

struct Enumeration : QObject {
    using QObject::QObject;
    qint64 current = 0;
    bool busy = false, stopped = false;
};

inline qint64 find(const QString &type, const QString &title, int skip, qint64 parent = 0, qint64 after = 0) {
#ifdef Q_OS_WIN
    if (QGuiApplication::platformName() == "windows") {
        const auto cls = type.toStdWString();
        const auto text = title.toStdWString();
        return id(FindWindowExW(native(parent), native(after), skip == 2 ? nullptr : cls.c_str(),
                                skip == 1 ? nullptr : text.c_str()));
    }
#endif
    QList<qint64> windows;
    if (!parent) windows = enumerate();
    else if (auto *w = widget(parent))
        for (auto *child : w->findChildren<QWidget *>(Qt::FindDirectChildrenOnly)) windows.append(handle(child));
    bool ready = !after;
    for (auto window : windows) {
        if (ready && (skip == 2 || className(window).compare(type, Qt::CaseInsensitive) == 0) &&
            (skip == 1 || caption(window).compare(title, Qt::CaseInsensitive) == 0)) return window;
        ready |= window == after;
    }
    return 0;
}

inline QRect geometry(qint64 window, bool normal = false) {
    if (const auto *w = widget(window)) {
        if (normal && (w->isMinimized() || w->isMaximized()) && w->normalGeometry().isValid())
            return w->normalGeometry();
        return w->isWindow() ? w->frameGeometry() : QRect(w->mapToGlobal(QPoint()), w->size());
    }
#ifdef Q_OS_WIN
    RECT rect{};
    WINDOWPLACEMENT placement{};
    placement.length = sizeof(placement);
    if (normal && GetWindowPlacement(native(window), &placement)) rect = placement.rcNormalPosition;
    else if (!GetWindowRect(native(window), &rect)) return {};
    return {int(rect.left), int(rect.top), int(rect.right - rect.left), int(rect.bottom - rect.top)};
#else
    return {};
#endif
}

enum class Dimension { Left, Top, Width, Height };

inline int dimension(qint64 window, Dimension part) {
    const auto rect = geometry(window, part == Dimension::Left || part == Dimension::Top);
    switch (part) {
    case Dimension::Left: return rect.x();
    case Dimension::Top: return rect.y();
    case Dimension::Width: return rect.width();
    case Dimension::Height: return rect.height();
    }
    return 0;
}

inline void changeGeometry(qint64 window, Dimension part, int value) {
    const bool move = part == Dimension::Left || part == Dimension::Top;
    const auto rect = geometry(window, move);
    if (!rect.isValid()) return;
    const QPoint pos(part == Dimension::Left ? value : rect.x(), part == Dimension::Top ? value : rect.y());
    const QSize size(part == Dimension::Width ? qMax(0, value) : rect.width(),
                     part == Dimension::Height ? qMax(0, value) : rect.height());
    if (auto *w = widget(window)) {
        if (move) w->move(w->isWindow() ? pos : w->parentWidget()->mapFromGlobal(pos));
        else w->resize((size - (rect.size() - w->size())).expandedTo(QSize(0, 0)));
        return;
    }
#ifdef Q_OS_WIN
    auto placement = pos;
    if (move && (GetWindowLongPtrW(native(window), GWL_STYLE) & WS_CHILD)) {
        POINT point{pos.x(), pos.y()};
        ScreenToClient(GetParent(native(window)), &point);
        placement = QPoint(point.x, point.y);
    }
    SetWindowPos(native(window), nullptr, placement.x(), placement.y(), size.width(), size.height(),
                 SWP_NOZORDER | SWP_NOACTIVATE | (move ? SWP_NOSIZE : SWP_NOMOVE));
#endif
}

inline void startMove(qint64 window) {
    if (!window) return;
    if (auto *w = widget(window); w && w->window()->windowHandle() &&
        w->window()->windowHandle()->startSystemMove()) return;
#ifdef Q_OS_WIN
    ReleaseCapture();
    PostMessageW(native(window), WM_SYSCOMMAND, SC_MOVE | HTCAPTION, 0);
#endif
}

struct Info : QObject {
    using QObject::QObject;
    QString title, type, language;
    QRect frame;
    QPoint clientOrigin;
    QSize client{0, 0};
    QImage icon;
    qint64 window = 0, parentHandle = 0;
    qint64 threadId = 0, processId = 0, controlId = 0, context = 0;
    bool exists = false, shown = false, usable = false;
    int zoom = 0;

    ~Info() override { releaseContext(); }

    void releaseContext() {
#ifdef Q_OS_WIN
        if (context) ReleaseDC(native(window), reinterpret_cast<HDC>(quintptr(context)));
#endif
        context = 0;
    }

    void read(qint64 target, bool needsContext) {
        releaseContext();
        window = target;
        title = caption(target);
        type = className(target);
        frame = geometry(target);
        shown = visible(target);
        usable = enabled(target);
        client = QSize(0, 0);
        clientOrigin = {};
        icon = {};
        threadId = processId = controlId = parentHandle = zoom = 0;
        language.clear();
        auto *w = widget(target);
        exists = w;
        if (w) {
            client = w->size();
            zoom = w->isMinimized() ? 0 : w->isMaximized() ? 2 : 1;
            parentHandle = handle(w->parentWidget());
            icon = w->windowIcon().pixmap(32, 32).toImage();
        }
#ifdef Q_OS_WIN
        const auto hwnd = native(target);
        if (!IsWindow(hwnd)) return;
        exists = true;
        DWORD process = 0;
        threadId = GetWindowThreadProcessId(hwnd, &process);
        processId = process;
        controlId = GetDlgCtrlID(hwnd);
        parentHandle = id(GetParent(hwnd));
        wchar_t name[128]{};
        const auto keyboard = reinterpret_cast<quintptr>(GetKeyboardLayout(DWORD(threadId)));
        if (VerLanguageNameW(LOWORD(keyboard), name, 128)) language = QString::fromWCharArray(name);
        if (needsContext) context = qint64(reinterpret_cast<quintptr>(GetWindowDC(hwnd)));
        if (!w) {
            RECT area{};
            if (GetClientRect(hwnd, &area)) {
                client = QSize(area.right - area.left, area.bottom - area.top);
                clientOrigin = QPoint(area.left, area.top);
            }
            zoom = IsIconic(hwnd) ? 0 : IsZoomed(hwnd) ? 2 : 1;
            if (const auto hicon = reinterpret_cast<HICON>(GetClassLongPtrW(hwnd, GCLP_HICON)))
                icon = QImage::fromHICON(hicon);
        }
#else
        Q_UNUSED(needsContext);
#endif
    }
};

inline QString executable(qint64 window) {
    if (widget(window)) return QCoreApplication::applicationFilePath();
#ifdef Q_OS_WIN
    DWORD pid = 0;
    GetWindowThreadProcessId(native(window), &pid);
    const auto process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!process) return {};
    QString path(32768, Qt::Uninitialized);
    DWORD length = DWORD(path.size());
    const auto ok = QueryFullProcessImageNameW(process, 0, reinterpret_cast<wchar_t *>(path.data()), &length);
    CloseHandle(process);
    return ok ? path.left(length) : QString();
#else
    return {};
#endif
}

enum class Action {
    Visible, Topmost, Activate, Close, Quit, Caption, Enable, Minimize, Maximize, Restore,
    TransparentColor, Opacity, Redraw, Bottom
};

inline void act(qint64 window, Action action, qint64 value = 0, const QString &text = {}) {
    if (!window) return;
    if (auto *w = widget(window)) {
        switch (action) {
        case Action::Visible: w->setVisible(value); return;
        case Action::Activate: w->activateWindow(); return;
        case Action::Close: case Action::Quit: w->close(); return;
        case Action::Caption: w->setWindowTitle(text); return;
        case Action::Enable: w->setEnabled(value); return;
        case Action::Minimize: w->showMinimized(); return;
        case Action::Maximize: w->showMaximized(); return;
        case Action::Restore: w->showNormal(); return;
        case Action::Opacity: w->setWindowOpacity(qBound(qint64(0), value, qint64(255)) / 255.0); return;
        case Action::Redraw: w->update(); return;
#ifndef Q_OS_WIN
        case Action::Topmost: {
            const bool shown = w->isVisible();
            w->setWindowFlag(Qt::WindowStaysOnTopHint, value);
            if (shown) w->show();
            return;
        }
        case Action::Bottom: w->lower(); return;
#endif
        default: break;
        }
    }
#ifdef Q_OS_WIN
    const auto hwnd = native(window);
    const auto zorder = [&](HWND after) {
        SetWindowPos(hwnd, after, 0, 0, 0, 0, SWP_NOSIZE | SWP_NOMOVE | SWP_NOACTIVATE);
    };
    switch (action) {
    case Action::Visible: ShowWindow(hwnd, value ? SW_SHOW : SW_HIDE); break;
    case Action::Topmost: zorder(value ? HWND_TOPMOST : HWND_NOTOPMOST); break;
    case Action::Activate: SetForegroundWindow(hwnd); break;
    case Action::Close: PostMessageW(hwnd, WM_CLOSE, 0, 0); break;
    case Action::Quit: PostMessageW(hwnd, WM_QUIT, 0, 0); break;
    case Action::Caption: SetWindowTextW(hwnd, reinterpret_cast<LPCWSTR>(text.utf16())); break;
    case Action::Enable: EnableWindow(hwnd, value); break;
    case Action::Minimize: ShowWindow(hwnd, SW_MINIMIZE); break;
    case Action::Maximize: ShowWindow(hwnd, SW_MAXIMIZE); break;
    case Action::Restore: ShowWindow(hwnd, SW_RESTORE); break;
    case Action::TransparentColor: case Action::Opacity:
        SetWindowLongPtrW(hwnd, GWL_EXSTYLE, GetWindowLongPtrW(hwnd, GWL_EXSTYLE) | WS_EX_LAYERED);
        SetLayeredWindowAttributes(hwnd, COLORREF(value), BYTE(qBound(qint64(0), value, qint64(255))),
                                   action == Action::Opacity ? LWA_ALPHA : LWA_COLORKEY);
        break;
    case Action::Redraw: InvalidateRect(hwnd, nullptr, TRUE); break;
    case Action::Bottom: zorder(HWND_NOTOPMOST); zorder(HWND_BOTTOM); break;
    }
#endif
}

inline qint64 messageCode(const QString &name) {
    static const QHash<QString, qint64> codes{
        {"WM_NULL", 0}, {"WM_USER", 0x400}, {"WM_MOVE", 3}, {"WM_SIZE", 5}, {"WM_SETREDRAW", 11},
        {"WM_ACTIVATE", 6}, {"WM_CHILDACTIVATE", 34}, {"WM_CLOSE", 16}, {"WM_COMMAND", 273},
        {"CB_SELECTSTRING", 333}, {"WM_SETTEXT", 12}, {"WM_PAINT", 15}, {"WM_SETFONT", 48},
        {"WM_GETTEXT", 13}, {"WM_FONTCHANGE", 29}};
    return codes.value(name);
}

inline qint64 send(qint64 window, qint64 message, qint64 wParam, qint64 lParam) {
#ifdef Q_OS_WIN
    DWORD_PTR result = 0;
    return SendMessageTimeoutW(native(window), UINT(message), WPARAM(wParam), LPARAM(lParam),
                               SMTO_ABORTIFHUNG, 1000, &result) ? qint64(result) : 0;
#else
    if (message == 16 && widget(window)) return widget(window)->close();
    Q_UNUSED(wParam);
    Q_UNUSED(lParam);
    return 0;
#endif
}

enum class MenuItem { Close, Minimize, Maximize, SystemMenu };

inline void setMenu(qint64 window, MenuItem item, bool show) {
    if (!window) return;
#ifdef Q_OS_WIN
    const auto hwnd = native(window);
    if (item == MenuItem::Close) {
        if (const auto menu = GetSystemMenu(hwnd, FALSE)) {
            EnableMenuItem(menu, SC_CLOSE, MF_BYCOMMAND | (show ? MF_ENABLED : MF_GRAYED));
            DrawMenuBar(hwnd);
        }
        return;
    }
    const LONG_PTR flag = item == MenuItem::Minimize ? WS_MINIMIZEBOX :
                          item == MenuItem::Maximize ? WS_MAXIMIZEBOX : WS_SYSMENU;
    const auto style = GetWindowLongPtrW(hwnd, GWL_STYLE);
    SetWindowLongPtrW(hwnd, GWL_STYLE, show ? style | flag : style & ~flag);
    SetWindowPos(hwnd, nullptr, 0, 0, 0, 0, SWP_FRAMECHANGED | SWP_NOACTIVATE | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER);
#else
    if (auto *w = widget(window)) {
        const Qt::WindowType flag = item == MenuItem::Close ? Qt::WindowCloseButtonHint :
            item == MenuItem::Minimize ? Qt::WindowMinimizeButtonHint :
            item == MenuItem::Maximize ? Qt::WindowMaximizeButtonHint : Qt::WindowSystemMenuHint;
        const bool shown = w->isVisible();
        w->setWindowFlag(flag, show);
        if (shown) w->show();
    }
#endif
}

inline bool setParent(qint64 window, qint64 parent, qint64 &old) {
    old = 0;
    if (!window || window == parent) return false;
    auto *w = widget(window);
    if (auto *p = widget(parent); w && (p || !parent)) {
        if (p && w->isAncestorOf(p)) return false;
        old = handle(w->parentWidget());
        const bool shown = w->isVisible();
        w->setParent(p);
        if (shown) w->show();
        return true;
    }
#ifdef Q_OS_WIN
    SetLastError(ERROR_SUCCESS);
    auto previous = SetParent(native(window), native(parent));
    if (!previous && GetLastError() != ERROR_SUCCESS) return false;
    old = id(previous);
    return true;
#else
    return false;
#endif
}

inline QImage capture(qint64 window) {
    if (auto *w = widget(window)) return w->grab().toImage();
    if (auto *screen = QGuiApplication::primaryScreen()) return screen->grabWindow(WId(window)).toImage();
    return {};
}

inline QImage captureRegion(qint64 window, const QRegion &mask, const QColor &background) {
    const auto image = capture(window);
    const auto bounds = mask.boundingRect().intersected(image.rect());
    if (bounds.isEmpty()) return {};
    QImage result(bounds.size(), QImage::Format_ARGB32_Premultiplied);
    result.fill(background);
    QPainter painter(&result);
    painter.setClipRegion(mask.translated(-bounds.topLeft()));
    painter.drawImage(-bounds.topLeft(), image);
    return result;
}

class Animation final : public QObject {
public:
    using QObject::QObject;

    void play(qint64 window, int type, int speed, int step, bool clearMask, bool async, std::function<void(int)> done) {
        if (current_) {
            return;
        }
        const bool hide = type > 0 && type % 2 == 0;
        const int result = hide ? 1 : 0;
        const int duration = qBound(16, 255 - qBound(0, speed, 255), 255) * 25 / qBound(1, step, 25);
        auto *w = widget(window);
        if (!w || type == 0) {
            const auto finish = [window, type, duration, hide, result, done] {
#ifdef Q_OS_WIN
                if (type && !AnimateWindow(native(window), DWORD(duration), AW_CENTER | (hide ? AW_HIDE : 0)))
                    act(window, Action::Visible, !hide);
#endif
                done(result);
            };
            if (async) QTimer::singleShot(0, this, finish);
            else finish();
            return;
        }
        const QRegion previous = w->mask();
        auto *animation = new QVariantAnimation(this);
        current_ = animation;
        animation->setDuration(duration);
        animation->setStartValue(0.0);
        animation->setEndValue(1.0);
        const QPointer<QWidget> target(w);
        const auto update = [target, previous, type, hide](qreal phase) {
            if (!target) return;
            const auto area = target->rect();
            const qreal fraction = hide ? 1 - phase : phase;
            int width = qMax(1, qRound(area.width() * fraction));
            int height = qMax(1, qRound(area.height() * fraction));
            if (type == 7 || type == 8 || type == 9 || type == 10 || (type >= 11 && type <= 14)) width = area.width();
            if (type == 5 || type == 6) height = area.height();
            const int top = type == 11 || type == 12 ? 0 : type == 13 || type == 14 ?
                area.height() - height : (area.height() - height) / 2;
            const QRect rect((area.width() - width) / 2, top, width, height);
            QRegion mask(rect, type <= 2 ? QRegion::Ellipse : QRegion::Rectangle);
            if (type >= 15) {
                const auto center = QRectF(area).center();
                const qreal radius = std::hypot(area.width(), area.height()) / 2.0 + 1;
                const QRectF circle(center.x() - radius, center.y() - radius, 2 * radius, 2 * radius);
                QPainterPath sector;
                sector.moveTo(center);
                sector.arcTo(circle, 90, (type <= 16 ? -360 : 360) * fraction);
                sector.closeSubpath();
                mask = QRegion(sector.toFillPolygon().toPolygon()).intersected(area);
            }
            if (!previous.isEmpty()) mask &= previous;
            target->setMask(mask.isEmpty() ? QRegion(-1, -1, 1, 1) : mask);
        };
        update(0);
        if (!hide) w->show();
        connect(animation, &QVariantAnimation::valueChanged, this, [update](const QVariant &p) { update(p.toReal()); });
        connect(animation, &QVariantAnimation::finished, this, [this, target, previous, animation, clearMask, hide, result, done] {
            if (target) {
                if (hide) target->hide();
                if (clearMask || previous.isEmpty()) target->clearMask();
                else target->setMask(previous);
            }
            current_ = nullptr;
            animation->deleteLater();
            done(result);
        });
        animation->start();
    }

private:
    QVariantAnimation *current_ = nullptr;
};

}
