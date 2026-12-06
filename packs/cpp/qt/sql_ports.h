#pragma once

#include <QObject>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QSqlRecord>
#include <QUuid>
#include <QVariant>

namespace HiasmSql {

class Database final : public QObject {
public:
    using QObject::QObject;
    ~Database() override { close(); }

    bool open(const QString &file, const QString &driver = QStringLiteral("QSQLITE"),
              const QString &host = {}, const QString &user = {}, const QString &password = {}, int port = -1) {
        close();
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

    void close() {
        if (name_.isEmpty()) return;
        db_.close();
        db_ = {};
        QSqlDatabase::removeDatabase(name_);
        name_.clear();
    }

    QSqlDatabase &connection() { return db_; }
    bool selectDatabase(QString database) {
        if (!db_.isOpen() || db_.driverName() != QStringLiteral("QMYSQL")) {
            error = tr("MySQL database is closed");
            return false;
        }
        database.replace(QStringLiteral("`"), QStringLiteral("``"));
        QSqlQuery query(db_);
        if (query.exec(QStringLiteral("USE `") + database + u'`')) return true;
        error = query.lastError().text();
        return false;
    }
    QString error;

private:
    QString name_;
    QSqlDatabase db_;
};

inline Database *database(Database *db) { return db; }
inline Database *database(QObject *db) { return dynamic_cast<Database *>(db); }
inline Database *database(const QVariant &db) { return dynamic_cast<Database *>(db.value<QObject *>()); }
template<class T> Database *database(const T &) { return nullptr; }

struct Result {
    QVariantList columns;
    QList<QVariantList> rows;
    QVariant lastId;
    QString error;
};

enum Mode { Execute, Rows, Scalar };

inline Result query(Database *db, const QString &statement, Mode mode) {
    Result result;
    if (!db || !db->connection().isOpen()) {
        result.error = QObject::tr("Database is closed");
        return result;
    }
    QSqlQuery query(db->connection());
    query.setForwardOnly(true);
    if (!query.exec(statement)) {
        result.error = query.lastError().text();
        return result;
    }
    result.lastId = query.lastInsertId();
    if (!result.lastId.isValid() && db->connection().driverName() == "QSQLITE") {
        QSqlQuery id(db->connection());
        if (id.exec(QStringLiteral("SELECT last_insert_rowid()")) && id.next()) result.lastId = id.value(0);
    }
    if (mode == Execute) return result;
    const auto record = query.record();
    for (int i = 0; i < record.count(); ++i) result.columns.append(record.fieldName(i));
    while (query.next()) {
        QVariantList row;
        for (int i = 0; i < record.count(); ++i) row.append(query.value(i));
        result.rows.append(std::move(row));
        if (mode == Scalar) break;
    }
    if (query.lastError().isValid()) result.error = query.lastError().text();
    return result;
}

}
