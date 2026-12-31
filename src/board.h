// A whiteboard: endless paper to draw, write and stick notes on. It is kept as an SVG picture that any
// program shows, Joplin included, with the parts it was made of inside, so that it can be edited again.
#pragma once
#include <QColor>
#include <QPainterPath>
#include <QPolygonF>
#include <QQuickPaintedItem>
#include <QUrl>
#include <QtQml/qqmlregistration.h>

namespace Board {
struct Item {
    QString type;    // pen | marker | line | arrow | rect | ellipse | text | note
    QPolygonF points; // two corners or ends for all but pen and marker; what they enclose for text and note
    QColor color;
    qreal width = 3;
    QString text;
    bool operator==(const Item &) const = default;
};
struct Page {
    QString paper = "dots"; // plain | dots | grid
    QList<Item> items;
};
QByteArray toSvg(const Page &page);
// False: not one of our whiteboards, or damaged.
bool fromSvg(const QByteArray &svg, Page &page);
QRectF bounds(const Item &item);
}

class Canvas : public QQuickPaintedItem {
    Q_OBJECT
    QML_NAMED_ELEMENT(BoardCanvas) // QtQuick has a Canvas already
    Q_PROPERTY(QString tool MEMBER m_tool NOTIFY toolChanged) // an Item's type, or select | hand | eraser
    Q_PROPERTY(QColor ink READ ink WRITE setInk NOTIFY toolChanged) // also recolours what is selected
    Q_PROPERTY(qreal nib READ nib WRITE setNib NOTIFY toolChanged)
    Q_PROPERTY(QString paper READ paper WRITE setPaper NOTIFY edited)
    Q_PROPERTY(bool canUndo READ canUndo NOTIFY edited)
    Q_PROPERTY(bool canRedo READ canRedo NOTIFY edited)
    Q_PROPERTY(bool selected READ selected NOTIFY edited)
    Q_PROPERTY(bool dirty READ dirty NOTIFY edited)
    Q_PROPERTY(bool empty READ empty NOTIFY edited)
    Q_PROPERTY(qreal zoom READ zoom NOTIFY viewChanged)
public:
    explicit Canvas(QQuickItem *parent = nullptr);
    QColor ink() const { return m_ink; }
    void setInk(const QColor &c);
    qreal nib() const { return m_nib; }
    void setNib(qreal w);
    QString paper() const { return m_page.paper; }
    void setPaper(const QString &paper);
    bool canUndo() const { return !m_undo.isEmpty(); }
    bool canRedo() const { return !m_redo.isEmpty(); }
    bool selected() const { return m_selected >= 0; }
    bool dirty() const { return m_dirty; }
    bool empty() const { return m_page.items.isEmpty(); }
    qreal zoom() const { return m_zoom; }

    Q_INVOKABLE bool load(const QUrl &svg); // an empty URL: a new one
    Q_INVOKABLE QByteArray svg() const { return Board::toSvg(m_page); }
    Q_INVOKABLE void saved() { m_dirty = false; emit edited(); }
    Q_INVOKABLE void undo();
    Q_INVOKABLE void redo();
    Q_INVOKABLE void removeSelected();
    Q_INVOKABLE void setText(const QString &text); // the answer to textWanted(); empty takes the text away
    Q_INVOKABLE void zoomBy(qreal factor);
    Q_INVOKABLE void fit();
    void paint(QPainter *p) override;

signals:
    void toolChanged();
    void edited();
    void viewChanged();
    void textWanted(const QString &text);

protected:
    void mousePressEvent(QMouseEvent *e) override;
    void mouseMoveEvent(QMouseEvent *e) override;
    void mouseReleaseEvent(QMouseEvent *e) override;
    void mouseDoubleClickEvent(QMouseEvent *e) override;
    void mouseUngrabEvent() override;
    void touchEvent(QTouchEvent *e) override;
    void geometryChange(const QRectF &now, const QRectF &before) override;
    void wheelEvent(QWheelEvent *e) override;

private:
    QPointF toPage(const QPointF &p) const { return p / m_zoom + m_origin; }
    void press(const QPointF &p);
    void move(const QPointF &p);
    void release();
    void cancel();
    void begin(); // before a change: remembers how it was
    void changed();
    void zoomAt(const QPointF &p, qreal factor);
    int at(const QPointF &p) const;
    QRectF handle() const; // to resize what is selected, in page coordinates
    void eraseAt(const QPointF &p);

    Board::Page m_page, m_before;
    QList<Board::Page> m_undo, m_redo;
    QString m_tool = "pen";
    QColor m_ink = "#1e1e1e";
    qreal m_nib = 3, m_zoom = 1;
    QPointF m_origin{-40, -40}, m_last;
    int m_selected = -1, m_asking = -1;
    enum { Idle, Drawing, Moving, Resizing, Panning, Erasing } m_doing = Idle;
    bool m_dirty = false, m_changing = false, m_pinching = false, m_fitting = false; // m_fitting: until the paper is first touched
    quint64 m_tapped = 0; // the last tap, to see a double one
    QPointF m_tapAt;
};
