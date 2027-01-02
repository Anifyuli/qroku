// Markdown as a finished document, for the preview and for paper. Qt reads CommonMark, tables, task lists
// and strikethrough by itself; the rest of what https://markdown.org/ lists is added here.
#pragma once
#include <QColor>
#include <QFont>
#include "diagram.h"
#include <QSet>
#include <QString>
#include <functional>

class QTextDocument;

namespace Markdown {
struct Look {
    QColor ink = "#1a1a1a", dim = "#666666", line = "#999999", code = "#f2f2f2";
    QColor link;                      // none: the document's own
    bool dark = false;
    bool screen = false;              // checkboxes, folded <details> and abbreviations can be tapped
    QSet<int> toggled;                // lines of <details> that were folded or unfolded by hand
    qreal width = 0;                  // room for pictures; 0: leave them alone
    std::function<QString(const QString &)> file; // the file of attachment ":/id", "" if there is none
    std::function<Diagram::Picture(const QString &)> diagram; // of a Mermaid source; none without an address
};
// On the blocks of quotes and callouts, for whoever draws a bar beside them.
enum Property { BarColor = 0x100000 + 100, CalloutTitle, DiagramPicture };
// The Mermaid sources in a note.
QStringList diagrams(const QString &body);
// Links it makes: "qroku-check:<line>", "qroku-fold:<line>", "qroku-abbr:<text>", "#anchor".
void render(QTextDocument &doc, const QString &body, const Look &look);
// Code on its own ground, lines around tables.
void dress(QTextDocument &doc, const Look &look);
// Where the heading or footnote "name" is in a rendered document, or -1.
int anchor(const QTextDocument &doc, const QString &name);
// LaTeX as plain text, as far as that goes: Greek, operators, fractions, roots. ^{} and _{} are left
// between the marks that render() turns into raised and lowered text.
// ponytail: one line of text, no layout. A real typesetter (MicroTeX) if formulas matter.
QString math(const QString &tex);
}
