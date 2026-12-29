#pragma once

#include <QByteArray>
#include <QList>
#include <QIcon>
#include <QJsonObject>
#include <QString>
#include <optional>

class QCursor;
class QPalette;

struct ConfigProperty {
    QByteArray name;
    int type = 0;
    QByteArray initial;
    QList<QByteArray> choices;
    QByteArray description;
    QByteArray group;
    bool setter = false;
    bool primary = false;
};

struct ConfigPort {
    QByteArray name;
    int kind = 0;
    int type = 0;
    bool optional = false;
    QByteArray propertySuffix;
    QByteArray description;
};

struct ElementConfig {
    bool isSdkFrame() const { return className == "EditMulti" || className == "EditMultiEx" || className == "HCEditMulti" || className == "EditPoliMulti"; }
    bool createsSdkOnInsertion() const {
        return className == "MultiElement" || className == "MultiElementEx" || className == "HCMultiElement" ||
               className == "PoliMultiElement";
    }
    QByteArray sub;
    QByteArray editClass;
    QList<QPair<QByteArray, QByteArray>> editProperties;
    QByteArray className;
    QByteArray interfaces;
    QByteArray inherit;
    QByteArray version;
    QString description;
    bool custom = false;
    bool defined = false;
    QList<ConfigProperty> properties;
    QList<ConfigPort> ports;
    QString error;
};

ElementConfig elementConfig(const QString &packs, const QString &pack, const QString &element);
ElementConfig legacyElementConfig(const QString &packs, const QString &pack, const QString &element);
ElementConfig localizedElementConfig(const QString &packs, const QString &pack, const QString &element, const QString &language);
bool interfaceTextProperty(const QString &element, const ElementConfig &config, const QByteArray &property);

class PackagePalette {
public:
    PackagePalette(const QString &directory, const QString &language);
    QString text(const QString &category, const QString &key, const QString &fallback) const;

private:
    QJsonObject entries_;
    int languageIndex_;
};

QList<ConfigPort> elementPorts(const ElementConfig &config, const QList<QPair<QString,QString>> &properties);
struct SchemeDiagram;
struct SchemeElement;
QList<ConfigPort> schemeElementPorts(const QString &packs, const QString &pack, const SchemeDiagram &diagram, const SchemeElement &element);
bool decodeSchemeLines(const QString &source, QStringList &lines);
QString encodeSchemeLines(const QStringList &lines);
struct SchemeArrayItem {
    QString name;
    QString value;
};
std::optional<QList<SchemeArrayItem>> decodeSchemeArray(QStringView source);
QString encodeSchemeArray(const QList<SchemeArrayItem> &items);
QIcon elementIcon(const QString &packs, const QString &pack, const QString &name);
QCursor elementPlacementCursor(const QIcon &icon, const QPalette &palette);
QString editorPackRoot(const QString &pack);
QString editorPackageDatabase(const QString &pack);
