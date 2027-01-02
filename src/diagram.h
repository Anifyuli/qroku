// Mermaid diagrams as pictures, drawn by data/mermaid/mermaid.js in Qt's own JavaScript engine: flowcharts,
// sequences, states, classes, entities and bar or line charts.
#pragma once
#include <QColor>
#include <QSizeF>
#include <QString>
#include <QStringList>

namespace Diagram {
// Draws what has not been drawn yet and remembers it. Takes half a second and 150 MB, which it gives back:
// for a worker thread. Sources that it cannot draw are remembered as such.
void draw(const QStringList &sources);
bool drawn(const QString &source); // or given up

struct Picture { QString url; QSizeF size; }; // url empty: there is none, show the source
// From what is drawn, in these colours.
Picture file(const QString &source, const QColor &ink, const QColor &paper, qreal scale); // a PNG that lasts as long as the program
Picture data(const QString &source, const QColor &ink, const QColor &paper); // an SVG inside its own address
}
