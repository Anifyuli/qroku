// Requests for the sync targets. They block, so they belong in a worker thread, and throw Joplin::Failure.
// QThread::requestInterruption() stops them.
#pragma once
#include "connection.h"
#include <QJsonObject>
#include <QNetworkAccessManager>

namespace Http {
struct Answer {
    int status = 0;
    QByteArray body, location, etag;
};
using Headers = QList<QPair<QByteArray, QByteArray>>;

class Client {
public:
    // Waits and tries again when the server is busy. in: what to send. out: gets the body of a 200, instead of the answer.
    // Redirects are not followed: what the headers hold is for this server only. silence: for how long the server may say nothing, in ms.
    Answer exchange(const QByteArray &method, const QUrl &url, const Headers &headers, QIODevice *in = nullptr, QIODevice *out = nullptr, int silence = 60000);
private:
    QNetworkAccessManager m_net;
};

void mayGoOn(); // throws if the thread has been asked to stop
QString encoded(const QString &path); // each part, without a slash at either end
// An ETag as it goes into If-Match. Some come without quotation marks, some weak: Apache's for a second only, which is no change.
QString tagged(QString etag);
// Sign-ins, in a file that only this user can read.
// ponytail: as Joplin does on Linux. The desktop's keyring (Secret Service) would also keep it from
// other programs of the same user.
void saveSecret(const QString &file, const QJsonObject &o);
QJsonObject loadSecret(const QString &file);
}
