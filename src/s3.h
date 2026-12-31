// A bucket on Amazon S3, or on anything that speaks the same, as a target. Blocks and throws like http.h.
#pragma once
#include "http.h"
#include "sync.h"

namespace S3 {
struct Login {
    QString url, bucket, region, key, secret; // url: of the service, without the bucket
    bool pathStyle = false; // the bucket's name goes into the path, not in front of the host
};
Login login(const QString &file); // all empty: none
void save(const QString &file, const Login &login);
// The service's address from what the user typed, "" if that is none or the bucket cannot be called so.
QString address(const QString &typed, const QString &bucket);
QString region(const QString &url); // a guess from the address
std::unique_ptr<Joplin::Target> target(const Login &login);
// The Authorization header of Signature Version 4. headers: all that are signed, host included. time: yyyyMMddTHHmmssZ.
QByteArray signature(const QByteArray &method, const QUrl &url, Http::Headers headers, const QByteArray &bodyHash, const QByteArray &time, const Login &login);
}
