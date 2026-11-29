#pragma once

#include <QString>
#include <optional>

class QWidget;

std::optional<QString> editArrayProperty(QWidget *parent, int itemType, const QString &value, bool legacyColors);
