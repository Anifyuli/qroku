#include "joplinserver.h"
#include "http.h"
#include "webdav.h"
#include <QBuffer>
#include <QDeadlineTimer>
#include <QElapsedTimer>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QSet>
#include <QThread>
#include <QUuid>

// The server's interface: https://joplinapp.org/help/dev/spec/server_delta_sync and .../sync_lock

namespace JoplinServer {
using Joplin::Failure;

Account account(const QString &file)
{
    const auto o = Http::loadSecret(file);
    return {o["url"].toString(), o["user"].toString(), o["name"].toString()};
}

QString address(const QString &typed)
{
    static const QRegularExpression page("/(login|home|items|applications|admin)(/.*)?$"); // copied from the browser
    return WebDav::address(typed, false).remove(page);
}

namespace {
const QString kState = ".state"; // beside the sign-in: what the server had last time

QJsonObject json(const Http::Answer &a) { return QJsonDocument::fromJson(a.body).object(); }

class Session {
public:
    Session(const QString &file, const QJsonObject &login) : m_file(file), m_login(login) {}

    QString url() const { return m_login["url"].toString(); }
    QString user() const { return m_login["user"].toString(); }

    Http::Answer call(const QByteArray &method, const QString &path, QIODevice *in = nullptr, QIODevice *out = nullptr, const QByteArray &type = "application/octet-stream", int silence = 60000)
    {
        for (bool again = false;; again = true) {
            if (m_login["session"].toString().isEmpty()) signIn();
            const auto a = exchange(method, path, {{"X-API-AUTH", m_login["session"].toString().toUtf8()}, {"Content-Type", type}}, in, out, silence);
            if (a.status != 403) return a;
            if (json(a)["code"] == "isReadOnly") throw Joplin::Refused{{"a shared notebook is read-only for you"}};
            if (again) fail(a);
            m_login.remove("session"); // they expire
        }
    }
    Http::Answer post(const QString &path, const QJsonObject &o)
    {
        QBuffer in;
        in.setData(QJsonDocument(o).toJson());
        in.open(QIODevice::ReadOnly);
        return path == "/api/sessions" ? exchange("POST", path, {{"Content-Type", "application/json"}}, &in) : call("POST", path, &in, nullptr, "application/json");
    }
    Http::Answer exchange(const QByteArray &method, const QString &path, Http::Headers headers = {}, QIODevice *in = nullptr, QIODevice *out = nullptr, int silence = 60000)
    {
        headers.emplaceBack("X-API-MIN-VERSION", "2.6.0"); // the first one with these locks
        const auto a = m_http.exchange(method, QUrl::fromEncoded((url() + path).toUtf8()), headers, in, out, silence);
        if (a.status >= 300 && a.status < 400) throw Failure{"the server says that it is at another address: " + QString::fromUtf8(a.location)};
        return a;
    }
    void signIn()
    {
        const auto a = post("/api/sessions", {{"email", m_login["id"]}, {"password", m_login["password"]}, {"platform", 0}, {"type", 0}, {"version", "0.1.0"}});
        if (a.status == 403) throw Failure{"the server no longer lets Qroku in. Sign in again"};
        if (a.status != 200) fail(a);
        m_login["session"] = json(a)["id"];
        m_login["user"] = json(a)["user_id"];
        if (!m_file.isEmpty()) Http::saveSecret(m_file, m_login);
    }
    [[noreturn]] void fail(const Http::Answer &a) const
    {
        const QString why = json(a)["error"].toString();
        const Failure f{QUrl(url()).host() + (why.isEmpty() ? QString(" answered %1").arg(a.status) : ": " + why)};
        if (a.status == 409 || a.status == 413 || a.status == 422) throw Joplin::Refused{f}; // this file will not do, others may
        throw f;
    }
    void save(const QString &file, const QString &name) { m_login["name"] = name; Http::saveSecret(file, m_login); }

private:
    QString m_file;
    QJsonObject m_login; // url, id and password (those of the app, not the user's), session, user, name
    Http::Client m_http;
};

class ServerTarget : public Joplin::Target {
public:
    explicit ServerTarget(const QString &file) : m_session(file, Http::loadSecret(file)), m_state(file + kState), m_lock("1_1_" + QUuid::createUuid().toString(QUuid::Id128)) {}
    ~ServerTarget() override
    {
        if (!m_locked.isValid()) return;
        try { m_session.call("DELETE", "/api/locks/" + m_lock, nullptr, nullptr, "application/json", 5000); } catch (const Failure &) {} // it expires by itself
    }

    // The server's own list comes in pages that shift when something is deleted meanwhile, so a file could
    // seem to be gone. Its log of changes has no such gaps: that says what there is, and the list only the versions.
    QHash<QString, QString> list() override
    {
        QHash<QString, QString> files;
        QSet<QString> changed;
        QString cursor;
        const auto state = Http::loadSecret(m_state);
        if (state["url"].toString() == m_session.url() && state["user"].toString() == m_session.user()) {
            cursor = state["cursor"].toString();
            const auto had = state["files"].toObject();
            for (auto it = had.begin(); it != had.end(); ++it) files.insert(it.key(), it.value().toString());
        }
        for (bool more = true, afresh = false; more;) {
            const auto a = call("GET", "/api/items/root:/:/delta" + (cursor.isEmpty() ? QString() : "?cursor=" + QString::fromLatin1(QUrl::toPercentEncoding(cursor))));
            if (a.status != 200 && json(a)["code"] == "resyncRequired" && !afresh) { // it no longer knows that far back
                afresh = true;
                cursor.clear(); files.clear(); changed.clear();
                continue;
            }
            const auto page = checked(a);
            for (const auto &v : page["items"].toArray()) {
                const QString name = v.toObject()["item_name"].toString();
                if (!name.endsWith(".md") || name.contains('/')) continue;
                if (v.toObject()["type"].toInt() == 3) { files.remove(name); changed.remove(name); }
                else changed.insert(name);
            }
            const QString next = page["cursor"].toString();
            more = page["has_more"].toBool();
            if (more && next == cursor) throw Failure{"the server gave a list that cannot be read"};
            if (!next.isEmpty()) cursor = next;
        }
        // Newest first, 100 at a time; the last few are quicker to ask for one by one.
        QString at;
        for (bool more = true; more && changed.size() > 10;) {
            const auto page = checked(call("GET", "/api/items/root:/:/children" + at));
            for (const auto &v : page["items"].toArray()) {
                const QString name = v.toObject()["name"].toString();
                if (changed.remove(name)) files.insert(name, versionOf(v.toObject()));
            }
            at = "?cursor=" + QString::fromLatin1(QUrl::toPercentEncoding(page["cursor"].toString()));
            more = page["has_more"].toBool();
        }
        for (const QString &name : std::as_const(changed)) {
            if (const QString v = version(name); v.isEmpty()) files.remove(name);
            else files.insert(name, v);
        }
        QJsonObject known;
        for (auto it = files.cbegin(); it != files.cend(); ++it) known.insert(it.key(), it.value());
        Http::saveSecret(m_state, {{"url", m_session.url()}, {"user", m_session.user()}, {"cursor", cursor}, {"files", known}});
        if (const QString v = version("info.json"); !v.isEmpty()) files.insert("info.json", v); // not in the log
        return files;
    }

    bool read(const QString &name, QIODevice &out) override
    {
        const auto a = call("GET", item(name) + "/content", nullptr, &out);
        if (a.status == 404) return false;
        if (a.status != 200) m_session.fail(a);
        return true;
    }

    // ponytail: the server has no conditional writing, so a change that arrives between these two requests
    // is overwritten; Joplin itself has the same gap, a longer one.
    QString write(const QString &name, QIODevice &in, const QString &expected) override
    {
        if (!expected.isNull() && version(name) != expected) return {};
        return versionOf(checked(call("PUT", item(name) + "/content", &in)));
    }

    void remove(const QString &name) override
    {
        const auto a = call("DELETE", item(name));
        if (a.status != 200 && a.status != 204 && a.status != 404) m_session.fail(a);
    }

private:
    static QString item(const QString &name) { return "/api/items/root:/" + Http::encoded(name) + ':'; }
    static QString versionOf(const QJsonObject &o)
    {
        const qint64 t = o["updated_time"].toInteger();
        if (!t) throw Failure{"the server does not say when a file was changed"};
        return QString::number(t);
    }
    QString version(const QString &name) // "" if there is none
    {
        const auto a = call("GET", item(name));
        return a.status == 404 ? QString("") : versionOf(checked(a));
    }
    QJsonObject checked(const Http::Answer &a) const
    {
        if (a.status != 200) m_session.fail(a);
        return json(a);
    }
    // Every request keeps the lock alive. It shuts nobody out but a client that rebuilds the whole target.
    Http::Answer call(const QByteArray &method, const QString &path, QIODevice *in = nullptr, QIODevice *out = nullptr)
    {
        if (!m_locked.isValid() || m_locked.elapsed() > 60000) {
            const auto a = m_session.post("/api/locks", {{"type", 1}, {"clientType", 1}, {"clientId", m_lock.section('_', 2)}});
            if (json(a)["code"] == "hasExclusiveLock") throw Failure{"another device is upgrading the server's notes. Try again later"};
            if (a.status != 200) m_session.fail(a);
            m_locked.start();
        }
        return m_session.call(method, path, in, out);
    }

    Session m_session;
    QString m_state, m_lock;
    QElapsedTimer m_locked;
};
}

void signIn(const QString &file, const QString &url, const std::function<void(const QUrl &)> &open)
{
    Session guest({}, {{"url", url}});
    if (const auto a = guest.exchange("GET", "/api/ping"); a.status != 200 || !json(a)["message"].toString().startsWith("Joplin")) throw Failure{"there is no Joplin Server at " + url};
    const QString id = QUuid::createUuid().toString(QUuid::Id128);
    open(QUrl((url == kCloud ? "https://joplincloud.com" : url) + "/applications/" + id + "/confirm?platform=0&type=0&version=0.1.0"));
    QJsonObject app;
    for (QDeadlineTimer until(15 * 60 * 1000); app["status"].toString() != "finished";) {
        for (int i = 0; i < 15; ++i) { Http::mayGoOn(); QThread::msleep(100); }
        if (until.hasExpired()) throw Failure{"nobody answered in the browser"};
        const auto a = guest.exchange("GET", "/api/application_auth/" + id);
        if (a.status == 404) throw Failure{"this Joplin Server is too old to sign in to from here"};
        if (a.status != 200 && a.status != 403) guest.fail(a); // 403: not yet
        app = json(a);
    }
    Session session({}, {{"url", url}, {"id", app["id"]}, {"password", app["password"]}});
    session.signIn();
    const auto me = session.call("GET", "/api/users/" + session.user());
    session.save(file, json(me)["email"].toString());
}

void signOut(const QString &file) { QFile::remove(file); QFile::remove(file + kState); }
std::unique_ptr<Joplin::Target> target(const QString &file) { return std::make_unique<ServerTarget>(file); }
}
