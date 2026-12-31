// What changed between two texts, line by line and, in lines that were reworded, word by word.
#pragma once
#include <QList>
#include <QString>

namespace Diff {
struct Part { QString text; bool changed; };
// kind: ' ' the same, '-' only before, '+' only after, '@' lines left out here (count of them in before).
struct Line { char kind; int before, after; QList<Part> parts; }; // line numbers from 1; 0: not there
QList<Line> lines(const QString &before, const QString &after, int context = 3);
struct Count { int added = 0, removed = 0; };
Count count(const QString &before, const QString &after);
}
