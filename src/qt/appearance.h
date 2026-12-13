#pragma once

#include <QIcon>
#include "../../packs/cpp/qt/widget_theme_colors.h"

inline QString studioLogoPath() {
    static const auto path = [] {
        const auto svg = QStringLiteral(":/hiasm/logo.svg");
        return QIcon(svg).pixmap(32, 32).isNull() ? QStringLiteral(":/hiasm/logo.png") : svg;
    }();
    return path;
}

using HiasmColors::themePalette;
