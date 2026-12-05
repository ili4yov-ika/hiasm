#pragma once

#include <QApplication>
#include <QClipboard>
#include <QCursor>
#include <QDrag>
#include <QIcon>
#include <QImage>
#include <QKeyEvent>
#include <QKeySequence>
#include <QMimeData>
#include <QPainter>
#include <QPointer>
#include <QSystemTrayIcon>
#include <QTimer>
#include <QToolTip>
#include <QVariant>
#include <QWidget>
#include <functional>

namespace HiasmControls {

inline QPoint unpackPoint(quint32 value) {
    return {qint16(value & 0xffffu), qint16(value >> 16)};
}

inline QImage image(const QImage &value) { return value; }
inline QImage image(const QPixmap &value) { return value.toImage(); }
inline QImage image(const QIcon &value) { return value.pixmap(32).toImage(); }
inline QImage image(const QString &value) { return QImage(value); }
inline QImage image(const char *value) { return image(QString::fromUtf8(value)); }
inline QImage image(const QVariant &value) {
    if (value.metaType().id() == QMetaType::QString) return image(value.toString());
    if (value.canConvert<QImage>()) return value.value<QImage>();
    return {};
}
template<class T> QImage image(const T &) { return {}; }

class MessageOptions final : public QObject {
public:
    using QObject::QObject;
    int type = 0, icon = 0, defaultButton = 0;
};

class Clipboard final : public QObject {
public:
    Clipboard(QObject *parent, bool sendText) : QObject(parent) {
        auto *clipboard = QApplication::clipboard();
        connect(clipboard, &QClipboard::dataChanged, this, [this, clipboard, sendText] {
            if (writing) return;
            const auto bitmap = clipboard->image();
            if (!bitmap.isNull()) {
                if (onBitmap) onBitmap(bitmap);
            } else if (onText && clipboard->mimeData() && clipboard->mimeData()->hasText()) {
                onText(sendText ? clipboard->text() : QString());
            }
        });
    }

    void setText(const QString &text) {
        writing = true;
        QApplication::clipboard()->setText(text);
        writing = false;
    }

    void paste(quintptr handle) {
        auto *widget = handle ? QWidget::find(WId(handle)) : QApplication::focusWidget();
        if (!widget) return;
        if (handle && widget->focusWidget()) widget = widget->focusWidget();
        const auto bindings = QKeySequence::keyBindings(QKeySequence::Paste);
        if (bindings.isEmpty()) return;
        const auto binding = bindings.constFirst()[0];
        QPointer<QWidget> target(widget);
        QKeyEvent press(QEvent::KeyPress, binding.key(), binding.keyboardModifiers());
        QApplication::sendEvent(target, &press);
        if (!target) return;
        QKeyEvent release(QEvent::KeyRelease, binding.key(), binding.keyboardModifiers());
        QApplication::sendEvent(target, &release);
    }

    std::function<void(const QString &)> onText;
    std::function<void(const QImage &)> onBitmap;

private:
    bool writing = false;
};

class DragSource final : public QObject {
public:
    explicit DragSource(QWidget *parent) : QObject(parent) {}
    Qt::DropActions actions;
    bool defaultCursor = true;
    std::function<void(int)> feedback, dropped, completed;

    void start(QMimeData *data) {
        if (!data->hasText() && !data->hasUrls()) {
            delete data;
            return;
        }
        if (!actions) {
            delete data;
            if (completed) completed(3);
            return;
        }
        auto *drag = new QDrag(parent());
        drag->setMimeData(data);
        if (!defaultCursor) {
            QPixmap marker(18, 18);
            marker.fill(Qt::transparent);
            QPainter painter(&marker);
            painter.setBrush(qApp->palette().color(QPalette::Highlight));
            painter.setPen(qApp->palette().color(QPalette::HighlightedText));
            painter.drawRect(1, 1, 12, 14);
            painter.drawLine(4, 5, 10, 5);
            painter.drawLine(4, 8, 10, 8);
            painter.end();
            for (auto action : {Qt::CopyAction, Qt::MoveAction, Qt::LinkAction})
                drag->setDragCursor(marker, action);
        }
        connect(drag, &QDrag::actionChanged, this, [this](Qt::DropAction action) {
            if (feedback) feedback(int(action));
        });
        const QPointer<DragSource> active(this);
        if (feedback) feedback(0);
        if (!active) return;
        const auto result = drag->exec(actions);
        if (!active) return;
        int code = 3;
        if (result == Qt::CopyAction) code = 0;
        else if (result == Qt::MoveAction) code = 1;
        else if (result == Qt::LinkAction) code = 2;
        if (code != 3 && dropped) dropped(code);
        if (active && completed) completed(code);
    }
};

class Balloon final : public QObject {
public:
    explicit Balloon(QWidget *widget) : QObject(widget), owner(widget) {}
    ~Balloon() override { if (visible) QToolTip::hideText(); }

    QString title;
    int icon = 0;
    bool tracking = false;

    void create(quintptr handle, const QString &value) {
        destroy();
        target = handle ? QWidget::find(WId(handle)) : owner.data();
        text = value;
        if (target && !tracking) {
            previous = target->toolTip();
            applied = contents();
            target->setToolTip(applied);
        }
    }

    void destroy() {
        if (target && !tracking && target->toolTip() == applied) target->setToolTip(previous);
        if (visible) QToolTip::hideText();
        visible = false;
        target.clear();
    }

    void show(bool enabled, QPoint point) {
        if (!target) return;
        if (enabled) QToolTip::showText(point, contents(), target);
        else QToolTip::hideText();
        visible = enabled;
    }

private:
    QString contents() const {
        const QStringList icons{{}, QStringLiteral("ℹ "), QStringLiteral("⚠ "), QStringLiteral("✖ ")};
        const auto heading = (icons.at(qBound(0, icon, 3)) + title).toHtmlEscaped();
        auto body = text.toHtmlEscaped().replace(u'\n', QStringLiteral("<br>"));
        return heading.isEmpty() ? body : QStringLiteral("<b>%1</b><br>%2").arg(heading, body);
    }

    QPointer<QWidget> owner, target;
    QString text, previous, applied;
    bool visible = false;
};

class IconGraph final : public QObject {
public:
    using QObject::QObject;
    int maximum = 100, sensitivity = 2, style = 0, orientation = 0, channels = 0;
    bool transparent = true, frame = true;
    QColor background, maskFill, graph, text, frameColor, low, middle, high;
    std::function<void(const QImage &)> onIcon, onBitmap;

    void plot(int channel, double value) {
        constexpr int size = 16;
        if (!qIsFinite(value)) return;
        value = qBound(0., value, double(qMax(1, maximum)));
        levels[channel] = value;
        samples.append(value);
        if (samples.size() > size) samples.removeFirst();
        QImage canvas(size, size, QImage::Format_ARGB32_Premultiplied);
        canvas.fill(Qt::transparent);
        QPainter painter(&canvas);
        const auto ratio = [this](double n) { return n < sensitivity ? 0. : n / qMax(1, maximum); };
        switch (style) {
        case 0:
        case 1: {
            painter.setPen(graph);
            QPoint previous;
            const int start = size - int(samples.size());
            for (qsizetype i = 0; i < samples.size(); ++i) {
                const int x = start + int(i), y = size - 1 - qRound((size - 2) * ratio(samples.at(i)));
                if (style == 0) painter.drawLine(x, size - 1, x, y);
                else if (i > 0) painter.drawLine(previous, QPoint(x, y));
                else painter.drawPoint(x, y);
                previous = {x, y};
            }
            break;
        }
        case 2: {
            painter.setPen(text);
            auto font = painter.font();
            font.setPixelSize(8);
            painter.setFont(font);
            painter.drawText(canvas.rect(), Qt::AlignCenter, QString::number(value, 'g', 2));
            break;
        }
        default: {
            const int count = channels == 1 ? 2 : 1;
            for (int i = 0; i < count; ++i) {
                QRect section = orientation == 0 ? QRect(i * size / count, 0, size / count, size)
                                                 : QRect(0, i * size / count, size, size / count);
                if (frame) {
                    painter.setPen(frameColor);
                    painter.drawRect(section.adjusted(0, 0, -1, -1));
                    section.adjust(1, 1, -1, -1);
                }
                const int length = orientation == 0 ? section.height() : section.width();
                for (int step = 0; step < qRound(length * ratio(levels[count == 1 ? channel : i])); ++step) {
                    const auto &color = step < length / 2 ? low : step < length * 11 / 14 ? middle : high;
                    if (orientation == 0)
                        painter.fillRect(section.left(), section.bottom() - step, section.width(), 1, color);
                    else
                        painter.fillRect(section.left() + step, section.top(), 1, section.height(), color);
                }
            }
        }
        }
        painter.end();
        if (onIcon) onIcon(transparent ? canvas : composite(canvas, background));
        if (onBitmap) onBitmap(composite(canvas, maskFill));
    }

    void setStyle(int value) { style = value; samples.clear(); }

    static QImage composite(const QImage &source, const QColor &fill) {
        QImage output(source.size(), QImage::Format_ARGB32_Premultiplied);
        output.fill(fill);
        QPainter painter(&output);
        painter.drawImage(0, 0, source);
        return output;
    }

private:
    double levels[2]{};
    QList<double> samples;
};

class IconAnimation final : public QObject {
public:
    explicit IconAnimation(QObject *parent) : QObject(parent) {
        timer.setSingleShot(true);
        connect(&timer, &QTimer::timeout, this, [this] { tick(); });
    }
    QList<QImage> frames;
    QList<int> indexes;
    int delay = 83, cycleDelay = 83, size = 16;
    bool circular = false;
    QColor mask, fill;
    std::function<void(const QImage &)> onIcon, onBitmap;
    std::function<void()> onEnd;

    void start(int value) {
        ++generation;
        timer.stop();
        current = value;
        stopAtEnd = false;
        running = true;
        tick();
    }

    void requestStop() { stopAtEnd = true; }
    void indexedFrame(int index) {
        if (!running && index >= 0 && index < indexes.size()) frame(indexes.at(index));
    }
    void directFrame(int index) {
        if (!running) frame(index);
    }

private:
    bool frame(int index) {
        if (index < 0 || index >= frames.size() || frames.at(index).isNull()) return false;
        const int edge = size < 16 ? 32 : qMin(size, 512);
        auto icon = frames.at(index).scaled(edge, edge, Qt::IgnoreAspectRatio, Qt::FastTransformation)
            .convertToFormat(QImage::Format_ARGB32);
        for (int y = 0; y < icon.height(); ++y) {
            auto *row = reinterpret_cast<QRgb *>(icon.scanLine(y));
            for (int x = 0; x < icon.width(); ++x)
                if ((row[x] & 0x00ffffff) == (mask.rgb() & 0x00ffffff)) row[x] = 0;
        }
        if (onIcon) onIcon(icon);
        if (onBitmap) onBitmap(IconGraph::composite(icon, fill));
        return true;
    }

    void tick() {
        if (current < 0 || current >= indexes.size()) { running = false; return; }
        const auto activeGeneration = generation;
        const bool valid = frame(indexes.at(current));
        if (activeGeneration != generation) return;
        if (!valid) { running = false; return; }
        ++current;
        if (current < indexes.size()) { timer.start(qMax(10, delay)); return; }
        current = 0;
        if (onEnd) onEnd();
        if (activeGeneration != generation) return;
        running = circular && !stopAtEnd;
        if (running) timer.start(qMax(10, cycleDelay));
    }

    QTimer timer;
    quint64 generation = 0;
    int current = 0;
    bool running = false, stopAtEnd = false;
};

class Tray final : public QSystemTrayIcon {
public:
    explicit Tray(QWidget *parent) : QSystemTrayIcon(parent), window(parent->window()) {
        setIcon(window->windowIcon().isNull() ? qApp->windowIcon() : window->windowIcon());
        window->installEventFilter(this);
        connect(this, &QSystemTrayIcon::activated, this, [this](ActivationReason reason) {
            lastPosition = QCursor::pos();
            if (reason == DoubleClick) {
                if (doubleClick) doubleClick(0);
                return;
            }
            if (reason != Trigger && reason != Context && reason != MiddleClick) return;
            const int button = reason == Trigger ? 0 : reason == Context ? 1 : 2;
            if (mouseUp) mouseUp(button);
            if (click) click(button);
        });
        connect(this, &QSystemTrayIcon::messageClicked, this, [this] {
            timeout.stop();
            if (messageClick) messageClick();
        });
        timeout.setSingleShot(true);
        connect(&timeout, &QTimer::timeout, this, [this] { if (messageTimeout) messageTimeout(); });
    }
    bool formHook = false, minimizeInTray = false, keepIcon = false;
    QPoint lastPosition;
    std::function<void(int)> click, doubleClick, mouseUp;
    std::function<void()> hidden, messageShow, messageTimeout, messageClick;

    void hideWindow() {
        if (!window || !isSystemTrayAvailable()) return;
        show();
        window->hide();
        if (hidden) hidden();
    }
    void restoreWindow() {
        if (!window) return;
        if (!keepIcon) hide();
        window->showNormal();
        window->raise();
        window->activateWindow();
    }
    void message(const QString &title, const QString &text, int icon) {
        if (!isVisible() || !supportsMessages()) return;
        constexpr int duration = 10000;
        showMessage(title, text, MessageIcon(qBound(0, icon, 3)), duration);
        timeout.start(duration);
        if (messageShow) messageShow();
    }

protected:
    bool eventFilter(QObject *, QEvent *event) override {
        if (event->type() == QEvent::Close && formHook && isSystemTrayAvailable()) {
            hideWindow();
            event->ignore();
            return true;
        }
        if (event->type() == QEvent::WindowStateChange && minimizeInTray && window && window->isMinimized() &&
            isSystemTrayAvailable())
            QTimer::singleShot(0, this, [this] { if (window && window->isMinimized()) hideWindow(); });
        if (event->type() == QEvent::WindowIconChange && window) setIcon(window->windowIcon());
        return false;
    }

private:
    QPointer<QWidget> window;
    QTimer timeout;
};

} // namespace HiasmControls
