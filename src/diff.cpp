#include "diff.h"
#include <QStringList>
#include <QTextBoundaryFinder>
#include <algorithm>

namespace Diff {
namespace {
struct Step { char kind; int a, b; }; // indexes into before and after

// Myers' algorithm: the fewest additions and removals.
QList<Step> steps(const QStringList &a, const QStringList &b)
{
    int head = 0, tail = 0;
    const int n = int(a.size()), m = int(b.size()), least = qMin(n, m);
    while (head < least && a[head] == b[head]) ++head;
    while (tail < least - head && a[n - 1 - tail] == b[m - 1 - tail]) ++tail;
    const int N = n - head - tail, M = m - head - tail;
    QList<Step> middle;
    // ponytail: memory grows with the square of the changes; beyond this many it is "all replaced"
    constexpr int kMost = 1500;
    const int most = qMin(N + M, kMost), zero = most + 1;
    QList<int> reach(2 * most + 3, 0);
    QList<QList<int>> trail;
    int found = -1;
    for (int d = 0; d <= most && found < 0; ++d) {
        trail << reach.mid(zero - d - 1, 2 * d + 3);
        for (int k = -d; k <= d; k += 2) {
            int x = k == -d || (k != d && reach[zero + k - 1] < reach[zero + k + 1]) ? reach[zero + k + 1] : reach[zero + k - 1] + 1;
            while (x < N && x - k < M && a[head + x] == b[head + x - k]) ++x;
            reach[zero + k] = x;
            if (x >= N && x - k >= M) { found = d; break; }
        }
    }
    if (found < 0) {
        for (int i = 0; i < N; ++i) middle << Step{'-', head + i, -1};
        for (int i = 0; i < M; ++i) middle << Step{'+', -1, head + i};
    } else {
        int x = N, y = M;
        for (int d = found; d >= 0; --d) {
            const auto &was = trail[d];
            const auto at = [&](int k) { return was[k + d + 1]; };
            const int k = x - y;
            const int from = k == -d || (k != d && at(k - 1) < at(k + 1)) ? k + 1 : k - 1;
            const int px = d ? at(from) : 0, py = d ? px - from : 0;
            while (x > px && y > py && x > 0 && y > 0) { --x; --y; middle << Step{' ', head + x, head + y}; }
            if (!d) break;
            if (x == px) middle << Step{'+', -1, head + --y};
            else middle << Step{'-', head + --x, -1};
        }
        std::reverse(middle.begin(), middle.end());
    }
    QList<Step> out;
    for (int i = 0; i < head; ++i) out << Step{' ', i, i};
    out << middle;
    for (int i = tail; i > 0; --i) out << Step{' ', n - i, m - i};
    return out;
}

QStringList words(const QString &line)
{
    QStringList out;
    QTextBoundaryFinder f(QTextBoundaryFinder::Word, line); // knows where words are in Japanese, too
    for (qsizetype from = 0, to = f.toNextBoundary(); to > from; from = to, to = f.toNextBoundary()) out << line.mid(from, to - from);
    return out;
}

void compareWords(Line &before, Line &after)
{
    const QString was = before.parts[0].text, now = after.parts[0].text;
    const QStringList a = words(was), b = words(now);
    const auto all = steps(a, b);
    qsizetype same = 0;
    for (const Step &s : all) if (s.kind == ' ' && !a[s.a].trimmed().isEmpty()) same += a[s.a].size();
    if (same * 3 < qMax(was.size(), now.size())) return; // another line, not a reworded one
    before.parts.clear();
    after.parts.clear();
    const auto add = [](QList<Part> &to, const QString &text, bool changed) {
        if (!to.isEmpty() && to.last().changed == changed) to.last().text += text;
        else to << Part{text, changed};
    };
    for (const Step &s : all) {
        if (s.kind != '+') add(before.parts, a[s.a], s.kind == '-');
        if (s.kind != '-') add(after.parts, b[s.b], s.kind == '+');
    }
}

QStringList split(const QString &text) { return text.isEmpty() ? QStringList() : text.split('\n'); }
}

QList<Line> lines(const QString &before, const QString &after, int context)
{
    const QStringList a = split(before), b = split(after);
    QList<Line> all;
    for (const Step &s : steps(a, b)) all << Line{s.kind, s.a + 1, s.b + 1, {{s.kind == '+' ? b[s.b] : a[s.a], false}}};
    // Within a run of changes the removed come first, and the nth removed is compared with the nth added.
    for (qsizetype i = 0; i < all.size();) {
        if (all[i].kind == ' ') { ++i; continue; }
        qsizetype end = i;
        while (end < all.size() && all[end].kind != ' ') ++end;
        std::stable_partition(all.begin() + i, all.begin() + end, [](const Line &l) { return l.kind == '-'; });
        const auto added = std::find_if(all.begin() + i, all.begin() + end, [](const Line &l) { return l.kind == '+'; }) - all.begin();
        for (qsizetype k = 0; i + k < added && added + k < end; ++k) compareWords(all[i + k], all[added + k]);
        i = end;
    }
    QList<bool> near(all.size(), false);
    for (qsizetype i = 0; i < all.size(); ++i)
        if (all[i].kind != ' ') for (qsizetype j = qMax<qsizetype>(0, i - context); j <= qMin(all.size() - 1, i + context); ++j) near[j] = true;
    QList<Line> out;
    for (qsizetype i = 0; i < all.size(); ++i) {
        if (near[i]) out << all[i];
        else if (!out.isEmpty() && out.last().kind == '@') ++out.last().before;
        else out << Line{'@', 1, 0, {}};
    }
    if (out.size() == 1 && out[0].kind == '@') out.clear(); // nothing changed
    return out;
}

Count count(const QString &before, const QString &after)
{
    Count c;
    for (const Step &s : steps(split(before), split(after))) { c.added += s.kind == '+'; c.removed += s.kind == '-'; }
    return c;
}
}
