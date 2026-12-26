#pragma once

#include <QCoreApplication>
#include <QDebug>
#include <QDir>
#include <QDomDocument>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLibraryInfo>
#include <QLocale>
#include <QReadWriteLock>
#include <QSaveFile>
#include <QSet>
#include <QTranslator>
#include <memory>

namespace HiasmLinguist {

inline QString filePath(const QString &name) {
    return QDir(QCoreApplication::applicationDirPath()).filePath(name);
}

inline QString tsPath(const QString &name) {
    auto path = filePath(name);
    if (QFileInfo(path).suffix().isEmpty()) path += QStringLiteral(".ts");
    return path;
}

inline QString readTs(const QString &path, QDomDocument &document) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) return file.errorString();
    const auto parsed = document.setContent(&file, QDomDocument::ParseOption::PreserveSpacingOnlyNodes);
    if (!parsed) return QStringLiteral("%1 (line %2)").arg(parsed.errorMessage).arg(parsed.errorLine);
    if (document.documentElement().tagName() != "TS") return QStringLiteral("This is not a Qt TS catalog.");
    return {};
}

inline QString tsText(const QDomElement &element) {
    QString text;
    for (auto node = element.firstChild(); !node.isNull(); node = node.nextSibling()) {
        if (node.isText() || node.isCDATASection()) text += node.nodeValue();
        else if (node.toElement().tagName() == "byte") {
            auto value = node.toElement().attribute("value");
            const bool hex = value.startsWith(u'x');
            if (hex) value.remove(0, 1);
            bool valid = false;
            const auto code = value.toUInt(&valid, hex ? 16 : 10);
            if (valid && code <= 0xffff) text += QChar(ushort(code));
        }
    }
    return text;
}

inline QDomElement appendText(QDomElement parent, const QString &tag, const QString &text) {
    auto document = parent.ownerDocument();
    auto node = document.createElement(tag);
    parent.appendChild(node);
    qsizetype start = 0;
    for (qsizetype i = 0; i < text.size(); ++i) {
        const auto ch = text.at(i).unicode();
        if ((ch >= 32 && ch < 0xfffe) || ch == 9 || ch == 10 || ch == 13) continue;
        if (i > start) node.appendChild(document.createTextNode(text.mid(start, i - start)));
        auto byte = document.createElement("byte");
        byte.setAttribute("value", QStringLiteral("x") + QString::number(ch, 16));
        node.appendChild(byte);
        start = i + 1;
    }
    if (start < text.size()) node.appendChild(document.createTextNode(text.mid(start)));
    return node;
}

inline QString exportTs(const QString &name, QString language, QString sourceLanguage,
                        const QJsonArray &messages) {
    if (name.trimmed().isEmpty()) return QStringLiteral("Choose the output TS file.");
    if (messages.isEmpty()) return QStringLiteral("The scheme contains no translatable text.");
    if (language.isEmpty()) {
        const QLocale locale;
        language = locale.language() == QLocale::English || locale.language() == QLocale::C
            ? QStringLiteral("ru") : locale.name();
    }
    if (sourceLanguage.isEmpty()) sourceLanguage = QStringLiteral("en");
    const auto path = tsPath(name);
    if (QFileInfo(path).suffix().compare(QStringLiteral("ts"), Qt::CaseInsensitive) != 0)
        return QStringLiteral("The output file must have the .ts extension.");
    const bool update = QFileInfo::exists(path);
    QDomDocument document("TS");
    if (update) {
        const auto error = readTs(path, document);
        if (!error.isEmpty()) return error;
    } else {
        document.appendChild(document.createProcessingInstruction("xml", "version=\"1.0\" encoding=\"UTF-8\""));
        auto root = document.createElement("TS");
        root.setAttribute("version", "2.1");
        document.appendChild(root);
    }
    auto root = document.documentElement();
    if (!root.attribute("language").isEmpty() && root.attribute("language") != language)
        return QStringLiteral("The existing TS file is for a different language (%1).").arg(root.attribute("language"));
    root.setAttribute("language", language);
    if (root.attribute("sourcelanguage").isEmpty()) root.setAttribute("sourcelanguage", sourceLanguage);

    QHash<QString, QDomElement> contexts;
    QHash<QString, QSet<QPair<QString, QString>>> keys;
    for (auto context = root.firstChildElement("context"); !context.isNull(); context = context.nextSiblingElement("context")) {
        const auto contextName = tsText(context.firstChildElement("name"));
        contexts.insert(contextName, context);
        for (auto msg = context.firstChildElement("message"); !msg.isNull(); msg = msg.nextSiblingElement("message"))
            keys[contextName].insert({tsText(msg.firstChildElement("source")), tsText(msg.firstChildElement("comment"))});
    }
    for (const auto &item : messages) {
        const auto message = item.toObject();
        const auto contextName = message.value("context").toString();
        const auto source = message.value("source").toString();
        const auto comment = message.value("comment").toString();
        auto &seen = keys[contextName];
        if (seen.contains({source, comment})) continue;
        seen.insert({source, comment});
        auto &context = contexts[contextName];
        if (context.isNull()) {
            context = document.createElement("context");
            root.appendChild(context);
            appendText(context, "name", contextName);
        }
        auto msg = document.createElement("message");
        context.appendChild(msg);
        const bool plural = message.value("plural").toBool();
        if (plural) msg.setAttribute("numerus", "yes");
        appendText(msg, "source", source);
        if (!comment.isEmpty()) appendText(msg, "comment", comment);
        auto translation = document.createElement("translation");
        msg.appendChild(translation);
        const auto russian = message.value("ru").toString();
        if (!plural && (language == "ru" || language.startsWith("ru_") || language.startsWith("ru-")) &&
            sourceLanguage == "en" && !russian.isEmpty()) {
            msg.removeChild(translation);
            appendText(msg, "translation", russian);
            continue;
        }
        translation.setAttribute("type", "unfinished");
        if (plural) translation.appendChild(document.createElement("numerusform"));
    }
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly)) return file.errorString();
    const auto bytes = document.toByteArray(update ? -1 : 2);
    if (file.write(bytes) != bytes.size() || !file.commit()) return file.errorString();
    return {};
}

class Catalog : public QTranslator {
public:
    QString load(const QString &name) {
        const auto path = name.trimmed();
        if (path.isEmpty()) {
            for (const auto &directory : {QStringLiteral("../locale"), QStringLiteral("locale")}) {
                const auto resolved = HiasmLinguist::filePath(directory);
                if (!QFileInfo(resolved).isDir()) continue;
                const auto error = loadDirectory(resolved);
                if (error.isEmpty()) return {};
            }
            return QStringLiteral("No translation for %1 in %2.").arg(QLocale().name(), HiasmLinguist::filePath("../locale"));
        }
        const auto resolved = HiasmLinguist::filePath(path);
        return QFileInfo(resolved).isDir() ? loadDirectory(resolved) : loadFile(resolved);
    }

    QString importTs(const QString &name) {
        if (QFileInfo(name.trimmed()).suffix().compare("ts", Qt::CaseInsensitive) != 0)
            return QStringLiteral("Choose a .ts catalog.");
        return loadFile(HiasmLinguist::filePath(name.trimmed()));
    }

    void clear() { replace({}, {}, {}); }
    QString language() const { const QReadLocker locker(&lock_); return language_; }

    bool isEmpty() const override {
        const QReadLocker locker(&lock_);
        return !qm_ && ts_.isEmpty();
    }

    QString translate(const char *context, const char *source, const char *comment, int count) const override {
        return lookup(QString::fromUtf8(context), QString::fromUtf8(source), QString::fromUtf8(comment), count);
    }

    QString lookup(const QString &context, const QString &source, const QString &comment = {}, int count = -1) const {
        const QReadLocker locker(&lock_);
        if (qm_) {
            const auto contextUtf8 = context.toUtf8(), sourceUtf8 = source.toUtf8(), commentUtf8 = comment.toUtf8();
            return qm_->translate(contextUtf8.constData(), sourceUtf8.constData(),
                                  comment.isEmpty() ? nullptr : commentUtf8.constData(), count);
        }
        return ts_.value(context).value(source).value(comment);
    }

    QString text(const QString &context, const QString &source, const QString &comment, int count) const {
        auto result = lookup(context, source, comment, count);
        if (result.isNull()) result = source;
        if (count >= 0) {
            result.replace(QStringLiteral("%Ln"), QLocale().toString(count));
            result.replace(QStringLiteral("%n"), QString::number(count));
        }
        return result;
    }

private:
    using Table = QHash<QString, QHash<QString, QHash<QString, QString>>>;

    QString loadDirectory(const QString &path) {
        const QDir root(path);
        auto languages = QLocale().uiLanguages();
        languages.prepend(QLocale().name());
        QSet<QString> searched;
        for (auto language : languages) {
            language.replace(u'-', u'_');
            while (!language.isEmpty() && !searched.contains(language)) {
                searched.insert(language);
                for (const auto *extension : {"qm", "ts"}) {
                    const auto suffix = language + u'.' + QString::fromLatin1(extension);
                    auto candidates = root.entryList({suffix, "*_" + suffix, "*." + suffix}, QDir::Files, QDir::Name);
                    const auto preferred = QCoreApplication::applicationName() + u'_' + suffix;
                    if (candidates.removeOne(preferred)) candidates.prepend(preferred);
                    for (const auto &file : candidates) {
                        if (file.startsWith("qtbase_") || file.startsWith("qt_")) continue;
                        return loadFile(root.filePath(file));
                    }
                }
                const auto separator = language.lastIndexOf(u'_');
                language = separator < 0 ? QString() : language.left(separator);
            }
        }
        return QStringLiteral("No translation for %1 in %2.").arg(QLocale().name(), path);
    }

    void replace(QString language, Table table, std::unique_ptr<QTranslator> compiled, const QString &directory = {}) {
        if (qtBase_) QCoreApplication::removeTranslator(qtBase_.get());
        QCoreApplication::removeTranslator(this);
        qtBase_.reset();
        if (!language.isEmpty()) {
            auto base = std::make_unique<QTranslator>();
            const QLocale locale(language);
            if ((!directory.isEmpty() && base->load(locale, "qtbase", "_", directory)) ||
                base->load(locale, "qtbase", "_", QLibraryInfo::path(QLibraryInfo::TranslationsPath))) {
                QCoreApplication::installTranslator(base.get());
                qtBase_ = std::move(base);
            }
        }
        {
            const QWriteLocker locker(&lock_);
            language_ = std::move(language);
            ts_ = std::move(table);
            qm_ = std::move(compiled);
        }
        if (!isEmpty()) QCoreApplication::installTranslator(this);
    }

    QString loadFile(const QString &path) {
        const QFileInfo file(path);
        if (!file.isFile()) return QStringLiteral("Catalog not found: %1").arg(path);
        const auto extension = file.suffix().toLower();
        if (extension == "qm") {
            auto next = std::make_unique<QTranslator>();
            if (!next->load(path)) return QStringLiteral("Cannot load the QM catalog.");
            const auto language = next->language();
            replace(language, {}, std::move(next), file.absolutePath());
            return {};
        }
        if (extension != "ts") return QStringLiteral("Choose a TS or QM catalog.");
        QDomDocument document;
        const auto error = readTs(path, document);
        if (!error.isEmpty()) return error;
        const auto root = document.documentElement();
        Table next;
        for (auto context = root.firstChildElement("context"); !context.isNull(); context = context.nextSiblingElement("context")) {
            const auto contextName = tsText(context.firstChildElement("name"));
            for (auto msg = context.firstChildElement("message"); !msg.isNull(); msg = msg.nextSiblingElement("message")) {
                const auto translation = msg.firstChildElement("translation");
                if (translation.isNull() || translation.hasAttribute("type") || msg.attribute("numerus") == "yes") continue;
                const auto variant = translation.firstChildElement("lengthvariant");
                const auto translated = tsText(variant.isNull() ? translation : variant);
                if (!translated.isEmpty())
                    next[contextName][tsText(msg.firstChildElement("source"))].insert(
                        tsText(msg.firstChildElement("comment")), translated);
            }
        }
        replace(root.attribute("language"), std::move(next), {}, file.absolutePath());
        return {};
    }

    mutable QReadWriteLock lock_;
    Table ts_;
    std::unique_ptr<QTranslator> qm_;
    std::unique_ptr<QTranslator> qtBase_;
    QString language_;
};

inline Catalog &catalog() {
    static Catalog instance;
    return instance;
}

inline void loadAtStartup(const QByteArray &list) {
    const auto files = QJsonDocument::fromJson(list).array();
    for (const auto &file : files) {
        const auto name = file.isObject() ? QDir::current().absoluteFilePath(file.toObject().value("schemePath").toString())
                                          : file.toString();
        const auto error = catalog().load(name);
        if (!error.isEmpty() && !name.isEmpty()) qWarning().noquote() << name << error;
    }
}

} // namespace HiasmLinguist
