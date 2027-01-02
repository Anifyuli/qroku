// Markdown as formatted text, edited in place, and back. What was not touched keeps its source to the
// letter; what Qt cannot show as formatted text (tables, HTML, maths, footnotes) shows as its source.
#pragma once
#include "diagram.h"
#include "spelling.h"
#include <QColor>
#include <QObject>
#include <QPointer>
#include <QStringList>
#include <QSyntaxHighlighter>
#include <QTextCharFormat>
#include <QVariantList>

class QQuickTextDocument;
class QThread;
class QTextDocument;

class RichText {
public:
    void load(QTextDocument *doc, const QString &markdown, const QString &resourceDir = {});
    QString markdown(const QTextDocument *doc) const;

    // Formatting; "from" and "to" are positions in the document.
    // what: bold, italic, strike, code (without a selection: for what is typed next), heading or h1 to h3, list, numbers, checklist or quote.
    void toggle(QTextDocument *doc, int from, int to, const QString &what);
    static void link(QTextDocument *doc, int from, int to, const QString &url);
    // Enter: leaves an empty list item or a heading, else goes on as before.
    void newLine(QTextDocument *doc, int from, int to);
    // Items one level in (by 1) or out (-1), with what is below them. False outside lists.
    bool indent(QTextDocument *doc, int from, int to, int by);
    // Counts from 1 at that item, or goes on with the list before it again. False if it has no number.
    bool restart(QTextDocument *doc, int at);
    // Markdown typed in front of the cursor ("# ", "- ", "**bold**") becomes the format it stands for.
    // Call it after each insertion of that many characters.
    bool autoformat(QTextDocument *doc, int position, int added = 1);

private:
    struct Chunk { QString source, gap, pristine; }; // gap: the blank lines after it
    QList<Chunk> m_chunks;
    QString m_lead;
    int m_nextAt = -1; // what is typed next at this position gets the format m_next
    QTextCharFormat m_next;
};

// Colours Markdown source while it is typed, and underlines words that are spelled wrong.
class Highlighter : public QSyntaxHighlighter {
public:
    // source: whether the text is Markdown. Formatted text only has its spelling checked.
    Highlighter(QTextDocument *doc, Spelling *spelling, bool source);
    ~Highlighter() override { setDocument(nullptr); } // the base class would do it when m_typed is gone, and the document tells of a change
    QColor accent, dim, code, wrong;
    void cursorAt(int position); // a word that is being typed is not wrong yet
protected:
    void highlightBlock(const QString &text) override;
private:
    void colour(const QString &text, QString &rest); // rest: the text with spaces where no words of the user's are
    Spelling *m_spelling;
    bool m_source;
    int m_typed = -1; // where the last typing ended
};

// The two above for QML.
class Editor : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool colouring READ colouring) // the change of the text that is being told is none of its words or formats
public:
    explicit Editor(const QString &resourceDir, QObject *parent = nullptr) : QObject(parent), m_resourceDir(resourceDir) {}
    ~Editor() override;
    Q_INVOKABLE void load(QQuickTextDocument *doc, const QString &markdown);
    Q_INVOKABLE QString markdown(QQuickTextDocument *doc) const;
    Q_INVOKABLE void toggle(QQuickTextDocument *doc, int from, int to, const QString &what);
    Q_INVOKABLE void link(QQuickTextDocument *doc, int from, int to, const QString &url);
    Q_INVOKABLE void newLine(QQuickTextDocument *doc, int from, int to);
    Q_INVOKABLE bool indent(QQuickTextDocument *doc, int from, int to, int by);
    Q_INVOKABLE bool restart(QQuickTextDocument *doc, int at);
    // The same in Markdown source. what: enter, in, out or restart. {handled, from, length, text, anchor, cursor}
    Q_INVOKABLE QVariantMap listEdit(const QString &markdown, int from, int to, const QString &what) const;
    Q_INVOKABLE bool autoformat(QQuickTextDocument *doc, int position, int added);
    Q_INVOKABLE void highlight(QQuickTextDocument *doc, const QColor &accent, const QColor &dim, const QColor &code);

    // Spelling. Languages of Spelling::available(), {id, name}; none switches it off and unloads everything.
    Q_INVOKABLE QVariantList spellingLanguages() const;
    Q_INVOKABLE QStringList usualSpelling() const { return Spelling::usual(); }
    Q_INVOKABLE void spell(QQuickTextDocument *source, QQuickTextDocument *rich, const QStringList &languages, const QStringList &words, const QColor &wrong);
    Q_INVOKABLE void cursorAt(QQuickTextDocument *doc, int position);
    Q_INVOKABLE QVariantMap misspelt(QQuickTextDocument *doc, int position); // {from, length, word, suggestions}, or empty if the word there is fine
    Q_INVOKABLE void replace(QQuickTextDocument *doc, int from, int length, const QString &text);
    bool colouring() const { return m_colouring; }

    // Fills a read-only text with the finished note. colors: ink, dim, line, code, link. paper: what is behind it.
    Q_INVOKABLE void show(QQuickTextDocument *doc, const QString &markdown, qreal width, bool dark, const QVariantList &colors, const QVariantList &toggled, const QColor &paper = Qt::white);
    // Qt Quick draws no grounds behind paragraphs, so the page does: {y, height, color, bar} for code, quotes and callouts.
    // The lines of the source that stand between these heights: {n, y, height} of each one's first row, however often it wraps.
    Q_INVOKABLE QVariantList lines(QQuickTextDocument *doc, qreal top, qreal bottom) const;
    Q_INVOKABLE int lineOf(QQuickTextDocument *doc, int position) const;
    Q_INVOKABLE QVariantList grounds(QQuickTextDocument *doc) const;
    Q_INVOKABLE int anchor(QQuickTextDocument *doc, const QString &name) const;

signals:
    void diagramsDrawn(); // show() again to see them

private:
    Diagram::Picture diagram(const QString &source, const QColor &ink, const QColor &paper, QStringList &shown);
    QStringList m_diagrams, m_missing; // those shown last, from the last one up, and those to draw
    QThread *m_drawer = nullptr;
    QString m_resourceDir;
    RichText m_rich;
    Highlighter *highlighter(QQuickTextDocument *doc) const;
    QPointer<Highlighter> m_highlighter, m_richHighlighter;
    Spelling m_spelling;
    bool m_colouring = false;
};
