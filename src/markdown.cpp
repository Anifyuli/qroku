#include "markdown.h"
#include <QRegularExpression>
#include <QStringList>

static const QRegularExpression &checkbox()
{
    static const QRegularExpression re(R"(^(\s*(?:[-*+]|\d+[.)])\s+)\[([ xX])\](?=\s))");
    return re;
}

// Tracks ``` and ~~~ blocks, line by line.
class Fence {
public:
    bool inside(const QString &line) // also true for the fence lines themselves
    {
        static const QRegularExpression re(R"(^ {0,3}(`{3,}|~{3,})(.*)$)");
        const auto m = re.match(line);
        if (!m.hasMatch()) return !m_open.isEmpty();
        const QString mark = m.captured(1);
        if (m_open.isEmpty()) {
            if (mark[0] == '`' && m.captured(2).contains('`')) return false; // inline code
            m_open = mark;
        } else if (mark[0] == m_open[0] && mark.size() >= m_open.size() && m.captured(2).trimmed().isEmpty()) {
            m_open.clear();
        }
        return true;
    }
private:
    QString m_open;
};

// U+FE0E after a box: the plain sign, not the emoji.
QString Markdown::preview(const QString &body)
{
    QStringList lines = body.split('\n');
    Fence fence;
    for (int i = 0; i < lines.size(); ++i) {
        QString &l = lines[i];
        if (fence.inside(l)) continue;
        if (const auto m = checkbox().match(l); m.hasMatch())
            l = m.captured(1) + QStringLiteral("[%1\uFE0E](qroku-check:%2)").arg(m.captured(2) == " " ? u'☐' : u'☑').arg(i) + l.mid(m.capturedEnd());
        if (!l.trimmed().isEmpty()) l += "  "; // a hard line break
    }
    return lines.join('\n');
}

QString Markdown::toggleCheckbox(const QString &body, int line)
{
    QStringList lines = body.split('\n');
    if (line < 0 || line >= lines.size()) return body;
    const auto m = checkbox().match(lines[line]);
    if (!m.hasMatch()) return body;
    lines[line][m.capturedStart(2)] = m.captured(2) == " " ? u'x' : u' ';
    return lines.join('\n');
}

QString Markdown::firstLine(const QString &body)
{
    static const QRegularExpression marks(R"(^\s*(?:#{1,6}\s+|>\s*|(?:[-*+]|\d+[.)])\s+(?:\[[ xX]\]\s+)?)*)");
    for (const auto &line : QStringView(body).split(u'\n')) {
        const QString t = line.toString().remove(marks).trimmed();
        if (!t.isEmpty()) return t.left(120);
    }
    return {};
}
