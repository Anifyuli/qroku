#include "clipper.h"
#include "foreign.h"
#include "http.h"
#include "store.h"
#include <QBuffer>
#include <QCryptographicHash>
#include <QFile>
#include <QImage>
#include <QImageReader>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkReply>
#include <QPointer>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QTcpSocket>
#include <QTimer>
#include <QUrlQuery>

namespace {
constexpr qsizetype kHead = 32 * 1024, kBody = 100 * 1024 * 1024, kPicture = 50 * 1024 * 1024;
constexpr int kPictures = 300, kWait = 40000; // how many of a page's pictures, and for how long in all, in ms

QString randomText() // 256 bits
{
    QByteArray bytes(32, 0);
    QRandomGenerator::system()->generate(reinterpret_cast<quint32 *>(bytes.data()), reinterpret_cast<quint32 *>(bytes.data() + bytes.size()));
    return QString::fromLatin1(bytes.toHex());
}

void reply(QTcpSocket *socket, const QByteArray &origin, int status, const QByteArray &body, const char *type = "application/json")
{
    QByteArray head = "HTTP/1.1 " + QByteArray::number(status) + (status == 200 ? " OK" : " Error") + "\r\nContent-Type: " + type + "; charset=utf-8\r\nContent-Length: " + QByteArray::number(body.size())
                      + "\r\nCache-Control: no-store\r\nX-Content-Type-Options: nosniff\r\nVary: Origin\r\nConnection: close\r\n";
    if (!origin.isEmpty())
        head += "Access-Control-Allow-Origin: " + origin + "\r\nAccess-Control-Allow-Methods: GET, POST, OPTIONS\r\nAccess-Control-Allow-Headers: content-type, accept\r\nAccess-Control-Allow-Private-Network: true\r\n";
    socket->write(head + "\r\n" + body);
    socket->disconnectFromHost();
}
void reply(QTcpSocket *socket, const QByteArray &origin, const QJsonObject &o, int status = 200) { reply(socket, origin, status, QJsonDocument(o).toJson(QJsonDocument::Compact)); }
void refuse(QTcpSocket *socket, const QByteArray &origin, int status, const QString &why) { reply(socket, origin, {{"error", why}}, status); }
}

struct Clipper::Request {
    QByteArray in, method, origin; // in: the body, once the head is read
    QString path;
    QUrlQuery query;
    qsizetype length = -1; // of the body; -1: the head is not complete
    bool done = false;
};

struct Clipper::Clip {
    struct Picture { QString alt, url, id; int width = 0; bool drop = false; }; // width: on the page
    QPointer<QTcpSocket> socket; // the browser may not wait
    QByteArray origin;
    QString title, body, folder, source, mark;
    QStringList tags;
    QList<Picture> pictures;
    QHash<QString, QNetworkReply *> replies; // by address: a page may show one several times
    int open = 0;
    bool over = false;
};

Clipper::Clipper(Store &store, const QString &secret, QObject *parent) : QObject(parent), m_store(store), m_secret(secret), m_token(Http::loadSecret(secret)["token"].toString())
{
    connect(&m_server, &QTcpServer::newConnection, this, [this] { while (auto *s = m_server.nextPendingConnection()) serve(s); });
}

void Clipper::setOn(bool on)
{
    if (on == m_on) return;
    m_on = on;
    m_server.close();
    for (quint16 p = kPort; on && p < kPort + kPorts && !m_server.isListening(); ++p) m_server.listen(QHostAddress::LocalHost, p);
    emit changed();
}

void Clipper::answer(bool allow)
{
    if (m_ask.isEmpty()) return;
    m_answer = allow ? Accepted : Rejected;
    if (allow && m_token.isEmpty()) {
        m_token = randomText();
        Http::saveSecret(m_secret, {{"token", m_token}});
    }
    emit changed();
}

void Clipper::forget()
{
    m_token.clear();
    m_ask.clear();
    QFile::remove(m_secret);
    emit changed();
}

void Clipper::serve(QTcpSocket *socket)
{
    connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
    if (m_server.findChildren<QTcpSocket *>().size() > 64) { socket->abort(); return; }
    const auto r = std::make_shared<Request>();
    QTimer::singleShot(60000, socket, [socket, r] { if (!r->done) socket->abort(); });
    connect(socket, &QTcpSocket::readyRead, this, [this, socket, r] { read(socket, *r); });
    if (socket->bytesAvailable()) read(socket, *r);
}

void Clipper::read(QTcpSocket *socket, Request &r)
{
    if (r.done) { socket->readAll(); return; }
    r.in += socket->readAll();
    if (r.length < 0) {
        const qsizetype end = r.in.indexOf("\r\n\r\n");
        if (end < 0 ? r.in.size() > kHead : end > kHead) { socket->abort(); return; }
        if (end < 0) return;
        const auto lines = r.in.left(end).split('\n');
        r.in.remove(0, end + 4);
        QHash<QByteArray, QByteArray> head;
        for (const QByteArray &l : lines.mid(1)) head.insert(l.left(l.indexOf(':')).trimmed().toLower(), l.mid(l.indexOf(':') + 1).trimmed());
        const auto first = lines[0].split(' ');
        r.method = first[0];
        const QByteArray target = first.value(1);
        r.path = QUrl::fromPercentEncoding(target.split('?')[0]);
        while (r.path.startsWith('/')) r.path.remove(0, 1);
        if (target.contains('?')) r.query = QUrlQuery(QString::fromLatin1(target.mid(target.indexOf('?') + 1)));
        r.length = qMax(0LL, head.value("content-length").toLongLong());
        const auto stop = [&](int status, const QString &why) { r.done = true; refuse(socket, r.origin, status, why); };

        // A page can send requests here, and with a name that leads to this computer even read the answers.
        // Its requests carry its own origin, or that name as the host.
        static const QRegularExpression here("^(?:127\\.0\\.0\\.1|localhost)(?::\\d+)?$"), extension("^[a-z-]+-extension://[A-Za-z0-9._-]+$");
        if (!here.match(QString::fromLatin1(head.value("host"))).hasMatch()) return stop(403, "Not for other computers");
        if (head.contains("origin") && !extension.match(QString::fromLatin1(head["origin"])).hasMatch()) return stop(403, "Not for web pages");
        r.origin = head.value("origin");
        if (r.method == "OPTIONS") { r.done = true; reply(socket, r.origin, 200, {}, "text/plain"); return; }
        const bool open = r.path == "ping" || r.path == "auth" || r.path == "auth/check";
        if (!open && (m_token.isEmpty() || r.query.queryItemValue("token", QUrl::FullyDecoded) != m_token)) return stop(403, "Invalid \"token\" parameter");
        if (r.length > (open ? 1024 : kBody)) return stop(413, "Too large");
    }
    if (r.in.size() < r.length) return;
    r.done = true;
    r.in.truncate(r.length);
    route(socket, r);
}

void Clipper::route(QTcpSocket *socket, const Request &r)
{
    const auto field = [&](const char *key) { return r.query.queryItemValue(key, QUrl::FullyDecoded); };
    const bool get = r.method == "GET", post = r.method == "POST";
    if (get && r.path == "ping") reply(socket, r.origin, 200, "JoplinClipperServer", "text/plain"); // what the extension looks for
    else if (post && r.path == "auth") {
        const bool again = m_answer == Waiting && !m_ask.isEmpty() && !m_askUntil.hasExpired(); // it is being asked already
        m_ask = randomText();
        m_answer = Waiting;
        m_askUntil.setRemainingTime(5 * 60 * 1000); // as long as the extension keeps it
        reply(socket, r.origin, {{"auth_token", m_ask}});
        if (!again) emit asked();
    } else if (get && r.path == "auth/check") {
        if (!r.query.hasQueryItem("auth_token")) { reply(socket, r.origin, {{"valid", !m_token.isEmpty() && field("token") == m_token}}); return; }
        if (m_ask.isEmpty() || m_askUntil.hasExpired() || field("auth_token") != m_ask) { refuse(socket, r.origin, 400, "Invalid auth token"); return; }
        if (m_answer == Accepted) { reply(socket, r.origin, {{"status", "accepted"}, {"token", m_token}}); m_ask.clear(); }
        else reply(socket, r.origin, {{"status", m_answer == Rejected ? "rejected" : "waiting"}});
    } else if (get && r.path == "folders") {
        const QVariantList all = m_store.folders(); // depth first
        qsizetype at = 0;
        const std::function<QJsonArray(int)> level = [&](int depth) {
            QJsonArray out;
            while (at < all.size() && all[at].toMap()["depth"].toInt() == depth) {
                const auto f = all[at++].toMap();
                QJsonObject o{{"id", f["id"].toString()}, {"title", f["title"].toString()}};
                if (const auto in = level(depth + 1); !in.isEmpty()) o["children"] = in;
                out << o;
            }
            return out;
        };
        reply(socket, r.origin, 200, QJsonDocument(level(0)).toJson(QJsonDocument::Compact));
    } else if (get && r.path == "tags") {
        QJsonArray items;
        for (const auto &t : m_store.tags()) items << QJsonObject{{"id", t.toMap()["id"].toString()}, {"title", t.toMap()["title"].toString()}};
        reply(socket, r.origin, {{"items", items}, {"has_more", false}});
    } else if (post && r.path == "notes") {
        if (const QString nonce = field("nounce"); !nonce.isEmpty()) { // the extension's spelling
            const QByteArray hash = QCryptographicHash::hash(r.in, QCryptographicHash::Sha256);
            if (m_nonces.value(nonce) == hash) { refuse(socket, r.origin, 400, "Duplicate Nounce"); return; } // it knows this answer, and takes it as done
            if (m_nonces.size() > 1000) m_nonces.clear();
            m_nonces.insert(nonce, hash);
        }
        socket->setProperty("origin", r.origin);
        clip(socket, r.in);
    } else refuse(socket, r.origin, 404, "Not Found");
}

// ponytail: always Markdown. "Clip complete page (HTML)" would need notes in HTML, which Qroku does not edit.
void Clipper::clip(QTcpSocket *socket, const QByteArray &body)
{
    const auto c = std::make_shared<Clip>();
    c->socket = socket;
    c->origin = socket->property("origin").toByteArray();
    const QJsonObject o = QJsonDocument::fromJson(body).object();
    if (o.isEmpty()) { refuse(socket, c->origin, 400, "Not a note"); return; }
    c->title = o["title"].toString().simplified().left(1000);
    c->tags = o["tags"].toString().split(',', Qt::SkipEmptyParts);
    c->folder = o["parent_id"].toString();
    const auto web = [](const QUrl &u) { return u.scheme() == "http" || u.scheme() == "https"; };
    if (const QUrl u(o["source_url"].toString()); web(u)) c->source = u.toString(QUrl::FullyEncoded);

    c->mark = "qroku" + randomText().left(24) + 'x'; // stands for a picture until they are all here
    const QUrl base(c->source.isEmpty() ? o["base_url"].toString() + '/' : c->source); // base_url is the page's folder
    c->body = o["body_html"].toString().isEmpty() ? o["body"].toString() : Joplin::htmlToMarkdown(o["body_html"].toString(), [&](const QString &tag, const QHash<QString, QString> &a) {
        if (tag != "img" || a.value("src").isEmpty()) return QString();
        const QString src = a.value("src");
        const QString url = src.startsWith("data:", Qt::CaseInsensitive) ? src : QUrl(src).isRelative() ? base.resolved(QUrl(src)).toString(QUrl::FullyEncoded) : QUrl(src).toString(QUrl::FullyEncoded);
        static const QRegularExpression odd("[\\[\\]\\\\\\s]+");
        c->pictures << Clip::Picture{QString(a.value("alt")).replace(odd, " ").trimmed(), url, {}, a.value("width").toInt(), false};
        return c->mark + QString::number(c->pictures.size() - 1) + ';';
    }, nullptr, base);

    if (const QString shot = o["image_data_url"].toString(); shot.startsWith("data:image/")) { // a part of the screen
        const QJsonObject rect = o["crop_rect"].toObject();
        QImage image = QImage::fromData(QByteArray::fromBase64(shot.mid(shot.indexOf(',') + 1).toLatin1()));
        if (!rect.isEmpty()) image = image.copy(QRectF(rect["x"].toDouble(), rect["y"].toDouble(), rect["width"].toDouble(), rect["height"].toDouble()).toAlignedRect() & image.rect());
        QByteArray data;
        QBuffer b(&data);
        b.open(QIODevice::WriteOnly);
        if (image.isNull() || !image.save(&b, "JPEG", 92)) { refuse(socket, c->origin, 400, "Cannot read the picture"); return; }
        c->body += (c->body.isEmpty() ? "" : "\n\n") + QString("![](:/%1)").arg(m_store.keepPicture(data, tr("Screenshot") + ".jpg"));
    }

    for (auto &p : c->pictures) {
        const QUrl url(p.url);
        if ((!web(url) && !p.url.startsWith("data:image/", Qt::CaseInsensitive)) || c->replies.contains(p.url) || c->replies.size() >= kPictures) continue;
        QNetworkRequest q(url);
        q.setTransferTimeout(15000);
        q.setRawHeader("User-Agent", "Mozilla/5.0 (Qroku Calmnote)"); // some servers give nothing to what does not look like a browser
        if (web(url) && web(base)) q.setRawHeader("Referer", (base.scheme() + "://" + base.authority(QUrl::RemoveUserInfo | QUrl::FullyEncoded) + '/').toLatin1());
        auto *n = m_net.get(q);
        c->replies.insert(p.url, n);
        ++c->open;
        connect(n, &QNetworkReply::downloadProgress, n, [n](qint64 got, qint64 all) { if (qMax(got, all) > kPicture) n->abort(); });
        connect(n, &QNetworkReply::finished, this, [this, c] { if (!--c->open) finish(c); }, Qt::QueuedConnection);
    }
    if (!c->open) finish(c);
    else QTimer::singleShot(kWait, this, [this, c] { finish(c); }); // without those that are not here by then
}

void Clipper::finish(const std::shared_ptr<Clip> &c)
{
    if (c->over) return;
    c->over = true;
    QHash<QString, QString> kept;
    QHash<QString, int> widths;
    for (auto &p : c->pictures) {
        auto *n = c->replies.value(p.url);
        if (!n) continue;
        if (!kept.contains(p.url)) {
            QByteArray data = n->isFinished() && n->error() == QNetworkReply::NoError ? n->readAll() : QByteArray();
            QBuffer b(&data);
            const QSize size = QImageReader(&b).size();
            widths.insert(p.url, size.width());
            QString name = p.url.startsWith("data:", Qt::CaseInsensitive) ? QString() : QUrl(p.url).fileName();
            if (size.isValid() && size.width() <= 2 && size.height() <= 2) name = "-"; // it only counts visitors
            kept.insert(p.url, name == "-" ? name : data.isEmpty() ? QString() : m_store.keepPicture(data, name));
        }
        p.id = kept[p.url];
        if (p.id == "-") p.drop = true;
    }
    for (auto *n : std::as_const(c->replies)) { n->disconnect(this); n->abort(); n->deleteLater(); }

    static const QRegularExpression digits("(\\d+);");
    QString body;
    qsizetype at = 0;
    for (qsizetype i; (i = c->body.indexOf(c->mark, at)) >= 0;) {
        body += QStringView(c->body).mid(at, i - at);
        const auto m = digits.match(c->body, i + c->mark.size());
        const auto p = c->pictures.value(m.captured(1).toInt());
        // One that did not come stays on the web.
        // A logo or a face that is much larger than the page shows it: with its width, as Joplin writes it too.
        if (!p.drop && !p.id.isEmpty() && p.width > 0 && p.width <= 400 && widths[p.url] > p.width * 1.5) body += "<img src=\":/" + p.id + "\" alt=\"" + p.alt.toHtmlEscaped() + "\" width=\"" + QString::number(p.width) + "\">";
        else if (!p.drop && !(p.id.isEmpty() && p.url.startsWith("data:", Qt::CaseInsensitive))) body += "![" + p.alt + "](" + (p.id.isEmpty() ? QString(p.url).replace('(', "%28").replace(')', "%29") : ":/" + p.id) + ')';
        at = m.capturedEnd();
    }
    body += QStringView(c->body).mid(at);

    const QString id = m_store.addClip(c->folder, c->title, body.trimmed(), c->tags, c->source);
    if (c->socket) {
        if (id.isEmpty()) refuse(c->socket, c->origin, 500, "Qroku could not save the note");
        else reply(c->socket, c->origin, {{"id", id}, {"title", c->title}});
    }
    if (!id.isEmpty()) emit clipped(id);
}
