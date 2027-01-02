// Vi's keys for the Markdown editor, as far as they make sense for a single note: https://vim.rtorr.com
#pragma once
#include <QHash>
#include <QObject>
#include <QTextCursor>
#include <QVariantMap>

class QQuickTextDocument;
class QTextDocument;

class Vi : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString mode READ mode NOTIFY told) // normal, insert, replace, visual or line
    Q_PROPERTY(QString pending READ pending NOTIFY told) // what has been typed of a command, such as 2d or /word
    Q_PROPERTY(QString recording READ recording NOTIFY told) // the macro's letter
public:
    using QObject::QObject;
    struct Place { int anchor, cursor; }; // the selection is between them
    QString mode() const;
    QString pending() const { return m_keys; }
    QString recording() const { return m_recording.isNull() ? QString() : QString(m_recording); }
    QString said() const { return m_said; }
    void sight(int top, int bottom) { m_top = top; m_bottom = bottom; } // the lines one sees, from 0
    // One key: a character, \r, \b, \x1b for Escape, or \x12, \x04 and \x15 for Ctrl+R, D and U.
    // While inserting also \x7f, \x17 and \n for Ctrl+H, W and J. False: not a matter of Vi's.
    bool key(QTextDocument *doc, Place &place, QChar key);
    // {handled, anchor, cursor, said}. said, if the window has to do something: top, middle or bottom (the cursor goes there),
    // write, quit, help, replaced <number>, missing <text>, unknown <command>
    Q_INVOKABLE QVariantMap key(QQuickTextDocument *doc, int anchor, int cursor, const QString &key, int top, int bottom);
    Q_INVOKABLE void reset(); // another note
signals:
    void told();

private:
    enum Mode { Normal, Insert, Replace, Visual, Line };
    struct Register { QString text; bool lines = false; };
    enum Result { More, Bad, Done }; // of reading the keys so far
    struct Motion { int to = -1; bool lines = false, with = false; int from = -1; }; // with: the character there, too. from: of a text object
    Result run();
    Result step(QChar key); // in normal and visual mode
    Result play(const QString &keys);
    Result command(const QString &line);
    bool place(const QString &name, int &at) const; // of a mark
    void typeIn(QChar key); // what the editor does by itself while nobody replays anything
    Result motion(int &at, int count, bool counted, QChar op, Motion &m);
    bool object(QChar around, QChar what, Motion &m) const;
    bool find(const QString &what, bool back, int count, int &to) const;
    bool word(QChar key, int count, int &to) const;
    void operate(QChar op, int from, int to, bool lines);
    void put(bool before, int count, bool behind);
    void store(const QString &text, bool lines, bool yanked);
    Register fetch() const;
    void shift(int from, int to, int by);
    void insertAt(int position, int count = 1);
    void leaveInsert();
    void change(int from, int to, const QString &text); // and nothing else changes the text
    void mark();
    void undo(bool again);
    int first(int position) const, last(int position) const; // of its line: where it starts and where its break is
    int ink(int position) const; // its line's first letter
    int next(int position) const, previous(int position) const; // whole characters
    int down(int position, int lines) const;

    QTextDocument *m_doc = nullptr; // while a key is being handled
    QString m_text;
    Mode m_mode = Normal;
    QString m_keys;
    int m_at = 0, m_from = 0; // the cursor, and where the visual modes began
    Place m_shown{-1, -1};
    int m_column = -1; // that j and k would like to be in
    int m_top = 0, m_bottom = 20;
    QHash<QChar, Register> m_registers; // " is the one without a name
    QChar m_name; // of the register for this command
    QHash<QChar, QTextCursor> m_places; // marks; they move along with the text
    QChar m_recording, m_played;
    QString m_macro;
    int m_steps = 0, m_depth = 0; // of a macro that is running
    QStringList m_covered; // what replace mode has written over, for Backspace
    QString m_said;
    QString m_sought, m_found; // last of / and ?, last of f, t, F and T with its letter
    bool m_soughtBack = false;
    QString m_again, m_typed; // what "." does: keys, and the text typed then
    int m_start = 0, m_tail = 0, m_times = 1; // the insertion: where it began, how much text was behind it
    bool m_repeating = false;
    QList<int> m_marks; // how many steps could be undone before each change
};
