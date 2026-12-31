// Lists as a word processor has them: items go on, nest and number themselves. In Markdown source,
// and what formatted text needs for the same.
#pragma once
#include <QString>

class QTextDocument;
class QTextListFormat;

namespace Lists {
// Replace length characters at from by text, and select from anchor to cursor.
struct Edit { bool handled = false; int from = 0, length = 0; QString text; int anchor = 0, cursor = 0; };
Edit enter(const QString &markdown, int from, int to);              // not handled: an ordinary new line
Edit indent(const QString &markdown, int from, int to, int by);     // by: 1 or -1, with what is below the items
Edit restart(const QString &markdown, int at);                      // counts from 1 there, or goes on again

// "a. " is no list in Markdown. Such lines become numbers with a sign that dress() turns into letters.
// Lines stay lines. "a." starts a list; "A." only with a "B." after it, as it may be somebody's initial.
QString lettersToNumbers(const QString &markdown);
// Signs become letters; nested numbers show as 1, a, i and nested bullets differ, as in a word processor.
void dress(QTextDocument *doc);

bool ordered(const QTextListFormat &f);
int letters(const QTextListFormat &f); // written as letters in the source: 0, 'a' or 'A'
void setLetters(QTextListFormat &f, int first);
}
