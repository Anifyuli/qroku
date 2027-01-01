// A database connection of its own, for work in a thread. Errors are thrown as Failure.
#pragma once
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QStringList>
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
    // From here on this connection sees only these notes, and the notebooks they are in: SQLite
    // looks for a name among the temporary tables and views first.
    void onlySee(const QStringList &notes)
    {
        exec("CREATE TEMP TABLE chosen (id TEXT PRIMARY KEY)");
        for (const QString &id : notes) exec("INSERT OR IGNORE INTO temp.chosen VALUES (?)", {id});
        exec("CREATE TEMP VIEW notes AS SELECT * FROM main.notes WHERE id IN (SELECT id FROM temp.chosen)");
        exec("CREATE TEMP VIEW folders AS WITH RECURSIVE up(id) AS (SELECT parent_id FROM main.notes WHERE id IN (SELECT id FROM temp.chosen)"
             " UNION SELECT f.parent_id FROM main.folders f JOIN up ON f.id = up.id) SELECT * FROM main.folders WHERE id IN (SELECT id FROM up)");
    }
    QSqlDatabase m_db;
private:
    QString m_name;
};
}
