#pragma once

#include <QApplication>
#include <QColor>
#include <QEvent>
#include <QHash>
#include <QPalette>
#include <QStyle>
#include <QStyleFactory>
#include <QStyleHints>
#include <QVariant>
#include <QWidget>

namespace HiasmColors {

inline constexpr auto darkSuffix = ".Dark";

enum class FormTheme { System, Light, Dark };

inline FormTheme formTheme(int value) {
    return value == 1 ? FormTheme::Light : value == 2 ? FormTheme::Dark : FormTheme::System;
}

inline Qt::ColorScheme colorScheme(FormTheme mode) {
    if (mode == FormTheme::Light) return Qt::ColorScheme::Light;
    if (mode == FormTheme::Dark) return Qt::ColorScheme::Dark;
    return Qt::ColorScheme::Unknown;
}

inline bool darkPalette(const QPalette &palette) {
    return palette.color(QPalette::Window).lightness() < 128;
}

inline QPalette themePalette(QPalette colors, bool dark, bool explicitLight = true) {
    if (dark) {
        const QColor text("#e6e8eb");
        colors.setColor(QPalette::Window, QColor("#282b30"));
        colors.setColor(QPalette::WindowText, text);
        colors.setColor(QPalette::Base, QColor("#1e2024"));
        colors.setColor(QPalette::AlternateBase, QColor("#30343a"));
        colors.setColor(QPalette::Text, text);
        colors.setColor(QPalette::Button, QColor("#373b42"));
        colors.setColor(QPalette::ButtonText, text);
        colors.setColor(QPalette::Mid, QColor("#747d89"));
        colors.setColor(QPalette::Light, QColor("#545b65"));
        colors.setColor(QPalette::Dark, QColor("#191b1e"));
        colors.setColor(QPalette::ToolTipBase, QColor("#31353b"));
        colors.setColor(QPalette::ToolTipText, text);
        colors.setColor(QPalette::Highlight, QColor("#305e96"));
        colors.setColor(QPalette::HighlightedText, Qt::white);
        colors.setColor(QPalette::Link, QColor("#86bbff"));
        colors.setColor(QPalette::PlaceholderText, QColor("#a1a8b3"));
        for (auto role : {QPalette::WindowText, QPalette::ButtonText, QPalette::Text})
            colors.setColor(QPalette::Disabled, role, QColor("#969da6"));
    } else if (explicitLight) {
        colors = QPalette(QColor("#242629"), QColor("#efefef"), Qt::white, QColor("#b8bcc2"),
                          QColor("#969ba2"), Qt::black, Qt::black, Qt::white, QColor("#f2f3f5"));
        colors.setColor(QPalette::Highlight, QColor("#305e96"));
        colors.setColor(QPalette::HighlightedText, Qt::white);
        colors.setColor(QPalette::AlternateBase, QColor("#f5f6f8"));
        colors.setColor(QPalette::ToolTipBase, QColor("#fffbdc"));
        colors.setColor(QPalette::ToolTipText, Qt::black);
        for (auto role : {QPalette::WindowText, QPalette::ButtonText, QPalette::Text})
            colors.setColor(QPalette::Disabled, role, QColor("#686d73"));
    }
    return colors;
}

class FormThemeStyle final : public QObject {
public:
    FormThemeStyle() : QObject(qApp), style_(QStyleFactory::create(QStringLiteral("Fusion"))) {
        if (style_) style_->setParent(this);
        qApp->installEventFilter(this);
    }

    void apply(QWidget &window, FormTheme mode) const {
        window.setProperty("hiasmFormTheme", int(mode));
        if (mode == FormTheme::System) return;
        if (style_) window.setStyle(style_);
        window.setPalette(themePalette(QApplication::palette(), mode == FormTheme::Dark));
    }

protected:
    bool eventFilter(QObject *object, QEvent *event) override {
        if (event->type() != QEvent::Polish) return false;
        auto *widget = qobject_cast<QWidget *>(object);
        if (!widget) return false;
        for (auto *parent = widget; parent; parent = parent->parentWidget()) {
            const auto mode = parent->property("hiasmFormTheme");
            if (!mode.isValid()) continue;
            if (formTheme(mode.toInt()) != FormTheme::System) {
                if (style_ && widget->style() == QApplication::style()) widget->setStyle(style_);
                if (widget != parent && widget->isWindow() && !widget->testAttribute(Qt::WA_SetPalette))
                    widget->setPalette(parent->palette());
            }
            break;
        }
        return false;
    }

private:
    QStyle *style_;
};

inline void applyFormTheme(QWidget &window, int value) {
    const auto mode = formTheme(value);
    if (mode == FormTheme::System) {
        window.setProperty("hiasmFormTheme", int(mode));
        return;
    }
    static const auto *style = new FormThemeStyle;
    style->apply(window, mode);
}

inline QColor resolve(QString value, const QPalette &palette) {
    value = value.trimmed().toLower();
    if (value.startsWith(u'"') && value.endsWith(u'"')) value = value.mid(1, value.size() - 2);
    if (value.startsWith(QStringLiteral("cl"))) {
        value.remove(0, 2);
        static const QHash<QString, QPalette::ColorRole> roles{
            {QStringLiteral("btnface"), QPalette::Button}, {QStringLiteral("btntext"), QPalette::ButtonText},
            {QStringLiteral("window"), QPalette::Base}, {QStringLiteral("windowtext"), QPalette::Text},
            {QStringLiteral("highlight"), QPalette::Highlight}, {QStringLiteral("highlighttext"), QPalette::HighlightedText},
            {QStringLiteral("btnshadow"), QPalette::Dark}, {QStringLiteral("btnhighlight"), QPalette::Light},
            {QStringLiteral("3ddkshadow"), QPalette::Shadow}, {QStringLiteral("infobk"), QPalette::ToolTipBase},
            {QStringLiteral("infotext"), QPalette::ToolTipText}, {QStringLiteral("menu"), QPalette::Window},
            {QStringLiteral("inactivecaption"), QPalette::Mid}
        };
        const auto role = roles.constFind(value);
        if (role != roles.cend()) return palette.color(role.value());
        if (value == QStringLiteral("lime")) return QColor(0, 255, 0);
        if (value == QStringLiteral("green")) return QColor(0, 128, 0);
        if (value == QStringLiteral("medgray")) return QColor(160, 160, 164);
        if (value == QStringLiteral("skyblue")) return QColor(166, 202, 240);
    }
    if (const auto named = QColor::fromString(value); named.isValid()) return named;
    bool ok = false;
    const quint32 bgr = value.startsWith(u'$') ? value.mid(1).toUInt(&ok, 16) :
        quint32(value.toLongLong(&ok));
    if (ok && bgr <= 0xffffff) return QColor(bgr & 255, (bgr >> 8) & 255, (bgr >> 16) & 255);
    if (ok && ((bgr & 0xffffff00u) == 0xff000000u || (bgr & 0xffffff00u) == 0x80000000u)) {
        using P = QPalette;
        static constexpr P::ColorRole windowsRoles[] = {
            P::Mid, P::Window, P::Highlight, P::Highlight, P::Window, P::Base,
            P::Dark, P::WindowText, P::Text, P::HighlightedText, P::Mid, P::Mid,
            P::Dark, P::Highlight, P::HighlightedText, P::Button, P::Dark, P::Text,
            P::ButtonText, P::HighlightedText, P::Light, P::Shadow, P::Midlight,
            P::ToolTipText, P::ToolTipBase
        };
        const unsigned index = bgr & 255u;
        if (index < sizeof(windowsRoles) / sizeof(windowsRoles[0])) {
            const auto group = index == 17 ? P::Disabled : (index == 3 || index == 11 || index == 19 ? P::Inactive : P::Active);
            return palette.color(group, windowsRoles[index]);
        }
    }
    return {};
}

inline QString themedValue(const char *light, const char *dark, int theme = 0) {
    auto palette = QApplication::palette();
    const auto mode = formTheme(theme);
    const auto scheme = mode == FormTheme::System ? QGuiApplication::styleHints()->colorScheme() : colorScheme(mode);
    if (mode != FormTheme::System) palette = themePalette(palette, mode == FormTheme::Dark);
    const bool useDark = scheme == Qt::ColorScheme::Dark ||
        (scheme == Qt::ColorScheme::Unknown && darkPalette(palette));
    const auto value = QString::fromUtf8(useDark ? dark : light);
    const auto color = resolve(value, palette);
    return color.isValid() ? color.name(color.alpha() == 255 ? QColor::HexRgb : QColor::HexArgb) : value;
}

inline void applyBackground(QWidget *widget, const QString &value) {
    auto palette = widget->palette();
    const auto color = resolve(value, palette);
    if (!color.isValid()) return;
    for (const auto role : {QPalette::Window, QPalette::Base, QPalette::Button}) palette.setColor(role, color);
    widget->setPalette(palette);
    if (widget->backgroundRole() == QPalette::Window) widget->setAutoFillBackground(true);
}

}
