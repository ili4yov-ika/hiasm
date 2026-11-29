#pragma once

#include <QApplication>
#include <QColor>
#include <QHash>
#include <QPalette>
#include <QStyleHints>
#include <QWidget>

namespace HiasmColors {

inline constexpr auto darkSuffix = ".Dark";

inline bool darkPalette(const QPalette &palette) {
    return palette.color(QPalette::Window).lightness() < 128;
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

inline QString themedValue(const char *light, const char *dark) {
    const auto palette = QApplication::palette();
    const auto scheme = QGuiApplication::styleHints()->colorScheme();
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
