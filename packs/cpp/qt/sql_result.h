#pragma once

#include <QList>
#include <QString>
#include <QVariant>

namespace HiasmSql {

enum Mode { Execute, Rows, Scalar };

struct Result {
    QVariantList columns;
    QList<QVariantList> rows;
    QList<int> columnTypes;
    QVariant lastId;
    qint64 affected = -1;
    QString error;
};

}
