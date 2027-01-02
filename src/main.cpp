// Qroku Calmnote: Markdown notes and to-dos.
#include "clipper.h"
#include "mcp.h"
#include "richtext.h"
#include "vi.h"
#include "shell.h"
#include "store.h"
#include <QCryptographicHash>
#include <QDir>
#include <QFontDatabase>
#include <QGuiApplication>
#include <QIcon>
#include <QLocalServer>
#include <QLocalSocket>
#include <QProcess>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>
#include <QStandardPaths>
#ifdef Q_OS_ANDROID
using App = QGuiApplication;
#else
#include <QApplication> // the tray menu is a widget
#include <QSettings>
#include <chrono>
#include <iostream>
#include <mutex>
#include <string>
#include <thread>
#ifdef Q_OS_WIN
#include <fcntl.h>
#include <io.h>
#endif
using App = QApplication;
#endif

#ifdef Q_OS_ANDROID
#include <QJniObject>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSettings>

// SyncService.java runs this, with no window. Main.qml reads the settings anew when Qroku comes back.
static int syncOnce(int argc, char *argv[])
{
    QCoreApplication app(argc, argv);
    QSettings settings;
    settings.beginGroup("sync");
    Store store(QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation) + "/qroku.sqlite");
    const QString where = settings.value("folder").toString();
    QJniObject alarms;
    if (store.ready() && !where.isEmpty()) {
        QObject::connect(&store, &Store::synced, &app, [&](const QVariantMap &r) {
            const QString error = r["error"].toString();
            qInfo("synchronised in the background: %d up, %d down %s", r["uploaded"].toInt() + r["removedThere"].toInt(), r["downloaded"].toInt() + r["removedHere"].toInt(), qPrintable(error));
            if (error.isEmpty()) settings.setValue("last", double(QDateTime::currentMSecsSinceEpoch()));
            QVariantList coming; // what the alarms' broadcast can carry
            for (const QVariant &a : store.alarms()) if (coming.size() < 500 && a.toMap()["due"].toLongLong() > QDateTime::currentMSecsSinceEpoch()) coming << a;
            alarms = QJniObject::fromString(QString::fromUtf8(QJsonDocument(QJsonArray::fromVariantList(coming)).toJson(QJsonDocument::Compact)));
            app.quit();
        });
        store.sync(where, settings.value("conflicts", "Conflicts").toString());
        app.exec();
    }
    settings.sync();
    const QJniObject context = QNativeInterface::QAndroidApplication::context();
    QJniObject::callStaticMethod<void>("io/github/anifyuli/qroku/SyncService", "done", "(Landroid/content/Context;Ljava/lang/String;)V", context.object(), alarms.object<jstring>());
    return 0;
}
#endif

#ifndef Q_OS_ANDROID
// The running app's address. It sits next to the notes, in a folder only this user can reach.
static QString address(const QString &dir)
{
#ifdef Q_OS_WIN
    return "qroku-" + QCryptographicHash::hash(dir.toUtf8(), QCryptographicHash::Sha256).toHex().left(32); // a pipe's name, not a file
#else
    return dir + "/qroku.sock";
#endif
}

// An AI app runs this, with no window: see mcp.h.
static int serveAi(int argc, char *argv[])
{
    QCoreApplication app(argc, argv);
    const auto allowed = [](const char *key, bool usual) { return QSettings().value(key, usual).toBool(); };
    if (!allowed("ai/on", true)) { fputs("Switched off in Qroku: Settings, AI apps.\n", stderr); return 1; }
#ifdef Q_OS_WIN
    _setmode(_fileno(stdin), _O_BINARY);
    _setmode(_fileno(stdout), _O_BINARY);
#endif
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    QDir().mkpath(dir);
    Store store(dir + "/qroku.sqlite");
    if (!store.ready()) return 2;
    Mcp mcp(store, [&] { return allowed("ai/write", false); }, [&] {
        QLocalSocket s; // the open window shows what has changed
        s.connectToServer(address(dir));
        if (s.waitForConnected(500)) { s.write("changed"); s.waitForBytesWritten(500); s.disconnectFromServer(); }
    });
    static std::mutex working;
    std::thread([&allowed] { // switched off while it runs: nothing of it stays
        for (;;) {
            std::this_thread::sleep_for(std::chrono::seconds(3));
            const std::lock_guard lock(working);
            if (!allowed("ai/on", true)) std::_Exit(0);
        }
    }).detach();
    for (std::string line; std::getline(std::cin, line);) {
        const std::lock_guard lock(working);
        if (QByteArray::fromStdString(line).trimmed().isEmpty()) continue;
        if (QByteArray out = mcp.answer(QByteArray::fromStdString(line)); !out.isEmpty()) {
            out += '\n';
            fwrite(out.constData(), 1, size_t(out.size()), stdout);
            fflush(stdout);
        }
    }
    fflush(stdout);
    std::_Exit(0); // the thread above has no other end
}
#endif

static int run(int argc, char *argv[])
{
#ifdef Q_OS_ANDROID
    if (argc > 1 && QByteArray(argv[1]) == "--sync") {
        QCoreApplication::setOrganizationName("Qroku");
        QCoreApplication::setApplicationName("Calmnote");
        return syncOnce(argc, argv);
    }
#endif
    QGuiApplication::setHighDpiScaleFactorRoundingPolicy(Qt::HighDpiScaleFactorRoundingPolicy::PassThrough);
    QCoreApplication::setOrganizationName("Qroku");
    QCoreApplication::setApplicationName("Calmnote");
    QCoreApplication::setApplicationVersion(QROKU_VERSION);
    QGuiApplication::setDesktopFileName(qEnvironmentVariable("FLATPAK_ID", "qroku"));
#ifndef Q_OS_ANDROID
    if (argc > 1 && QByteArray(argv[1]) == "--mcp") return serveAi(argc, argv);
#endif
    App app(argc, argv);
#ifndef Q_OS_ANDROID
    app.setQuitOnLastWindowClosed(false); // closing goes to the tray; Main.qml quits otherwise
#endif
    app.setApplicationDisplayName("Qroku Calmnote");
    app.setWindowIcon(QIcon::fromTheme("qroku", QIcon(":/qt/qml/Qroku/data/qroku.svg")));

    const QString dir = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    QDir().mkpath(dir);

#ifndef Q_OS_ANDROID
    // One window per collection: two editors on one note would overwrite each other.
    QFile::setPermissions(dir, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    const QString socket = address(dir);
    {
        QLocalSocket s;
        s.connectToServer(socket);
        if (s.waitForConnected(500)) return 0; // the running one shows its window
    }
    QLocalServer server;
    server.setSocketOptions(QLocalServer::UserAccessOption);
    QLocalServer::removeServer(socket); // stale: connecting above failed
    if (!server.listen(socket)) qWarning("no single-instance socket: %s", qPrintable(server.errorString()));
#endif

    Shell shell;
    shell.translate();
    QQuickStyle::setStyle("Material");
    QFontDatabase::addApplicationFont(":/qt/qml/Qroku/data/fonts/Roboto.ttf");

    Store store(dir + "/qroku.sqlite");
    Editor editor(dir + "/resources");
    Vi vi;
    Clipper clipper(store, dir + "/clipper.json");
    QQmlApplicationEngine engine;
    QObject::connect(&shell, &Shell::languageChanged, &engine, [&] { shell.translate(&engine); });
    engine.rootContext()->setContextProperty(QStringLiteral("shell"), &shell);
    engine.rootContext()->setContextProperty(QStringLiteral("store"), &store);
    engine.rootContext()->setContextProperty(QStringLiteral("richText"), &editor);
    engine.rootContext()->setContextProperty(QStringLiteral("vi"), &vi);
    engine.rootContext()->setContextProperty(QStringLiteral("clipper"), &clipper);
    QObject::connect(&engine, &QQmlApplicationEngine::objectCreationFailed, &app, [] { QCoreApplication::exit(2); }, Qt::QueuedConnection);
    engine.loadFromModule("Qroku", "Main");

#ifndef Q_OS_ANDROID
    QObject::connect(&server, &QLocalServer::newConnection, &app, [&] {
        auto *s = server.nextPendingConnection();
        QObject::connect(s, &QLocalSocket::disconnected, &app, [&, s] {
            if (s->readAll() == "changed") emit store.changedOutside(); // by an AI app
            else emit shell.showRequested(); // a second start
            s->deleteLater();
        });
        if (s->state() == QLocalSocket::UnconnectedState) emit s->disconnected(); // gone before we looked
    });
#endif
    return app.exec();
}

int main(int argc, char *argv[])
{
    const int code = run(argc, argv);
#if QT_CONFIG(process)
    if (code == Shell::Restart) return QProcess::startDetached(Shell::program(), {}) ? 0 : 1; // only now: the notes are closed, and so is the single-instance socket
#endif
    return code;
}
