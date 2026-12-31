// OneDrive as a target, personal or Microsoft 365, through Microsoft Graph. Everything here blocks,
// so it belongs in a worker thread, and throws Joplin::Failure. QThread::requestInterruption() stops it.
#pragma once
#include "sync.h"
#include <QStringList>
#include <QUrl>

namespace OneDrive {
struct Endpoints {
    QString login = "https://login.microsoftonline.com/common/oauth2/v2.0";
    QString graph = "https://graph.microsoft.com/v1.0";
};
extern Endpoints endpoints; // the tests put their own server here

struct Account { QString name, drive; }; // both empty: not signed in
// file: where the sign-in is kept, for this user's eyes only.
Account account(const QString &file);
// Lets the user sign in with their browser: open is called with the page. Returns the folders on the
// drive that Joplin seems to use.
QStringList signIn(const QString &file, const std::function<void(const QUrl &)> &open);
// folder: its path from the root, such as "Apps/Joplin". Made when first written to.
std::unique_ptr<Joplin::Target> target(const QString &file, const QString &folder);
}
