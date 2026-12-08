#pragma once

#include "package_utilities.h"
#include "sql_result.h"
#include "sql_ole.h"

#include <QBuffer>
#include <QDir>
#include <QFileInfo>
#include <QObject>
#include <QPointer>
#include <QRegularExpression>
#include <QSignalBlocker>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlField>
#include <QSqlQuery>
#include <QSqlRecord>
#include <QTableWidget>
#include <QUuid>
#include <QtEndian>
#include <functional>
#include <memory>
#include <utility>

namespace HiasmSql {

inline QString mysqlIdentifier(QString name) {
    return u'\x60' + name.replace(u'\x60', QStringLiteral("\x60\x60")) + u'\x60';
}

class Database final : public QObject {
public:
    using QObject::QObject;
    ~Database() override { close(); }

    bool open(const QString &file, const QString &driver = QStringLiteral("QSQLITE"),
              const QString &host = {}, const QString &user = {}, const QString &password = {}, int port = -1) {
        close();
        error.clear();
        if (!QSqlDatabase::isDriverAvailable(driver)) {
            error = tr("Qt SQL driver %1 is unavailable").arg(driver);
            return false;
        }
        name_ = QUuid::createUuid().toString(QUuid::WithoutBraces);
        db_ = QSqlDatabase::addDatabase(driver, name_);
        db_.setDatabaseName(file);
        if (!host.isEmpty()) db_.setHostName(host);
        if (port > 0) db_.setPort(port);
        db_.setUserName(user);
        db_.setPassword(password);
        if (db_.open()) return true;
        error = db_.lastError().text();
        close();
        return false;
    }

    bool openOle(const QString &connectionString) {
        close();
        error.clear();
#ifdef Q_OS_WIN
        auto connection = std::make_unique<OleConnection>();
        if (!connection->open(connectionString, error)) return false;
        ole_ = std::move(connection);
        ++generation_;
        return true;
#else
        Q_UNUSED(connectionString);
        error = tr("OLE DB requires Windows and a matching OLE DB provider");
        return false;
#endif
    }

    bool openMySql(const QString &host, int port, const QString &database, const QString &user,
                   const QString &password, const QString &odbcConnection) {
        if (!odbcConnection.isEmpty()) return open(odbcConnection, QStringLiteral("QODBC"), {}, user, password);
        return open(database, QStringLiteral("QMYSQL"), host, user, password, port);
    }

    bool openMssql(const QString &file, const QString &connectionString) {
        const auto connection = connectionString.trimmed();
        if (!connection.isEmpty()) {
            static const QRegularExpression provider(QStringLiteral("(?:^|;)\\s*Provider\\s*="),
                QRegularExpression::CaseInsensitiveOption);
            return provider.match(connection).hasMatch() ? openOle(connection) : open(connection, "QODBC");
        }
        const QFileInfo databaseFile(file);
        const auto format = databaseFile.suffix().toLower();
        if (!databaseFile.isFile() || (format != "mdb" && format != "accdb")) {
            close();
            error = tr("Select an Access file or set ConnectionString for the SQL Server driver");
            return false;
        }
        auto path = QDir::toNativeSeparators(databaseFile.absoluteFilePath()).replace(u'"', QStringLiteral("\"\""));
        const auto suffix = QStringLiteral(";Data Source=\"") + path + QStringLiteral("\";Persist Security Info=False;");
        if (openOle(QStringLiteral("Provider=Microsoft.ACE.OLEDB.12.0") + suffix)) return true;
        if (format == "mdb" && sizeof(void *) == 4)
            return openOle(QStringLiteral("Provider=Microsoft.Jet.OLEDB.4.0") + suffix);
        return false;
    }

    void close() {
#ifdef Q_OS_WIN
        if (ole_) {
            ole_.reset();
            ++generation_;
        }
#endif
        if (name_.isEmpty()) return;
        db_.close();
        db_ = {};
        QSqlDatabase::removeDatabase(name_);
        name_.clear();
        ++generation_;
    }

    bool isOpen() const {
#ifdef Q_OS_WIN
        if (ole_) return true;
#endif
        return db_.isOpen();
    }

    unsigned generation() const { return generation_; }

    Result run(const QString &statement, Mode mode, const QVariantList &bindings = {}) const;
    bool selectDatabase(const QString &database) {
        if (database.isEmpty()) {
            error = tr("Specify a database name");
            return false;
        }
        error = run(QStringLiteral("USE ") + mysqlIdentifier(database), Execute).error;
        return error.isEmpty();
    }

    bool setCharset(int index) {
        static const QStringList charsets{"utf8mb4", "ascii", "cp1251", "latin1", "ucs2", "utf8mb4"};
        // Keep the Qt driver's negotiated encoding for input and output.
        error = run(QStringLiteral("SET character_set_connection = '") + charsets.value(index, charsets.first()) + u'\'',
                    Execute).error;
        return error.isEmpty();
    }

    QString charset() const {
        const auto result = run(QStringLiteral("SELECT @@character_set_connection"), Scalar);
        return result.rows.value(0).value(0).toString();
    }

    QString error;

private:
    QString name_;
    QSqlDatabase db_;
    unsigned generation_ = 0;
#ifdef Q_OS_WIN
    std::unique_ptr<OleConnection> ole_;
#endif
};

inline int odbcFieldType(QMetaType type) {
    switch (type.id()) {
    case QMetaType::Bool: return -7;
    case QMetaType::SChar: case QMetaType::UChar: return -6;
    case QMetaType::Short: case QMetaType::UShort: return 5;
    case QMetaType::Int: case QMetaType::UInt: return 4;
    case QMetaType::LongLong: case QMetaType::ULongLong: return -5;
    case QMetaType::Float: return 7;
    case QMetaType::Double: return 8;
    case QMetaType::QByteArray: return -4;
    case QMetaType::QDate: return 91;
    case QMetaType::QTime: return 92;
    case QMetaType::QDateTime: return 93;
    default: return 12;
    }
}

inline Result Database::run(const QString &statement, Mode mode, const QVariantList &bindings) const {
    Result result;
    if (!isOpen()) {
        result.error = tr("Database is closed");
        return result;
    }
#ifdef Q_OS_WIN
    if (ole_) {
        if (bindings.isEmpty()) return ole_->query(statement, mode);
        result.error = tr("OLE DB does not support this parameter binding");
        return result;
    }
#endif
    QSqlQuery query(db_);
    query.setForwardOnly(true);
    bool ok;
    if (bindings.isEmpty()) {
        ok = query.exec(statement);
    } else {
        ok = query.prepare(statement);
        if (ok) {
            for (const auto &value : bindings) query.addBindValue(value);
            ok = query.exec();
        }
    }
    if (!ok) {
        result.error = query.lastError().text();
        return result;
    }
    result.affected = query.numRowsAffected();
    result.lastId = query.lastInsertId();
    if (mode != Execute) {
        const auto record = query.record();
        for (int i = 0; i < record.count(); ++i) {
            result.columns.append(record.fieldName(i));
            result.columnTypes.append(odbcFieldType(record.field(i).metaType()));
        }
        while (query.next()) {
            QVariantList row;
            row.reserve(record.count());
            for (int i = 0; i < record.count(); ++i) row.append(query.value(i));
            result.rows.append(std::move(row));
            if (mode == Scalar) break;
        }
        if (query.lastError().isValid()) result.error = query.lastError().text();
    }
    query.finish();
    if (!result.lastId.isValid() && db_.driverName() == "QSQLITE") {
        QSqlQuery id(db_);
        if (id.exec(QStringLiteral("SELECT last_insert_rowid()")) && id.next()) result.lastId = id.value(0);
    }
    return result;
}

inline Database *database(Database *db) { return db; }
inline Database *database(QObject *db) { return dynamic_cast<Database *>(db); }
inline Database *database(const QVariant &db) { return dynamic_cast<Database *>(db.value<QObject *>()); }
inline Database *database(const QVariantList &db) { return database(db.value(0)); }
template<class T> Database *database(const T &) { return nullptr; }

inline Result query(Database *db, const QString &statement, Mode mode, const QVariantList &bindings = {}) {
    if (db) return db->run(statement, mode, bindings);
    Result result;
    result.error = QObject::tr("Database is closed");
    return result;
}

inline QString textPayload(const QVariant &value, const QString &fallback) {
    if (value.metaType().id() == QMetaType::QString) return value.toString();
    if (value.metaType().id() == QMetaType::QByteArray) return QString::fromUtf8(value.toByteArray());
    return fallback;
}

struct QueryState final : QObject {
    using QObject::QObject;
    Result result;
};

struct Session final : QObject {
    using QObject::QObject;
    void assign(Database *source) {
        database = source;
        generation = source ? source->generation() : 0;
    }
    Database *connection() const {
        return database && database->generation() == generation ? database.data() : nullptr;
    }
    QPointer<Database> database;
    unsigned generation = 0;
};

inline Session *session(Session *value) { return value; }
inline Session *session(const QVariant &value) { return dynamic_cast<Session *>(value.value<QObject *>()); }
inline Session *session(const QVariantList &value) { return session(value.value(0)); }
template<class T> Session *session(const T &) { return nullptr; }

inline Database *fromSession(Session *session) { return session ? session->connection() : nullptr; }

inline std::shared_ptr<QIODevice> stream(const QByteArray &bytes) {
    auto result = std::make_shared<QBuffer>();
    result->setData(bytes);
    result->open(QIODevice::ReadOnly);
    return result;
}

inline QByteArray binaryField(const QVariant &value, int type) {
    if (value.isNull()) return {};
    QByteArray bytes;
    switch (type) {
    case -7: case -6:
        return QByteArray(1, char(value.toInt()));
    case 5:
        bytes.resize(2);
        qToLittleEndian(value.value<qint16>(), bytes.data());
        return bytes;
    case 4:
        bytes.resize(4);
        qToLittleEndian(value.toInt(), bytes.data());
        return bytes;
    case -5:
        bytes.resize(8);
        qToLittleEndian(value.toLongLong(), bytes.data());
        return bytes;
    default:
        return value.toByteArray();
    }
}

inline Result mysqlExec(Database *db, const QString &statement,
                        const std::function<QVariant(const QString &, int)> &blob) {
    // Match quoted text and comments before matching named BLOB parameters.
    static const QRegularExpression tokens(QStringLiteral(
        "'(?:''|\\\\.|[^'\\\\])*'|\"(?:\"\"|\\\\.|[^\"\\\\])*\"|"
        "\x60(?:\x60\x60|[^\x60])*\x60|/\\*[\\s\\S]*?\\*/|--(?=\\s|$)[^\\r\\n]*|#[^\\r\\n]*|(?<!:):[A-Za-z_][A-Za-z0-9_]*"));
    QString sql;
    QVariantList bindings;
    qsizetype start = 0;
    for (auto items = tokens.globalMatch(statement); items.hasNext();) {
        const auto item = items.next();
        if (!item.capturedView().startsWith(u':')) continue;
        sql += QStringView(statement).mid(start, item.capturedStart() - start);
        sql += u'?';
        start = item.capturedEnd();
        const auto value = blob(item.captured().mid(1), int(bindings.size()));
        if (!value.isValid()) {
            Result result;
            result.error = QObject::tr("No BLOB was supplied for %1").arg(item.captured());
            return result;
        }
        bindings.append(value);
    }
    sql += QStringView(statement).mid(start);
    return query(db, sql, Execute, bindings);
}

inline Result tableNames(Database *db, const QString &schema) {
    return query(db, schema.isEmpty() ? QStringLiteral("SHOW TABLES") :
        QStringLiteral("SHOW TABLES FROM ") + mysqlIdentifier(schema), Rows);
}

inline Result changeTable(Database *db, const QString &name, const QString &command) {
    if (!name.trimmed().isEmpty()) {
        QStringList parts = name.split(u'.');
        for (auto &part : parts) part = mysqlIdentifier(part);
        return query(db, command + parts.join(u'.'), Execute);
    }
    Result result;
    result.error = QObject::tr("Specify a table name");
    return result;
}

inline Result tableResult(const Result &result) { return result; }
inline Result tableResult(const QVariant &result) { return result.value<Result>(); }
inline Result tableResult(const QVariantList &result) { return tableResult(result.value(0)); }
template<class T> Result tableResult(const T &) { return {}; }

inline void fillTable(QTableWidget *table, const Result &result) {
    if (!table) return;
    const QSignalBlocker block(table);
    const auto sorting = table->isSortingEnabled();
    table->setSortingEnabled(false);
    table->clear();
    table->setColumnCount(int(result.columns.size()));
    table->setRowCount(int(result.rows.size()));
    QStringList headers;
    for (const auto &name : result.columns) headers.append(name.toString());
    table->setHorizontalHeaderLabels(headers);
    for (int row = 0; row < table->rowCount(); ++row) {
        const auto &values = result.rows.at(row);
        for (int column = 0; column < table->columnCount(); ++column)
            table->setItem(row, column, new QTableWidgetItem(values.value(column).toString()));
    }
    table->setSortingEnabled(sorting);
}

}
