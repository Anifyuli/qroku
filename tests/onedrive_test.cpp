// OneDrive against a server of our own that behaves like Microsoft's. With --serve it only serves.
#include "../src/connection.h"
#include "../src/joplin.h"
#include "../src/onedrive.h"
#include "../src/store.h"
#include <QBuffer>
#include <QCryptographicHash>
#include <QDir>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QThread>
#include <QUrlQuery>
#include <cassert>
#include <thread>

class Fake : public QTcpServer {
public:
    struct File { QByteArray bytes; int version; };
    QMap<QString, File> files;
    QSet<QString> folders{"Aplikasi", "Aplikasi/Joplin", "Music"};
    QString challenge, refresh, access;
    int serial = 0, busy = 0, cut = 0, requests = 0, page = 1000;
    bool expired = false;

    Fake()
    {
        assert(listen(QHostAddress::LocalHost));
        connect(this, &QTcpServer::newConnection, this, [this] {
            while (auto *s = nextPendingConnection()) {
                auto data = std::make_shared<QByteArray>();
                connect(s, &QTcpSocket::disconnected, s, &QObject::deleteLater);
                connect(s, &QTcpSocket::readyRead, s, [this, s, data] {
                    *data += s->readAll();
                    const qsizetype head = data->indexOf("\r\n\r\n");
                    if (head < 0) return;
                    QHash<QByteArray, QByteArray> headers;
                    const auto lines = data->left(head).split('\n');
                    for (const QByteArray &l : lines.mid(1)) headers[l.left(l.indexOf(':')).trimmed().toLower()] = l.mid(l.indexOf(':') + 1).trimmed();
                    if (data->size() - head - 4 < headers["content-length"].toLongLong()) return;
                    const auto [status, type, body] = answer(lines[0].split(' ')[0], lines[0].split(' ')[1], headers, data->mid(head + 4));
                    data->clear();
                    s->write("HTTP/1.1 " + QByteArray::number(status) + " X\r\nConnection: close\r\nContent-Length: " + QByteArray::number(body.size()) + "\r\n" + type + "\r\n" + (cut ? body.left(body.size() / 2) : body));
                    if (cut) --cut;
                    s->disconnectFromHost();
                });
            }
        });
    }
    QString address(const QString &path) const { return "http://127.0.0.1:" + QString::number(serverPort()) + path; }

private:
    struct Reply { int status; QByteArray headers, body; };
    static Reply json(int status, const QJsonObject &o) { return {status, "Content-Type: application/json\r\n", QJsonDocument(o).toJson()}; }
    static Reply error(int status, const char *what) { return json(status, {{"error", QJsonObject{{"code", "x"}, {"message", what}}}}); }
    QJsonObject item(const QString &path) const
    {
        QJsonObject o{{"name", path.section('/', -1)}, {"eTag", "e" + QString::number(serial)}};
        if (files.contains(path)) { o["file"] = QJsonObject(); o["cTag"] = "\"c:" + QString::number(files[path].version) + "\""; }
        else o["folder"] = QJsonObject();
        return o;
    }
    Reply children(const QString &path, int skip)
    {
        QStringList all;
        for (const QString &p : files.keys() + QStringList(folders.begin(), folders.end())) if (p.section('/', 0, -2) == path) all << p;
        QJsonArray some;
        for (const QString &p : all.mid(skip, page)) some << item(p);
        QJsonObject o{{"value", some}};
        if (all.size() > skip + page) o["@odata.nextLink"] = address("/v1.0/me/drive/root:/" + path + ":/children?skip=" + QString::number(skip + page));
        return json(200, o);
    }
    Reply answer(const QByteArray &method, const QByteArray &target, const QHash<QByteArray, QByteArray> &headers, const QByteArray &body)
    {
        ++requests;
        const QUrl url = QUrl::fromEncoded(target);
        const QUrlQuery query(url);
        QString path = url.path();
        if (path == "/login/authorize") { // the user says yes at once
            challenge = query.queryItemValue("code_challenge");
            assert(query.queryItemValue("code_challenge_method") == "S256" && query.queryItemValue("scope", QUrl::FullyDecoded) == "Files.ReadWrite offline_access");
            return {302, "Location: " + query.queryItemValue("redirect_uri", QUrl::FullyDecoded).toUtf8() + "/?code=c%2B1&state=" + query.queryItemValue("state").toUtf8() + "\r\n", {}};
        }
        if (path == "/login/token") {
            const QUrlQuery form(QString::fromUtf8(body));
            const auto f = [&](const char *k) { return form.queryItemValue(k, QUrl::FullyDecoded); };
            const bool code = f("grant_type") == "authorization_code";
            const auto hash = QCryptographicHash::hash(f("code_verifier").toLatin1(), QCryptographicHash::Sha256).toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals);
            if (code ? f("code") != "c+1" || hash != challenge.toLatin1() || !f("redirect_uri").startsWith("http://localhost:") : f("refresh_token") != refresh || refresh.isEmpty())
                return json(400, {{"error", "invalid_grant"}, {"error_description", "AADSTS70000: no"}});
            refresh = "r/+=" + QString::number(++serial);
            access = "a" + QString::number(serial);
            expired = false;
            return json(200, {{"access_token", access}, {"refresh_token", refresh}, {"expires_in", 3600}});
        }
        if (path.startsWith("/download/")) {
            assert(!headers.contains("authorization")); // the token is for Graph only
            return {200, {}, files.value(path.mid(10)).bytes};
        }
        if (headers["authorization"] != "Bearer " + access.toUtf8() || expired) return error(401, "expired");
        if (busy) { --busy; return {429, "Retry-After: 0\r\n", {}}; }
        path.remove(0, 5); // "/v1.0"
        if (path == "/me/drive") return json(200, {{"id", "drive1"}, {"owner", QJsonObject{{"user", QJsonObject{{"email", "someone@example.com"}}}}}});
        QString what;
        if (path.startsWith("/me/drive/root:/")) {
            path.remove(0, 16);
            const auto colon = path.indexOf(":/");
            if (colon >= 0) { what = path.mid(colon + 2); path.truncate(colon); }
        } else if (path == "/me/drive/root/children") {
            path.clear();
            what = "children";
        } else return error(400, "bad path");
        const bool there = path.isEmpty() || files.contains(path) || folders.contains(path);
        if (what == "children" && method == "GET") return there ? children(path, query.queryItemValue("skip").toInt()) : error(404, "not found");
        if (what == "children" && method == "POST") {
            const auto o = QJsonDocument::fromJson(body).object();
            const QString made = (path.isEmpty() ? "" : path + '/') + o["name"].toString();
            assert(o["@microsoft.graph.conflictBehavior"] == "fail" && there);
            if (folders.contains(made)) return error(409, "exists");
            folders << made;
            return json(201, item(made));
        }
        if (what == "content" && method == "GET") return files.contains(path) ? Reply{302, "Location: " + address("/download/").toUtf8() + QUrl::toPercentEncoding(path, "/") + "\r\n", {}} : error(404, "not found");
        if (what == "content" && method == "PUT") {
            assert(folders.contains(path.section('/', 0, -2)));
            const bool had = files.contains(path);
            if (had && query.queryItemValue("@microsoft.graph.conflictBehavior") == "fail") return error(409, "exists");
            if (headers.contains("if-match") && (!had || headers["if-match"] != item(path)["cTag"].toString().toUtf8())) return error(412, "changed");
            files[path] = {body, ++serial};
            return json(had ? 200 : 201, item(path));
        }
        if (method == "DELETE") return files.remove(path) ? Reply{204, {}, {}} : error(404, "not found");
        return there ? json(200, item(path)) : error(404, "not found");
    }
};

template <typename Work> static QString failure(const Work &work)
{
    try { work(); } catch (const Joplin::Failure &f) { return f.message; }
    return {};
}

int main(int argc, char *argv[])
{
    QGuiApplication app(argc, argv);
    Fake fake;
    if (app.arguments().contains("--serve")) {
        printf("%d\n", fake.serverPort());
        fflush(stdout);
        return app.exec();
    }
    OneDrive::endpoints = {fake.address("/login"), fake.address("/v1.0")};
    QTemporaryDir dir;
    const QString file = dir.filePath("onedrive.json");

    // Signing in. The "browser" first knocks with a wrong state, as any page could: that is not an answer.
    assert(!failure([&] { OneDrive::target(file, "Aplikasi/Joplin"); }).isEmpty());
    std::thread browser;
    const auto visit = [](quint16 port, const QByteArray &path) {
        QTcpSocket s;
        s.connectToHost(QHostAddress::LocalHost, port);
        assert(s.waitForConnected(3000));
        s.write("GET " + path + " HTTP/1.1\r\nHost: localhost\r\n\r\n");
        QByteArray all;
        while (s.waitForReadyRead(3000)) all += s.readAll();
        return all;
    };
    const auto open = [&](const QUrl &page) {
        const quint16 port = QUrl(QUrlQuery(page).queryItemValue("redirect_uri", QUrl::FullyDecoded)).port();
        const QString state = QUrlQuery(page).queryItemValue("state");
        fake.challenge = QUrlQuery(page).queryItemValue("code_challenge");
        browser = std::thread([=] {
            assert(visit(port, "/?code=evil&state=x").startsWith("HTTP/1.1 404"));
            assert(visit(port, "/?code=c%2B1&state=" + state.toLatin1()).startsWith("HTTP/1.1 200"));
        });
    };
    assert(OneDrive::signIn(file, open) == QStringList{"Aplikasi/Joplin"});
    browser.join();
    assert(OneDrive::account(file).name == "someone@example.com" && OneDrive::account(file).drive == "drive1");
    assert(QFile::permissions(file) == (QFile::ReadOwner | QFile::WriteOwner | QFile::ReadUser | QFile::WriteUser));
    const auto refuse = [&](const QUrl &page) {
        const quint16 port = QUrl(QUrlQuery(page).queryItemValue("redirect_uri", QUrl::FullyDecoded)).port();
        const QByteArray state = QUrlQuery(page).queryItemValue("state").toLatin1();
        browser = std::thread([=] { visit(port, "/?error=access_denied&state=" + state); });
    };
    assert(failure([&] { OneDrive::signIn(file, refuse); }).contains("cancelled"));
    browser.join();
    assert(OneDrive::account(file).drive == "drive1"); // the old one still counts

    // Writing never replaces what someone else changed.
    {
        const auto t = OneDrive::target(file, "New one/ä #1"); // made on the way
        QBuffer in, out;
        in.setData("one"); in.open(QIODevice::ReadOnly);
        out.open(QIODevice::ReadWrite);
        assert(t->list().isEmpty() && !t->read("a.md", out));
        const QString v1 = t->write("a.md", in, "");
        assert(!v1.isEmpty() && t->list() == (QHash<QString, QString>{{"a.md", v1}}));
        assert(t->write("a.md", in, "").isNull() && t->write("a.md", in, "\"c:0\"").isNull());
        fake.expired = true; // the token runs out, and the server is busy
        fake.busy = 3;
        const QString v2 = t->write("a.md", in, v1);
        assert(!v2.isEmpty() && v2 != v1 && t->write("a.md", in, v1).isNull());
        assert(!t->write(".resource/x", in, {}).isNull() && t->list().size() == 1);
        assert(t->read("a.md", out) && out.data() == "one");
        fake.cut = 1; // an answer that ends halfway is an error, not a shorter list
        assert(!failure([&] { t->list(); }).isEmpty());
        t->remove("a.md");
        t->remove("a.md");
        assert(t->list().isEmpty());
    }

    // Two devices, page by page.
    fake.page = 3;
    struct Device {
        QString db, files, file;
        Store s;
        Device(const QString &d, const QString &file) : db((QDir().mkpath(d), d + "/t.sqlite")), files(d + "/resources"), file(file), s(db) {}
        Joplin::SyncResult sync() { return Joplin::sync(*OneDrive::target(file, "Aplikasi/Joplin"), "x", db, files, "Conflicts"); }
    } a(dir.filePath("a"), file), b(dir.filePath("b"), file);
    assert(Joplin::importNotes(TEST_DATA "/joplin.jex", a.db, a.files, "Imported").error.isEmpty());
    auto r = a.sync();
    assert(r.error.isEmpty() && r.uploaded == 12);
    r = b.sync();
    assert(r.error.isEmpty() && r.downloaded == 12 && a.s.folders() == b.s.folders());
    assert(QDir(a.files).entryList(QDir::Files) == QDir(b.files).entryList(QDir::Files));
    r = b.sync();
    assert(r.error.isEmpty() && r.downloaded + r.uploaded == 0);
    const QString id = a.s.notes("all", "Minutes", "title")[0].toMap()["id"].toString();
    assert(a.s.saveNote(id, "Minutes", "from a") && b.s.saveNote(id, "Minutes", "from b") && a.sync().uploaded == 1);
    r = b.sync();
    assert(r.error.isEmpty() && r.conflicts == 1 && b.s.note(id)["body"] == "from a");
    assert(a.sync().downloaded == 2 && a.s.deleteNote(id) && a.sync().removedThere >= 1 && b.sync().removedHere >= 1 && b.s.note(id).isEmpty());

    // A folder that is gone, or a sign-in that was withdrawn, changes nothing here.
    const auto count = a.s.notes("all", "", "title").size();
    const auto had = fake.files;
    fake.files.clear();
    assert(a.sync().error.contains("lost") && a.s.notes("all", "", "title").size() == count);
    fake.files = had;
    fake.refresh = "withdrawn";
    assert(failure([&] { a.sync(); }).contains("Sign in again") && a.s.notes("all", "", "title").size() == count);

    // Stopping does not wait for an answer that never comes.
    QTcpServer silent;
    assert(silent.listen(QHostAddress::LocalHost));
    OneDrive::endpoints.login = "http://127.0.0.1:" + QString::number(silent.serverPort());
    QString said;
    const std::unique_ptr<QThread> worker(QThread::create([&] { said = failure([&] { OneDrive::target(file, "x"); }); }));
    worker->start();
    QThread::msleep(300);
    worker->requestInterruption();
    assert(worker->wait(2000) && said == "stopped");
    puts("ok");
}
