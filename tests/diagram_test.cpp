// Mermaid diagrams: each kind is drawn, and what Qt's SVG does not know is gone. With a folder: leaves the pictures there.
#include "../src/render.h"
#include <QElapsedTimer>
#include <QFile>
#include <QGuiApplication>
#include <QImage>
#include <QUrl>
#undef NDEBUG
#include <cassert>

int main(int argc, char *argv[])
{
    QGuiApplication app(argc, argv);
    const QList<std::pair<QString, QString>> all{
        {"flow", "graph TD\n  A[Mulai<br>dua **tebal**] --> B{Hujan?}\n  B -->|Ya| C[Payung & <x>]\n  B -.->|Tidak| D[(Data)]\n  subgraph Luar\n  C ==> E((Selesai))\n  D --> E\n  end\n  style D fill:#f9f"},
        {"sequence", "sequenceDiagram\n  participant A as Ani\n  A->>Budi: Halo\n  loop Tiap hari\n  Budi-->>A: Hai\n  end\n  Note over A,Budi: 日本語"},
        {"state", "stateDiagram-v2\n  [*] --> Draft\n  Draft --> Done: ok\n  Done --> [*]"},
        {"class", "classDiagram\n  Animal <|-- Duck\n  Animal : +int age\n  Duck : +swim()"},
        {"er", "erDiagram\n  CUSTOMER ||--o{ ORDER : places\n  ORDER {\n    int id PK\n    string name\n  }"},
        {"chart", "xychart-beta\n  title \"Sales\"\n  x-axis [jan, feb, mar]\n  y-axis \"Rp\" 0 --> 10\n  bar [3, 7, 5]\n  line [2, 6, 9]"}};
    QStringList sources{"pie title Pets\n  \"Dogs\" : 3", "nonsense", ""};
    for (const auto &[name, s] : all) sources << s;
    assert(!Diagram::drawn(sources[3]) && Diagram::file(sources[3], Qt::black, Qt::white, 1).url.isEmpty());
    QElapsedTimer t;
    t.start();
    Diagram::draw(sources);
    printf("%lld ms\n", t.elapsed());
    for (int i = 0; i < 3; ++i) assert(Diagram::drawn(sources[i]) && Diagram::file(sources[i], Qt::black, Qt::white, 1).url.isEmpty()); // stay as their source
    for (const auto &[name, s] : all) {
        const auto p = Diagram::file(s, QColor("#eeeeee"), QColor("#202020"), 2);
        const QImage image(QUrl(p.url).toLocalFile());
        assert(!image.isNull() && p.size.width() > 50 && qAbs(image.width() - p.size.width() * 2) < 2);
        int painted = 0;
        for (int y = 0; y < image.height(); y += 2) for (int x = 0; x < image.width(); x += 2) painted += qAlpha(image.pixel(x, y)) > 0;
        assert(painted > 200);
        const QString svg = QByteArray::fromBase64(Diagram::data(s, Qt::black, Qt::white).url.section(',', 1).toLatin1());
        assert(svg.startsWith("<svg") && !svg.contains("var(") && !svg.contains("color-mix") && !svg.contains(" dy=") && !svg.contains("http://fonts") && !svg.contains("https://fonts"));
        if (argc > 1) QFile::copy(QUrl(p.url).toLocalFile(), QString(argv[1]) + '/' + name + ".png");
    }
    t.restart();
    Diagram::draw(sources);
    assert(t.elapsed() < 50); // remembered

    // Arrows without spaces, of any length; and what cannot be read stays as it is written, rather than lose a part.
    const QStringList right{"graph TD\nA-->B", "graph TD\nA-.->|yes|B[Two]", "graph TD;A--yes-->B;B ----> C;", "graph TD\nus-east:::big-->eu-west --o C", "graph TD\nあ-->い"},
                      wrong{"graph TD\nA ~~what~~ B", "classDiagram\nA<|--B"};
    Diagram::draw(right + wrong);
    for (const QString &d : right) assert(!Diagram::file(d, Qt::black, Qt::white, 1).url.isEmpty());
    for (const QString &d : wrong) assert(Diagram::drawn(d) && Diagram::file(d, Qt::black, Qt::white, 1).url.isEmpty());
    // The sources in a note, each for itself.
    assert(Markdown::diagrams("a\n```mermaid\ngraph LR\n  A-->B\n```\n```mermaid\npie\n```\n> ~~~ Mermaid\n> x\n>\n> y\n> ~~~\n````\n```mermaid\nno\n```\n````\n```js\nno\n```") == (QStringList{"graph LR\n  A-->B", "pie", "x\n\ny"}));
    puts("ok");
}
