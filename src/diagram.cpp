#include "diagram.h"
#include <QCryptographicHash>
#include <QFile>
#include <QHash>
#include <QImage>
#include <QJSEngine>
#include <QLoggingCategory>
#include <QMutex>
#include <QPainter>
#include <QRegularExpression>
#include <QSvgRenderer>
#include <QTemporaryDir>
#include <QThread>
#include <QUrl>

namespace {
using Re = QRegularExpression;
QMutex s_lock;
QHash<QString, QString> s_drawn; // by source; "" where it failed

QString known(const QString &source)
{
    const QMutexLocker l(&s_lock);
    return s_drawn.value(source);
}

// Its colours are CSS variables mixed from two: "color-mix(in srgb, var(--fg) 20%, var(--bg))".
QColor colour(const QString &css, const QHash<QString, QString> &names, int depth = 0)
{
    static const Re name("\\A(--[\\w-]+)\\s*(?:,\\s*(.+))?\\z");
    const QString v = css.trimmed();
    if (depth > 20) return Qt::gray;
    if (v.startsWith("var(")) {
        const auto m = name.match(v.mid(4).chopped(1));
        return colour(names.contains(m.captured(1)) ? names[m.captured(1)] : m.captured(2), names, depth + 1);
    }
    if (v.startsWith("color-mix(")) {
        QStringList parts(QString{}); // at the commas outside of brackets
        int deep = 0;
        for (const QChar c : v.mid(10).chopped(1)) {
            deep += c == '(' ? 1 : c == ')' ? -1 : 0;
            if (c == ',' && !deep) parts << QString(); else parts.last() += c;
        }
        static const Re share("\\s+([\\d.]+)%\\s*\\z");
        if (parts.size() != 3) return Qt::gray;
        const qreal part = share.match(parts[1]).captured(1).toDouble() / 100;
        const QColor a = colour(parts[1].remove(share), names, depth + 1), b = colour(parts[2].remove(share), names, depth + 1);
        const auto mix = [&](float x, float y) { return float(x * part + y * (1 - part)); };
        return QColor::fromRgbF(mix(a.redF(), b.redF()), mix(a.greenF(), b.greenF()), mix(a.blueF(), b.blueF()));
    }
    const QColor c = QColor::fromString(v);
    return c.isValid() ? c : QColor(Qt::gray);
}

QString attribute(const QString &tag, const QString &name)
{
    const Re at("\\s" + name + "=\"([^\"]*)\"");
    return at.match(tag).captured(1);
}
qreal height(const QString &v, qreal font) { return v.endsWith("em") ? v.chopped(2).toDouble() * font : v.toDouble(); }

// What Qt's SVG does not know, put in other words: variables, and text moved by "dy".
QString plain(QString svg, const QColor &ink, const QColor &paper)
{
    QHash<QString, QString> names;
    static const Re variable("(--[\\w-]+):\\s*([^;\"{}]+);");
    for (auto it = variable.globalMatch(svg); it.hasNext();) { const auto m = it.next(); names[m.captured(1)] = m.captured(2).trimmed(); }
    names["--bg"] = paper.name();
    names["--fg"] = ink.name();
    svg.remove(variable).remove(Re("@import [^\\n]*\\n|/\\*.*?\\*/|\\bsvg \\{\\s*\\}", Re::DotMatchesEverythingOption));
    svg.replace(Re("font-family:[^;]*system-ui[^;]*;"), "font-family: Roboto, sans-serif;");

    const auto each = [](const QString &s, const Re &re, const auto &change) {
        QString out;
        qsizetype at = 0;
        for (auto it = re.globalMatch(s); it.hasNext();) { const auto m = it.next(); out += s.mid(at, m.capturedStart() - at) + change(m); at = m.capturedEnd(); }
        return out + s.mid(at);
    };
    svg = each(svg, Re("var\\(--[\\w-]+\\)"), [&](const auto &m) { return colour(m.captured(), names).name(); });
    // Qt turns arrowheads the right way only on single lines: the first and last piece of a longer one are drawn again as such.
    svg = each(svg, Re("<polyline([^>]*)/>"), [&](const auto &m) {
        QString tag = m.captured(1);
        const QStringList at = attribute(tag, "points").split(' ', Qt::SkipEmptyParts);
        const QString start = attribute(tag, "marker-start"), end = attribute(tag, "marker-end");
        static const Re marks("\\s(?:marker-start|marker-end|points)=\"[^\"]*\"");
        if (at.size() < 2 || (start.isEmpty() && end.isEmpty())) return m.captured();
        tag.remove(marks);
        const auto piece = [&](const QString &a, const QString &b, const QString &mark) {
            return "<line x1=\"" + a.section(',', 0, 0) + "\" y1=\"" + a.section(',', 1) + "\" x2=\"" + b.section(',', 0, 0) + "\" y2=\"" + b.section(',', 1) + '"' + tag + ' ' + mark + "/>";
        };
        return "<polyline points=\"" + at.join(' ') + '"' + tag + "/>" + (start.isEmpty() ? QString() : piece(at[0], at[1], "marker-start=\"" + start + '"'))
             + (end.isEmpty() ? QString() : piece(at[at.size() - 2], at.last(), "marker-end=\"" + end + '"'));
    });
    static const Re text("<text([^>]*)>(.*?)</text>", Re::DotMatchesEverythingOption), line("<tspan(?= )([^>]*\\bdy=[^>]*)>"), moved("\\s(?:x|y|dy)=\"[^\"]*\"");
    return each(svg, text, [&](const QRegularExpressionMatch &m) {
        const QString tag = m.captured(1), inner = m.captured(2);
        const qreal font = qMax(1., attribute(tag, "font-size").toDouble());
        qreal y = attribute(tag, "y").toDouble() + height(attribute(tag, "dy"), font);
        const auto one = [&](const QString &x, const QString &what) { return "<text x=\"" + x + "\" y=\"" + QString::number(y) + '"' + QString(tag).remove(moved) + '>' + what + "</text>"; };
        QList<QRegularExpressionMatch> lines;
        for (auto it = line.globalMatch(inner); it.hasNext();) lines << it.next();
        if (lines.isEmpty()) return one(attribute(tag, "x"), inner);
        QString out;
        for (int i = 0; i < lines.size(); ++i) {
            QString what = inner.mid(lines[i].capturedEnd(), (i + 1 < lines.size() ? lines[i + 1].capturedStart() : inner.size()) - lines[i].capturedEnd()).trimmed();
            if (what.endsWith("</tspan>")) what.chop(8);
            y += height(attribute(lines[i].captured(1), "dy"), font);
            out += one(attribute(lines[i].captured(1), "x"), what);
        }
        return out;
    });
}
}

bool Diagram::drawn(const QString &source)
{
    const QMutexLocker l(&s_lock);
    return s_drawn.contains(source);
}

void Diagram::draw(const QStringList &sources)
{
    QStringList todo;
    for (const QString &s : sources) if (!drawn(s) && !todo.contains(s)) todo << s;
    if (todo.isEmpty()) return;
    static const bool quiet = (QLoggingCategory::setFilterRules("qt.qml.usedbeforedeclared=false"), true); // thousands, about code that is not ours
    Q_UNUSED(quiet);

    QHash<QString, QString> made;
    QJSEngine *engine = nullptr;
    QMutex lock; // of engine
    QThread *worker = QThread::create([&] { // with a deep stack: the script nests far
        QJSEngine e;
        { const QMutexLocker l(&lock); engine = &e; }
        QJSValue all = e.globalObject();
        for (const char *name : {"globalThis", "window", "self", "global"}) all.setProperty(name, all);
        e.evaluate("setTimeout = f => { f(); return 0 }; clearTimeout = () => {}; console = {log() {}, warn() {}, error() {}, info() {}, debug() {}}");
        QFile f(":/qt/qml/Qroku/data/mermaid/mermaid.js");
        if (f.open(QIODevice::ReadOnly)) e.evaluate(QString::fromUtf8(f.readAll()), "mermaid.js");
        for (const QString &s : std::as_const(todo)) {
            const QJSValue svg = s.size() > 50000 ? QJSValue() : all.property("mermaid").call({s});
            made[s] = svg.isString() && svg.toString().startsWith("<svg") ? svg.toString() : QString();
        }
        const QMutexLocker l(&lock);
        engine = nullptr;
    });
    worker->setStackSize(16 << 20);
    worker->start();
    if (!worker->wait(15000)) { // a diagram that never ends
        { const QMutexLocker l(&lock); if (engine) engine->setInterrupted(true); }
        worker->wait();
    }
    delete worker;
    const QMutexLocker l(&s_lock);
    if (s_drawn.size() > 300) s_drawn.clear();
    for (const QString &s : std::as_const(todo)) s_drawn[s] = made.value(s);
}

Diagram::Picture Diagram::file(const QString &source, const QColor &ink, const QColor &paper, qreal scale)
{
    const QString svg = known(source);
    if (svg.isEmpty()) return {};
    static const QTemporaryDir dir;
    const QString name = dir.filePath(QString::fromLatin1(QCryptographicHash::hash((source + ink.name() + paper.name() + QString::number(scale)).toUtf8(), QCryptographicHash::Sha1).toHex()) + ".png");
    QSvgRenderer picture(plain(svg, ink, paper).toUtf8());
    const QSizeF size = picture.viewBoxF().size();
    if (!picture.isValid() || size.isEmpty()) return {};
    if (!QFile::exists(name)) {
        scale = qMin(scale, 8000 / qMax(size.width(), size.height())); // a graph without end still fits into memory
        QImage image((size * scale).toSize().expandedTo({1, 1}), QImage::Format_ARGB32_Premultiplied);
        image.fill(Qt::transparent);
        QPainter p(&image);
        picture.setAspectRatioMode(Qt::KeepAspectRatio);
        picture.render(&p);
        p.end();
        if (!image.save(name)) return {};
    }
    return {QUrl::fromLocalFile(name).toString(), size};
}

Diagram::Picture Diagram::data(const QString &source, const QColor &ink, const QColor &paper)
{
    const QString svg = known(source);
    if (svg.isEmpty()) return {};
    const QByteArray out = plain(svg, ink, paper).toUtf8();
    return {"data:image/svg+xml;base64," + QString::fromLatin1(out.toBase64()), QSvgRenderer(out).viewBoxF().size()};
}
