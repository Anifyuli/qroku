#include "markdown.h"
#include <QRegularExpression>
#include <QStringList>

static const QRegularExpression &checkbox()
{
    static const QRegularExpression re(R"(^(\s*(?:[-*+]|\d+[.)])\s+)\[([ xX])\](?=\s))");
    return re;
}

bool Markdown::Fence::inside(const QString &line)
{
    static const QRegularExpression re(R"(^ {0,3}(`{3,}|~{3,})(.*)$)");
    const auto m = re.match(line);
    if (!m.hasMatch()) return open();
    const QString mark = m.captured(1);
    if (m_open.isEmpty()) {
        if (mark[0] == '`' && m.captured(2).contains('`')) return false; // inline code
        m_open = mark;
    } else if (mark[0] == m_open[0] && mark.size() >= m_open.size() && m.captured(2).trimmed().isEmpty()) {
        m_open.clear();
    }
    return true;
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
    static const QRegularExpression links(R"(!?\[((?:\\.|[^\[\]\\])*)\]\([^()\s]*\))"); // and pictures: only what they are called
    for (const auto &line : QStringView(body).split(u'\n')) {
        const QString t = line.toString().remove(marks).replace(links, "\\1").trimmed();
        if (!t.isEmpty()) return t.left(120);
    }
    return {};
}
