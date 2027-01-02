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
    Q_PROPERTY(QString busy READ busy NOTIFY busyChanged) // "import", "export", "sync", "signin" or ""
    Q_PROPERTY(QString oneDrive READ oneDrive NOTIFY oneDriveChanged) // who is signed in, or ""
    Q_PROPERTY(QString dropbox READ dropbox NOTIFY oneDriveChanged)
    Q_PROPERTY(int unread READ unread NOTIFY unreadChanged) // pictures whose text is being looked for
    Q_PROPERTY(bool canSignIn READ canSignIn CONSTANT)
    Q_PROPERTY(int done READ done NOTIFY progressed)   // of a sync; total is 0 while it compares
    Q_PROPERTY(int total READ total NOTIFY progressed)
public:
    explicit Store(const QString &path, QObject *parent = nullptr);
    ~Store() override;
    bool ready() const { return m_ready; }
    QString busy() const { return m_busy; }
    QString oneDrive() const;
    QString dropbox() const;
    bool canSignIn() const;
    int done() const { return m_done; }
    int total() const { return m_total; }

    // Depth first, sorted by title: {id, title, depth, count}.
    Q_INVOKABLE QVariantList folders();
    Q_INVOKABLE QVariantList tags(); // in use, sorted by title: {id, title, count}
    // view: "all", "trash", "tag:<id>" or a notebook's id. A search looks through all notebooks, trash excluded.
    // sort: "updated", "created" or "title".
    Q_INVOKABLE QVariantList notes(const QString &view, const QString &search, const QString &sort);
    // For going to a note: {id, title, folder}, the last changed first. All words are in the title.
    Q_INVOKABLE QVariantList find(const QString &words);
    Q_INVOKABLE QVariantList linksTo(const QString &id); // the notes that link to it, likewise
    Q_INVOKABLE QVariantMap note(const QString &id); // empty if there is none

    // These return the new id, or "" on failure.
    Q_INVOKABLE QString newFolder(const QString &title, const QString &parentId = {});
    Q_INVOKABLE QString newNote(const QString &folderId, bool todo);
    Q_INVOKABLE QString duplicateNote(const QString &id); // beside it, with its look and tags; both show the same attachments

    // These return false on failure, after failed() told why.
    Q_INVOKABLE bool saveNote(const QString &id, const QString &title, const QString &body);
    // For an editor that was filled with oldTitle and oldBody. If a sync has changed or removed the note
    // since, the editor's text is saved all the same, and what the sync brought goes to conflictFolder.
    Q_INVOKABLE bool saveEdited(const QString &id, const QString &title, const QString &body, const QString &oldTitle, const QString &oldBody, const QString &conflictFolder);
    Q_INVOKABLE bool setTodo(const QString &id, bool todo);
    Q_INVOKABLE bool setDone(const QString &id, bool done);
    // A to-do's alarm, in ms since the epoch; 0 for none. Joplin's todo_due, so it is the same there.
    Q_INVOKABLE bool setDue(const QString &id, double due);
    Q_INVOKABLE QVariantList alarms(); // of the to-dos still to be done: [{id, title, due}], the past ones too
    // How a note looks: {icon: an emoji, card and back: "#rrggbb", pattern: "lines", "grid" or "dots"}, "" for none.
    // Earlier versions of a note, kept on this device for 90 days. One is kept when the note changes for
    // the first time in 10 minutes, loses much text at once, or is replaced by a sync.
    // Newest first, the present one at the top: {id (0: the present), time, added, removed}, against the one before.
    Q_INVOKABLE QVariantList history(const QString &id);
    // From version "from" to version "to", as in history(); from -1: from nothing. {kind, before, after, text}, text as HTML.
    Q_INVOKABLE QVariantList changes(const QString &id, qint64 from, qint64 to, const QString &strongAdded, const QString &strongRemoved);
    Q_INVOKABLE bool restoreVersion(const QString &id, qint64 version);
    // Kept in Joplin's user_data, so it syncs, and Joplin leaves it alone.
    Q_INVOKABLE bool setStyle(const QString &id, const QVariantMap &style);
    Q_INVOKABLE bool moveNote(const QString &id, const QString &folderId);
    Q_INVOKABLE bool trashNote(const QString &id);
    Q_INVOKABLE bool restoreNote(const QString &id); // with the notebooks it sits in
    Q_INVOKABLE bool deleteNote(const QString &id);  // for good
    // The same for several: all of them, or none if it fails.
    Q_INVOKABLE bool moveNotes(const QStringList &ids, const QString &folderId);
    Q_INVOKABLE bool trashNotes(const QStringList &ids);
    Q_INVOKABLE bool restoreNotes(const QStringList &ids);
    Q_INVOKABLE bool deleteNotes(const QStringList &ids);
    Q_INVOKABLE bool tagNotes(const QStringList &ids, const QStringList &add, const QStringList &remove); // titles
    Q_INVOKABLE bool renameFolder(const QString &id, const QString &title);
    // Into another one, or to the top (""). Not into itself or what is in it.
    Q_INVOKABLE bool moveFolder(const QString &id, const QString &parentId);
    Q_INVOKABLE QStringList tagsOf(const QString &noteId); // titles
    Q_INVOKABLE bool setTags(const QString &noteId, const QStringList &titles); // makes those that are new
    Q_INVOKABLE bool setFolderIcon(const QString &id, const QString &emoji); // "" for none
    Q_INVOKABLE bool trashFolder(const QString &id); // with everything in it
    Q_INVOKABLE bool emptyTrash();

    // Attachments. These return the new one's id, or "" on failure.
    Q_INVOKABLE QString addPicture(const QUrl &file);
    QString keepPicture(const QByteArray &data, const QString &name); // "" if it is none that Qroku can show; failed() stays silent
    // A note from the web, all at once. An unknown notebook means the first one. source: the page's address.
    QString addClip(const QString &folderId, const QString &title, const QString &body, const QStringList &tags, const QString &source);
    Q_INVOKABLE QVariantMap addFile(const QUrl &file); // of any kind: {id, title, picture}; empty on failure
    Q_INVOKABLE QVariantMap attachment(const QString &id); // {title, safe: opening it cannot start a program}; empty if there is none
    Q_INVOKABLE bool openAttachment(const QString &id); // a copy, in the app for it
    Q_INVOKABLE bool saveAttachment(const QString &id, const QUrl &to);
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
    // file for "jex" and a folder for the others. With ids only those notes; a single one as one "md", "html" or "pdf" file.
    Q_INVOKABLE void exportNotes(const QUrl &target, const QString &format, const QStringList &ids = {});

    // Synchronises with a folder that Joplin can use as well; synced() tells how it went.
    // where: the address of a local folder, "onedrive:" or "dropbox:" and a path there, or what setWebDav(), setS3() and signIn() gave.
    // encryption: "on" or "off" switches it for the target, with the password that setMasterPassword() kept.
    Q_INVOKABLE void sync(const QString &where, const QString &conflictFolder, const QString &encryption = {});
    Q_INVOKABLE bool setMasterPassword(const QString &password);
    Q_INVOKABLE void signIn(const QString &server = {}); // in the browser; to OneDrive, "dropbox", a Joplin Server at this address, or "cloud". signedIn() tells how it went
    Q_INVOKABLE void signOut(); // of every target: forgets the sign-ins and passwords
    // Keeps the sign-in for a WebDAV folder and returns what sync() calls it, or "" if the address is none.
    // An empty password stands for the one that is kept already, if the address and user are the same.
    Q_INVOKABLE QString setWebDav(const QString &address, bool nextcloud, const QString &folder, const QString &user, const QString &password);
    Q_INVOKABLE QString webDavUser() const;
    // The same for a bucket on S3; s3() gives back what was set, without the secret key.
    Q_INVOKABLE QString setS3(const QString &address, const QString &bucket, const QString &region, const QString &key, const QString &secret, bool pathStyle);
    Q_INVOKABLE QVariantMap s3() const;
    Q_INVOKABLE QString serverUser() const; // on the Joplin Server
    Q_INVOKABLE bool isAddress(const QString &server) const; // whether signIn() can take it
    // Text in pictures, for the search. Languages: {id, name} of those that are installed; none means there is no reader.
    Q_INVOKABLE QVariantList readerLanguages() const;
    Q_INVOKABLE QStringList usualReading() const;
    Q_INVOKABLE void readPictures(const QStringList &languages); // those that nobody has read yet, one after the other; none to stop
    int unread() const { return m_unread; }
    Q_INVOKABLE void stop(); // what is running in the background, if it can be
    // Starts anew with a target: both sides are merged, and nothing counts as deleted.
    Q_INVOKABLE void resetSync(const QString &where);

    Q_INVOKABLE QString toggleCheckbox(const QString &body, int line) const;

signals:
    void changed();
    void changedOutside(); // another process has written to the notes
    void failed(const QString &message);
    void busyChanged();
    void oneDriveChanged();
    void signedIn(const QVariantMap &result); // {error, stopped, folders: those on OneDrive or Dropbox that Joplin seems to use, dropbox: whether it is that, where: what sync() calls the server}
    void progressed();
    void unreadChanged();
    void imported(const QVariantMap &result); // Joplin::ImportResult's fields
    void exported(const QVariantMap &result); // Joplin::ExportResult's
    void synced(const QVariantMap &result);   // Joplin::SyncResult's

private:
    QSqlQuery query(const QString &sql, const QVariantList &args = {}, bool *ok = nullptr);
    bool write(const QString &sql, const QVariantList &args);
    bool transaction(const std::function<bool()> &work); // within another one it is part of that
    bool each(const QStringList &ids, const std::function<bool(const QString &)> &work);
    bool m_inside = false;
    QString attach(const QByteArray &data, const QString &title, const QString &mime, const QString &extension);
    QString files() const; // the attachments' folder
    QString fileOf(const QString &id, QString *title = nullptr); // "" if it is not here
    QVariantList titles(QSqlQuery &&q);
    QString signInFolder() const;
    QString signInFile(const QString &name = "onedrive") const;
    QString syncKey(const QString &where) const;
    QSqlDatabase m_db;
    bool m_ready = false;
    void inBackground(const QString &what, const std::function<QVariantMap()> &work);
    QThread *m_worker = nullptr, *m_reader = nullptr; // the second reads pictures, whatever the first does
    int m_unread = 0;
    QString m_busy;
    int m_done = 0, m_total = 0;
};
