#include "http.h"
#include <QCryptographicHash>
#include <QDeadlineTimer>
#include <QEventLoop>
#include <QFile>
#include <QJsonDocument>
#include <QNetworkReply>
#include <QRandomGenerator>
#include <QSaveFile>
#include <QTcpServer>
#include <QTcpSocket>
#include <QThread>
#include <QTimer>
#include <QUrlQuery>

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

QByteArray form(const Fields &fields)
{
    QByteArray out; // by hand: QUrlQuery leaves a "+" as it is, which a form reads as a space
    for (const auto &[key, value] : fields) out += (out.isEmpty() ? "" : "&") + key.toUtf8() + '=' + QUrl::toPercentEncoding(value);
    return out;
}

namespace {
QString randomText() // 256 bits
{
    QByteArray bytes(32, 0);
    QRandomGenerator::system()->generate(reinterpret_cast<quint32 *>(bytes.data()), reinterpret_cast<quint32 *>(bytes.data() + bytes.size()));
    return QString::fromLatin1(bytes.toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals));
}

// The browser comes back to this address with the code.
QString waitForCode(const QString &who, QTcpServer &server, const QString &state)
{
    for (QDeadlineTimer until(10 * 60 * 1000); !until.hasExpired();) {
        mayGoOn();
        if (!server.waitForNewConnection(200)) continue;
        const std::unique_ptr<QTcpSocket> socket(server.nextPendingConnection());
        QByteArray request;
        while (!request.contains("\r\n") && request.size() < 16384 && socket->waitForReadyRead(2000)) request += socket->readAll();
        const QUrlQuery query(QUrl::fromEncoded(request.split(' ').value(1)));
        const auto field = [&](const char *key) { return query.queryItemValue(key, QUrl::FullyDecoded); };
        const bool ours = field("state") == state; // anything else is not an answer to us
        const QString code = ours ? field("code") : QString(), error = ours ? field("error") : QString();
        const QByteArray text = !code.isEmpty() ? "Almost done. You can close this page and go back to Qroku." : !error.isEmpty() ? "Not signed in. You can close this page and go back to Qroku." : "Nothing here.";
        const QByteArray page = "<!DOCTYPE html><meta name=viewport content='width=device-width'><title>Qroku</title><p style='font:18px sans-serif;margin:3em'>" + text;
        socket->write((code.isEmpty() && error.isEmpty() ? "HTTP/1.1 404 Not Found" : "HTTP/1.1 200 OK") + QByteArray("\r\nContent-Type: text/html; charset=utf-8\r\nConnection: close\r\nContent-Length: ")
                      + QByteArray::number(page.size()) + "\r\n\r\n" + page);
        socket->disconnectFromHost();
        if (socket->state() != QAbstractSocket::UnconnectedState) socket->waitForDisconnected(2000);
        if (!code.isEmpty()) return code;
        if (error == "access_denied") throw Failure{"the sign-in was cancelled"};
        if (!error.isEmpty()) throw Failure{who + " refused the sign-in: " + field("error_description").replace('+', ' ').section("\r\n", 0, 0)};
    }
    throw Failure{"nobody signed in"};
}
}

Login browse(const QString &who, const QString &page, Fields fields, const std::function<void(const QUrl &)> &open, quint16 port)
{
    QTcpServer server;
    if (!server.listen(QHostAddress::LocalHost, port)) throw Failure{server.errorString()};
    Login out{{}, "http://localhost:" + QString::number(server.serverPort()), randomText()};
    const QString state = randomText();
    const QString challenge = QString::fromLatin1(QCryptographicHash::hash(out.verifier.toLatin1(), QCryptographicHash::Sha256).toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals));
    fields << Fields{{"response_type", "code"}, {"redirect_uri", out.back}, {"state", state}, {"code_challenge", challenge}, {"code_challenge_method", "S256"}};
    open(QUrl::fromEncoded(page.toUtf8() + '?' + form(fields)));
    out.code = waitForCode(who, server, state);
    return out;
}
}
