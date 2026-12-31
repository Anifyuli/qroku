// Notes and notebooks in one SQLite file. Column names, ids (32 hex digits) and times (ms, UTC)
// are Joplin's, so that importing and syncing its items needs no conversion.
#pragma once
#include <QObject>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QVariantList>
#include <QUrl>
#include <functional>

class QThread;

class Store : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool ready READ ready CONSTANT)
    Q_PROPERTY(QString busy READ busy NOTIFY busyChanged) // "import", "export" or ""
public:
    explicit Store(const QString &path, QObject *parent = nullptr);
    ~Store() override;
    bool ready() const { return m_ready; }
    QString busy() const { return m_busy; }

    // Depth first, sorted by title: {id, title, depth, count}.
    Q_INVOKABLE QVariantList folders();
    Q_INVOKABLE QVariantList tags(); // in use, sorted by title: {id, title, count}
    // view: "all", "trash", "tag:<id>" or a notebook's id. A search looks through all notebooks, trash excluded.
    // sort: "updated", "created" or "title".
    Q_INVOKABLE QVariantList notes(const QString &view, const QString &search, const QString &sort);
    Q_INVOKABLE QVariantMap note(const QString &id); // empty if there is none

    // These return the new id, or "" on failure.
    Q_INVOKABLE QString newFolder(const QString &title, const QString &parentId = {});
    Q_INVOKABLE QString newNote(const QString &folderId, bool todo);

    // These return false on failure, after failed() told why.
    Q_INVOKABLE bool saveNote(const QString &id, const QString &title, const QString &body);
    Q_INVOKABLE bool setTodo(const QString &id, bool todo);
    Q_INVOKABLE bool setDone(const QString &id, bool done);
    Q_INVOKABLE bool moveNote(const QString &id, const QString &folderId);
    Q_INVOKABLE bool trashNote(const QString &id);
    Q_INVOKABLE bool restoreNote(const QString &id); // with the notebooks it sits in
    Q_INVOKABLE bool deleteNote(const QString &id);  // for good
    Q_INVOKABLE bool renameFolder(const QString &id, const QString &title);
    Q_INVOKABLE bool trashFolder(const QString &id); // with everything in it
    Q_INVOKABLE bool emptyTrash();

    // Reads a Joplin archive in the background; imported() tells how it went.
    Q_INVOKABLE void importJex(const QUrl &file, const QString &orphanFolder);
    Q_INVOKABLE void exportJex(const QUrl &file); // likewise, with exported()

    Q_INVOKABLE QString preview(const QString &body) const;
    Q_INVOKABLE QString toggleCheckbox(const QString &body, int line) const;

signals:
    void changed();
    void failed(const QString &message);
    void busyChanged();
    void imported(const QVariantMap &result); // Joplin::ImportResult's fields
    void exported(const QVariantMap &result); // Joplin::ExportResult's

private:
    QSqlQuery query(const QString &sql, const QVariantList &args = {}, bool *ok = nullptr);
    bool write(const QString &sql, const QVariantList &args);
    bool transaction(const std::function<bool()> &work);
    QSqlDatabase m_db;
    bool m_ready = false;
    void inBackground(const QString &what, const std::function<QVariantMap()> &work);
    QThread *m_worker = nullptr;
    QString m_busy;
};
