#include "vi.h"
#include <QClipboard>
#include <QGuiApplication>
#include <QQuickTextDocument>
#include <QRegularExpression>
#include <QTextBlock>
#include <QTextCursor>
#include <QTextDocument>

// ponytail: each key copies the text, about a millisecond for 400 KB. Read the blocks when notes get larger.

static int kind(QChar c, bool big) { return c.isSpace() ? 0 : big || c.isLetterOrNumber() || c == '_' || c.isSurrogate() || c.isMark() ? 1 : 2; }

QString Vi::mode() const { return m_mode == Normal ? "normal" : m_mode == Insert ? "insert" : m_mode == Replace ? "replace" : m_mode == Visual ? "visual" : "line"; }
void Vi::reset()
{
    m_mode = Normal;
    m_keys.clear();
    m_marks.clear();
    m_places.clear();
    m_recording = {};
    m_column = -1;
    m_shown = {-1, -1};
    emit told();
}

QVariantMap Vi::key(QQuickTextDocument *doc, int anchor, int cursor, const QString &k, int top, int bottom)
{
    sight(top, bottom);
    Place p{anchor, cursor};
    const bool handled = k.size() == 1 && key(doc->textDocument(), p, k[0]);
    return {{"handled", handled}, {"anchor", p.anchor}, {"cursor", p.cursor}, {"said", m_said}};
}

// ------------------------------------------------------------------ places

int Vi::first(int p) const { return p <= 0 ? 0 : int(m_text.lastIndexOf('\n', p - 1)) + 1; }
int Vi::last(int p) const { const auto n = m_text.indexOf('\n', p); return int(n < 0 ? m_text.size() : n); }
int Vi::ink(int p) const { int i = first(p); while (i < m_text.size() && m_text[i] != '\n' && m_text[i].isSpace()) ++i; return i; }
int Vi::next(int p) const { QTextCursor c(m_doc); c.setPosition(qBound(0, p, int(m_text.size()))); c.movePosition(QTextCursor::NextCharacter); return c.position(); }
int Vi::previous(int p) const { QTextCursor c(m_doc); c.setPosition(qBound(0, p, int(m_text.size()))); c.movePosition(QTextCursor::PreviousCharacter); return c.position(); }
int Vi::down(int p, int lines) const
{
    const auto b = m_doc->findBlock(p);
    return m_doc->findBlockByNumber(qBound(0, b.blockNumber() + lines, m_doc->blockCount() - 1)).position();
}

bool Vi::word(QChar k, int count, int &to) const
{
    const bool big = k.isUpper();
    const int size = int(m_text.size());
    const auto at = [&](int i) { return kind(m_text[i], big); };
    const auto blank = [&](int i) { return m_text[i] == '\n' && (i == 0 || m_text[i - 1] == '\n'); }; // an empty line is a word
    int p = m_at;
    for (; count > 0; --count) {
        if (k.toLower() == 'w') {
            if (p >= size) break;
            const int was = at(p);
            if (was) while (p < size && at(p) == was) ++p;
            else ++p;
            while (p < size && !at(p) && !blank(p)) ++p;
        } else if (k.toLower() == 'e') {
            ++p;
            while (p < size && !at(p)) ++p;
            while (p + 1 < size && at(p + 1) == at(p)) ++p;
            p = qMin(p, qMax(0, size - 1));
        } else if (k.toLower() == 'g') { // ge: back to the end of the word before
            if (p >= size) p = size - 1;
            const int was = p < 0 ? 0 : at(p);
            while (p > 0 && was && at(p) == was) --p;
            if (p > 0 && !was) --p;
            while (p > 0 && !at(p)) --p;
            p = qMax(0, p);
        } else {
            if (p > 0) --p;
            while (p > 0 && !at(p) && !blank(p)) --p;
            while (p > 0 && at(p) && at(p - 1) == at(p)) --p;
        }
    }
    to = p;
    return true;
}

// Small letters find large ones, too. What is sought is text, no pattern.
bool Vi::find(const QString &what, bool back, int count, int &to) const
{
    if (what.isEmpty()) return false;
    const auto cs = what == what.toLower() ? Qt::CaseInsensitive : Qt::CaseSensitive;
    qsizetype p = m_at;
    for (; count > 0; --count) {
        const qsizetype n = back ? (p > 0 ? m_text.lastIndexOf(what, p - 1, cs) : -1) : m_text.indexOf(what, p + 1, cs);
        p = n >= 0 ? n : back ? m_text.lastIndexOf(what, -1, cs) : m_text.indexOf(what, 0, cs); // round the end
        if (p < 0) return false;
    }
    to = int(p);
    return true;
}

bool Vi::object(QChar around, QChar what, Motion &m) const
{
    const int size = int(m_text.size()), begin = first(m_at), end = last(m_at);
    const bool all = around == 'a';
    if (what == 'w' || what == 'W') {
        if (begin == end) return false;
        const auto at = [&](int i) { return kind(m_text[i], what == 'W'); };
        int a = qMin(m_at, end - 1), b = a;
        while (a > begin && at(a - 1) == at(b)) --a;
        const int was = at(b);
        while (b < end && at(b) == was) ++b;
        if (all) { // with the spaces behind it, or else those before it
            const int had = b;
            while (b < end && (was ? !at(b) : at(b) != 0)) ++b;
            if (b == had) while (a > begin && !at(a - 1)) --a;
        }
        m = {b, false, false, a};
        return true;
    }
    if (what == '"' || what == '\'' || what == '`') {
        for (int a = begin; a < end;) { // the pair around the cursor, or the next one
            a = int(m_text.indexOf(what, a));
            const int b = a < 0 || a >= end ? -1 : int(m_text.indexOf(what, a + 1));
            if (b < 0 || b >= end) return false;
            if (b >= m_at) { m = {all ? b + 1 : b, false, false, all ? a : a + 1}; return true; }
            a = b + 1;
        }
        return false;
    }
    if (what == 'p') { // the lines up to the next empty one
        const auto empty = [&](int line) { return m_text.mid(line, last(line) - line).trimmed().isEmpty(); };
        const bool was = empty(begin);
        int a = begin, b = begin;
        while (a > 0 && empty(first(a - 1)) == was) a = first(a - 1);
        const auto on = [&](bool as) { while (last(b) < size && empty(last(b) + 1) == as) b = last(b) + 1; };
        on(was);
        if (all) on(!was);
        m = {b, true, false, a};
        return true;
    }
    if (what == 't') { // the innermost pair of tags around the cursor
        static const QRegularExpression tag("<(/?)([A-Za-z][\\w-]*)[^<>]*?(/?)>");
        QList<QRegularExpressionMatch> open;
        for (auto it = tag.globalMatch(m_text); it.hasNext();) {
            const auto t = it.next();
            if (t.capturedLength(3)) continue;
            if (!t.capturedLength(1)) { open << t; continue; }
            while (!open.isEmpty() && open.last().captured(2) != t.captured(2)) open.removeLast(); // such as <br>
            if (open.isEmpty()) continue;
            const auto start = open.takeLast();
            if (start.capturedStart() > m_at || t.capturedEnd() <= m_at) continue;
            m = all ? Motion{int(t.capturedEnd()), false, false, int(start.capturedStart())} : Motion{int(t.capturedStart()), false, false, int(start.capturedEnd())};
            return true;
        }
        return false;
    }
    static const QString open = "([{<", close = ")]}>";
    const auto k = qMax(QString("([{<").indexOf(what), qMax(close.indexOf(what), what == 'b' ? 0 : what == 'B' ? 2 : -1));
    if (k < 0 || size == 0) return false;
    int a = qMin(m_at, size - 1), depth = 0;
    if (m_text[a] == close[k]) --a; // on the closing one
    for (; a >= 0; --a) {
        if (m_text[a] == close[k]) ++depth;
        else if (m_text[a] == open[k] && depth-- == 0) break;
    }
    if (a < 0) return false;
    int b = a + 1;
    for (depth = 0; b < size; ++b) {
        if (m_text[b] == open[k]) ++depth;
        else if (m_text[b] == close[k] && depth-- == 0) break;
    }
    if (b >= size) return false;
    m = {all ? b + 1 : b, false, false, all ? a : a + 1};
    return true;
}

// Reads a motion from m_keys at this place. op: the operator before it, or nothing.
Vi::Result Vi::motion(int &at, int count, bool counted, QChar op, Motion &m)
{
    if (at >= m_keys.size()) return More;
    const QChar k = m_keys[at++];
    const int begin = first(m_at), end = last(m_at);
    const auto column = [&](int line) { // as far to the right as before
        const int e = last(line);
        return m_column < 0 ? e : qMin(line + m_column, op.isNull() ? qMax(line, e - 1) : e);
    };
    const bool keep = k == 'j' || k == 'k' || k == '\x04' || k == '\x15';
    if (!keep) m_column = -1;
    else if (m_column < 0) m_column = m_at - begin;
    switch (k.unicode()) {
    case 'h': case '\b': m.to = m_at; while (count-- > 0 && m.to > begin) m.to = previous(m.to); return Done;
    case 'l': case ' ': m.to = m_at; while (count-- > 0 && m.to < end) m.to = next(m.to); return Done;
    case 'j': case 'k': {
        const int line = down(m_at, k == 'j' ? count : -count);
        if (line == begin) return Bad; // no further
        m = {column(line), true};
        return Done;
    }
    case '\x04': case '\x15': m = {column(down(m_at, (k == '\x04' ? 1 : -1) * qMax(1, (m_bottom - m_top) / 2))), true}; return Done;
    case '\r': case '+': case '-': m = {ink(down(m_at, k == '-' ? -count : count)), true}; return Done;
    case '0': m.to = begin; return Done;
    case '^': m.to = ink(m_at); return Done;
    case '$': {
        const int line = down(m_at, count - 1);
        m.to = op.isNull() && m_mode == Normal ? qMax(line, last(line) - 1) : last(line);
        return Done;
    }
    case 'G': m = {ink(counted ? down(0, count - 1) : first(int(m_text.size()))), true}; return Done;
    case 'g': {
        if (at >= m_keys.size()) return More;
        const QChar g = m_keys[at++];
        if (g == 'g') { m = {ink(down(0, count - 1)), true}; return Done; }
        if (g == 'e' || g == 'E') { word(g == 'E' ? 'G' : 'g', count, m.to); m.with = op.isNull(); return Done; }
        if (g == '_') {
            const int line = down(m_at, count - 1);
            m.to = last(line);
            while (m.to > line && m_text[m.to - 1].isSpace()) --m.to;
            if (m.to > line) m.to = previous(m.to);
            m.with = true;
            return Done;
        }
        if (g != 'j' && g != 'k') return Bad;
        QTextCursor c(m_doc); // by the rows one sees
        c.setPosition(m_at);
        c.movePosition(g == 'j' ? QTextCursor::Down : QTextCursor::Up, QTextCursor::MoveAnchor, count);
        m.to = c.position();
        return Done;
    }
    case 'w': case 'W':
        if (op == 'c' && m_at < m_text.size() && !m_text[m_at].isSpace()) { // cw leaves the space behind the word
            const bool big = k == 'W';
            m.to = m_at;
            for (; count > 0; --count) {
                while (m.to < m_text.size() && m_text[m.to].isSpace()) ++m.to;
                const int was = m.to < m_text.size() ? kind(m_text[m.to], big) : 0;
                while (m.to < m_text.size() && was && kind(m_text[m.to], big) == was) ++m.to;
            }
            return Done;
        }
        word(k, count, m.to);
        if (!op.isNull()) { // the last word of a line: not the break behind it
            const auto n = m_text.lastIndexOf('\n', m.to - 1);
            if (n >= m_at && QStringView(m_text).mid(n, m.to - n).trimmed().isEmpty()) m.to = qMax(m_at, int(n));
        }
        return Done;
    case 'b': case 'B': word(k, count, m.to); return Done;
    case 'e': case 'E': word(k, count, m.to); m.with = true; return Done;
    case '{': case '}': {
        int line = begin;
        for (; count > 0; --count) {
            const int step = k == '}' ? 1 : -1;
            do { const int was = line; line = down(line, step); if (was == line) break; } while (last(line) != line);
        }
        m.to = k == '}' && last(line) != line ? last(line) : line;
        return Done;
    }
    case 'f': case 't': case 'F': case 'T': case ';': case ',': {
        QString f = QString(k);
        if (k == ';' || k == ',') {
            if (m_found.isEmpty()) return Bad;
            f = m_found;
            if (k == ',') f[0] = f[0].isUpper() ? f[0].toLower() : f[0].toUpper();
        } else {
            if (at >= m_keys.size()) return More;
            if (m_keys[at].isHighSurrogate() && at + 1 >= m_keys.size()) return More;
            f += m_keys[at++];
            if (f[1].isHighSurrogate()) f += m_keys[at++];
            m_found = f;
        }
        const bool back = f[0].isUpper(), till = f[0].toLower() == 't';
        const QString what = f.mid(1);
        qsizetype p = m_at;
        if (till && k == ';' ) p += back ? -1 : 1; // not the same one again
        for (; count > 0; --count) {
            p = back ? (p > begin ? m_text.lastIndexOf(what, p - 1) : -1) : m_text.indexOf(what, p + 1);
            if (p < begin || p >= end) return Bad;
        }
        m.to = int(till ? p + (back ? what.size() : -1) : p);
        m.with = !back;
        return Done;
    }
    case '/': case '?': {
        const auto stop = m_keys.indexOf('\r', at);
        if (stop < 0) return More;
        if (stop > at) m_sought = m_keys.mid(at, stop - at);
        at = int(stop) + 1;
        m_soughtBack = k == '?';
        return find(m_sought, m_soughtBack, count, m.to) ? Done : Bad;
    }
    case 'H': case 'M': case 'L': {
        const int line = k == 'H' ? m_top + count - 1 : k == 'L' ? m_bottom - count + 1 : (m_top + m_bottom) / 2;
        m = {ink(down(0, qBound(m_top, line, qMax(m_top, m_bottom)))), true};
        return Done;
    }
    case '%': { // the other one of the next bracket in this line
        static const QString pairs = "()[]{}";
        int p = m_at;
        while (p < end && !pairs.contains(m_text[p])) ++p;
        if (p >= end) return Bad;
        const auto which = pairs.indexOf(m_text[p]);
        const int step = which % 2 ? -1 : 1;
        int depth = 0;
        for (; p >= 0 && p < m_text.size(); p += step) {
            if (m_text[p] == pairs[which]) ++depth;
            else if (m_text[p] == pairs[which ^ 1] && --depth == 0) { m = {p, false, true}; return Done; }
        }
        return Bad;
    }
    case '`': case '\'': {
        if (at >= m_keys.size()) return More;
        if (!place(m_keys.mid(at++, 1), m.to)) return Bad;
        if (k == '\'') m = {ink(m.to), true};
        return Done;
    }
    case 'n': case 'N': return find(m_sought, m_soughtBack != (k == 'N'), count, m.to) ? Done : Bad;
    case '*': {
        Motion w;
        if (!object('i', 'w', w)) return Bad;
        m_sought = m_text.mid(w.from, w.to - w.from);
        m_soughtBack = false;
        return find(m_sought, false, count, m.to) ? Done : Bad;
    }
    }
    return Bad;
}

// ------------------------------------------------------------------ changes

void Vi::mark()
{
    const int now = m_doc->availableUndoSteps();
    while (!m_marks.isEmpty() && m_marks.last() >= now) m_marks.removeLast();
    m_marks << now;
}
void Vi::change(int from, int to, const QString &text)
{
    QTextCursor c(m_doc);
    c.beginEditBlock(); // or it would be one step with what was typed before
    c.setPosition(from);
    c.setPosition(to, QTextCursor::KeepAnchor);
    c.insertText(text);
    c.endEditBlock();
    c.setPosition(from);
    m_places['.'] = c;
    m_text.replace(from, to - from, text);
}
void Vi::undo(bool again)
{
    const int now = m_doc->availableUndoSteps();
    int at = INT_MAX;
    const auto told = QObject::connect(m_doc, &QTextDocument::contentsChange, m_doc, [&](int p, int, int) { at = qMin(at, p); }); // the cursor goes where it changes
    if (again) {
        int to = INT_MAX;
        for (const int m : std::as_const(m_marks)) if (m > now) { to = m; break; }
        while (m_doc->isRedoAvailable() && m_doc->availableUndoSteps() < to) m_doc->redo();
    } else {
        int to = now - 1;
        for (const int m : std::as_const(m_marks)) if (m < now) to = m;
        while (m_doc->isUndoAvailable() && m_doc->availableUndoSteps() > to) m_doc->undo();
    }
    m_text = m_doc->toPlainText();
    QObject::disconnect(told);
    if (at != INT_MAX) m_at = at;
}

void Vi::insertAt(int position, int count)
{
    m_mode = Insert;
    m_at = m_start = position;
    m_tail = int(m_text.size()) - position;
    m_times = count;
}
void Vi::leaveInsert()
{
    const int end = int(m_text.size()) - m_tail;
    const QString typed = end > m_start ? m_text.mid(m_start, end - m_start) : QString(); // whatever was typed elsewhere meanwhile is not repeated
    if (!m_repeating) m_typed = typed;
    if (m_times > 1 && !typed.isEmpty() && m_at == end) { const QString more = typed.repeated(m_times - 1); change(end, end, more); m_at = end + int(more.size()); }
    m_mode = Normal;
    if (m_at > first(m_at)) m_at = previous(m_at);
}

bool Vi::place(const QString &name, int &at) const
{
    const auto c = m_places.constFind(name == "\'" ? QChar('`') : name[0]);
    if (c == m_places.cend() || c->isNull()) return false;
    at = qMin(c->position(), int(m_text.size()));
    return true;
}

void Vi::store(const QString &text, bool lines, bool yanked)
{
    if (m_name == '_') return;
    if (m_name == '+' || m_name == '*' || (yanked && m_name.isNull())) QGuiApplication::clipboard()->setText(lines ? text + '\n' : text);
    Register r{text, lines};
    if (m_name.isUpper()) { // adds to it
        const Register was = m_registers.value(m_name.toLower());
        r = {was.text + (was.lines || lines ? "\n" : "") + text, was.lines || lines};
        if (was.text.isEmpty()) r = {text, lines};
    }
    if (!m_name.isNull()) m_registers[m_name.toLower()] = r;
    else if (yanked) m_registers['0'] = r;
    m_registers['"'] = r;
}
Vi::Register Vi::fetch() const
{
    if (m_name != '+' && m_name != '*') return m_name == '/' ? Register{m_sought} : m_name == '.' ? Register{m_typed} : m_registers.value(m_name.isNull() ? QChar('"') : m_name.toLower());
    QString text = QGuiApplication::clipboard()->text().replace("\r\n", "\n");
    const bool lines = text.endsWith('\n');
    if (lines) text.chop(1);
    return {text, lines};
}

void Vi::shift(int from, int to, int by)
{
    QStringList lines = m_text.mid(first(from), last(to) - first(from)).split('\n');
    for (QString &l : lines) {
        if (by > 0) { if (!l.isEmpty()) l.prepend(QString(4 * by, ' ')); continue; }
        int gone = 0, wide = 0;
        while (gone < l.size() && wide < -4 * by && (l[gone] == ' ' || l[gone] == '\t')) wide += l[gone++] == '\t' ? 4 : 1;
        l.remove(0, gone);
    }
    change(first(from), last(to), lines.join('\n'));
}

void Vi::operate(QChar op, int from, int to, bool lines)
{
    if (op == '>' || op == '<') { mark(); const int line = first(from); shift(from, to, op == '>' ? 1 : -1); m_at = ink(line); return; }
    if (lines) { from = first(from); to = last(to); }
    QString text = m_text.mid(from, to - from);
    if (op == '~' || op == 'u' || op == 'U') {
        if (op == 'u') text = text.toLower();
        else if (op == 'U') text = text.toUpper();
        else for (QChar &c : text) c = c.isUpper() ? c.toLower() : c.toUpper();
        mark();
        change(from, to, text);
        m_at = from;
        return;
    }
    if (op != 'y' || !text.isEmpty() || lines) store(text, lines, op == 'y');
    if (op == 'y') {
        m_at = lines && m_mode == Normal ? m_at : from;
        return;
    }
    mark();
    if (op == 'c') {
        change(from, to, {});
        insertAt(from);
        return;
    }
    if (lines) { // and one break with them
        if (to < m_text.size()) ++to;
        else if (from > 0) --from;
    }
    change(from, to, {});
    m_at = lines ? ink(qMin(from, int(m_text.size()))) : from;
}

void Vi::put(bool before, int count, bool behind)
{
    const Register r = fetch();
    if (r.text.isEmpty() && !r.lines) return;
    mark();
    if (r.lines) {
        const int at = before ? first(m_at) : last(m_at);
        QString text;
        for (; count > 0; --count) text += before ? r.text + '\n' : '\n' + r.text;
        change(at, at, text);
        m_at = behind ? qMin(int(m_text.size()), at + int(text.size()) + !before) : ink(before ? at : at + 1);
    } else {
        const int at = before || m_at == last(m_at) ? m_at : next(m_at);
        const QString text = r.text.repeated(count);
        change(at, at, text);
        m_at = behind ? at + int(text.size()) : text.contains('\n') ? at : previous(at + int(text.size()));
    }
}

// ------------------------------------------------------------------ inserting and replaying

void Vi::typeIn(QChar k)
{
    const int line = first(m_at);
    if (m_mode == Replace) {
        if (k == '\b' || k == '\x7f') {
            if (m_at <= m_start || m_covered.isEmpty()) return;
            const int from = previous(m_at);
            change(from, m_at, m_covered.takeLast());
            m_at = from;
        } else {
            const int to = k == '\n' || k == '\r' || m_at >= last(m_at) || k.isLowSurrogate() ? m_at : next(m_at);
            if (!k.isLowSurrogate()) m_covered << m_text.mid(m_at, to - m_at);
            change(m_at, to, k == '\r' ? QString('\n') : QString(k));
            ++m_at;
        }
        m_tail = int(m_text.size()) - m_at;
    } else if (k == '\b' || k == '\x7f' || k == '\x17') {
        if (m_at == 0) return;
        int from = previous(m_at);
        if (k == '\x17' && m_at > line) { word('b', 1, from); from = qMax(from, line); }
        change(from, m_at, {});
        m_at = from;
    } else {
        change(m_at, m_at, k == '\r' ? QString('\n') : QString(k));
        ++m_at;
    }
}

Vi::Result Vi::step(QChar k)
{
    if (m_mode == Insert || m_mode == Replace) {
        if (k == '\x1b') leaveInsert(); else typeIn(k);
        return Done;
    }
    Result r = Done;
    if (k == '\x1b') {
        if (m_keys.isEmpty()) m_mode = Normal;
        m_keys.clear();
    } else if (k == '\b' && m_keys.contains(QRegularExpression("[/?:]"))) {
        m_keys.chop(1);
    } else {
        if (m_mode == Normal && m_at > first(m_at) && m_at == last(m_at)) m_at = previous(m_at); // on the last letter, not behind it
        m_keys += k;
        m_name = {};
        r = run();
        if (r != More) m_keys.clear();
    }
    return r;
}

// Stops at the first command that cannot be done, as Vim does: that is how a macro with a large count ends.
Vi::Result Vi::play(const QString &keys)
{
    if (keys.isEmpty() || m_depth > 20) return Bad;
    if (m_depth == 0) m_steps = 0;
    ++m_depth;
    Result r = Done;
    m_keys.clear();
    for (const QChar k : keys) {
        if (++m_steps > 50000) r = Bad; // one that calls itself for ever
        else r = step(k);
        if (r == Bad) break;
    }
    --m_depth;
    m_keys.clear();
    return r == Bad ? Bad : Done;
}

// ------------------------------------------------------------------ commands with a colon

Vi::Result Vi::command(const QString &line)
{
    // ponytail: one range and one command, and text instead of patterns
    static const QRegularExpression form(R"re(\A\s*(%|(?:(\d+|[.$]|'[a-z<>])([+-]\d+)?)(?:\s*,\s*(\d+|[.$]|'[a-z<>])([+-]\d+)?)?)?\s*(.*?)\s*\z)re");
    const auto m = form.match(line);
    bool ok = true;
    const auto address = [&](const QString &what, const QString &more) {
        int p = m_at;
        if (what == "$") p = int(m_text.size());
        else if (what.startsWith('\'')) ok = ok && place(what.mid(1), p);
        else if (what != ".") p = down(0, qMax(1, what.toInt()) - 1);
        return first(more.isEmpty() ? p : down(p, more.toInt()));
    };
    const QString range = m.captured(1), rest = m.captured(6);
    int from = first(m_at), to = from;
    if (range == "%") { from = 0; to = first(int(m_text.size())); }
    else if (!range.isEmpty()) {
        from = to = address(m.captured(2), m.captured(3));
        if (!m.captured(4).isEmpty()) to = address(m.captured(4), m.captured(5));
        if (from > to) std::swap(from, to);
    }
    const auto unknown = [&] { m_said = "unknown " + line; return Bad; };
    if (!ok) return unknown();
    if (rest.isEmpty()) { if (!range.isEmpty()) m_at = ink(to); return Done; }
    if (rest == "d" || rest == "delete") { m_mode = Normal; operate('d', from, to, true); return Done; }
    if (rest == "y" || rest == "yank") { const int was = m_at; operate('y', from, to, true); m_at = was; return Done; }
    if (rest == ">" || rest == "<") { operate(rest[0], from, to, true); return Done; }
    if (range.isEmpty()) {
        if (rest == "w" || rest == "write") { m_said = "write"; return Done; }
        if (QStringList{"q", "quit", "wq", "x", "xit"}.contains(rest)) { m_said = "quit"; return Done; }
        if (QStringList{"h", "help"}.contains(rest)) { m_said = "help"; return Done; }
        if (QString("nohlsearch").startsWith(rest) && rest.size() >= 3) return Done; // nothing is lit
    }
    // s/old/new/flags, g/text/d, g!/text/d and v/text/d, with any sign in place of the slash
    static const QRegularExpression verb("\\A(s|g!|g|v)([^\\w\\s\\\\\"|])");
    const auto v = verb.match(rest);
    if (!v.hasMatch()) return unknown();
    const QChar sign = v.captured(2)[0];
    QStringList part{QString()};
    for (qsizetype i = v.capturedLength(); i < rest.size(); ++i) {
        if (rest[i] == '\\' && i + 1 < rest.size()) {
            const QChar n = rest[++i];
            part.last() += n == sign || n == '\\' ? QString(n) : n == 'n' || n == 'r' ? QString('\n') : n == 't' ? QString('\t') : '\\' + QString(n);
        } else if (rest[i] == sign && part.size() < 3) part << QString();
        else part.last() += rest[i];
    }
    const QString what = part[0].isEmpty() ? m_sought : part[0];
    if (what.isEmpty()) return unknown();
    if (v.captured(1) == "s") {
        const QString with = part.value(1), flags = part.value(2);
        if (flags.contains(QRegularExpression("[^giI]"))) return unknown();
        const auto cs = flags.contains('i') ? Qt::CaseInsensitive : Qt::CaseSensitive;
        const int end = last(to);
        QString out;
        int count = 0, done = from, lastLine = -1;
        for (qsizetype p = from; (p = m_text.indexOf(what, p, cs)) >= 0 && p + what.size() <= end; ) {
            const int in = first(int(p));
            if (!flags.contains('g') && in == lastLine) { p += what.size(); continue; }
            lastLine = in;
            out += QStringView(m_text).mid(done, p - done);
            out += with;
            done = int(p += what.size());
            ++count;
        }
        m_sought = what;
        if (!count) { m_said = "missing " + what; return Bad; }
        mark();
        change(from, done, out);
        m_at = ink(qMin(int(m_text.size()), from + int(out.size())));
        m_said = "replaced " + QString::number(count);
        return Done;
    }
    if (part.value(1) != "d" && part.value(1) != "delete") return unknown();
    if (range.isEmpty()) { from = 0; to = first(int(m_text.size())); }
    const bool without = v.captured(1) != "g";
    QStringList kept, gone;
    int above = 0; // the last one that goes
    for (const QString &l : m_text.mid(from, last(to) - from).split('\n')) {
        if (l.contains(what) == without) { kept << l; continue; }
        gone << l;
        above = int(kept.size());
    }
    m_sought = what;
    if (gone.isEmpty()) { m_said = "missing " + what; return Bad; }
    store(gone.join('\n'), true, false);
    mark();
    int end = last(to);
    if (kept.isEmpty()) { if (end < m_text.size()) ++end; else if (from > 0) --from; }
    change(from, end, kept.join('\n'));
    m_at = ink(down(qMin(from, int(m_text.size())), qMin(above, qMax(0, int(kept.size()) - 1))));
    return Done;
}

// ------------------------------------------------------------------ all others

// Reads m_keys from the start each time: a command that is not complete yet has done nothing.
Vi::Result Vi::run()
{
    int at = 0;
    const auto number = [&](bool &given) {
        int n = 0;
        given = false;
        while (at < m_keys.size() && m_keys[at].unicode() >= (given ? '0' : '1') && m_keys[at].unicode() <= '9') { n = qMin(99999, n * 10 + m_keys[at++].digitValue()); given = true; }
        return given ? n : 1;
    };
    if (m_keys[0] == '"') { // into or out of this register
        if (m_keys.size() < 3) return More;
        m_name = m_keys[1];
        at = 2;
    }
    bool counted = false;
    int count = number(counted);
    if (at >= m_keys.size()) return More;
    const QChar k = m_keys[at];
    const bool visual = m_mode == Visual || m_mode == Line;
    const int size = int(m_text.size());
    const auto changed = [&] { if (!m_repeating) m_again = m_keys; };

    if (visual) {
        int from = qMin(m_at, m_from), to = qMax(m_at, m_from);
        const bool lines = m_mode == Line;
        if (!lines) to = qMin(size, to < last(to) ? next(to) : to + 1);
        // For ".": as much again from the cursor on.
        const auto asMuch = [&](const char *chars, const char *whole) {
            const int rows = int(m_text.mid(from, to - from).count('\n'));
            if (m_repeating) return;
            m_again = lines ? QString::number(rows + 1) + whole : rows ? QString() : QString::number(to - from) + chars;
        };
        switch (k.unicode()) {
        case 'v': case 'V': {
            const Mode want = k == 'v' ? Visual : Line;
            m_mode = m_mode == want ? Normal : want;
            return Done;
        }
        case 'o': std::swap(m_at, m_from); return Done;
        case 'd': case 'x': case 'X': case 'D': asMuch("x", "dd"); operate('d', from, to, lines || k.isUpper()); m_mode = Normal; return Done;
        case 'c': case 's': asMuch("s", "cc"); operate('c', from, to, lines); return Done;
        case 'y': case 'Y': operate('y', from, to, lines || k == 'Y'); m_mode = Normal; return Done;
        case 'p': case 'P': {
            const Register r = fetch();
            if (lines) { from = first(from); to = last(to); }
            const QString gone = m_text.mid(from, to - from);
            mark();
            change(from, to, r.lines && !lines ? '\n' + r.text + '\n' : r.text);
            m_name = {};
            store(gone, lines, false);
            m_at = from;
            m_mode = Normal;
            return Done;
        }
        case '~': case 'u': case 'U': operate(k, from, to, lines); m_mode = Normal; return Done;
        case '>': case '<': {
            if (!lines && to > from && m_text[to - 1] == '\n') --to; // not the line that only its break touches
            if (!m_repeating) m_again = QString::number(int(m_text.mid(from, to - from).count('\n')) + 1) + k + k;
            mark();
            const int line = first(from);
            shift(from, to, k == '>' ? count : -count);
            m_at = ink(line);
            m_mode = Normal;
            return Done;
        }
        case ':': {
            QTextCursor c(m_doc);
            c.setPosition(from);
            m_places['<'] = c;
            c.setPosition(previous(to));
            m_places['>'] = c;
            m_mode = Normal;
            m_keys = ":'<,'>";
            return More;
        }
        case 'J': count = qMax(2, int(m_text.mid(from, to - from).count('\n')) + 1); m_at = from; m_mode = Normal; m_keys = QString::number(count) + 'J'; return run();
        case 'i': case 'a': {
            if (at + 1 >= m_keys.size()) return More;
            Motion m;
            if (!object(k, m_keys[at + 1], m) || (m.to <= m.from && !m.lines)) return Bad;
            m_mode = m.lines ? Line : Visual;
            m_from = m.from;
            m_at = m.lines ? m.to : previous(m.to);
            return Done;
        }
        }
        if (k != 'z') {
            Motion m;
            const Result r = motion(at, count, counted, {}, m);
            if (r == Done) m_at = m.to;
            return r;
        }
    }

    const int begin = first(m_at), end = last(m_at);
    switch (k.unicode()) {
    case 'z': {
        if (at + 1 >= m_keys.size()) return More;
        const QChar where = m_keys[at + 1];
        m_said = where == 't' || where == '\r' ? "top" : where == 'z' || where == '.' ? "middle" : where == 'b' || where == '-' ? "bottom" : "";
        return m_said.isEmpty() ? Bad : Done;
    }
    case 'Z': if (at + 1 >= m_keys.size()) return More; if (m_keys[at + 1] != 'Z') return Bad; m_said = "quit"; return Done;
    case ':': {
        const auto stop = m_keys.indexOf('\r', at);
        return stop < 0 ? More : command(m_keys.mid(at + 1, stop - at - 1));
    }
    case 'm': {
        if (at + 1 >= m_keys.size()) return More;
        if (m_keys[at + 1] < 'a' || m_keys[at + 1] > 'z') return Bad;
        QTextCursor c(m_doc);
        c.setPosition(m_at);
        m_places[m_keys[at + 1]] = c;
        return Done;
    }
    case 'q':
        if (m_depth) return Bad;
        if (!m_recording.isNull()) { m_registers[m_recording] = {m_macro, false}; m_recording = {}; return Done; }
        if (at + 1 >= m_keys.size()) return More;
        if (m_keys[at + 1] < 'a' || m_keys[at + 1] > 'z') return Bad;
        m_recording = m_keys[at + 1];
        m_macro.clear();
        return Done;
    case '@': {
        if (at + 1 >= m_keys.size()) return More;
        const QChar name = m_keys[at + 1] == '@' ? m_played : m_keys[at + 1];
        if (name.isNull()) return Bad;
        m_played = name;
        const QString keys = m_registers.value(name).text;
        Result r = Done;
        while (count-- > 0 && r == Done) r = play(keys);
        return r;
    }
    case 'd': case 'c': case 'y': case '>': case '<': case 'g': {
        ++at;
        QChar op = k;
        if (k == 'g') { // g~, gu and gU; gJ, gp and gP; all others are motions
            if (at >= m_keys.size()) return More;
            op = m_keys[at];
            if (op == 'J') { if (end >= size) return Bad; changed(); mark(); for (count = qMax(1, count - 1); count > 0 && last(m_at) < m_text.size(); --count) { m_at = last(m_at); change(m_at, m_at + 1, {}); } return Done; }
            if (op == 'p' || op == 'P') { changed(); put(op == 'P', count, true); return Done; }
            if (op != '~' && op != 'u' && op != 'U') { --at; break; }
            ++at;
        }
        bool second = false;
        const int more = number(second);
        if (at >= m_keys.size()) return More;
        count = int(qMin(99999ll, qint64(count) * more));
        counted = counted || second;
        int from = m_at, to;
        bool lines = false;
        if (m_keys[at] == op) { // dd
            lines = true;
            to = down(m_at, count - 1);
        } else if (m_keys[at] == 'i' || m_keys[at] == 'a') {
            if (at + 1 >= m_keys.size()) return More;
            Motion m;
            if (!object(m_keys[at], m_keys[at + 1], m)) return Bad;
            from = m.from;
            to = m.to;
            lines = m.lines;
        } else {
            Motion m;
            const Result r = motion(at, count, counted, op, m);
            if (r != Done) return r;
            m_column = -1;
            lines = m.lines;
            from = qMin(m_at, m.to);
            to = qMax(m_at, m.to);
            if (m.with && to < last(to)) to = next(to);
            if (!lines && from == to && op != 'c') return Bad;
        }
        if (op != 'y') changed();
        operate(op, from, to, lines);
        return Done;
    }
    case 'D': changed(); operate('d', m_at, last(down(m_at, count - 1)), false); return Done;
    case 'C': changed(); operate('c', m_at, last(down(m_at, count - 1)), false); return Done;
    case 'Y': operate('y', begin, down(m_at, count - 1), true); return Done;
    case 'S': changed(); operate('c', begin, down(m_at, count - 1), true); return Done;
    case 'x': case 's': case 'X': {
        int from = m_at, to = m_at;
        for (; count > 0; --count) { if (k == 'X' && from > begin) from = previous(from); if (k != 'X' && to < end) to = next(to); }
        if (from == to && k != 's') return Bad;
        changed();
        operate(k == 's' ? 'c' : 'd', from, to, false);
        return Done;
    }
    case 'p': case 'P': changed(); put(k == 'P', count, false); return Done;
    case 'r': {
        if (at + 1 >= m_keys.size() || (m_keys[at + 1].isHighSurrogate() && at + 2 >= m_keys.size())) return More;
        const QString with = m_keys[at + 1] == '\r' ? QString('\n') : m_keys.mid(at + 1);
        int to = m_at;
        for (int i = 0; i < count; ++i) { if (to >= end) return Bad; to = next(to); }
        changed();
        mark();
        change(m_at, to, with == "\n" ? with : with.repeated(count));
        m_at = with == "\n" ? m_at + 1 : m_at + int(with.size()) * (count - 1);
        return Done;
    }
    case '~': {
        int to = m_at;
        while (count-- > 0 && to < end) to = next(to);
        if (to == m_at) return Bad;
        changed();
        operate('~', m_at, to, false);
        m_at = to;
        return Done;
    }
    case 'J': {
        if (end >= size) return Bad;
        changed();
        mark();
        for (count = qMax(1, count - 1); count > 0 && last(m_at) < size; --count) {
            const int from = last(m_at);
            int to = from + 1;
            while (to < m_text.size() && m_text[to] != '\n' && m_text[to].isSpace()) ++to;
            const bool gap = from > first(from) && !m_text[from - 1].isSpace() && to < m_text.size() && m_text[to] != '\n';
            change(from, to, gap ? " " : "");
            m_at = from;
        }
        return Done;
    }
    case 'i': changed(); mark(); insertAt(m_at, count); return Done;
    case 'a': changed(); mark(); insertAt(m_at < end ? next(m_at) : m_at, count); return Done;
    case 'I': changed(); mark(); insertAt(ink(m_at), count); return Done;
    case 'A': changed(); mark(); insertAt(end, count); return Done;
    case 'o': changed(); mark(); change(end, end, "\n"); insertAt(end + 1); return Done;
    case 'O': changed(); mark(); change(begin, begin, "\n"); insertAt(begin); return Done;
    case 'R': changed(); mark(); insertAt(m_at, count); m_mode = Replace; m_covered.clear(); return Done;
    case 'v': m_mode = Visual; m_from = m_at; return Done;
    case 'V': m_mode = Line; m_from = m_at; return Done;
    case 'u': while (count-- > 0) undo(false); return Done;
    case '\x12': while (count-- > 0) undo(true); return Done;
    case '.': {
        if (m_again.isEmpty()) return Bad;
        m_repeating = true;
        const int mine = counted ? count : 1;
        for (int i = 0; i < mine; ++i) {
            m_keys = m_again;
            m_name = {};
            run();
            if (m_mode != Insert && m_mode != Replace) continue;
            for (const QChar c : std::as_const(m_typed)) typeIn(c);
            leaveInsert();
        }
        m_repeating = false;
        return Done;
    }
    }
    Motion m;
    const int was = m_at;
    const Result r = motion(at, count, counted, {}, m);
    if (r != Done) return r;
    m_at = m.to;
    if (QString("G/?nN*%{}HML`\'").contains(k) || m_keys.endsWith("gg")) { // `` leads back
        QTextCursor c(m_doc);
        c.setPosition(was);
        m_places['`'] = c;
    }
    return Done;
}

bool Vi::key(QTextDocument *doc, Place &place, QChar k)
{
    if (m_mode == Insert && k != '\x1b' && k != '\x7f' && k != '\x17' && k != '\n') return false; // the editor does what it always does
    m_said.clear();
    m_doc = doc;
    m_text = doc->toPlainText();
    const int size = int(m_text.size());
    const bool visual = m_mode == Visual || m_mode == Line;
    if (m_mode == Replace && place.cursor != m_shown.cursor) { m_covered.clear(); m_start = place.cursor; m_tail = size - m_start; } // moved meanwhile
    if (!visual || place.anchor != m_shown.anchor || place.cursor != m_shown.cursor) { // or the mouse has been there
        m_at = qBound(0, place.cursor, size);
        if (place.anchor != place.cursor && m_mode != Insert && m_mode != Replace) {
            m_mode = Visual;
            m_from = place.anchor < place.cursor ? place.anchor : previous(place.anchor);
            if (place.cursor > place.anchor) m_at = previous(m_at);
        } else if (visual) m_mode = Normal;
    }
    const bool typing = m_mode == Insert || m_mode == Replace, recorded = !m_recording.isNull();
    step(k);
    if (recorded && !m_recording.isNull()) { // what was typed is taken as it ended up
        if (!typing) m_macro += k;
        else if (k == '\x1b') m_macro += m_typed + k;
    }
    m_at = qBound(0, m_at, int(m_text.size()));
    if (m_mode == Normal && m_at > first(m_at) && m_at == last(m_at)) m_at = previous(m_at);
    place = {m_at, m_at};
    if (m_mode == Visual || m_mode == Line) {
        int from = qMin(m_at, m_from), to = qMax(m_at, m_from);
        if (m_mode == Line) { from = first(from); to = last(to); }
        else to = qMin(int(m_text.size()), to < last(to) ? next(to) : to + 1);
        place = m_at < m_from ? Place{to, from} : Place{from, to};
    }
    m_shown = place;
    emit told();
    return true;
}
