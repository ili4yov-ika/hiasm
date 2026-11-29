#pragma once

#include <QImage>
#include <optional>

class QWidget;

bool imageProperty(int type);
QImage decodePropertyImage(const QString &value);
std::optional<QString> encodePropertyImage(const QImage &image, int type);
std::optional<QString> editPropertyImage(QWidget *parent, int type, bool icon, const QString &original);
