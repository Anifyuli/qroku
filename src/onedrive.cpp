#include "onedrive.h"
#include "connection.h"
#include <QBuffer>
#include <QCryptographicHash>
#include <QDeadlineTimer>
#include <QEventLoop>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QRandomGenerator>
#include <QSaveFile>
#include <QSet>
#include <QTcpServer>
#include <QTcpSocket>
#include <QThread>
#include <QTimer>
#include <QUrlQuery>

namespace OneDrive {
using Joplin::Failure;
Endpoints endpoints;

namespace {
// Qroku's own registration at Microsoft: a public client, so there is no secret to keep.
const QString kClient = "20e0d178-9592-423d-b03b-f4bb47881726";
const QString kScope = "Files.ReadWrite offline_access";

void mayGoOn() { if (QThread::currentThread()->isInterruptionRequested()) throw Failure{"stopped"}; }

QByteArray form(const QList<QPair<QString, QString>> &fields)
{
    QByteArray out; // by hand: QUrlQuery leaves a "+" as it is, which a form reads as a space
    for (const auto &[key, value] : fields) out += (out.isEmpty() ? "" : "&") + key.toUtf8() + '=' + QUrl::toPercentEncoding(value);
    return out;
}

struct Answer {
    int status = 0;
    QByteArray body, location;
    QJsonObject json() const { return QJsonDocument::fromJson(body).object(); }
    [[noreturn]] void fail() const
    {
        const QString said = json()["error"].toObject()["message"].toString();
        throw Failure{QString("OneDrive answered %1").arg(status) + (said.isEmpty() ? "" : ": " + said)};
    }
};

class Session {
public:
    explicit Session(const QString &file) : m_file(file)
    {
        QFile f(file);
        if (f.open(QIODevice::ReadOnly)) m_saved = QJsonDocument::fromJson(f.readAll()).object();
    }
    const QJsonObject &saved() const { return m_saved; }

    void token(QList<QPair<QString, QString>> fields)
    {
        fields << qMakePair(QString("client_id"), kClient) << qMakePair(QString("scope"), kScope);
        QBuffer body;
        body.setData(form(fields));
        body.open(QIODevice::ReadOnly);
        const Answer a = exchange("POST", QUrl(endpoints.login + "/token"), {{"Content-Type", "application/x-www-form-urlencoded"}}, &body);
        const auto json = a.json();
        m_access = json["access_token"].toString().toUtf8();
        if (m_access.isEmpty()) {
            const QString error = json["error"].toString();
            if (error == "invalid_grant" || error == "interaction_required") throw Failure{"the sign-in to OneDrive is no longer valid. Sign in again"};
            throw Failure{"Microsoft refused the sign-in: " + (error.isEmpty() ? QString::number(a.status) : json["error_description"].toString(error).section("\r\n", 0, 0))};
        }
        const QString refresh = json["refresh_token"].toString();
        if (!refresh.isEmpty() && refresh != m_saved["refresh"].toString()) {
            m_saved["refresh"] = refresh;
            if (m_saved.contains("drive")) save(); // a new one with every use; signing in saves at its end
        }
    }
    void renew()
    {
        const QString refresh = m_saved["refresh"].toString();
        if (refresh.isEmpty()) throw Failure{"not signed in to OneDrive"};
        token({{"grant_type", "refresh_token"}, {"refresh_token", refresh}});
    }
    void setAccount(const QString &name, const QString &drive)
    {
        m_saved["name"] = name;
        m_saved["drive"] = drive;
        save();
    }

    // To Graph, with the token. path: what follows the version, or a whole address that Graph gave.
    Answer call(const QByteArray &method, const QString &path, const QList<QPair<QByteArray, QByteArray>> &headers = {}, QIODevice *in = nullptr)
    {
        const QUrl url(path.startsWith('/') ? endpoints.graph + path : path);
        if (!url.toString().startsWith(endpoints.graph + '/')) throw Failure{"OneDrive gave an address outside Microsoft Graph"}; // not with our token
        for (bool again = true;; again = false) {
            auto all = headers;
            all.append({"Authorization", "Bearer " + m_access});
            const Answer a = exchange(method, url, all, in);
            if (a.status != 401 || !again) return a;
            renew(); // it lasts about an hour
        }
    }
    // An address that carries its own permission: it must not see the token.
    Answer download(const QUrl &url, QIODevice &out) { return exchange("GET", url, {}, nullptr, &out); }

private:
    void save()
    {
        // ponytail: a file only this user can read, as Joplin does on Linux. The desktop's keyring
        // (Secret Service) would also keep it from other programs of the same user.
        QSaveFile f(m_file);
        if (!f.open(QIODevice::WriteOnly) || !f.setPermissions(QFile::ReadOwner | QFile::WriteOwner)) throw Failure{f.errorString()};
        f.write(QJsonDocument(m_saved).toJson());
        if (!f.commit()) throw Failure{f.errorString()};
    }

    Answer exchange(const QByteArray &method, const QUrl &url, const QList<QPair<QByteArray, QByteArray>> &headers, QIODevice *in = nullptr, QIODevice *out = nullptr)
    {
        for (int tried = 0;; ++tried) {
            mayGoOn();
            if (in) in->seek(0);
            QNetworkRequest request(url);
            request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
            request.setTransferTimeout(60000); // without a sign of life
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
                if (wait > 120) throw Failure{QString("OneDrive is busy and asks to wait %1 minutes").arg((wait + 59) / 60)};
                for (QDeadlineTimer until(qint64(wait) * 1000); !until.hasExpired(); QThread::msleep(50)) mayGoOn();
                continue;
            }
            return {code, reply->readAll(), reply->rawHeader("Location")};
        }
    }

    QString m_file;
    QJsonObject m_saved;
    QByteArray m_access;
    QNetworkAccessManager m_net;
};

QString encoded(const QString &path)
{
    QStringList out;
    for (const QString &part : path.split('/', Qt::SkipEmptyParts)) out << QString::fromLatin1(QUrl::toPercentEncoding(part));
    return out.join('/');
}

class DriveTarget : public Joplin::Target {
public:
    DriveTarget(const QString &file, const QString &folder) : m_session(file), m_folder(folder)
    {
        if (encoded(folder).isEmpty()) throw Failure{"no OneDrive folder is chosen"};
        m_session.renew();
    }

    QHash<QString, QString> list() override
    {
        QHash<QString, QString> out;
        for (QString next = item({}) + ":/children?$top=1000&$select=name,file,cTag,eTag"; !next.isEmpty();) {
            const Answer a = m_session.call("GET", next);
            if (a.status == 404) return {}; // no such folder yet; the caller knows whether there should be one
            if (a.status != 200) a.fail();
            const auto json = a.json();
            if (!json["value"].isArray()) throw Failure{"OneDrive gave a list that cannot be read"};
            for (const auto &v : json["value"].toArray()) if (v.toObject().contains("file")) out.insert(v.toObject()["name"].toString(), version(v.toObject()));
            next = json["@odata.nextLink"].toString();
        }
        return out;
    }

    bool read(const QString &name, QIODevice &out) override
    {
        Answer a = m_session.call("GET", item(name) + ":/content");
        if (a.status == 404) return false;
        if (a.status == 302) {
            a = m_session.download(QUrl::fromEncoded(a.location), out);
            if (a.status == 404) return false; // removed in between
            if (a.status != 200) a.fail();
            return true;
        }
        if (a.status != 200) a.fail();
        if (out.write(a.body) != a.body.size()) throw Failure{out.errorString()};
        return true;
    }

    // ponytail: one request takes up to 250 MB. An upload session would take more.
    QString write(const QString &name, QIODevice &in, const QString &expected) override
    {
        if (in.size() > 250'000'000) throw Failure{"an attachment is larger than 250 MB, which Qroku cannot send to OneDrive yet"};
        makeFolder(name.contains('/') ? m_folder + '/' + name.section('/', 0, -2) : m_folder);
        const bool fresh = !expected.isNull() && expected.isEmpty();
        QList<QPair<QByteArray, QByteArray>> headers{{"Content-Type", "application/octet-stream"}};
        if (!expected.isEmpty()) headers.append({"If-Match", expected.toUtf8()});
        const Answer a = m_session.call("PUT", item(name) + ":/content" + (fresh ? "?@microsoft.graph.conflictBehavior=fail" : ""), headers, &in);
        if (!expected.isNull() && (a.status == 412 || a.status == 409)) return {};
        if (a.status != 200 && a.status != 201) a.fail();
        const QString now = version(a.json());
        if (now.isEmpty()) throw Failure{"OneDrive did not say which version it saved"};
        return now;
    }

    void remove(const QString &name) override // to OneDrive's recycle bin
    {
        const Answer a = m_session.call("DELETE", item(name));
        if (a.status != 204 && a.status != 404) a.fail();
    }

private:
    QString item(const QString &name) const { return "/me/drive/root:/" + encoded(m_folder + '/' + name); }
    // The content's tag: Joplin sets a file's time after writing it, which changes only the other one.
    static QString version(const QJsonObject &o) { return o["cTag"].toString(o["eTag"].toString()); }

    void makeFolder(const QString &path)
    {
        if (m_made.contains(path)) return;
        QString above;
        for (const QString &part : path.split('/', Qt::SkipEmptyParts)) {
            const QString here = above.isEmpty() ? part : above + '/' + part;
            if (!m_made.contains(here)) {
                QBuffer body;
                body.setData(QJsonDocument(QJsonObject{{"name", part}, {"folder", QJsonObject()}, {"@microsoft.graph.conflictBehavior", "fail"}}).toJson());
                body.open(QIODevice::ReadOnly);
                const Answer a = m_session.call("POST", above.isEmpty() ? "/me/drive/root/children" : "/me/drive/root:/" + encoded(above) + ":/children", {{"Content-Type", "application/json"}}, &body);
                if (a.status != 201 && a.status != 409) a.fail(); // 409: it is there
                m_made.insert(here);
            }
            above = here;
        }
        m_made.insert(path);
    }

    Session m_session;
    QString m_folder;
    QSet<QString> m_made;
};

QString randomText() // 256 bits
{
    QByteArray bytes(32, 0);
    QRandomGenerator::system()->generate(reinterpret_cast<quint32 *>(bytes.data()), reinterpret_cast<quint32 *>(bytes.data() + bytes.size()));
    return QString::fromLatin1(bytes.toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals));
}

// The browser comes back to this address with the code.
QString waitForCode(QTcpServer &server, const QString &state)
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
        if (!error.isEmpty()) throw Failure{"Microsoft refused the sign-in: " + field("error_description").replace('+', ' ').section("\r\n", 0, 0)};
    }
    throw Failure{"nobody signed in"};
}
}

Account account(const QString &file)
{
    const Session s(file);
    return {s.saved()["name"].toString(), s.saved()["drive"].toString()};
}

QStringList signIn(const QString &file, const std::function<void(const QUrl &)> &open)
{
    QTcpServer server;
    if (!server.listen(QHostAddress::LocalHost)) throw Failure{server.errorString()};
    const QString back = "http://localhost:" + QString::number(server.serverPort()); // Microsoft allows any port here
    const QString state = randomText(), verifier = randomText();
    const QString challenge = QString::fromLatin1(QCryptographicHash::hash(verifier.toLatin1(), QCryptographicHash::Sha256).toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals));
    open(QUrl::fromEncoded(endpoints.login.toUtf8() + "/authorize?" + form({{"client_id", kClient}, {"response_type", "code"}, {"redirect_uri", back}, {"scope", kScope},
        {"state", state}, {"code_challenge", challenge}, {"code_challenge_method", "S256"}, {"prompt", "select_account"}})));
    const QString code = waitForCode(server, state);
    server.close();

    QFile::remove(file + ".new");
    Session session(file + ".new"); // the old sign-in stays until this one works
    session.token({{"grant_type", "authorization_code"}, {"code", code}, {"redirect_uri", back}, {"code_verifier", verifier}});
    const Answer drive = session.call("GET", "/me/drive");
    if (drive.status != 200) drive.fail();
    const auto owner = drive.json()["owner"].toObject()["user"].toObject();

    // Joplin's folder is "Apps/Joplin", with "Apps" in the language of the account.
    QStringList found;
    const Answer root = session.call("GET", "/me/drive/root/children?$top=200&$select=name,folder");
    if (root.status != 200) root.fail();
    for (const auto &v : root.json()["value"].toArray()) {
        const QString name = v.toObject()["name"].toString() + "/Joplin";
        if (v.toObject().contains("folder") && session.call("GET", "/me/drive/root:/" + encoded(name) + "?$select=name").status == 200) found << name;
    }
    session.setAccount(owner["email"].toString(owner["displayName"].toString("OneDrive")), drive.json()["id"].toString());
    QFile::remove(file);
    if (!QFile::rename(file + ".new", file)) throw Failure{"cannot write " + file};
    return found;
}

std::unique_ptr<Joplin::Target> target(const QString &file, const QString &folder) { return std::make_unique<DriveTarget>(file, folder); }
}
