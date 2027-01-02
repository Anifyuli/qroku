// The tray icon, and appearance settings that QML cannot reach by itself; the same options as in Suzune.
#pragma once
#include <QClipboard>
#include <QGuiApplication>
#include <QColor>
#include <QDateTime>
#include <QFileSystemWatcher>
#include <QObject>
#include <QTimer>
#include <QTranslator>
#include <QUrl>
#include <QVariantList>
#include <memory>

class QQmlEngine;

class Shell : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString language READ language WRITE setLanguage NOTIFY changed) // "system" or a code from languages()
    Q_PROPERTY(bool systemFont READ systemFont WRITE setSystemFont NOTIFY changed)
    Q_PROPERTY(QString systemFontFamily READ systemFontFamily NOTIFY changed)
    // The system's font size as a factor of Qt's usual 10 pt.
    Q_PROPERTY(qreal fontScale READ fontScale NOTIFY changed)
    Q_PROPERTY(bool tray READ tray WRITE setTray NOTIFY changed)
    Q_PROPERTY(bool trayAvailable READ trayAvailable NOTIFY changed)
    // [{name, version}] of what Qroku is built with and running on, Qt first.
    Q_PROPERTY(QVariantList techStack READ techStack CONSTANT)
    Q_PROPERTY(QString notesFolder READ notesFolder CONSTANT)
    Q_PROPERTY(QStringList aiCommand READ aiCommand CONSTANT) // what an AI app has to start
    Q_PROPERTY(bool updated READ updated NOTIFY updatedChanged) // a newer Qroku is installed than the one that runs
    Q_PROPERTY(bool restarts READ restarts CONSTANT) // false in Flatpak: only the system can start the new one there
public:
    static constexpr int Restart = 77; // main() ends with it: then Qroku starts anew
    static QString program(); // what to start for that
    bool updated() const { return m_updated; }
    static bool restarts();
    explicit Shell(QObject *parent = nullptr);
    ~Shell() override;
    static QStringList languages() { return {"system", "en", "id", "ja", "zh_CN", "zh_HK", "zh_TW"}; }
    QString language() const;
    void setLanguage(const QString &code);
    bool systemFont() const;
    void setSystemFont(bool on);
    QString systemFontFamily() const;
    qreal fontScale() const;
    bool tray() const;
    void setTray(bool on);
    bool trayAvailable() const; // never on Android
    QVariantList techStack() const;
    QString notesFolder() const;
    static QStringList aiCommand();
    // Loads the chosen language; the engine's texts change at once.
    void translate(QQmlEngine *engine = nullptr);
    // Qt renders Markdown links in the application palette's colour, which QML cannot set.
    Q_INVOKABLE void setLinkColor(const QColor &c);
    // For the file chooser
    Q_INVOKABLE QVariantList files(const QString &folder, const QStringList &patterns, bool hidden) const; // folders first: {name, path, dir, size, modified}
    Q_INVOKABLE bool exists(const QString &path) const;
    Q_INVOKABLE QString toPath(const QUrl &file) const { return file.toLocalFile(); }
    Q_INVOKABLE QUrl toUrl(const QString &path) const { return QUrl::fromLocalFile(path); }

    Q_INVOKABLE void copy(const QString &text) const { QGuiApplication::clipboard()->setText(text); }

    // Android's camera app; photoTaken() if a photo comes of it. False: there is none.
    Q_INVOKABLE bool takePhoto();
    Q_INVOKABLE void dropPhoto(); // the camera's own copy, once it is read

    // The alarms of to-dos, past ones too: [{id, title, due}]. Each gives a notification once; one that
    // came while Qroku was closed does so at the next start, or on Android at its time.
    Q_INVOKABLE void setAlarms(const QVariantList &alarms);

    Q_INVOKABLE int modifiers() const; // the keys held down: a click on a button does not tell
    Q_INVOKABLE QVariantMap takeShared(); // from another Android app, once: {title, text, files}; empty if there is nothing
    // Android: synchronises in the background, so many minutes apart; 0 for never. Elsewhere Qroku does so itself, from the tray.
    Q_INVOKABLE void scheduleSync(int minutes, bool wifi);

public slots:
    void openLink(const QUrl &url); // qroku:<a note's id>, from Android's notifications
    // From the desktop's notifications
    void noticeClicked(uint notice, const QString &action);
    void noticeToken(uint notice, const QString &token);
    void portalClicked(const QString &id, const QString &action, const QVariantList &parameter);

signals:
    void noteRequested(const QString &id);
    void alarmsRefused(); // the system does not let Qroku show notifications
    void photoTaken(const QUrl &file);
    void changed();
    void languageChanged();
    void showRequested();
    void toggleRequested(); // a click on the tray icon
    void createRequested(bool todo);
    void quitRequested();
    void restartRequested();
    void updatedChanged();

protected:
    bool eventFilter(QObject *o, QEvent *e) override;

private:
    void updateTray();
    void ring();
    void notify(const QString &id, const QString &title, const QString &when);
    void watchProgram();
    bool m_updated = false;
    QFileSystemWatcher m_watcher;
    QTimer m_settled; // the package manager has done its work
    QDateTime m_built;
    qint64 m_size = 0;
    struct Tray;
    std::unique_ptr<Tray> m_tray;
    QTranslator m_translator;
    QVariantList m_alarms;
    QTimer m_alarmTimer;
    QHash<uint, QString> m_notices; // a notification's number and its note
};
