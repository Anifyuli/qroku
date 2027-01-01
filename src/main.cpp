// Qroku Calmnote: Markdown notes and to-dos.
#include "richtext.h"
#include "shell.h"
#include "store.h"
#include <QCryptographicHash>
#include <QDir>
#include <QFontDatabase>
#include <QGuiApplication>
#include <QIcon>
#include <QLocalServer>
#include <QLocalSocket>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>
#include <QStandardPaths>
#ifdef Q_OS_ANDROID
using App = QGuiApplication;
#else
#include <QApplication> // the tray menu is a widget
using App = QApplication;
#endif

int main(int argc, char *argv[])
{
    QGuiApplication::setHighDpiScaleFactorRoundingPolicy(Qt::HighDpiScaleFactorRoundingPolicy::PassThrough);
    QCoreApplication::setOrganizationName("Qroku");
    QCoreApplication::setApplicationName("Calmnote");
    QCoreApplication::setApplicationVersion(QROKU_VERSION);
    QGuiApplication::setDesktopFileName(qEnvironmentVariable("FLATPAK_ID", "qroku"));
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
    // The socket sits next to the notes, in a folder only this user can reach.
    QFile::setPermissions(dir, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
#ifdef Q_OS_WIN
    const QString socket = "qroku-" + QCryptographicHash::hash(dir.toUtf8(), QCryptographicHash::Sha256).toHex().left(32); // a pipe's name, not a file
#else
    const QString socket = dir + "/qroku.sock";
#endif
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
    QQmlApplicationEngine engine;
    QObject::connect(&shell, &Shell::languageChanged, &engine, [&] { shell.translate(&engine); });
    engine.rootContext()->setContextProperty(QStringLiteral("shell"), &shell);
    engine.rootContext()->setContextProperty(QStringLiteral("store"), &store);
    engine.rootContext()->setContextProperty(QStringLiteral("richText"), &editor);
    QObject::connect(&engine, &QQmlApplicationEngine::objectCreationFailed, &app, [] { QCoreApplication::exit(2); }, Qt::QueuedConnection);
    engine.loadFromModule("Qroku", "Main");

#ifndef Q_OS_ANDROID
    QObject::connect(&server, &QLocalServer::newConnection, &app, [&] {
        server.nextPendingConnection()->deleteLater();
        emit shell.showRequested();
    });
#endif
    return app.exec();
}
