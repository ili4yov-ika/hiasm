#pragma once

#include <QList>
#include <QPointF>
#include <QSize>
#include <QString>
#include <optional>

struct SchemeTextSpan {
    qsizetype start;
    qsizetype length;
};

struct SchemeLinkHint {
    QPoint offset;
    QSize size;
    QString property;
    SchemeTextSpan line;
};

struct SchemeElement {
    QString name;
    int id;
    QPointF position;
    SchemeTextSpan xText;
    SchemeTextSpan yText;
    QList<QPair<QString, QString>> properties;
    QList<SchemeTextSpan> propertyValues;
    int child = -1;
    qsizetype bodyEnd = 0;
    SchemeTextSpan declaration{};
    QStringList explicitPorts;
    QList<SchemeTextSpan> explicitPortLines;
    QList<int> childLayers;
    SchemeTextSpan nameText{};
    SchemeTextSpan idText{};
    std::optional<int> linkOwner;
    SchemeTextSpan linkOwnerText{};
    SchemeTextSpan linkOwnerLine{};
    QList<SchemeLinkHint> hints;
    QStringList translatedProperties;
    QList<SchemeTextSpan> translationLines;

    int propertyIndex(const QString &name) const;
    QString value(const QString &name) const;
};

struct SchemeConnection {
    int source;
    int targetId;
    QString sourcePoint;
    QString targetPoint;
    QList<QPointF> bends;
    SchemeTextSpan line{};
    SchemeTextSpan targetText{};
    SchemeTextSpan bendText{};
};

struct SchemeLayer {
    QList<SchemeElement> elements;
    QList<SchemeConnection> connections;
    qsizetype insertionOffset = 0;
    qsizetype startOffset = 0;
};

struct SchemeDiagram {
    QList<SchemeLayer> layers;
    int errorLine = 0;
};

SchemeDiagram readSchemeDiagram(const QString &source, const QString &defaultPack = {});
bool isCoreAnnotation(const QString &name);
std::optional<QPair<int, QPoint>> lineBreakPrimary(const SchemeElement &element);
const SchemeElement *linkedOriginal(const SchemeLayer &layer, const SchemeElement &element);
QList<QPair<QString, QString>> linkedProperties(const SchemeElement &element, const SchemeElement &original);
QString formThemeValue(const SchemeDiagram &diagram, int layer, const SchemeElement &form);

struct SchemeWebWidgets {
    bool browser = false;
    bool flash = false;
    bool needsWebEngine() const { return browser || flash; }
};

SchemeWebWidgets schemeWebWidgets(const SchemeDiagram &diagram);
