#pragma once

#include <QIcon>
#include <QGuiApplication>
#include <QSettings>
#include "../../packs/cpp/qt/widget_theme_colors.h"

inline QString studioLogoPath() {
    if (!qobject_cast<QGuiApplication *>(QCoreApplication::instance())) return QStringLiteral(":/hiasm/logo.svg");
    static const auto path = [] {
        const auto svg = QStringLiteral(":/hiasm/logo.svg");
        return QIcon(svg).pixmap(32, 32).isNull() ? QStringLiteral(":/hiasm/logo.png") : svg;
    }();
    return path;
}

inline QIcon studioSettingsIcon() {
    const QIcon svg(QStringLiteral(":/hiasm/actions/settings.svg"));
    return svg.pixmap(20, 20).isNull() ? QIcon(QStringLiteral(":/hiasm/actions/settings.png")) : svg;
}

using HiasmColors::themePalette;

inline QColor preferenceColor(const QSettings &settings, const QString &key, const QColor &fallback = {}) {
    const auto color = QColor::fromString(settings.value(key).toString());
    return color.isValid() ? color : fallback;
}
