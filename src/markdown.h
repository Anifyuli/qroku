// Markdown helpers that Qt's own renderer lacks.
#pragma once
#include <QString>

namespace Markdown {
// The body with the checkbox on that line flipped; unchanged if there is none.
QString toggleCheckbox(const QString &body, int line);
// First line with text, without its heading or list marks: stands in for a missing title.
QString firstLine(const QString &body);
// Tracks ``` and ~~~ blocks, line by line.
class Fence {
public:
    bool inside(const QString &line); // also true for the fence lines themselves
    bool open() const { return !m_open.isEmpty(); }
private:
    QString m_open;
};
}
