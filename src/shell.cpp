#include "shell.h"
#include <QBuffer>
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
struct Shell::Tray { QMenu menu; QSystemTrayIcon icon; };
#else
#include <QCoreApplication>
#include <QJniObject>
#include <QtCore/private/qandroidextras_p.h>
struct Shell::Tray {};
#endif

Shell::Shell(QObject *parent) : QObject(parent) { qApp->installEventFilter(this); }
Shell::~Shell() = default;

bool Shell::eventFilter(QObject *o, QEvent *e)
{
    if (o == qApp && e->type() == QEvent::ApplicationFontChange) emit changed();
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
    const qreal px = QFontInfo(QFontDatabase::systemFont(QFontDatabase::GeneralFont)).pixelSize();
    // Steps of 5 %, so the rounding of a pixel size doesn't count as a wish. Limits: what fits the layout.
    return px > 0 ? std::clamp(std::round(px / (10 * 96 / 72.0) * 20) / 20, 0.85, 1.5) : 1;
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
    if (!light) svg.replace("#2e3436", "#fcfcfc");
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
