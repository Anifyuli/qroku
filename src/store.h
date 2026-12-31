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
    Q_PROPERTY(QString busy READ busy NOTIFY busyChanged) // "import", "export", "sync" or ""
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
    // For an editor that was filled with oldTitle and oldBody. If a sync has changed or removed the note
    // since, the editor's text is saved all the same, and what the sync brought goes to conflictFolder.
    Q_INVOKABLE bool saveEdited(const QString &id, const QString &title, const QString &body, const QString &oldTitle, const QString &oldBody, const QString &conflictFolder);
    Q_INVOKABLE bool setTodo(const QString &id, bool todo);
    Q_INVOKABLE bool setDone(const QString &id, bool done);
    // How a note looks: {icon: an emoji, card and back: "#rrggbb", pattern: "lines", "grid" or "dots"}, "" for none.
    // Kept in Joplin's user_data, so it syncs, and Joplin leaves it alone.
    Q_INVOKABLE bool setStyle(const QString &id, const QVariantMap &style);
    Q_INVOKABLE bool moveNote(const QString &id, const QString &folderId);
    Q_INVOKABLE bool trashNote(const QString &id);
    Q_INVOKABLE bool restoreNote(const QString &id); // with the notebooks it sits in
    Q_INVOKABLE bool deleteNote(const QString &id);  // for good
    Q_INVOKABLE bool renameFolder(const QString &id, const QString &title);
    Q_INVOKABLE bool setFolderIcon(const QString &id, const QString &emoji); // "" for none
    Q_INVOKABLE bool trashFolder(const QString &id); // with everything in it
    Q_INVOKABLE bool emptyTrash();

    // Attachments. These return the new one's id, or "" on failure.
    Q_INVOKABLE QString addPicture(const QUrl &file);
    Q_INVOKABLE QString pastePicture(); // from the clipboard
    Q_INVOKABLE bool pictureCopied() const;
    Q_INVOKABLE QString addBoard(const QByteArray &svg, const QString &title);
    // The whiteboards a note's text shows: {id, url}.
    Q_INVOKABLE QVariantList boards(const QString &body);
    // Removes those of these attachments that no note mentions any more.
    Q_INVOKABLE void dropUnused(const QStringList &ids);

    // Reads a file or a folder of any known kind in the background; imported() tells how it went.
    Q_INVOKABLE void importNotes(const QUrl &file, const QString &orphanFolder);
    // Likewise, with exported(). format: "jex", "raw", "md", "frontmatter", "html" or "pdf"; target is a
    // file for "jex" and a folder for the others. With a note's id, only that one as one "html" or "pdf" file.
    Q_INVOKABLE void exportNotes(const QUrl &target, const QString &format, const QString &noteId = {});

    // Synchronises with a folder that Joplin can use as well; synced() tells how it went.
    Q_INVOKABLE void sync(const QUrl &folder, const QString &conflictFolder);
    // Starts anew with a target: both sides are merged, and nothing counts as deleted.
    Q_INVOKABLE void resetSync(const QUrl &folder);

    Q_INVOKABLE QString toggleCheckbox(const QString &body, int line) const;

signals:
    void changed();
    void failed(const QString &message);
    void busyChanged();
    void imported(const QVariantMap &result); // Joplin::ImportResult's fields
    void exported(const QVariantMap &result); // Joplin::ExportResult's
    void synced(const QVariantMap &result);   // Joplin::SyncResult's

private:
    QSqlQuery query(const QString &sql, const QVariantList &args = {}, bool *ok = nullptr);
    bool write(const QString &sql, const QVariantList &args);
    bool transaction(const std::function<bool()> &work);
    QString attach(const QByteArray &data, const QString &title, const QString &mime, const QString &extension);
    QString files() const; // the attachments' folder
    QSqlDatabase m_db;
    bool m_ready = false;
    void inBackground(const QString &what, const std::function<QVariantMap()> &work);
    QThread *m_worker = nullptr;
    QString m_busy;
};
