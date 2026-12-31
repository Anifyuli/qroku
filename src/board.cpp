#include "board.h"
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMouseEvent>
#include <QPainter>
#include <QTextLayout>
#include <QXmlStreamReader>
#include <QXmlStreamWriter>
#include <cmath>

namespace Board {
static const QStringList kTypes{"pen", "marker", "line", "arrow", "rect", "ellipse", "text", "note"};
static const QStringList kPapers{"plain", "dots", "grid"};
constexpr int kStep = 24;     // between dots or lines
constexpr qreal kNotePad = 10;
static const QColor kPaper("#ffffff"), kRule("#d5d9e0"), kNoteInk("#1e1e1e");

static bool freehand(const Item &i) { return i.type == "pen" || i.type == "marker"; }
static bool written(const Item &i) { return i.type == "text" || i.type == "note"; }
static qreal penWidth(const Item &i) { return i.type == "marker" ? i.width * 5 : i.width; }
static int fontSize(const Item &i) { return i.type == "note" ? 16 : 14 + int(i.width * 2); }
static QFont font(const Item &i)
{
    QFont f("Roboto");
    f.setPixelSize(fontSize(i));
    return f;
}
static QRectF frame(const Item &i) { return i.points.size() < 2 ? QRectF() : QRectF(i.points[0], i.points[1]).normalized(); }

struct Line { QPointF at; QString text; }; // at: where its baseline starts
static QList<Line> lines(const Item &item)
{
    QList<Line> out;
    const QRectF box = item.type == "note" ? frame(item).adjusted(kNotePad, kNotePad, -kNotePad, -kNotePad) : frame(item);
    const QFont f = font(item);
    const QFontMetricsF metrics(f);
    qreal y = box.top();
    for (const QString &part : item.text.split('\n')) {
        QTextLayout layout(part, f);
        QTextOption wrap(Qt::AlignLeft);
        wrap.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
        layout.setTextOption(wrap);
        layout.beginLayout();
        bool any = false;
        for (QTextLine l = layout.createLine(); l.isValid(); l = layout.createLine()) {
            l.setLineWidth(item.type == "note" ? qMax(20.0, box.width()) : 100000);
            out << Line{{box.left(), y + metrics.ascent()}, part.mid(l.textStart(), l.textLength())};
            y += metrics.lineSpacing();
            any = true;
        }
        layout.endLayout();
        if (!any) y += metrics.lineSpacing();
    }
    return out;
}
// The box follows the text: its width for text, its height for a note.
static void grow(Item &item)
{
    const QFontMetricsF metrics(font(item));
    const QRectF box = frame(item);
    if (item.type == "text") {
        qreal width = 0;
        const QStringList all = item.text.split('\n');
        for (const QString &l : all) width = qMax(width, metrics.horizontalAdvance(l));
        item.points = {box.topLeft(), box.topLeft() + QPointF(width + 2, metrics.lineSpacing() * all.size())};
    } else if (const auto l = lines(item); !l.isEmpty()) {
        const qreal need = l.last().at.y() + metrics.descent() + kNotePad;
        if (need > box.bottom()) item.points = {box.topLeft(), QPointF(box.right(), need)};
    }
}

static QPainterPath path(const Item &item)
{
    QPainterPath p;
    const QPolygonF &v = item.points;
    if (v.isEmpty()) return p;
    if (freehand(item)) { // through the middles, bent by the points: a smooth line
        p.moveTo(v[0]);
        if (v.size() == 1) p.lineTo(v[0] + QPointF(0.01, 0));
        for (int i = 1; i + 1 < v.size(); ++i) p.quadTo(v[i], (v[i] + v[i + 1]) / 2);
        if (v.size() > 1) p.lineTo(v.last());
    } else if (v.size() > 1 && (item.type == "line" || item.type == "arrow")) {
        p.moveTo(v[0]);
        p.lineTo(v[1]);
        const QLineF l(v[1], v[0]);
        if (item.type == "arrow" && l.length() > 1) {
            const qreal size = qMin(l.length() / 2, 10 + item.width * 2);
            QLineF a = l, b = l;
            a.setLength(size); a.setAngle(l.angle() + 28);
            b.setLength(size); b.setAngle(l.angle() - 28);
            p.moveTo(a.p2()); p.lineTo(v[1]); p.lineTo(b.p2());
        }
    } else if (item.type == "ellipse") p.addEllipse(frame(item));
    else if (item.type == "rect") p.addRoundedRect(frame(item), 4, 4);
    else p.addRect(frame(item));
    return p;
}

QRectF bounds(const Item &item)
{
    if (written(item)) return frame(item);
    const qreal w = penWidth(item) / 2 + 1;
    return path(item).boundingRect().adjusted(-w, -w, w, w);
}

static QByteArray save(const Page &page)
{
    QJsonArray items;
    for (const Item &i : page.items) {
        QJsonArray points;
        for (const QPointF &p : i.points) points << std::round(p.x() * 10) / 10 << std::round(p.y() * 10) / 10;
        QJsonObject o{{"t", i.type}, {"c", i.color.name()}, {"w", i.width}, {"p", points}};
        if (!i.text.isEmpty()) o["s"] = i.text;
        items << o;
    }
    return QJsonDocument(QJsonObject{{"v", 1}, {"paper", page.paper}, {"items", items}}).toJson(QJsonDocument::Compact);
}

QByteArray toSvg(const Page &page)
{
    QRectF all;
    for (const Item &i : page.items) all |= bounds(i);
    if (all.isEmpty()) all = QRectF(0, 0, 320, 180);
    all = all.adjusted(-kStep, -kStep, kStep, kStep).toAlignedRect();
    const auto n = [](qreal v) { return QString::number(std::round(v * 100) / 100); };
    QByteArray out;
    QXmlStreamWriter x(&out);
    x.writeStartDocument();
    x.writeStartElement("svg");
    x.writeDefaultNamespace("http://www.w3.org/2000/svg");
    x.writeAttribute("width", n(all.width()));
    x.writeAttribute("height", n(all.height()));
    x.writeAttribute("viewBox", n(all.x()) + ' ' + n(all.y()) + ' ' + n(all.width()) + ' ' + n(all.height()));
    x.writeStartElement("metadata");
    x.writeAttribute("id", "qroku-board");
    x.writeCharacters(QString::fromUtf8(save(page)));
    x.writeEndElement();
    const auto rect = [&](const QRectF &r, const QColor &fill) {
        x.writeStartElement("rect");
        x.writeAttribute("x", n(r.x())); x.writeAttribute("y", n(r.y()));
        x.writeAttribute("width", n(r.width())); x.writeAttribute("height", n(r.height()));
        x.writeAttribute("fill", fill.name());
        x.writeEndElement();
    };
    rect(all, kPaper);
    if (page.paper != "plain") { // one path; Qt's SVG knows no patterns
        QString d;
        const int x0 = int(std::ceil(all.left() / kStep)) * kStep, y0 = int(std::ceil(all.top() / kStep)) * kStep;
        if (page.paper == "grid") {
            for (int v = x0; v < all.right(); v += kStep) d += QString("M%1 %2V%3").arg(v).arg(n(all.top()), n(all.bottom()));
            for (int v = y0; v < all.bottom(); v += kStep) d += QString("M%1 %2H%3").arg(n(all.left())).arg(v).arg(n(all.right()));
        } else if (all.width() * all.height() < 4e7) { // a huge one goes without
            for (int u = x0; u < all.right(); u += kStep) for (int v = y0; v < all.bottom(); v += kStep) d += QString("M%1 %2h2").arg(u - 1).arg(v);
        }
        if (!d.isEmpty()) {
            x.writeStartElement("path");
            x.writeAttribute("d", d);
            x.writeAttribute("fill", "none");
            x.writeAttribute("stroke", kRule.name());
            x.writeAttribute("stroke-width", page.paper == "grid" ? "1" : "2");
            x.writeEndElement();
        }
    }
    for (const Item &i : page.items) {
        if (i.type == "note") rect(frame(i), i.color);
        if (written(i)) {
            for (const Line &l : lines(i)) {
                x.writeStartElement("text");
                x.writeAttribute("x", n(l.at.x())); x.writeAttribute("y", n(l.at.y()));
                x.writeAttribute("font-family", "Roboto, sans-serif");
                x.writeAttribute("font-size", QString::number(fontSize(i)));
                x.writeAttribute("fill", (i.type == "note" ? kNoteInk : i.color).name());
                x.writeCharacters(l.text);
                x.writeEndElement();
            }
            continue;
        }
        QString d;
        const QPainterPath p = path(i);
        for (int e = 0; e < p.elementCount(); ++e) {
            const auto el = p.elementAt(e);
            d += (el.isMoveTo() ? "M" : el.isLineTo() ? "L" : el.isCurveTo() ? "C" : " ") + n(el.x) + ' ' + n(el.y);
        }
        x.writeStartElement("path");
        x.writeAttribute("d", d);
        x.writeAttribute("fill", "none");
        x.writeAttribute("stroke", i.color.name());
        x.writeAttribute("stroke-width", n(penWidth(i)));
        x.writeAttribute("stroke-linecap", "round");
        x.writeAttribute("stroke-linejoin", "round");
        if (i.type == "marker") x.writeAttribute("stroke-opacity", "0.35");
        x.writeEndElement();
    }
    x.writeEndDocument();
    return out;
}

bool fromSvg(const QByteArray &svg, Page &page)
{
    QXmlStreamReader x(svg);
    while (!x.atEnd() && !(x.readNext() == QXmlStreamReader::StartElement && x.name() == u"metadata" && x.attributes().value("id") == u"qroku-board")) {}
    if (x.atEnd()) return false;
    const auto o = QJsonDocument::fromJson(x.readElementText(QXmlStreamReader::SkipChildElements).toUtf8()).object();
    if (o["v"].toInt() != 1) return false; // of a newer Qroku: better not touched
    Page out;
    if (const QString paper = o["paper"].toString(); kPapers.contains(paper)) out.paper = paper;
    for (const auto &v : o["items"].toArray()) {
        const auto i = v.toObject();
        Item item{i["t"].toString(), {}, QColor::fromString(i["c"].toString()), qBound(0.5, i["w"].toDouble(3), 100.0), i["s"].toString()};
        const auto points = i["p"].toArray();
        for (int n = 0; n + 1 < points.size(); n += 2) item.points << QPointF(qBound(-1e6, points[n].toDouble(), 1e6), qBound(-1e6, points[n + 1].toDouble(), 1e6));
        if (!kTypes.contains(item.type) || !item.color.isValid() || item.points.size() < (freehand(item) ? 1 : 2)) return false; // half a board would be saved over the whole
        out.items << item;
    }
    page = out;
    return true;
}

static void draw(QPainter *p, const Item &i)
{
    if (i.type == "note") p->fillRect(frame(i), i.color);
    if (written(i)) {
        p->setPen(i.type == "note" ? kNoteInk : i.color);
        p->setFont(font(i));
        for (const Line &l : lines(i)) p->drawText(l.at, l.text);
        return;
    }
    QColor c = i.color;
    if (i.type == "marker") c.setAlphaF(0.35f);
    p->setBrush(Qt::NoBrush);
    p->setPen(QPen(c, penWidth(i), Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p->drawPath(path(i));
}
}

using namespace Board;

Canvas::Canvas(QQuickItem *parent) : QQuickPaintedItem(parent)
{
    setAcceptedMouseButtons(Qt::LeftButton | Qt::MiddleButton);
    setAcceptTouchEvents(true);
    setAntialiasing(true);
    setFillColor(kPaper);
    setClip(true);
    connect(this, &Canvas::toolChanged, this, [this] { if (m_tool != "select" && m_selected >= 0) { m_selected = -1; emit edited(); } update(); });
}

// ponytail: every change paints everything in sight again. Keep finished strokes in a picture if boards get heavy.
void Canvas::paint(QPainter *p)
{
    p->setRenderHint(QPainter::Antialiasing);
    const QRectF seen(m_origin, size() / m_zoom);
    p->scale(m_zoom, m_zoom);
    p->translate(-m_origin);
    if (m_page.paper != "plain" && kStep * m_zoom > 7) {
        QPen pen(kRule, m_page.paper == "grid" ? 1 : 2);
        pen.setCapStyle(Qt::RoundCap);
        p->setPen(pen);
        const int x0 = int(std::floor(seen.left() / kStep)) * kStep, y0 = int(std::floor(seen.top() / kStep)) * kStep;
        if (m_page.paper == "grid") {
            for (int x = x0; x <= seen.right(); x += kStep) p->drawLine(QPointF(x, seen.top()), QPointF(x, seen.bottom()));
            for (int y = y0; y <= seen.bottom(); y += kStep) p->drawLine(QPointF(seen.left(), y), QPointF(seen.right(), y));
        } else {
            QPolygonF dots;
            for (int x = x0; x <= seen.right(); x += kStep) for (int y = y0; y <= seen.bottom(); y += kStep) dots << QPointF(x, y);
            p->drawPoints(dots);
        }
    }
    for (const Item &i : std::as_const(m_page.items)) if (bounds(i).intersects(seen)) draw(p, i);
    if (m_selected >= 0) {
        p->setBrush(Qt::NoBrush);
        p->setPen(QPen(QColor("#2f6fed"), 1.5 / m_zoom, Qt::DashLine));
        const qreal gap = 4 / m_zoom;
        p->drawRect(bounds(m_page.items[m_selected]).adjusted(-gap, -gap, gap, gap));
        p->setPen(QPen(QColor("#2f6fed"), 2 / m_zoom));
        p->setBrush(Qt::white);
        p->drawEllipse(handle());
    }
}

QRectF Canvas::handle() const
{
    const qreal r = 7 / m_zoom;
    const QPointF c = bounds(m_page.items[m_selected]).bottomRight() + QPointF(4, 4) / m_zoom;
    return {c - QPointF(r, r), QSizeF(2 * r, 2 * r)};
}

int Canvas::at(const QPointF &p) const
{
    const qreal reach = 8 / m_zoom;
    for (int n = int(m_page.items.size()) - 1; n >= 0; --n) {
        const Item &i = m_page.items[n];
        if (!bounds(i).adjusted(-reach, -reach, reach, reach).contains(p)) continue;
        if (written(i)) return n;
        QPainterPathStroker s;
        s.setWidth(penWidth(i) + 2 * reach);
        if (s.createStroke(path(i)).contains(p)) return n;
    }
    return -1;
}

void Canvas::begin() { if (!m_changing) { m_before = m_page; m_changing = true; } }
void Canvas::changed()
{
    if (m_changing && (m_before.items != m_page.items || m_before.paper != m_page.paper)) {
        m_undo << m_before; // cheap: Qt's lists share what did not change
        if (m_undo.size() > 200) m_undo.removeFirst();
        m_redo.clear();
        m_dirty = true;
    }
    m_changing = false;
    emit edited();
    update();
}
void Canvas::undo()
{
    if (m_undo.isEmpty() || m_doing != Idle) return;
    m_redo << m_page;
    m_page = m_undo.takeLast();
    m_selected = -1;
    m_dirty = true;
    emit edited();
    update();
}
void Canvas::redo()
{
    if (m_redo.isEmpty() || m_doing != Idle) return;
    m_undo << m_page;
    m_page = m_redo.takeLast();
    m_selected = -1;
    m_dirty = true;
    emit edited();
    update();
}
void Canvas::setInk(const QColor &c)
{
    m_ink = c;
    if (m_selected >= 0) { begin(); m_page.items[m_selected].color = c; changed(); }
    emit toolChanged();
}
void Canvas::setNib(qreal w)
{
    m_nib = qBound(0.5, w, 100.0);
    if (m_selected >= 0) { begin(); Item &i = m_page.items[m_selected]; i.width = m_nib; if (i.type == "text") grow(i); changed(); }
    emit toolChanged();
}
void Canvas::setPaper(const QString &paper)
{
    if (!kPapers.contains(paper) || paper == m_page.paper) return;
    begin();
    m_page.paper = paper;
    changed();
}
void Canvas::removeSelected()
{
    if (m_selected < 0) return;
    begin();
    m_page.items.removeAt(m_selected);
    m_selected = -1;
    changed();
}

bool Canvas::load(const QUrl &svg)
{
    Page page;
    if (!svg.isEmpty()) {
        QFile f(svg.toLocalFile());
        if (!f.open(QIODevice::ReadOnly) || !fromSvg(f.readAll(), page)) return false;
    }
    m_page = page;
    m_undo.clear();
    m_redo.clear();
    m_selected = m_asking = -1;
    m_doing = Idle;
    m_dirty = m_changing = false;
    m_zoom = 1;
    m_origin = {-40, -40};
    m_fitting = !m_page.items.isEmpty();
    if (m_fitting) fit();
    emit edited();
    emit viewChanged();
    update();
    return true;
}

void Canvas::fit()
{
    QRectF all;
    for (const Item &i : std::as_const(m_page.items)) all |= bounds(i);
    if (all.isEmpty() || size().isEmpty()) return;
    m_zoom = qBound(0.1, qMin((width() - 48) / all.width(), (height() - 48) / all.height()), 1.0);
    m_origin = all.center() - QPointF(width(), height()) / 2 / m_zoom;
    emit viewChanged();
    update();
}
void Canvas::geometryChange(const QRectF &now, const QRectF &before)
{
    QQuickPaintedItem::geometryChange(now, before);
    if (m_fitting) fit(); // opened before the window had laid it out
}
void Canvas::zoomAt(const QPointF &p, qreal factor)
{
    m_fitting = false;
    const QPointF fixed = toPage(p);
    m_zoom = qBound(0.1, m_zoom * factor, 8.0);
    m_origin = fixed - p / m_zoom;
    emit viewChanged();
    update();
}
void Canvas::zoomBy(qreal factor) { zoomAt(QPointF(width(), height()) / 2, factor); }

void Canvas::eraseAt(const QPointF &p)
{
    if (const int n = at(p); n >= 0) { m_page.items.removeAt(n); update(); }
}

void Canvas::press(const QPointF &p)
{
    const QPointF at_ = toPage(p);
    m_last = p;
    m_fitting = false;
    if (m_tool == "hand") { m_doing = Panning; return; }
    if (m_tool == "eraser") { begin(); m_doing = Erasing; eraseAt(at_); return; }
    if (m_tool == "select") {
        const qreal r = 8 / m_zoom; // easier to hit than it looks
        if (m_selected >= 0 && handle().adjusted(-r, -r, r, r).contains(at_)) { begin(); m_doing = Resizing; return; }
        m_selected = at(at_);
        if (m_selected >= 0) begin();
        m_doing = m_selected >= 0 ? Moving : Panning;
        emit edited();
        update();
        return;
    }
    if (!kTypes.contains(m_tool)) return;
    begin();
    m_doing = Drawing;
    Item i{m_tool, {at_}, m_ink, m_nib, {}};
    if (!freehand(i)) i.points << at_;
    m_page.items << i;
    update();
}

void Canvas::move(const QPointF &p)
{
    const QPointF from = toPage(m_last), to = toPage(p), by = to - from;
    if (m_doing == Drawing) {
        Item &i = m_page.items.last();
        if (!freehand(i)) i.points[1] = to;
        else if (QLineF(i.points.last(), to).length() * m_zoom < 1.5) return;
        else i.points << to;
    } else if (m_doing == Moving) {
        m_page.items[m_selected].points.translate(by);
    } else if (m_doing == Resizing) {
        Item &i = m_page.items[m_selected];
        const QRectF box = i.points.boundingRect();
        if (i.type == "text") return; // its size is that of its text; the width button changes it
        const qreal sx = box.width() < 1 ? 1 : qMax(8.0, box.width() + by.x()) / box.width(), sy = box.height() < 1 ? 1 : qMax(8.0, box.height() + by.y()) / box.height();
        for (QPointF &q : i.points) q = {box.x() + (q.x() - box.x()) * sx, box.y() + (q.y() - box.y()) * sy};
    } else if (m_doing == Panning) {
        m_origin -= by;
        emit viewChanged();
    } else if (m_doing == Erasing) {
        const int steps = qBound(1, int(QLineF(m_last, p).length() / 6), 200);
        for (int n = 1; n <= steps; ++n) eraseAt(from + by * n / steps);
    } else return;
    m_last = p;
    update();
}

void Canvas::release()
{
    const auto was = m_doing;
    m_doing = Idle;
    if (was == Idle || was == Panning) return;
    if (was == Resizing && m_page.items[m_selected].type == "note") grow(m_page.items[m_selected]);
    if (was == Drawing) {
        Item &i = m_page.items.last();
        const bool dot = i.points.size() > 1 && QLineF(i.points[0], i.points[1]).length() * m_zoom < 4;
        if (written(i)) {
            const QRectF box = frame(i);
            if (i.type == "note") i.points = {box.topLeft(), dot ? box.topLeft() + QPointF(180, 140) : QPointF(box.left() + qMax(80.0, box.width()), box.top() + qMax(60.0, box.height()))};
            m_asking = int(m_page.items.size()) - 1;
            update();
            emit textWanted({}); // the change ends with setText()
            return;
        }
        if (!freehand(i) && dot) m_page.items.removeLast(); // only a click
    }
    changed();
}

void Canvas::setText(const QString &text)
{
    if (m_asking < 0 || m_asking >= m_page.items.size()) return;
    begin();
    Item &i = m_page.items[m_asking];
    i.text = QString(text).remove('\r');
    while (i.text.endsWith('\n')) i.text.chop(1);
    if (i.text.trimmed().isEmpty() && (i.type == "text" || i.text != text)) { m_page.items.removeAt(m_asking); m_selected = -1; }
    else if (i.text.trimmed().isEmpty() && m_before.items.size() < m_page.items.size()) m_page.items.removeAt(m_asking); // a new note, cancelled
    else grow(i);
    m_asking = -1;
    changed();
}

void Canvas::cancel()
{
    if (m_changing) m_page = m_before;
    m_changing = false;
    m_doing = Idle;
    m_selected = qMin(m_selected, int(m_page.items.size()) - 1);
    update();
}

void Canvas::mousePressEvent(QMouseEvent *e)
{
    if (e->button() == Qt::MiddleButton && m_doing == Idle) { m_last = e->position(); m_doing = Panning; }
    else if (m_doing == Idle) press(e->position());
    e->accept();
}
void Canvas::mouseMoveEvent(QMouseEvent *e) { move(e->position()); }
void Canvas::mouseReleaseEvent(QMouseEvent *) { release(); }
void Canvas::mouseUngrabEvent() { if (m_doing != Idle) release(); }
void Canvas::mouseDoubleClickEvent(QMouseEvent *e)
{
    if (m_tool != "select") { mousePressEvent(e); return; }
    cancel();
    const int n = at(toPage(e->position()));
    if (n < 0 || !written(m_page.items[n])) return;
    m_selected = m_asking = n;
    emit textWanted(m_page.items[n].text);
}

// One finger works like the mouse, two move and zoom the paper.
void Canvas::touchEvent(QTouchEvent *e)
{
    e->accept();
    const auto &points = e->points();
    if (e->type() == QEvent::TouchCancel) { cancel(); m_pinching = false; return; }
    if (points.size() >= 2) {
        if (!m_pinching) { cancel(); m_pinching = true; }
        const QPointF a = points[0].position(), b = points[1].position(), a0 = points[0].lastPosition(), b0 = points[1].lastPosition();
        const qreal was = QLineF(a0, b0).length(), now = QLineF(a, b).length();
        m_origin -= ((a + b) / 2 - (a0 + b0) / 2) / m_zoom;
        zoomAt((a + b) / 2, was > 10 ? now / was : 1);
    } else if (!points.isEmpty() && !m_pinching) {
        const QPointF p = points[0].position();
        if (points[0].state() == QEventPoint::Pressed) {
            const bool again = m_tool == "select" && e->timestamp() - m_tapped < 350 && QLineF(p, m_tapAt).length() < 20;
            m_tapped = e->timestamp();
            m_tapAt = p;
            if (again) {
                if (const int n = at(toPage(p)); n >= 0 && written(m_page.items[n])) { m_selected = m_asking = n; emit textWanted(m_page.items[n].text); return; }
            }
            press(p);
        } else if (points[0].state() == QEventPoint::Updated) move(p);
        else if (points[0].state() == QEventPoint::Released) release();
    }
    if (e->type() == QEvent::TouchEnd) m_pinching = false;
}

void Canvas::wheelEvent(QWheelEvent *e)
{
    const QPointF by = e->pixelDelta().isNull() ? QPointF(e->angleDelta()) / 2 : QPointF(e->pixelDelta());
    if (e->modifiers() & Qt::ControlModifier || (e->pixelDelta().isNull() && !(e->modifiers() & Qt::ShiftModifier) && e->angleDelta().x() == 0))
        zoomAt(e->position(), std::pow(1.0015, e->angleDelta().y()));
    else { m_origin -= by / m_zoom; emit viewChanged(); update(); }
    e->accept();
}
