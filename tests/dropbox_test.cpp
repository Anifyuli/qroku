// Dropbox against a server of our own that behaves like theirs. With --serve it only serves.
#include "../src/dropbox.h"
#include "target.h"
#include <QCryptographicHash>
#include <QEventLoop>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QThread>
#include <QUrlQuery>
#include <thread>

class Fake : public Server {
public:
    struct File { QByteArray bytes; QString rev; };
    QMap<QString, File> files; // by path, "/Aplikasi/Joplin/a.md"
    QSet<QString> folders{"/Aplikasi", "/Aplikasi/Joplin", "/Music"};
    QString challenge, back, refresh, access;
    int serial = 0, busy = 0, page = 2000;
    bool expired = false, full = false;

private:
    static Reply json(int status, const QJsonObject &o) { return {status, "Content-Type: application/json\r\n", QJsonDocument(o).toJson()}; }
    static Reply error(int status, const char *what) { return json(status, {{"error_summary", QString(what) + "/..."}, {"error", QJsonObject()}}); }
    QJsonObject entry(const QString &path) const
    {
        QJsonObject o{{"name", path.section('/', -1)}, {".tag", files.contains(path) ? "file" : "folder"}};
        if (files.contains(path)) o["rev"] = files[path].rev;
        return o;
    }
    Reply some(const QString &path, int skip) const
    {
        QStringList all;
        for (const QString &p : files.keys() + QStringList(folders.begin(), folders.end())) if (p.section('/', 0, -2) == path) all << p;
        all.sort();
        QJsonArray part;
        for (const QString &p : all.mid(skip, page)) part << entry(p);
        return json(200, {{"entries", part}, {"cursor", path + '|' + QString::number(skip + page)}, {"has_more", all.size() > skip + page}});
    }
    Reply answer(const QByteArray &method, const QByteArray &target, const Headers &headers, const QByteArray &body) override
    {
        const QUrl url = QUrl::fromEncoded(target);
        const QString path = url.path();
        if (path == "/authorize") { // the user says yes at once
            const QUrlQuery q(url);
            const auto f = [&](const char *k) { return q.queryItemValue(k, QUrl::FullyDecoded); };
            assert(f("code_challenge_method") == "S256" && f("token_access_type") == "offline" && f("client_id") == "mqygntlw358yy1r" && !target.contains("secret"));
            challenge = f("code_challenge");
            back = f("redirect_uri");
            return {302, "Location: " + back.toUtf8() + "/?code=c%2B1&state=" + f("state").toUtf8() + "\r\n", {}};
        }
        assert(method == "POST");
        if (path == "/oauth2/token") {
            const QUrlQuery q(QString::fromUtf8(body));
            const auto f = [&](const char *k) { return q.queryItemValue(k, QUrl::FullyDecoded); };
            const auto hash = QCryptographicHash::hash(f("code_verifier").toLatin1(), QCryptographicHash::Sha256).toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals);
            const bool code = f("grant_type") == "authorization_code";
            if (code ? f("code") != "c+1" || hash != challenge.toLatin1() || f("redirect_uri") != back : f("refresh_token") != refresh || refresh.isEmpty())
                return json(400, {{"error", "invalid_grant"}, {"error_description", "no"}});
            access = "a" + QString::number(++serial);
            expired = false;
            QJsonObject o{{"access_token", access}, {"expires_in", 14400}};
            if (code) o["refresh_token"] = refresh = "r/+=1";
            return json(200, o);
        }
        if (headers["authorization"] != "Bearer " + access.toUtf8() || expired) return error(401, "expired_access_token");
        if (busy) { --busy; return {429, "Retry-After: 0\r\n", {}}; }
        if (path == "/2/users/get_current_account") { assert(body == "null"); return json(200, {{"email", "someone@example.com"}, {"account_id", "dbid:1"}}); }

        const bool content = path == "/2/files/upload" || path == "/2/files/download";
        if (content) for (const char c : headers["dropbox-api-arg"]) assert(c >= 0x20 && c < 0x7f); // or Dropbox refuses it
        const auto args = QJsonDocument::fromJson(content ? headers["dropbox-api-arg"] : body).object();
        const QString what = args["path"].toString();
        if (path == "/2/files/list_folder/continue") return some(args["cursor"].toString().section('|', 0, 0), args["cursor"].toString().section('|', 1).toInt());
        assert(what.isEmpty() ? path == "/2/files/list_folder" : what.startsWith('/') && !what.endsWith('/') && !what.contains("//"));
        if (path == "/2/files/list_folder") return what.isEmpty() || folders.contains(what) ? some(what, 0) : error(409, "path/not_found");
        if (path == "/2/files/get_metadata") return files.contains(what) || folders.contains(what) ? json(200, entry(what)) : error(409, "path/not_found");
        if (path == "/2/files/download") return files.contains(what) ? Reply{200, {}, files[what].bytes} : error(409, "path/not_found");
        if (path == "/2/files/delete_v2") return files.remove(what) ? json(200, {}) : error(409, "path_lookup/not_found");
        if (path == "/2/files/upload") {
            const auto mode = args["mode"].toObject();
            const QString tag = mode[".tag"].toString();
            assert(args["autorename"] == false && args["strict_conflict"] == (tag != "overwrite"));
            if (full) return error(409, "path/insufficient_space");
            if (tag == "update" && !mode["update"].toString().startsWith("0")) return {400, {}, "Error in call to API function \"files/upload\": HTTP header \"Dropbox-API-Arg\": mode.update: 'x' does not match pattern '[0-9a-f]+' for rev"};
            if (tag == "add" ? files.contains(what) : tag == "update" && files.value(what).rev != mode["update"].toString()) return error(409, "path/conflict/file");
            for (QString up = what.section('/', 0, -2); !up.isEmpty(); up = up.section('/', 0, -2)) folders << up;
            files[what] = {body, "0" + QString::number(++serial, 16).rightJustified(12, '0')};
            return json(200, entry(what));
        }
        return error(404, "nothing");
    }
};

int main(int argc, char *argv[])
{
    QGuiApplication app(argc, argv);
    Fake fake;
    if (app.arguments().contains("--serve")) {
        printf("%d\n", fake.serverPort());
        fflush(stdout);
        return app.exec();
    }
    assert(Dropbox::endpoints.port == 41201); // registered at Dropbox
    Dropbox::endpoints = {fake.address("/authorize"), fake.address(""), fake.address(""), 0};
    QTemporaryDir dir;
    const QString file = dir.filePath("dropbox.json");
    assert(failure([&] { Dropbox::target(file, "Apps/Joplin"); }).contains("not signed in"));

    // The browser: asks for the page, and goes where it is sent.
    std::thread browser;
    const auto get = [](const QUrl &url) {
        QTcpSocket s;
        s.connectToHost(QHostAddress::LocalHost, url.port());
        assert(s.waitForConnected(3000));
        s.write("GET " + url.toEncoded(QUrl::RemoveScheme | QUrl::RemoveAuthority) + " HTTP/1.1\r\nHost: localhost\r\n\r\n");
        QByteArray all;
        while (s.waitForReadyRead(3000)) all += s.readAll();
        return all;
    };
    const auto open = [&](const QUrl &page) { browser = std::thread([=] {
        const QByteArray sent = get(page);
        assert(get(QUrl::fromEncoded(sent.mid(sent.indexOf("Location: ") + 10).split('\r')[0])).startsWith("HTTP/1.1 200"));
    }); };
    // The server answers in this thread, so signing in has to wait in another.
    QStringList found;
    QString said;
    const std::unique_ptr<QThread> worker(QThread::create([&] { said = failure([&] { found = Dropbox::signIn(file, open); }); }));
    QEventLoop loop;
    QObject::connect(worker.get(), &QThread::finished, &loop, &QEventLoop::quit);
    worker->start();
    loop.exec();
    browser.join();
    if (!said.isEmpty()) qFatal("%s", qPrintable(said));
    assert(found == QStringList{"Aplikasi/Joplin"});
    assert(Dropbox::account(file).name == "someone@example.com" && Dropbox::account(file).id == "dbid:1");

    // What every target does, in a folder with a name that no header takes as it is, page by page.
    const Make make = [&] { return Dropbox::target(file, " /New one/ä 🚀 \"1\"/"); };
    fake.page = 3;
    check(make);

    QBuffer in, out;
    in.setData("one"); in.open(QIODevice::ReadOnly);
    out.open(QIODevice::ReadWrite);
    const auto t = Dropbox::target(file, "Aplikasi/Joplin");
    fake.expired = true; // the token runs out, and the server is busy
    fake.busy = 3;
    const QString v = t->write("a.md", in, "");
    assert(!v.isEmpty() && t->read("a.md", out) && out.data() == "one" && fake.files.contains("/Aplikasi/Joplin/a.md"));
    fake.full = true;
    assert(failure([&] { t->write("a.md", in, v); }).contains("full"));
    fake.full = false;
    fake.cut = 1; // an answer that ends halfway is an error, not a shorter list
    assert(!failure([&] { t->list(); }).isEmpty());
    fake.refresh = "withdrawn";
    assert(failure([&] { Dropbox::target(file, "x"); }).contains("Sign in again"));
    puts("ok");
}
