// A database connection of its own, for work in a thread. Errors are thrown as Failure.
#pragma once
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QUuid>
#include <QVariant>

namespace Joplin {
struct Failure { QString message; };

class Connection {
protected:
    explicit Connection(const QString &database) : m_name(QUuid::createUuid().toString())
    {
        m_db = QSqlDatabase::addDatabase("QSQLITE", m_name);
        m_db.setDatabaseName(database);
        if (!m_db.open()) throw Failure{m_db.lastError().text()};
    }
    ~Connection()
    {
        m_db.rollback(); // does nothing after a commit
        m_db.close();
        m_db = {};
        QSqlDatabase::removeDatabase(m_name);
    }
    QSqlQuery exec(const QString &sql, const QVariantList &args = {})
    {
        QSqlQuery q(m_db);
        const bool ok = q.prepare(sql);
        for (const auto &a : args) q.addBindValue(a);
        if (!ok || !q.exec()) throw Failure{q.lastError().text()};
        return q;
    }
    QSqlDatabase m_db;
private:
    QString m_name;
};
}
