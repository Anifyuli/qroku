// Joplin Server against one of our own, or against a real one:
//   joplinserver_test <address> <email> <password of an account that may be emptied>
#include "../src/http.h"
#include "../src/joplinserver.h"
#include "server.h"
#include "target.h"
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QThread>
#include <QUrlQuery>

class Fake : public Server { // answers as version 3.8.1 does, with smaller pages
public:
    struct File { QByteArray bytes; qint64 time; };
    struct Event { QString name; int type; };
    QMap<QString, File> files;
    QList<Event> events;
    QSet<QString> locks;
    qint64 clock = 1798726121947;
    int sessions = 0, asked = 0;
    bool exclusive = false, forgot = false; // forgot: the next cursor means nothing to it
    QString slip; // deleted between two pages of the list

protected:
    static Reply json(const QJsonObject &o, int status = 200) { return {status, "Content-Type: application/json\r\n", QJsonDocument(o).toJson()}; }
    Reply answer(const QByteArray &method, const QByteArray &target, const Headers &headers, const QByteArray &body) override
    {
        const QUrl url = QUrl::fromEncoded(target);
        const QString path = url.path(), cursor = QUrlQuery(url).queryItemValue("cursor");
        const auto in = QJsonDocument::fromJson(body).object();
        if (path == "/api/ping") return json({{"status", "ok"}, {"message", "Joplin Server is running"}});
        if (path.startsWith("/api/application_auth/")) return ++asked < 2 ? json({{"error", "Application not authorized yet."}}, 403) : json({{"id", "app"}, {"password", "secret"}, {"status", "finished"}});
        if (path == "/api/sessions") return in["email"] == "app" && in["password"] == "secret" ? json({{"id", "s" + QString::number(++sessions)}, {"user_id", "ann"}}) : json({{"error", "Invalid email or password"}}, 403);
        if (headers["x-api-auth"] != "s" + QByteArray::number(sessions)) return json({{"error", "Your session has expired. Please login again."}}, 403);
        if (path == "/api/users/ann") return json({{"id", "ann"}, {"email", "ann@example.com"}});
        if (path == "/api/locks") {
            if (exclusive) return json({{"error", "Cannot acquire lock"}, {"code", "hasExclusiveLock"}}, 409);
            locks << "1_1_" + in["clientId"].toString();
            return json({{"updatedTime", clock}});
        }
        if (path.startsWith("/api/locks/")) { assert(method == "DELETE" && locks.remove(path.mid(11))); return {200, {}, {}}; }
        assert(!locks.isEmpty());
        if (path == "/api/items/root:/:/delta") {
            if (!cursor.isEmpty() && std::exchange(forgot, false)) return json({{"error", "Delta cursor is invalid"}, {"code", "resyncRequired"}}, 400);
            QJsonArray items;
            int at = cursor.toInt();
            for (; at < events.size() && items.size() < 3; ++at) items.append(QJsonObject{{"item_name", events[at].name}, {"type", events[at].type}, {"updated_time", 5}});
            return json({{"items", items}, {"cursor", at ? QString::number(at) : ""}, {"has_more", at < events.size()}});
        }
        if (path == "/api/items/root:/:/children") {
            QStringList names = files.keys();
            std::sort(names.begin(), names.end(), [&](const QString &a, const QString &b) { return files[a].time > files[b].time; });
            const int page = cursor.toInt();
            QJsonArray items;
            for (const QString &n : names.mid(page * 3, 3)) items.append(QJsonObject{{"name", n}, {"updated_time", files[n].time}});
            if (!slip.isEmpty()) { files.remove(slip); events.append({slip, 3}); slip.clear(); }
            return json({{"items", items}, {"cursor", QString::number(page + 1)}, {"has_more", names.size() > page * 3 + 3}});
        }
        const bool content = path.endsWith(":/content");
        const QString name = path.mid(17).section(':', 0, 0);
        assert(path.startsWith("/api/items/root:/"));
        if (method == "DELETE") { if (files.remove(name)) events.append({name, 3}); return {200, {}, {}}; }
        if (method == "PUT") {
            if (body.size() > 1000000 || body.startsWith("huge")) return json({{"error", "larger than the allowed limit"}}, 413);
            if (name != "info.json") events.append({name, files.contains(name) ? 2 : 1});
            files[name] = {body, ++clock};
        } else if (!files.contains(name)) return json({{"error", "Not found"}}, 404);
        else if (content) return {200, {}, files[name].bytes};
        return json({{"name", name}, {"updated_time", files[name].time}});
    }
};

int main(int argc, char *argv[])
{
    QGuiApplication app(argc, argv);
    const auto args = app.arguments();
    QTemporaryDir dir;
    const QString file = dir.filePath("joplinserver.json");
    if (args.size() == 4) {
        Http::saveSecret(file, {{"url", args[1]}, {"id", args[2]}, {"password", args[3]}});
        check([&] { return JoplinServer::target(file); });
        puts("ok");
        return 0;
    }

    assert(JoplinServer::address("notes.example.com/login") == "https://notes.example.com" && JoplinServer::address("http://x:22300/joplin/") == "http://x:22300/joplin");
    assert(JoplinServer::address("https://x.org/items?a=b").isEmpty() && JoplinServer::address("").isEmpty());

    QThread thread;
    auto *fake = new Fake;
    fake->moveToThread(&thread);
    thread.start();

    QUrl page;
    JoplinServer::signIn(file, fake->address(""), [&](const QUrl &p) { page = p; });
    assert(page.path().startsWith("/applications/") && page.path().endsWith("/confirm") && fake->asked == 2);
    assert(JoplinServer::account(file).name == "ann@example.com" && JoplinServer::account(file).id == "ann");
    check([&] { return JoplinServer::target(file); });
    assert(fake->locks.isEmpty() && fake->sessions == 1);

    const auto put = [&](Joplin::Target &t, const QString &name, const QByteArray &bytes = "x") {
        QBuffer in;
        in.setData(bytes); in.open(QIODevice::ReadOnly);
        return t.write(name, in, {});
    };
    {
        // More than one page, a deletion while it is being read, an expired session, a log cut short.
        auto t = JoplinServer::target(file);
        for (int i = 10; i < 40; ++i) put(*t, QString::number(i) + ".md");
        fake->slip = "39.md"; // the newest: every later page moves up by one
        fake->sessions++;
        const auto had = t->list();
        for (int i = 10; i < 39; ++i) assert(had.contains(QString::number(i) + ".md"));
        assert(t->list().size() == 29);
        fake->forgot = true;
        put(*t, "50.md");
        assert(t->list().size() == 30 && !fake->forgot);
        t->remove("50.md");
        assert(t->list().size() == 29);
    }
    fake->exclusive = true;
    assert(failure([&] { JoplinServer::target(file)->list(); }).contains("upgrading"));
    fake->exclusive = false;

    // One file that the server refuses does not hold up the others.
    emptied([&] { return JoplinServer::target(file); });
    const QString db = dir.filePath("t.sqlite");
    Store s(db);
    const QString folder = s.newFolder("F");
    for (const char *title : {"huge", "small"}) assert(s.saveNote(s.newNote(folder, false), title, "text"));
    const auto r = Joplin::sync(*JoplinServer::target(file), "x", db, dir.filePath("resources"), "Conflicts");
    assert(r.uploaded == 2 && r.error.contains("huge") && r.error.contains("larger"));

    Http::saveSecret(file, {{"url", fake->address("")}, {"id", "app"}, {"password", "revoked"}});
    assert(failure([&] { JoplinServer::target(file)->list(); }).contains("Sign in again"));
    JoplinServer::signOut(file);
    assert(JoplinServer::account(file).url.isEmpty() && !QFile::exists(file + ".state"));
    QMetaObject::invokeMethod(fake, [=] { delete fake; }, Qt::BlockingQueuedConnection);
    thread.quit();
    thread.wait();
    puts("ok");
}
