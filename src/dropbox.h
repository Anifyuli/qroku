// Dropbox as a target, through its HTTP API. Everything here blocks, so it belongs in a worker thread,
// and throws Joplin::Failure. QThread::requestInterruption() stops it.
#pragma once
#include "sync.h"
#include <QStringList>
#include <QUrl>

namespace Dropbox {
struct Endpoints {
    QString page = "https://www.dropbox.com/oauth2/authorize";
    QString api = "https://api.dropboxapi.com";
    QString content = "https://content.dropboxapi.com";
    quint16 port = 41201; // Dropbox sends the browser back only to an address that is registered, with its port
};
extern Endpoints endpoints; // the tests put their own server here

struct Account { QString name, id; }; // both empty: not signed in
// file: where the sign-in is kept, for this user's eyes only.
Account account(const QString &file);
// As OneDrive::signIn().
QStringList signIn(const QString &file, const std::function<void(const QUrl &)> &open);
// folder: its path from the root, such as "Apps/Joplin". Made when first written to.
std::unique_ptr<Joplin::Target> target(const QString &file, const QString &folder);
}
