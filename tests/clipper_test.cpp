// The web clipper's service, asked as Joplin's extension asks, and as what must not get in.
#include "../src/clipper.h"
#include "../src/foreign.h"
#include "../src/store.h"
#include <QCoreApplication>
#include <QBuffer>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QGuiApplication>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkReply>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTimer>
#undef NDEBUG
#include <cassert>

static QNetworkAccessManager *net;
static QString base;
struct Got { int status; QByteArray body, allowed; QJsonObject json() const { return QJsonDocument::fromJson(body).object(); } };
static Got ask(const QByteArray &method, const QString &path, const QByteArray &body = {}, const QByteArray &origin = "moz-extension://12ab-34", const QByteArray &host = {})
{
    QNetworkRequest q(QUrl(base + path));
    q.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    if (!origin.isEmpty()) q.setRawHeader("Origin", origin);
    if (!host.isEmpty()) q.setRawHeader("Host", host);
    auto *r = net->sendCustomRequest(q, method, body);
    QEventLoop l;
    QObject::connect(r, &QNetworkReply::finished, &l, &QEventLoop::quit);
    QTimer::singleShot(20000, &l, &QEventLoop::quit);
    l.exec();
    const Got got{r->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt(), r->readAll(), r->rawHeader("Access-Control-Allow-Origin")};
    r->deleteLater();
    return got;
}
static QByteArray png(int w, int h)
{
    QImage i(w, h, QImage::Format_RGB32);
    i.fill(Qt::red);
    QByteArray data;
    QBuffer b(&data);
    b.open(QIODevice::WriteOnly);
    i.save(&b, "PNG");
    return data;
}

int main(int argc, char *argv[])
{
    QGuiApplication app(argc, argv);
    QNetworkAccessManager manager;
    net = &manager;
    const auto md = [](const char *html) { return Joplin::htmlToMarkdown(html, {}, nullptr, QUrl("https://e.org/a/b")); };
    assert(md("<p><a href='c'>x</a> <a href='#y'>y</a> <a href='https://z.org/'>z</a></p>") == "[x](https://e.org/a/c) [y](https://e.org/a/b#y) [z](https://z.org/)");
    assert(md("<a href='/n'><div><h3>News</h3><p>today</p></div></a><p>after</p>").startsWith("[News today](https://e.org/n)")); // one link, not a broken one
    assert(Joplin::htmlToMarkdown("<a href='x'>one<p>two</p><p>three</p>").contains("three") && Joplin::htmlToMarkdown("<a href='x'>one<p>two</p><p>three</p>").contains('\n')); // never closed: still paragraphs

    assert(md("see<a href='c'> x </a>and <a href='c'> <b>y</b></a>") == "see [x](https://e.org/a/c) and [**y**](https://e.org/a/c)");

    { // a page four times as long may take four times as long, not sixteen: a very long one must not hold the window up
        const auto took = [](int parts) {
            QString page;
            for (int i = 0; i < parts; ++i) page += "<div class='x'><p>Some <b>bold</b> text with <a href='/p/" + QString::number(i) + "'>a link</a>, and more of it.</p><ul><li>one</li><li>two</li></ul></div>";
            QElapsedTimer t;
            t.start();
            assert(Joplin::htmlToMarkdown(page, {}, nullptr, QUrl("https://e.org/")).count("](https://e.org/p/") == parts);
            return t.elapsed() + 1;
        };
        const qint64 some = took(5000), many = took(20000);
        printf("5000 parts: %lld ms, 20000: %lld ms\n", qlonglong(some), qlonglong(many));
        assert(many < some * 9 + 200);
    }
    QTcpServer pictures; // a web site
    int asked = 0;
    assert(pictures.listen(QHostAddress::LocalHost));
    QObject::connect(&pictures, &QTcpServer::newConnection, [&] {
        auto *s = pictures.nextPendingConnection();
        QObject::connect(s, &QTcpSocket::readyRead, s, [&, s] {
            const QByteArray path = s->readAll().split(' ').value(1);
            ++asked;
            const QByteArray data = path == "/big.png" ? png(60, 40) : path == "/dot.png" ? png(1, 1) : path == "/page.png" ? QByteArray("<html>") : QByteArray();
            s->write((data.isEmpty() ? "HTTP/1.1 404 No" : "HTTP/1.1 200 OK") + QByteArray("\r\nConnection: close\r\nContent-Length: ") + QByteArray::number(data.size()) + "\r\n\r\n" + data);
            s->disconnectFromHost();
        });
    });
    const QString site = "http://127.0.0.1:" + QString::number(pictures.serverPort());

    QTemporaryDir dir;
    Store store(dir.path() + "/t.sqlite");
    const QString home = store.newFolder("Home"), sub = store.newFolder("Sub", home);
    QString token;
    {
        Clipper c(store, dir.path() + "/clipper.json");
        int questions = 0;
        QString last;
        QObject::connect(&c, &Clipper::asked, [&] { ++questions; });
        QObject::connect(&c, &Clipper::clipped, [&](const QString &id) { last = id; });
        c.setOn(true);
        if (!c.port()) { printf("no port is free: skipped\n"); return 0; }
        base = "http://127.0.0.1:" + QString::number(c.port()) + '/';
        assert(ask("GET", "ping").body == "JoplinClipperServer");
        assert(ask("GET", "ping").allowed == "moz-extension://12ab-34");

        // Pages are kept out, whatever they ask for
        for (const QByteArray origin : {"https://evil.example", "http://127.0.0.1:41184", "null", "file://", "moz-extension://a\tb"}) for (const char *path : {"ping", "auth/check", "notes", "/auth"}) {
            const Got g = ask(path == QByteArray("notes") || path == QByteArray("/auth") ? "POST" : "GET", path, {}, origin);
            assert(g.status == 403 && g.allowed.isEmpty());
        }
        assert(ask("GET", "ping", {}, {}, "evil.example:41184").status == 403);
        assert(ask("GET", "folders").status == 403 && ask("GET", "folders?token=").status == 403 && ask("GET", "folders?token=undefined").status == 403);
        assert(ask("POST", "notes?token=null", "{\"title\":\"x\"}").status == 403 && questions == 0);

        // Refused, then allowed
        assert(ask("GET", "auth/check?token=undefined").json()["valid"] == false);
        QString code = ask("POST", "auth").json()["auth_token"].toString();
        assert(code.size() == 64 && questions == 1 && ask("GET", "auth/check?auth_token=" + code).json()["status"] == "waiting");
        assert(ask("GET", "auth/check?auth_token=other").status == 400);
        c.answer(false);
        assert(ask("GET", "auth/check?auth_token=" + code).json()["status"] == "rejected" && !c.trusting());
        code = ask("POST", "auth").json()["auth_token"].toString();
        c.answer(true);
        const QJsonObject yes = ask("GET", "auth/check?auth_token=" + code).json();
        token = yes["token"].toString();
        assert(yes["status"] == "accepted" && token.size() == 64 && questions == 2);
        assert(ask("GET", "auth/check?auth_token=" + code).status == 400); // only once
        assert(ask("GET", "auth/check?token=" + token).json()["valid"] == true);

        const auto tree = QJsonDocument::fromJson(ask("GET", "folders?as_tree=1&token=" + token).body).array();
        assert(tree.size() == 1 && tree[0].toObject()["title"] == "Home" && tree[0].toObject()["children"].toArray()[0].toObject()["id"] == sub);

        // A page
        const QJsonObject page{{"title", " A  page "}, {"parent_id", sub}, {"tags", "News,to read"}, {"base_url", site + "/x"}, {"source_url", site + "/x/z?b=1"},
            {"body_html", "<h1>Head</h1><p>Text <a href='y'>link</a></p><img alt='a [1]' src='/big.png'><img src='/big.png'><a href='/big'><img src='/big.png' width=20 alt='\"small\"'></a><img src='/dot.png'><img alt=gone src='/gone.png'><img alt=page src='/page.png'><img src='file:///etc/hostname'>"}};
        const QByteArray body = QJsonDocument(page).toJson();
        const Got made = ask("POST", "notes?nounce=7&token=" + token, body);
        assert(made.status == 200 && made.json()["id"] == last && asked == 4); // each picture once, and no file of this computer
        auto n = store.note(last);
        assert(n["title"] == "A page" && n["folder"] == sub && n["source"] == site + "/x/z?b=1" && store.tagsOf(last) == QStringList({"news", "to read"}));
        const QString text = n["body"].toString();
        assert(text.startsWith("# Head\n\nText [link](" + site + "/x/y)") && text.count("](:/") == 2 && text.contains("![a 1](:/") && !text.contains("dot.png") && !text.contains("qroku"));
        assert(text.contains("[<img src=\":/") && text.contains("\" alt=\"&quot;small&quot;\" width=\"20\">](" + site + "/big)"));
        assert(text.contains("![gone](" + site + "/gone.png)") && text.contains("![page](" + site + "/page.png)"));
        assert(ask("POST", "notes?nounce=7&token=" + token, body).body == "{\"error\":\"Duplicate Nounce\"}"); // word for word what the extension waits for

        // A part of the screen; no notebook
        const QJsonObject shot{{"title", "Shot"}, {"image_data_url", "data:image/png;base64," + QString(png(100, 80).toBase64())}, {"crop_rect", QJsonObject{{"x", 10}, {"y", 10}, {"width", 30.4}, {"height", 500}}}};
        assert(ask("POST", "notes?token=" + token, QJsonDocument(shot).toJson()).status == 200);
        n = store.note(last);
        const QString id = n["body"].toString().mid(6, 32);
        assert(n["folder"] == home && QImage(dir.path() + "/resources/" + id + ".jpg").size() == QSize(31, 70));
        assert(ask("POST", "notes?token=" + token, "nonsense").status == 400 && ask("GET", "nothing?token=" + token).status == 404);
    }
    { // the next start still knows the browser, until it is forgotten
        Clipper c(store, dir.path() + "/clipper.json");
        c.setOn(true);
        base = "http://127.0.0.1:" + QString::number(c.port()) + '/';
#ifndef Q_OS_WIN // there the user's own folder keeps others out
        assert(QFile::permissions(dir.path() + "/clipper.json").testAnyFlags(QFile::ReadOther | QFile::ReadGroup) == false);
#endif
        assert(ask("GET", "tags?token=" + token).json()["items"].toArray().size() == 2);
        c.forget();
        assert(ask("GET", "tags?token=" + token).status == 403 && ask("GET", "tags?token=").status == 403);
        c.setOn(false);
        assert(ask("GET", "ping").status == 0);
    }
    printf("ok\n");
}
