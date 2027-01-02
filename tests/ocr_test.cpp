// Text in pictures: read, kept as Joplin keeps it, and found.
#include "../src/ocr.h"
#include "../src/connection.h"
#include "../src/joplin.h"
#include "../src/store.h"
#include <QBuffer>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QFontDatabase>
#include <QGuiApplication>
#include <QPainter>
#include <QTemporaryDir>
#undef NDEBUG
#include <cassert>

static QByteArray picture(const QStringList &lines, QColor ink, QColor paper)
{
    QImage i(900, 300, QImage::Format_ARGB32);
    i.fill(paper);
    QPainter p(&i);
    QFont f("Roboto");
    f.setPixelSize(40);
    p.setFont(f);
    p.setPen(ink);
    for (int n = 0; n < lines.size(); ++n) p.drawText(40, 80 + n * 70, lines[n]);
    p.end();
    QBuffer out;
    out.open(QIODevice::WriteOnly);
    i.save(&out, "PNG");
    return out.data();
}
struct Db : Joplin::Connection {
    explicit Db(const QString &file) : Connection(file) {}
    QString get(const QString &sql) { auto q = exec(sql); return q.next() ? q.value(0).toString() : QString(); }
};

int main(int argc, char *argv[])
{
    QGuiApplication app(argc, argv);
    setvbuf(stdout, nullptr, _IONBF, 0); // or a failed assert swallows it
    assert(QFontDatabase::addApplicationFont(QFileInfo(__FILE__).path() + "/../data/fonts/Roboto.ttf") >= 0); // Qt on Windows has none without a screen
    QString english;
    QElapsedTimer t;
    t.start();
    const auto languages = Ocr::languages();
    printf("languages: %lld ms\n", t.elapsed());
    for (const auto &l : languages) {
        printf("%s (%s)\n", qPrintable(l.id), qPrintable(l.name));
        if (english.isEmpty() && l.id.startsWith("en")) english = l.id;
    }
    if (english.isEmpty()) { puts("nothing here that reads English: skipped"); return 0; }

    QTemporaryDir dir;
    Store s(dir.filePath("t.sqlite"));
    const QString folder = s.newFolder("F", ""), a = s.newNote(folder, false), b = s.newNote(folder, false), c = s.newNote(folder, false);
    const QString dark = s.keepPicture(picture({"Invoice number 2047", "Payment until Monday"}, Qt::white, "#202020"), "p.png"); // light on dark
    const QString glass = s.keepPicture(picture({"Harbour festival"}, Qt::black, Qt::transparent), "p.png");
    const QString empty = s.keepPicture(picture({}, Qt::black, Qt::white), "p.png");
    assert(s.saveNote(a, "a", "![](:/" + dark + ")") && s.saveNote(b, "b", "![](:/" + glass + ")") && s.saveNote(c, "c", "![](:/" + empty + ")"));
    assert(s.notes("all", "invoice", "title").isEmpty());

    QEventLoop loop;
    QObject::connect(&s, &Store::changed, &loop, &QEventLoop::quit);
    t.start();
    s.readPictures({english});
    loop.exec();
    printf("3 pictures: %lld ms\n", t.elapsed());
    Db db(dir.filePath("t.sqlite"));
    printf("read: %s\n", qPrintable(db.get("SELECT group_concat(json_extract(extra, '$.ocr_text') || json_extract(extra, '$.ocr_error'), ' / ') FROM resources")));
    const auto found = [&](const QString &what) { QStringList out; for (const auto &n : s.notes("all", what, "title")) out << n.toMap()["title"].toString(); return out.join(' '); };
    assert(found("invoice") == "a" && found("\"until monday\"") == "a" && found("festival") == "b" && found("-festival") == "a c" && found("body:festival").isEmpty());

    assert(db.get("SELECT group_concat(json_extract(extra, '$.ocr_status') || typeof(json_extract(extra, '$.ocr_status'))) FROM resources") == "2text,2text,2text");
    assert(db.get("SELECT json_extract(extra, '$.ocr_text') FROM resources WHERE id = '" + empty + "'").isEmpty());
    assert(Ocr::readAll(dir.filePath("t.sqlite"), dir.filePath("resources"), {english}) == 0); // once is enough
    bool failed = false;
    try { Ocr::engine({"none"}); } catch (const Joplin::Failure &) { failed = true; }
    assert(failed);
    puts("ok");
}
