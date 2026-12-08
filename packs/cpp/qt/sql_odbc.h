#pragma once

#include "sql_ports.h"

#ifdef Q_OS_WIN
#include <sql.h>
#include <sqlext.h>
#include <odbcinst.h>
#endif

#include <QLibrary>
#include <array>

namespace HiasmSql {

struct OdbcState final : QObject {
    explicit OdbcState(QObject *parent) : QObject(parent), db(this) {}

    Database db;
    QString fieldName;
    qsizetype fieldSize = 0;
    int fieldType = 0, columns = 0;
};

inline QString odbcValue(QString value) {
    return u'{' + value.replace(u'}', QStringLiteral("}}")) + u'}';
}

inline QString odbcConnectString(const QString &connection, const QString &driver, const QString &file,
                                 bool readOnly, bool exclusive) {
    if (!connection.isEmpty()) return connection;
    return QStringLiteral("DRIVER=") + odbcValue(driver) + QStringLiteral(";DBQ=") + odbcValue(file)
        + (readOnly ? QStringLiteral(";ReadOnly=1") : QStringLiteral(";ReadOnly=0"))
        + (exclusive ? QStringLiteral(";Exclusive=1") : QStringLiteral(";Exclusive=0"));
}

struct OdbcCatalog {
    QList<QPair<QString, QString>> entries;
    QString error;
};

inline OdbcCatalog listOdbc(bool drivers) {
    OdbcCatalog catalog;
#ifdef Q_OS_WIN
    const auto library = QStringLiteral("odbc32");
    using Character = SQLWCHAR;
    using Allocate = decltype(&SQLAllocHandle);
    using Release = decltype(&SQLFreeHandle);
    using SetAttribute = decltype(&SQLSetEnvAttr);
    using Enumerate = decltype(&SQLDriversW);
    const auto operation = drivers ? "SQLDriversW" : "SQLDataSourcesW";
    const auto decode = [](const Character *value, qsizetype size) {
        return QString::fromUtf16(reinterpret_cast<const char16_t *>(value), size);
    };
#else
    // The ODBC driver manager's C ABI is stable, including on systems without development headers.
    auto library = QStringLiteral("odbc");
#ifdef Q_OS_LINUX
    if (!QLibrary::resolve(library, "SQLAllocHandle")) library = QStringLiteral("libodbc.so.2");
#endif
    if (!QLibrary::resolve(library, "SQLAllocHandle")) library = QStringLiteral("iodbc");
    using Character = unsigned char;
    using Allocate = short (*)(short, void *, void **);
    using Release = short (*)(short, void *);
    using SetAttribute = short (*)(void *, int, void *, int);
    using Enumerate = short (*)(void *, unsigned short, Character *, short, short *, Character *, short, short *);
    const auto operation = drivers ? "SQLDrivers" : "SQLDataSources";
    const auto decode = [](const Character *value, qsizetype size) {
        return QString::fromUtf8(reinterpret_cast<const char *>(value), size);
    };
#endif
    constexpr short environmentHandle = 1, noData = 100;
    constexpr unsigned short next = 1, first = 2;
    constexpr int odbcVersionAttribute = 200, odbcVersion3 = 3;
    const auto succeeded = [](short code) { return code == 0 || code == 1; };
    const auto allocate = reinterpret_cast<Allocate>(QLibrary::resolve(library, "SQLAllocHandle"));
    const auto release = reinterpret_cast<Release>(QLibrary::resolve(library, "SQLFreeHandle"));
    const auto setAttr = reinterpret_cast<SetAttribute>(QLibrary::resolve(library, "SQLSetEnvAttr"));
    const auto enumerate = reinterpret_cast<Enumerate>(QLibrary::resolve(library, operation));
    void *environment = nullptr;
    if (!allocate || !release || !setAttr || !enumerate ||
        !succeeded(allocate(environmentHandle, nullptr, &environment))) {
        catalog.error = QObject::tr("The ODBC driver manager is unavailable");
        return catalog;
    }
    if (succeeded(setAttr(environment, odbcVersionAttribute, reinterpret_cast<void *>(odbcVersion3), 0))) {
        std::array<Character, 1024> name{};
        std::array<Character, 16384> attributes{};
        short nameLength = 0, attributesLength = 0;
        unsigned short direction = first;
        for (;;) {
            const auto code = enumerate(environment, direction, name.data(), short(name.size()), &nameLength,
                attributes.data(), short(attributes.size()), &attributesLength);
            if (code == noData) break;
            if (!succeeded(code)) {
                catalog.error = QObject::tr("Cannot enumerate ODBC drivers or data sources");
                break;
            }
            auto description = decode(attributes.data(), qBound(qsizetype(0), qsizetype(attributesLength),
                                                                qsizetype(attributes.size() - 1)));
            description.replace(QChar::Null, u'\n');
            catalog.entries.append({decode(name.data(), qBound(qsizetype(0), qsizetype(nameLength),
                                                               qsizetype(name.size() - 1))), description});
            direction = next;
        }
    } else {
        catalog.error = QObject::tr("Cannot initialize the ODBC driver manager");
    }
    release(environmentHandle, environment);
    return catalog;
}

inline QString createOdbcDsn(const QString &driver, const QString &name, const QString &file,
                             bool readOnly, bool exclusive) {
#ifdef Q_OS_WIN
    if (driver.isEmpty() || name.trimmed().isEmpty() || file.isEmpty())
        return QObject::tr("Specify an ODBC driver, DSN and database path");
    if (driver.contains(QChar::Null) || name.contains(QChar::Null) || file.contains(QChar::Null))
        return QObject::tr("Invalid NUL in ODBC setup parameters");
    const auto setup = reinterpret_cast<decltype(&SQLConfigDataSourceW)>(
        QLibrary::resolve(QStringLiteral("odbccp32"), "SQLConfigDataSourceW"));
    if (!setup) return QObject::tr("The ODBC installer is unavailable");
    QString attributes = QStringLiteral("DSN=") + name + QChar::Null + QStringLiteral("DBQ=")
        + QDir::toNativeSeparators(QFileInfo(file).absoluteFilePath()) + QChar::Null
        + (readOnly ? QStringLiteral("ReadOnly=1") : QStringLiteral("ReadOnly=0")) + QChar::Null
        + (exclusive ? QStringLiteral("Exclusive=1") : QStringLiteral("Exclusive=0")) + QChar::Null + QChar::Null;
    if (setup(nullptr, ODBC_ADD_DSN, reinterpret_cast<LPCWSTR>(driver.utf16()),
              reinterpret_cast<LPCWSTR>(attributes.utf16()))) return {};
    return QObject::tr("Cannot create the ODBC data source: %1").arg(name);
#else
    Q_UNUSED(driver); Q_UNUSED(name); Q_UNUSED(file); Q_UNUSED(readOnly); Q_UNUSED(exclusive);
    return QObject::tr("Creating a DSN from a scheme requires Windows");
#endif
}

}
