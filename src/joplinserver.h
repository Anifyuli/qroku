// Joplin Server and Joplin Cloud as a target. Blocks and throws like http.h.
#pragma once
#include "sync.h"
#include <QUrl>

namespace JoplinServer {
inline const QString kCloud = "https://api.joplincloud.com";
struct Account { QString url, id, name; }; // all empty: nobody is signed in
Account account(const QString &file);
QString address(const QString &typed); // the server's, or "" if this is none
// Has the user allow Qroku in the browser, which open() shows the page in; Qroku never sees the password.
void signIn(const QString &file, const QString &url, const std::function<void(const QUrl &)> &open);
void signOut(const QString &file); // forgets it here
std::unique_ptr<Joplin::Target> target(const QString &file);
}
