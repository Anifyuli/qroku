// Qroku Calmnote: Markdown notes and to-dos.
#include "store.h"
#include <QDir>
#include <QFontDatabase>
#include <QGuiApplication>
#include <QIcon>
#include <QLocalServer>
#include <QLocalSocket>
#include <QPalette>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QStandardPaths>
#include <QTranslator>

// Qt renders Markdown links in the application palette's colour, which QML cannot set.
class Shell : public QObject {
    Q_OBJECT
public:
    Q_INVOKABLE void setLinkColor(const QColor &c)
    {
        QPalette p = QGuiApplication::palette();
        if (p.color(QPalette::Link) == c) return;
        p.setColor(QPalette::Link, c);
        QGuiApplication::setPalette(p);
    }
};

int main(int argc, char *argv[])
{
    QGuiApplication::setHighDpiScaleFactorRoundingPolicy(Qt::HighDpiScaleFactorRoundingPolicy::PassThrough);
    QCoreApplication::setOrganizationName("Qroku");
    QCoreApplication::setApplicationName("Calmnote");
    QCoreApplication::setApplicationVersion(QROKU_VERSION);
    QGuiApplication::setDesktopFileName(qEnvironmentVariable("FLATPAK_ID", "qroku"));
    QGuiApplication app(argc, argv);
    app.setApplicationDisplayName("Qroku Calmnote");
    app.setWindowIcon(QIcon::fromTheme("qroku", QIcon(":/qt/qml/Qroku/data/qroku.svg")));

    const QString dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    QDir().mkpath(dir);

#ifndef Q_OS_ANDROID
    // One window per collection: two editors on one note would overwrite each other.
    // The socket sits next to the notes, in a folder only this user can reach.
    QFile::setPermissions(dir, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    const QString socket = dir + "/qroku.sock";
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

    QTranslator translator;
    if (translator.load(QLocale(), "qroku", "_", ":/i18n")) app.installTranslator(&translator);
    QQuickStyle::setStyle("Material");
    QFontDatabase::addApplicationFont(":/qt/qml/Qroku/data/fonts/Roboto.ttf");

    Store store(dir + "/qroku.sqlite");
    Shell shell;
    QQmlApplicationEngine engine;
    engine.rootContext()->setContextProperty(QStringLiteral("shell"), &shell);
    engine.rootContext()->setContextProperty(QStringLiteral("store"), &store);
    QObject::connect(&engine, &QQmlApplicationEngine::objectCreationFailed, &app, [] { QCoreApplication::exit(2); }, Qt::QueuedConnection);
    engine.loadFromModule("Qroku", "Main");

#ifndef Q_OS_ANDROID
    QObject::connect(&server, &QLocalServer::newConnection, &app, [&] {
        server.nextPendingConnection()->deleteLater();
        if (auto *w = qobject_cast<QQuickWindow *>(engine.rootObjects().value(0))) { w->show(); w->raise(); w->requestActivate(); }
    });
#endif
    return app.exec();
}

#include "main.moc"
