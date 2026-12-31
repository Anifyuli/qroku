// Nextcloud and other WebDAV servers as a target. Blocks and throws like http.h.
#pragma once
#include "sync.h"

namespace WebDav {
struct Login { QString url, user, password; };
Login login(const QString &file); // all empty: none
void save(const QString &file, const Login &login);
// The folder's address from what the user typed; "" if that is none. A Nextcloud needs only its own address.
QString address(const QString &typed, bool nextcloud, const QString &folder = {});
std::unique_ptr<Joplin::Target> target(const Login &login);
}
