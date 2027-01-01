// What an AI app asks of "qroku --mcp", in the old and the new way, and what it may not do.
#include "../src/mcp.h"
#include "../src/store.h"
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QTemporaryDir>
#undef NDEBUG
#include <cassert>

int main(int argc, char *argv[])
{
    QGuiApplication app(argc, argv);
    QTemporaryDir dir;
    Store store(dir.path() + "/t.sqlite");
    bool write = false;
    int wrote = 0;
    Mcp mcp(store, [&] { return write; }, [&] { ++wrote; });
    const auto ask = [&](const QJsonObject &o) { const QByteArray a = mcp.answer(QJsonDocument(o).toJson(QJsonDocument::Compact)); assert(!a.contains('\n')); return QJsonDocument::fromJson(a).object(); };
    const auto call = [&](const char *tool, const QJsonObject &args, bool fails = false) {
        const auto r = ask({{"jsonrpc", "2.0"}, {"id", 5}, {"method", "tools/call"}, {"params", QJsonObject{{"name", tool}, {"arguments", args}}}})["result"].toObject();
        const QString text = r["content"].toArray()[0].toObject()["text"].toString();
        if (r["isError"].toBool() != fails) qFatal("%s: %s", tool, qPrintable(text));
        return text;
    };
    const auto read = [&](const QString &id) { return QJsonDocument::fromJson(call("read_note", {{"id", id}}).toUtf8()).object(); };

    // The handshake of the versions up to 2025, and no answer to a notification
    auto r = ask({{"jsonrpc", "2.0"}, {"id", "a"}, {"method", "initialize"}, {"params", QJsonObject{{"protocolVersion", "2025-06-18"}}}});
    assert(r["id"] == "a" && r["result"].toObject()["protocolVersion"] == "2025-06-18" && !r["result"].toObject().contains("resultType"));
    assert(ask({{"jsonrpc", "2.0"}, {"id", 1}, {"method", "initialize"}, {"params", QJsonObject{{"protocolVersion", "1999-01-01"}}}})["result"].toObject()["protocolVersion"] == "2025-11-25");
    assert(mcp.answer(R"({"jsonrpc":"2.0","method":"notifications/initialized"})").isEmpty());
    // The way since 2026
    const auto with = [](const char *v) { return QJsonObject{{"_meta", QJsonObject{{"io.modelcontextprotocol/protocolVersion", v}}}}; };
    r = ask({{"jsonrpc", "2.0"}, {"id", 2}, {"method", "server/discover"}, {"params", with("2026-07-28")}})["result"].toObject();
    assert(r["supportedVersions"].toArray()[0] == "2026-07-28" && r["resultType"] == "complete" && r["ttlMs"] == 0);
    assert(ask({{"jsonrpc", "2.0"}, {"id", 2}, {"method", "tools/list"}, {"params", with("2099-01-01")}})["error"].toObject()["code"] == -32022);
    assert(ask({{"jsonrpc", "2.0"}, {"id", 2}, {"method", "nothing"}})["error"].toObject()["code"] == -32601);
    assert(mcp.answer("{nonsense").contains("-32700") && mcp.answer("[]").contains("-32600"));

    // Reading only
    const QString home = store.newFolder("Home"), sub = store.newFolder("Plans", home);
    store.newFolder("Plans");
    const auto tools = [&] { return ask({{"jsonrpc", "2.0"}, {"id", 3}, {"method", "tools/list"}})["result"].toObject()["tools"].toArray().size(); };
    assert(tools() == 3);
    assert(call("create_note", {{"title", "x"}, {"body", "y"}}, true).contains("read the notes only") && store.notes("all", "", "").isEmpty() && wrote == 0);

    // Writing too
    write = true;
    assert(tools() == 6);
    assert(call("create_note", {{"title", "x"}, {"body", "y"}, {"notebook", "plans"}}, true).contains("give the id"));
    const QString id = QJsonDocument::fromJson(call("create_note", {{"title", "Trip"}, {"body", "one two\ntwo"}, {"notebook", "home / plans"}, {"todo", true}, {"tags", QJsonArray{"Far"}}}).toUtf8()).object()["id"].toString();
    auto n = read(id);
    assert(n["title"] == "Trip" && n["notebook"] == "Home / Plans" && n["done"] == false && n["tags"].toArray() == QJsonArray{"far"});
    assert(call("edit_note", {{"id", id}, {"old_text", "two"}, {"new_text", "2"}, {"title", "Never"}}, true).contains("2 times") && read(id)["title"] == "Trip");
    call("edit_note", {{"id", id}, {"old_text", "one two"}, {"new_text", "1 2"}, {"append", "three"}, {"done", true}, {"add_tags", QJsonArray{"new"}}, {"remove_tags", QJsonArray{"far"}}, {"notebook", home}});
    n = read(id);
    assert(n["body"] == "1 2\ntwo\nthree" && n["done"] == true && n["tags"].toArray() == QJsonArray{"new"} && n["notebook"] == "Home" && n["title"] == "Trip");
    assert(store.history(id).size() > 1); // the user can go back
    assert(call("search_notes", {{"query", "tag:new trip"}}).contains(id) && call("search_notes", {{"query", "nowhere"}}).contains("\"found\":0"));
    assert(call("list_notebooks", {}).contains("Home / Plans"));
    call("edit_note", {{"id", id}, {"append", QString(70000, 'x')}});
    assert(read(id)["next_offset"] == 60000);
    call("trash_note", {{"id", id}});
    assert(read(id)["in_trash"] == true && call("edit_note", {{"id", id}, {"append", "x"}}, true).contains("trash") && wrote == 4);
    call("read_note", {{"id", "' OR 1=1 --"}}, true);
    printf("ok\n");
}
