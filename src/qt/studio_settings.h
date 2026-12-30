#pragma once

#include <QSettings>

inline QSettings studioSettings() {
    return QSettings(QSettings::defaultFormat(), QSettings::UserScope, "HiAsm", "Studio");
}

inline constexpr char additionalPacksSetting[] = "integration/additionalPacksDirectory";
