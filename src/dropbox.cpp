#include "dropbox.h"
#include "http.h"
#include <QBuffer>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>

namespace Dropbox {
using Joplin::Failure;
Endpoints endpoints;

namespace {
// Qroku's own registration at Dropbox. With PKCE there is no secret to keep.
const QString kClient = "mqygntlw358yy1r";
const QString kScope = "account_info.read files.metadata.read files.content.read files.content.write";

struct Answer : Http::Answer {
    QJsonObject json() const { return QJsonDocument::fromJson(body).object(); }
    QString said() const { return json()["error_summary"].toString(); } // such as "path/not_found/..."
    bool missing() const { return status == 409 && said().contains("not_found/"); }
    [[noreturn]] void fail() const
    {
        if (said().contains("insufficient_space")) throw Failure{"your Dropbox is full"};
        const QString text = said().isEmpty() ? QString::fromUtf8(body.left(200)).simplified() : said();
        throw Failure{QString("Dropbox answered %1").arg(status) + (text.isEmpty() ? "" : ": " + text)};
    }
};

// For a header: everything beyond ASCII as \uXXXX.
QByteArray ascii(const QJsonObject &o)
{
    QByteArray out;
    for (const QChar c : QString::fromUtf8(QJsonDocument(o).toJson(QJsonDocument::Compact))) {
        if (c.unicode() < 0x7f) out += char(c.unicode());
        else out += "\\u" + QByteArray::number(c.unicode(), 16).rightJustified(4, '0');
    }
    return out;
}

class Session {
public:
    explicit Session(const QString &file) : m_file(file), m_saved(Http::loadSecret(file)) {}
    const QJsonObject &saved() const { return m_saved; }

    void token(Http::Fields fields)
    {
        fields << qMakePair(QString("client_id"), kClient);
        QBuffer body;
        body.setData(Http::form(fields));
        body.open(QIODevice::ReadOnly);
        const Answer a{m_http.exchange("POST", QUrl(endpoints.api + "/oauth2/token"), {{"Content-Type", "application/x-www-form-urlencoded"}}, &body)};
        const auto json = a.json();
        m_access = json["access_token"].toString().toUtf8();
        if (m_access.isEmpty()) {
            const QString error = json["error"].toString();
            if (error == "invalid_grant") throw Failure{"the sign-in to Dropbox is no longer valid. Sign in again"};
            throw Failure{"Dropbox refused the sign-in: " + (error.isEmpty() ? QString::number(a.status) : json["error_description"].toString(error))};
        }
        if (const QString refresh = json["refresh_token"].toString(); !refresh.isEmpty()) m_saved["refresh"] = refresh; // only when signing in
    }
    void renew()
    {
        const QString refresh = m_saved["refresh"].toString();
        if (refresh.isEmpty()) throw Failure{"not signed in to Dropbox"};
        token({{"grant_type", "refresh_token"}, {"refresh_token", refresh}});
    }
    void setAccount(const QString &name, const QString &id)
    {
        m_saved["name"] = name;
        m_saved["id"] = id;
        Http::saveSecret(m_file, m_saved);
    }

    // A question and an answer in JSON. Without args: for the calls that take none.
    Answer ask(const QString &what, const QJsonObject &args = {})
    {
        QBuffer body;
        body.setData(args.isEmpty() ? QByteArray("null") : QJsonDocument(args).toJson(QJsonDocument::Compact));
        body.open(QIODevice::ReadOnly);
        return exchange(endpoints.api + "/2/" + what, {{"Content-Type", "application/json"}}, &body, nullptr);
    }
    // With a file, in or out.
    Answer move(const QString &what, const QJsonObject &args, QIODevice *in, QIODevice *out)
    {
        return exchange(endpoints.content + "/2/" + what, {{"Dropbox-API-Arg", ascii(args)}, {"Content-Type", "application/octet-stream"}}, in, out);
    }

private:
    Answer exchange(const QString &url, const Http::Headers &headers, QIODevice *in, QIODevice *out)
    {
        for (bool again = true;; again = false) {
            auto all = headers;
            all.append({"Authorization", "Bearer " + m_access});
            const Answer a{m_http.exchange("POST", QUrl(url), all, in, out)};
            if (a.status != 401 || !again) return a;
            renew(); // it lasts about four hours
        }
    }

    QString m_file;
    QJsonObject m_saved;
    QByteArray m_access;
    Http::Client m_http;
};

class DropboxTarget : public Joplin::Target {
public:
    DropboxTarget(const QString &file, const QString &folder) : m_session(file), m_folder('/' + folder.split('/', Qt::SkipEmptyParts).join('/'))
    {
        if (m_folder == "/") throw Failure{"no Dropbox folder is chosen"};
        m_session.renew();
    }

    QHash<QString, QString> list() override
    {
        QHash<QString, QString> out;
        for (Answer a = m_session.ask("files/list_folder", {{"path", m_folder}, {"limit", 2000}});;) {
            if (a.missing()) return {}; // no such folder yet; the caller knows whether there should be one
            if (a.status != 200) a.fail();
            const auto json = a.json();
            if (!json["entries"].isArray()) throw Failure{"Dropbox gave a list that cannot be read"};
            for (const auto &v : json["entries"].toArray()) if (v.toObject()[".tag"] == "file") out.insert(v.toObject()["name"].toString(), v.toObject()["rev"].toString());
            if (!json["has_more"].toBool()) return out;
            a = m_session.ask("files/list_folder/continue", {{"cursor", json["cursor"]}});
        }
    }

    bool read(const QString &name, QIODevice &out) override
    {
        const Answer a = m_session.move("files/download", {{"path", item(name)}}, nullptr, &out);
        if (a.missing()) return false;
        if (a.status != 200) a.fail();
        return true;
    }

    // ponytail: one request takes up to 150 MB. An upload session would take more.
    QString write(const QString &name, QIODevice &in, const QString &expected) override
    {
        if (in.size() > 150'000'000) throw Failure{"an attachment is larger than 150 MB, which Qroku cannot send to Dropbox yet"};
        const QJsonObject mode = expected.isNull() ? QJsonObject{{".tag", "overwrite"}} : expected.isEmpty() ? QJsonObject{{".tag", "add"}} : QJsonObject{{".tag", "update"}, {"update", expected}};
        // strict: the same text from two devices is a conflict too. Folders on the way are made by themselves.
        const Answer a = m_session.move("files/upload", {{"path", item(name)}, {"mode", mode}, {"autorename", false}, {"strict_conflict", !expected.isNull()}, {"mute", true}}, &in, nullptr);
        if (!expected.isNull() && a.status == 409 && a.said().startsWith("path/conflict")) return {};
        if (a.status == 400 && a.body.contains("rev")) return {}; // what we expected is none of Dropbox's names for a version
        if (a.status != 200) a.fail();
        const QString now = a.json()["rev"].toString();
        if (now.isEmpty()) throw Failure{"Dropbox did not say which version it saved"};
        return now;
    }

    void remove(const QString &name) override // Dropbox keeps it for a while
    {
        const Answer a = m_session.ask("files/delete_v2", {{"path", item(name)}});
        if (a.status != 200 && !a.missing()) a.fail();
    }

private:
    QString item(const QString &name) const { return m_folder + '/' + name; }

    Session m_session;
    QString m_folder;
};
}

Account account(const QString &file)
{
    const Session s(file);
    return {s.saved()["name"].toString(), s.saved()["id"].toString()};
}

QStringList signIn(const QString &file, const std::function<void(const QUrl &)> &open)
{
    const auto login = Http::browse("Dropbox", endpoints.page, {{"client_id", kClient}, {"scope", kScope}, {"token_access_type", "offline"}}, open, endpoints.port);
    QFile::remove(file + ".new");
    Session session(file + ".new"); // the old sign-in stays until this one works
    session.token({{"grant_type", "authorization_code"}, {"code", login.code}, {"redirect_uri", login.back}, {"code_verifier", login.verifier}});
    const Answer who = session.ask("users/get_current_account");
    if (who.status != 200) who.fail();

    // Joplin's folder is "Apps/Joplin", with "Apps" in the language of the account.
    QStringList found;
    const Answer root = session.ask("files/list_folder", {{"path", ""}, {"limit", 2000}});
    if (root.status != 200) root.fail();
    for (const auto &v : root.json()["entries"].toArray()) {
        const QString name = v.toObject()["name"].toString() + "/Joplin";
        if (v.toObject()[".tag"] == "folder" && session.ask("files/get_metadata", {{"path", '/' + name}}).json()[".tag"] == "folder") found << name;
    }
    session.setAccount(who.json()["email"].toString("Dropbox"), who.json()["account_id"].toString());
    QFile::remove(file);
    if (!QFile::rename(file + ".new", file)) throw Failure{"cannot write " + file};
    return found;
}

std::unique_ptr<Joplin::Target> target(const QString &file, const QString &folder) { return std::make_unique<DropboxTarget>(file, folder); }
}
