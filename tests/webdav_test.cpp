// WebDAV against a server of our own with the habits of several real ones, or against a real one:
//   webdav_test <address of a folder that may be emptied> <user> <password>
#include "../src/joplin.h"
#include "../src/store.h"
#include "../src/webdav.h"
#include "server.h"
#include <QBuffer>
#include <QDir>
#include <QGuiApplication>
#include <QMap>
#include <QTemporaryDir>
#include <QThread>
#include <QUrl>

class Fake : public Server {
public:
    enum Habit { Tags, WeakTags, Dates, Bare } habit = Tags; // Bare: tags without quotation marks, and none when writing
    struct File { QByteArray bytes; int version; };
    QMap<QString, File> files;
    QSet<QString> folders{"/dav"};
    int serial = 0;
    bool moved = false;

protected:
    QByteArray tag(const QString &path) const { return (habit == WeakTags ? "W/" : "") + QByteArray("\"t") + QByteArray::number(files[path].version) + '"'; }
    QByteArray item(const QString &path) const
    {
        QByteArray href = QUrl::toPercentEncoding(path, "/");
        const bool folder = folders.contains(path);
        QByteArray props = folder ? "<D:resourcetype><D:collection/></D:resourcetype>" : "<D:resourcetype/><D:getcontentlength>" + QByteArray::number(files[path].bytes.size()) + "</D:getcontentlength>";
        if (!folder) props += "<lp1:getlastmodified xmlns:lp1=\"DAV:\">date " + QByteArray::number(files[path].version) + "</lp1:getlastmodified>";
        if (!folder && habit != Dates) props += "<D:getetag>" + (habit == Bare ? tag(path).replace('"', "") : tag(path)) + "</D:getetag>";
        return "<D:response><D:href>" + href + (folder ? "/" : "") + "</D:href><D:propstat><D:prop>" + props + "</D:prop><D:status>HTTP/1.1 200 OK</D:status></D:propstat>"
             + (habit == Dates ? "<D:propstat><D:prop><D:getetag/></D:prop><D:status>HTTP/1.1 404 Not Found</D:status></D:propstat>" : "") + "</D:response>";
    }
    Reply answer(const QByteArray &method, const QByteArray &target, const Headers &headers, const QByteArray &body) override
    {
        if (moved) return {301, "Location: https://elsewhere/\r\n", {}};
        if (headers["authorization"] != "Basic " + QByteArray("ann:p\xc3\xa4ss:1").toBase64()) return {401, "WWW-Authenticate: Basic realm=\"x\"\r\n", {}};
        QString path = QUrl::fromEncoded(target).path();
        if (path.startsWith("/page")) return {200, {}, "<html>hello</html>"};
        if (path.endsWith('/')) path.chop(1);
        const QString above = path.section('/', 0, -2);
        const bool file = files.contains(path), folder = folders.contains(path);
        if (method == "PROPFIND") {
            if (!file && !folder) return {404, {}, {}};
            QByteArray xml = "<?xml version=\"1.0\"?><D:multistatus xmlns:D=\"DAV:\">" + item(path);
            if (headers["depth"] == "1") for (const QString &p : files.keys() + QStringList(folders.begin(), folders.end())) if (p.section('/', 0, -2) == path) xml += item(p);
            return {207, "Content-Type: application/xml\r\n", xml + "</D:multistatus>"};
        }
        if (method == "MKCOL") {
            if (folder) return {405, {}, {}};
            if (!folders.contains(above)) return {409, {}, {}};
            folders << path;
            return {201, {}, {}};
        }
        if (method == "GET") return file ? Reply{200, {}, files[path].bytes} : Reply{404, {}, {}};
        if (method == "DELETE") return files.remove(path) ? Reply{204, {}, {}} : Reply{404, {}, {}};
        assert(method == "PUT");
        if (!folders.contains(above)) return {409, {}, {}};
        if (headers["if-none-match"] == "*" && file) return {412, {}, {}};
        if (headers.contains("if-match") && (!file || habit == WeakTags || headers["if-match"] != tag(path))) return {412, {}, {}};
        assert(habit != Dates || !headers.contains("if-match"));
        files[path] = {body, ++serial};
        return {file ? 204 : 201, habit == Tags ? "ETag: " + tag(path) + "\r\n" : QByteArray(), {}};
    }
};

static void emptied(const WebDav::Login &login)
{
    const auto t = WebDav::target(login);
    const auto had = t->list();
    for (auto it = had.cbegin(); it != had.cend(); ++it) t->remove(it.key());
}

static void check(const WebDav::Login &root)
{
    const WebDav::Login login{root.url + "/New%20one/%C3%A4%20%231", root.user, root.password}; // made on the way
    emptied(login);
    {
        const auto t = WebDav::target(login);
        QBuffer in, out;
        in.setData("one"); in.open(QIODevice::ReadOnly);
        out.open(QIODevice::ReadWrite);
        assert(t->list().isEmpty() && !t->read("a.md", out));
        const QString v1 = t->write("a.md", in, "");
        assert(!v1.isEmpty() && t->list() == (QHash<QString, QString>{{"a.md", v1}}));
        assert(t->write("a.md", in, "").isNull() && t->write("a.md", in, "\"other\"").isNull());
        in.close(); in.setData("three"); in.open(QIODevice::ReadOnly);
        const QString v2 = t->write("a.md", in, v1);
        assert(!v2.isEmpty() && v2 != v1 && t->write("a.md", in, v1).isNull() && t->list()["a.md"] == v2);
        assert(!t->write(".resource/x", in, {}).isNull() && !t->write(".resource/x", in, {}).isNull() && t->list().size() == 1);
        assert(t->read("a.md", out) && out.data() == "three" && t->read(".resource/x", out));
        t->remove("a.md");
        t->remove("a.md");
        assert(t->list().isEmpty());
    }

    // Two devices
    QTemporaryDir dir;
    struct Device {
        QString db, files;
        WebDav::Login login;
        Store s;
        Device(const QString &d, const WebDav::Login &l) : db((QDir().mkpath(d), d + "/t.sqlite")), files(d + "/resources"), login(l), s(db) {}
        Joplin::SyncResult sync() { return Joplin::sync(*WebDav::target(login), "x", db, files, "Conflicts"); }
    } a(dir.filePath("a"), login), b(dir.filePath("b"), login);
    assert(Joplin::importNotes(TEST_DATA "/joplin.jex", a.db, a.files, "Imported").error.isEmpty());
    auto r = a.sync();
    if (!r.error.isEmpty()) qFatal("%s", qPrintable(r.error));
    assert(r.uploaded == 12);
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

    // An emptied folder changes nothing here.
    const auto count = a.s.notes("all", "", "title").size();
    emptied(login);
    assert(a.sync().error.contains("lost") && a.s.notes("all", "", "title").size() == count);
    assert(failure([&] { WebDav::target({login.url, login.user, "wrong"})->list(); }).contains("password"));
}

int main(int argc, char *argv[])
{
    QGuiApplication app(argc, argv);
    const auto args = app.arguments();
    if (args.size() == 4) { check({args[1], args[2], args[3]}); puts("ok"); return 0; }

    const auto address = [](const char *typed, bool cloud = true) { return WebDav::address(typed, cloud, "Joplin"); };
    assert(address("cloud.example.com") == "https://cloud.example.com/remote.php/webdav/Joplin" && address("https://x.org/nc/index.php/apps/files/files") == "https://x.org/nc/remote.php/webdav/Joplin");
    assert(address("https://x.org/remote.php/dav/files/ann/") == "https://x.org/remote.php/dav/files/ann/Joplin" && address("http://x.org:81/apps/files/") == "http://x.org:81/remote.php/webdav/Joplin");
    assert(address(" dav.example.com/a b/ ", false) == "https://dav.example.com/a%20b" && address("ftp://x", false).isEmpty() && address("https://me:pw@x/", false).isEmpty() && address("", false).isEmpty());

    // The server has to answer while the target waits, so it lives in a thread of its own.
    QThread thread;
    auto *fake = new Fake;
    fake->moveToThread(&thread);
    thread.start();
    const WebDav::Login login{fake->address("/dav"), "ann", QString::fromUtf8("p\xc3\xa4ss:1")};
    for (const auto habit : {Fake::Tags, Fake::WeakTags, Fake::Dates, Fake::Bare}) {
        fake->habit = habit;
        check(login);
    }
    assert(failure([&] { WebDav::target({fake->address("/page"), login.user, login.password})->list(); }).contains("no WebDAV folder"));
    fake->cut = 1;
    assert(!failure([&] { WebDav::target(login)->list(); }).isEmpty());
    fake->moved = true;
    assert(failure([&] { WebDav::target(login)->list(); }).contains("https://elsewhere/"));
    QMetaObject::invokeMethod(fake, [=] { delete fake; }, Qt::BlockingQueuedConnection);
    thread.quit();
    thread.wait();
    puts("ok");
}
