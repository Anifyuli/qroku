#include "shell.h"
#include <QBuffer>
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QEvent>
#include <QFile>
#include <QFontDatabase>
#include <QFontInfo>
#include <QGuiApplication>
#include <QIcon>
#include <QImageReader>
#include <QLocale>
#include <QPalette>
#include <QQmlEngine>
#include <QPixmap>
#include <QSettings>
#include <QSslSocket>
#include <QStandardPaths>
#include <QSysInfo>
#include <QStyleHints>
#include <algorithm>
#include <cmath>
#ifndef Q_OS_ANDROID
#include <QMenu>
#include <QSystemTrayIcon>
#ifdef QT_DBUS_LIB
#include <QDBusConnection>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#endif
struct Shell::Tray { QMenu menu; QSystemTrayIcon icon; };
#else
#include <QCoreApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJniObject>
#include <QtCore/private/qandroidextras_p.h>
struct Shell::Tray {};
#endif

Shell::Shell(QObject *parent) : QObject(parent)
{
    qApp->installEventFilter(this);
    m_alarmTimer.setSingleShot(true);
    connect(&m_alarmTimer, &QTimer::timeout, this, &Shell::ring);
    QDesktopServices::setUrlHandler("qroku", this, "openLink");
    watchProgram();
}

// ------------------------------------------------------------------ updated while it runs

bool Shell::restarts() { return !qEnvironmentVariableIsSet("FLATPAK_ID"); }

QString Shell::program()
{
    static const QString path = [] { // first asked at the start: on Linux the running file loses its name when it is replaced
        const QString own = QCoreApplication::applicationFilePath(), dir = qEnvironmentVariable("APPDIR"), image = qEnvironmentVariable("APPIMAGE");
        return !image.isEmpty() && !dir.isEmpty() && own.startsWith(dir) ? image : own; // not another AppImage that started Qroku
    }();
    return path;
}

// Windows does not let an installer replace a running program, and Android ends it.
void Shell::watchProgram()
{
#if !defined(Q_OS_ANDROID) && !defined(Q_OS_WIN)
    const QString path = program();
    if (!restarts()) { // Flatpak puts this file into the old version
        m_watcher.addPath("/app");
    } else {
        const QFileInfo f(path);
        m_built = f.lastModified();
        m_size = f.size();
        m_watcher.addPath(path);
    }
    m_settled.setSingleShot(true);
    m_settled.setInterval(5000);
    connect(&m_watcher, &QFileSystemWatcher::fileChanged, &m_settled, qOverload<>(&QTimer::start));
    connect(&m_watcher, &QFileSystemWatcher::directoryChanged, &m_settled, qOverload<>(&QTimer::start));
    connect(&m_settled, &QTimer::timeout, this, [this, path, tries = 0]() mutable {
        if (m_updated) return;
        if (restarts()) {
            const QFileInfo f(path);
            if (!f.exists()) { if (++tries < 24) m_settled.start(); return; } // removed, or not there again yet
            tries = 0;
            if (!m_watcher.files().contains(path)) m_watcher.addPath(path);
            if (f.lastModified() == m_built && f.size() == m_size) return;
        } else if (!QFile::exists("/app/.updated")) return;
        m_updated = true;
        updateTray();
        emit updatedChanged();
        notify("update", tr("Qroku was updated"), restarts() ? tr("Restart it to use the new version.") : tr("Quit it and start it again to use the new version."));
    });
#endif
}

Shell::~Shell() = default;

bool Shell::eventFilter(QObject *o, QEvent *e)
{
    if (o == qApp && e->type() == QEvent::ApplicationFontChange) emit changed();
#ifdef Q_OS_ANDROID
    if (o == qApp && e->type() == QEvent::ApplicationActivate) emit changed(); // back from the phone's settings, perhaps
#endif
#ifdef Q_OS_MACOS
    if (o == qApp && e->type() == QEvent::ApplicationActivate) emit showRequested(); // a click on the Dock, with the window closed
#endif
    return QObject::eventFilter(o, e);
}

QString Shell::language() const
{
    const QString l = QSettings().value("language").toString();
    return languages().contains(l) ? l : "system";
}

void Shell::setLanguage(const QString &code)
{
    if (code == language() || !languages().contains(code)) return;
    QSettings().setValue("language", code);
    emit languageChanged();
    emit changed();
}

void Shell::translate(QQmlEngine *engine)
{
    const QString code = language();
    const QLocale locale = code == "system" ? QLocale::system() : QLocale(code);
    QLocale::setDefault(locale); // dates
    qApp->removeTranslator(&m_translator);
    if (m_translator.load(locale, "qroku", "_", ":/i18n")) qApp->installTranslator(&m_translator);
    if (engine) {
        engine->setUiLanguage(code == "system" ? QString() : code);
        engine->retranslate();
    }
    updateTray();
}

bool Shell::systemFont() const { return QSettings().value("systemFont", false).toBool(); }

void Shell::setSystemFont(bool on)
{
    QSettings().setValue("systemFont", on);
    emit changed();
}

QString Shell::systemFontFamily() const { return QFontDatabase::systemFont(QFontDatabase::GeneralFont).family(); }

qreal Shell::fontScale() const
{
#ifdef Q_OS_ANDROID
    // Qt's font there is larger than on a desktop, whatever the phone's setting: ask for that itself.
    const QJniObject context = QNativeInterface::QAndroidApplication::context();
    const QJniObject config = context.callObjectMethod("getResources", "()Landroid/content/res/Resources;")
                                  .callObjectMethod("getConfiguration", "()Landroid/content/res/Configuration;");
    return config.isValid() ? std::clamp<qreal>(config.getField<jfloat>("fontScale"), 0.85, 1.5) : 1;
#else
    const qreal px = QFontInfo(QFontDatabase::systemFont(QFontDatabase::GeneralFont)).pixelSize();
    // Steps of 5 %, so the rounding of a pixel size doesn't count as a wish. Limits: what fits the layout.
    return px > 0 ? std::clamp(std::round(px / (10 * 96 / 72.0) * 20) / 20, 0.85, 1.5) : 1;
#endif
}

void Shell::setLinkColor(const QColor &c)
{
    if (QGuiApplication::palette().color(QPalette::Active, QPalette::Link) == c) return;
    QPalette p; // only the link colour is ours: the rest keeps following the desktop
    p.setColor(QPalette::Link, c);
    QGuiApplication::setPalette(p);
}

QVariantList Shell::files(const QString &folder, const QStringList &patterns, bool hidden) const
{
    QDir::Filters show = QDir::AllDirs | QDir::Files | QDir::NoDotAndDotDot;
    if (hidden) show |= QDir::Hidden;
    QVariantList out;
    for (const QFileInfo &f : QDir(folder).entryInfoList(patterns, show, QDir::DirsFirst | QDir::IgnoreCase | QDir::LocaleAware))
        out << QVariantMap{{"name", f.fileName()}, {"path", f.filePath()}, {"dir", f.isDir()}, {"size", double(f.size())}, {"modified", f.lastModified()}};
    return out;
}

bool Shell::exists(const QString &path) const { return QFile::exists(path); }

QStringList Shell::aiCommand()
{
    if (const QString id = qEnvironmentVariable("FLATPAK_ID"); !id.isEmpty()) return {"flatpak", "run", id, "--mcp"};
    const QString image = qEnvironmentVariable("APPIMAGE"); // the file itself: where it is mounted changes
    return {image.isEmpty() ? QCoreApplication::applicationFilePath() : image, "--mcp"};
}

QString Shell::notesFolder() const { return QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation); }

QVariantList Shell::techStack() const
{
    const auto item = [](const QString &name, const QString &version) { return QVariantMap{{"name", name}, {"version", version}}; };
    const QString built = QT_VERSION_STR, tls = QSslSocket::sslLibraryVersionString(); // Windows and macOS have their own
#ifdef __clang__
    const QString compiler = QString("Clang %1.%2").arg(__clang_major__).arg(__clang_minor__);
#elif defined(_MSC_VER)
    const QString compiler = QString("MSVC %1.%2").arg(_MSC_VER / 100).arg(_MSC_VER % 100);
#else
    const QString compiler = QString("GCC %1.%2").arg(__GNUC__).arg(__GNUC_MINOR__);
#endif
    return {item("Qt", qVersion() == built ? built : QString("%1 (built with %2)").arg(qVersion(), built)), item(tls.startsWith("OpenSSL") ? "OpenSSL" : "TLS", tls), item("C++", compiler),
            item("System", QSysInfo::prettyProductName() + " · " + QSysInfo::kernelType() + ' ' + QSysInfo::kernelVersion() + " · " + QSysInfo::currentCpuArchitecture())};
}

// ------------------------------------------------------------------ tray

bool Shell::tray() const { return QSettings().value("tray", true).toBool(); }

void Shell::setTray(bool on)
{
    QSettings().setValue("tray", on);
    updateTray();
    emit changed();
}

#ifdef Q_OS_ANDROID
bool Shell::trayAvailable() const { return false; }
void Shell::updateTray() {}
#else
bool Shell::trayAvailable() const { return QSystemTrayIcon::isSystemTrayAvailable(); }

// Installed, it comes from the icon theme by name, so the panel recolours it to match. Else the
// bundled copy is drawn to suit the desktop's light or dark scheme.
static QIcon trayIcon()
{
    const QString name = qEnvironmentVariable("FLATPAK_ID", "qroku") + "-symbolic";
    if (QIcon::hasThemeIcon(name)) return QIcon::fromTheme(name);
    QFile f(":/qt/qml/Qroku/data/icons/qroku-symbolic.svg");
    if (!f.open(QIODevice::ReadOnly)) return QGuiApplication::windowIcon();
    const bool light = QGuiApplication::styleHints()->colorScheme() == Qt::ColorScheme::Light; // unknown: most panels are dark
    QByteArray svg = f.readAll();
    if (!light) svg.replace("#232629", "#fcfcfc");
    QIcon icon;
    for (const int s : {16, 22, 24, 32, 48, 64}) { // drawn at each size: crisp
        QBuffer buf(&svg);
        QImageReader r(&buf, "svg");
        r.setScaledSize(QSize(s, s));
        if (const QImage img = r.read(); !img.isNull()) icon.addPixmap(QPixmap::fromImage(img));
    }
    return icon.isNull() ? QGuiApplication::windowIcon() : icon;
}

void Shell::updateTray()
{
    if (!tray()) { m_tray.reset(); return; }
    if (!m_tray) {
        m_tray = std::make_unique<Tray>();
        m_tray->icon.setIcon(trayIcon());
        m_tray->icon.setToolTip("Qroku Calmnote");
        m_tray->icon.setContextMenu(&m_tray->menu);
        connect(&m_tray->icon, &QSystemTrayIcon::activated, this, [this](QSystemTrayIcon::ActivationReason r) {
            if (r == QSystemTrayIcon::Trigger) emit toggleRequested();
        });
        connect(QGuiApplication::styleHints(), &QStyleHints::colorSchemeChanged, &m_tray->icon, [this] { m_tray->icon.setIcon(trayIcon()); });
    }
    QMenu &menu = m_tray->menu; // filled anew: the language may have changed
    menu.clear();
    menu.addAction(QGuiApplication::windowIcon(), tr("Show Qroku Calmnote"), this, &Shell::showRequested);
    menu.addAction(QIcon::fromTheme("document-new"), tr("New note"), this, [this] { emit createRequested(false); });
    menu.addAction(QIcon::fromTheme("view-task-add", QIcon::fromTheme("task-new")), tr("New to-do"), this, [this] { emit createRequested(true); });
    menu.addSeparator();
    if (m_updated && restarts()) menu.addAction(QIcon::fromTheme("system-reboot"), tr("Restart for the update"), this, &Shell::restartRequested);
    menu.addAction(QIcon::fromTheme("application-exit"), tr("Quit"), this, &Shell::quitRequested);
    m_tray->icon.show();
}
#endif

#ifdef Q_OS_ANDROID
static QString photoFile() { return QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation) + "/camera.jpg"; }

bool Shell::takePhoto()
{
    QFile::remove(photoFile());
    const QJniObject context = QNativeInterface::QAndroidApplication::context();
    const QJniObject file("java/io/File", "(Ljava/lang/String;)V", QJniObject::fromString(photoFile()).object<jstring>());
    const QJniObject authority = QJniObject::fromString(context.callObjectMethod("getPackageName", "()Ljava/lang/String;").toString() + ".qtprovider");
    const QJniObject uri = QJniObject::callStaticObjectMethod("androidx/core/content/FileProvider", "getUriForFile",
        "(Landroid/content/Context;Ljava/lang/String;Ljava/io/File;)Landroid/net/Uri;", context.object(), authority.object<jstring>(), file.object());
    if (!uri.isValid()) return false;
    QJniObject intent("android/content/Intent", "(Ljava/lang/String;)V", QJniObject::fromString("android.media.action.IMAGE_CAPTURE").object<jstring>());
    intent.callObjectMethod("putExtra", "(Ljava/lang/String;Landroid/os/Parcelable;)Landroid/content/Intent;", QJniObject::fromString("output").object<jstring>(), uri.object());
    intent.callObjectMethod("addFlags", "(I)Landroid/content/Intent;", jint(3)); // may read and write that one file
    QtAndroidPrivate::startActivity(intent, 4711, [this](int, int result, const QJniObject &) {
        if (result == -1 && QFileInfo(photoFile()).size() > 0) QMetaObject::invokeMethod(this, [this] { emit photoTaken(QUrl::fromLocalFile(photoFile())); }, Qt::QueuedConnection);
    });
    return !QJniEnvironment().checkAndClearExceptions();
}
void Shell::dropPhoto() { QFile::remove(photoFile()); }
#else
bool Shell::takePhoto() { return false; }
void Shell::dropPhoto() {}
#endif

// ---- the alarms of to-dos

int Shell::modifiers() const { return QGuiApplication::keyboardModifiers(); }

QVariantMap Shell::takeShared()
{
#ifdef Q_OS_ANDROID
    const QString s = QJniObject::callStaticMethod<jstring>("io/github/anifyuli/qroku/Activity", "takeShared").toString();
    return QJsonDocument::fromJson(s.toUtf8()).object().toVariantMap();
#else
    return {};
#endif
}

void Shell::openLink(const QUrl &url) { emit noteRequested(url.path()); }

#ifdef Q_OS_ANDROID
void Shell::setAlarms(const QVariantList &alarms)
{
    const QJniObject context = QNativeInterface::QAndroidApplication::context();
    QJniObject::callStaticMethod<void>("io/github/anifyuli/qroku/Alarms", "set", "(Landroid/content/Context;Ljava/lang/String;Ljava/lang/String;)V", context.object(),
        QJniObject::fromString(QString::fromUtf8(QJsonDocument(QJsonArray::fromVariantList(alarms)).toJson(QJsonDocument::Compact))).object<jstring>(),
        QJniObject::fromString(tr("Alarms")).object<jstring>());
    const double now = QDateTime::currentMSecsSinceEpoch();
    static bool asked = false; // once each time Qroku runs, and only when there is something to show
    if (asked || QNativeInterface::QAndroidApplication::sdkVersion() < 33 || std::none_of(alarms.begin(), alarms.end(), [&](const QVariant &a) { return a.toMap()["due"].toDouble() > now; })) return;
    asked = true;
    QtAndroidPrivate::requestPermission("android.permission.POST_NOTIFICATIONS").then(this, [this](QtAndroidPrivate::PermissionResult r) {
        if (r != QtAndroidPrivate::Authorized) emit alarmsRefused();
    });
}
void Shell::scheduleSync(int minutes, bool wifi)
{
    const QJniObject context = QNativeInterface::QAndroidApplication::context();
    QJniObject::callStaticMethod<void>("io/github/anifyuli/qroku/SyncJob", "schedule", "(Landroid/content/Context;IZ)V", context.object(), jint(minutes), jboolean(wifi));
}
void Shell::ring() {}
void Shell::notify(const QString &, const QString &, const QString &) {}
void Shell::noticeClicked(uint, const QString &) {}
void Shell::noticeToken(uint, const QString &) {}
void Shell::portalClicked(const QString &, const QString &, const QVariantList &) {}
#else
void Shell::scheduleSync(int, bool) {}
void Shell::setAlarms(const QVariantList &alarms)
{
    m_alarms = alarms;
    ring();
}

// Shows what has become due since the last time, and waits for the next one.
void Shell::ring()
{
    QSettings settings;
    const qint64 now = QDateTime::currentMSecsSinceEpoch(), until = settings.value("alarms/until", now).toLongLong();
    settings.setValue("alarms/until", now);
    qint64 next = 0;
    for (const QVariant &v : std::as_const(m_alarms)) {
        const QVariantMap a = v.toMap();
        const qint64 due = a["due"].toLongLong();
        if (due > now) next = next ? qMin(next, due) : due;
        else if (due > until) notify(a["id"].toString(), a["title"].toString(), QLocale().toString(QDateTime::fromMSecsSinceEpoch(due), QLocale::ShortFormat));
    }
    // A timer stands still while the computer sleeps, and the clock may be set: look each minute.
    if (next) m_alarmTimer.start(int(qMin<qint64>(next - now, 60000)));
    else m_alarmTimer.stop();
}

void Shell::noticeClicked(uint notice, const QString &)
{
    if (const QString id = m_notices.take(notice); !id.isEmpty()) emit noteRequested(id);
}
// Wayland lets a window come forward only with this; Qt reads it there.
void Shell::noticeToken(uint notice, const QString &token) { if (m_notices.contains(notice)) qputenv("XDG_ACTIVATION_TOKEN", token.toUtf8()); }
void Shell::portalClicked(const QString &id, const QString &, const QVariantList &) { emit noteRequested(id); }

void Shell::notify(const QString &id, const QString &title, const QString &when)
{
#ifdef QT_DBUS_LIB
    auto bus = QDBusConnection::sessionBus();
    if (qEnvironmentVariableIsSet("FLATPAK_ID")) {
        const QString service = "org.freedesktop.portal.Desktop", path = "/org/freedesktop/portal/desktop", interface = "org.freedesktop.portal.Notification";
        static const bool listening = bus.connect(service, path, interface, "ActionInvoked", this, SLOT(portalClicked(QString, QString, QVariantList)));
        Q_UNUSED(listening)
        auto m = QDBusMessage::createMethodCall(service, path, interface, "AddNotification");
        m << id << QVariantMap{{"title", title}, {"body", when}, {"priority", "high"}, {"default-action", "open"}};
        bus.send(m);
        return;
    }
    const QString service = "org.freedesktop.Notifications", path = "/org/freedesktop/Notifications";
    static const bool listening = bus.connect(service, path, service, "ActionInvoked", this, SLOT(noticeClicked(uint, QString)))
                                  && bus.connect(service, path, service, "ActivationToken", this, SLOT(noticeToken(uint, QString)));
    Q_UNUSED(listening)
    auto m = QDBusMessage::createMethodCall(service, path, service, "Notify");
    m << "Qroku Calmnote" << 0u << "qroku" << title << when << QStringList{"default", id == "update" && restarts() ? tr("Restart") : tr("Open")}
      << QVariantMap{{"desktop-entry", "qroku"}, {"category", id == "update" ? "x-qroku.update" : "x-qroku.alarm"}} << 0; // stays until it is seen
    auto *reply = new QDBusPendingCallWatcher(bus.asyncCall(m), this);
    connect(reply, &QDBusPendingCallWatcher::finished, this, [this, reply, id] {
        const QDBusPendingReply<uint> r = *reply;
        if (r.isValid()) m_notices.insert(r.value(), id);
        else if (id != "update") emit alarmsRefused();
        reply->deleteLater();
    });
#else
    // Windows and macOS show it for a tray icon; without the tray one comes just for this.
    static QSystemTrayIcon *own = nullptr;
    if (!m_tray && !own) { own = new QSystemTrayIcon(trayIcon(), this); own->show(); }
    QSystemTrayIcon *icon = m_tray ? &m_tray->icon : own;
    disconnect(icon, &QSystemTrayIcon::messageClicked, this, nullptr);
    connect(icon, &QSystemTrayIcon::messageClicked, this, [this, id] { emit noteRequested(id); }); // ponytail: of several at once, the last one's note
    icon->showMessage(title, when, QGuiApplication::windowIcon());
#endif
}
#endif
