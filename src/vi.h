// Vi's keys for the Markdown editor: normal, insert, visual and line mode.
#pragma once
#include <QObject>
#include <QVariantMap>

class QQuickTextDocument;
class QTextDocument;

class Vi : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString mode READ mode NOTIFY told) // normal, insert, visual or line
    Q_PROPERTY(QString pending READ pending NOTIFY told) // what has been typed of a command, such as 2d or /word
public:
    using QObject::QObject;
    struct Place { int anchor, cursor; }; // the selection is between them
    QString mode() const;
    QString pending() const { return m_keys; }
    // One key: a character, \r, \b, \x1b for Escape, or \x12, \x04 and \x15 for Ctrl+R, D and U. False: not a matter of Vi's.
    bool key(QTextDocument *doc, Place &place, QChar key);
    Q_INVOKABLE QVariantMap key(QQuickTextDocument *doc, int anchor, int cursor, const QString &key, int linesInSight); // {handled, anchor, cursor}
    Q_INVOKABLE void reset(); // another note
signals:
    void told();

private:
    enum Mode { Normal, Insert, Visual, Line };
    enum Result { More, Bad, Done }; // of reading the keys so far
    struct Motion { int to = -1; bool lines = false, with = false; int from = -1; }; // with: the character there, too. from: of a text object
    Result run();
    Result motion(int &at, int count, bool counted, QChar op, Motion &m);
    bool object(QChar around, QChar what, Motion &m) const;
    bool find(const QString &what, bool back, int count, int &to) const;
    bool word(QChar key, int count, int &to) const;
    void operate(QChar op, int from, int to, bool lines);
    void put(bool before, int count);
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
    int m_page = 20;
    QString m_register;
    bool m_registerLines = false;
    QString m_sought, m_found; // last of / and ?, last of f, t, F and T with its letter
    bool m_soughtBack = false;
    QString m_again, m_typed; // what "." does: keys, and the text typed then
    int m_start = 0, m_tail = 0, m_times = 1; // the insertion: where it began, how much text was behind it
    bool m_repeating = false;
    QList<int> m_marks; // how many steps could be undone before each change
};
