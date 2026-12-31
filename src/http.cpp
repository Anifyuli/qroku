#include "http.h"
#include <QDeadlineTimer>
#include <QEventLoop>
#include <QFile>
#include <QJsonDocument>
#include <QNetworkReply>
#include <QSaveFile>
#include <QThread>
#include <QTimer>

namespace Http {
using Joplin::Failure;

void mayGoOn() { if (QThread::currentThread()->isInterruptionRequested()) throw Failure{"stopped"}; }


QString encoded(const QString &path)
{
    QStringList out;
    for (const QString &part : path.split('/', Qt::SkipEmptyParts)) out << QString::fromLatin1(QUrl::toPercentEncoding(part));
    return out.join('/');
}

QString tagged(QString etag)
{
    etag = etag.trimmed();
    if (etag.startsWith("W/")) etag.remove(0, 2);
    return etag.isEmpty() || etag.startsWith('"') ? etag : '"' + etag + '"';
}

void saveSecret(const QString &file, const QJsonObject &o)
{
    QSaveFile f(file);
    if (!f.open(QIODevice::WriteOnly) || !f.setPermissions(QFile::ReadOwner | QFile::WriteOwner)) throw Failure{f.errorString()};
    f.write(QJsonDocument(o).toJson());
    if (!f.commit()) throw Failure{f.errorString()};
}

QJsonObject loadSecret(const QString &file)
{
    QFile f(file);
    return f.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(f.readAll()).object() : QJsonObject();
}

Answer Client::exchange(const QByteArray &method, const QUrl &url, const Headers &headers, QIODevice *in, QIODevice *out, int silence)
{
    for (int tried = 0;; ++tried) {
        mayGoOn();
        if (in) in->seek(0);
        QNetworkRequest request(url);
        request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
        request.setTransferTimeout(silence);
        request.setRawHeader("User-Agent", "Qroku");
        for (const auto &[key, value] : headers) request.setRawHeader(key, value);
        const std::unique_ptr<QNetworkReply> reply(m_net.sendCustomRequest(request, method, in));

        QEventLoop loop;
        QTimer watch;
        bool full = false;
        const auto status = [&] { return reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt(); };
        const auto drain = [&] {
            if (!out || status() != 200) return;
            const QByteArray part = reply->readAll();
            if (!full && out->write(part) != part.size()) { full = true; reply->abort(); }
        };
        QObject::connect(reply.get(), &QNetworkReply::readyRead, &loop, drain);
        QObject::connect(reply.get(), &QNetworkReply::finished, &loop, &QEventLoop::quit);
        QObject::connect(&watch, &QTimer::timeout, &loop, [&] { if (QThread::currentThread()->isInterruptionRequested()) reply->abort(); });
        watch.start(200);
        if (!reply->isFinished()) loop.exec();
        mayGoOn();
        if (full) throw Failure{out->errorString()};
        drain();
        if (full) throw Failure{out->errorString()};
        // Below 100 the connection failed, maybe halfway; from there on it is the server's answer.
        if (reply->error() == QNetworkReply::OperationCanceledError) throw Failure{"no answer from " + url.host()};
        if (!status() || (reply->error() != QNetworkReply::NoError && reply->error() < 100)) throw Failure{reply->errorString()};

        const int code = status();
        if ((code == 429 || code == 502 || code == 503 || code == 504) && tried < 5) {
            bool given = false;
            int wait = reply->rawHeader("Retry-After").toInt(&given);
            if (!given) wait = 1 << tried;
            if (wait > 120) throw Failure{QString("%1 is busy and asks to wait %2 minutes").arg(url.host()).arg((wait + 59) / 60)};
            for (QDeadlineTimer until(qint64(wait) * 1000); !until.hasExpired(); QThread::msleep(50)) mayGoOn();
            continue;
        }
        return {code, reply->readAll(), reply->rawHeader("Location"), reply->rawHeader("ETag")};
    }
}
}
