#include "webdav.h"
#include "http.h"
#include <QBuffer>
#include <QUrl>
#include <QXmlStreamReader>

namespace WebDav {
using Joplin::Failure;

Login login(const QString &file)
{
    const auto o = Http::loadSecret(file);
    return {o["url"].toString(), o["user"].toString(), o["password"].toString()};
}
void save(const QString &file, const Login &l) { Http::saveSecret(file, {{"url", l.url}, {"user", l.user}, {"password", l.password}}); }

QString address(const QString &typed, bool nextcloud, const QString &folder)
{
    QString text = typed.trimmed();
    if (!text.contains("://")) text.prepend("https://");
    QUrl url(text);
    if ((url.scheme() != "https" && url.scheme() != "http") || url.host().isEmpty() || !url.userInfo().isEmpty() || url.hasQuery() || url.hasFragment()) return {};
    QString path = url.path();
    if (nextcloud) {
        // What the browser shows, or the address from Nextcloud's own settings
        if (!path.contains("/remote.php/")) path = path.section("/index.php", 0, 0).section("/apps/", 0, 0) + "/remote.php/webdav";
        path += '/' + folder;
    }
    while (path.contains("//")) path.replace("//", "/");
    while (path.endsWith('/')) path.chop(1);
    url.setPath(path);
    return url.toString(QUrl::FullyEncoded);
}

namespace {
class DavTarget : public Joplin::Target {
public:
    explicit DavTarget(const Login &l) : m_url(l.url), m_auth("Basic " + (l.user + ':' + l.password).toUtf8().toBase64())
    {
        while (m_url.endsWith('/')) m_url.chop(1);
    }

    QHash<QString, QString> list() override { return find({}, 1); }

    bool read(const QString &name, QIODevice &out) override
    {
        const auto a = call("GET", name, {}, nullptr, &out);
        if (a.status == 404) return false;
        if (a.status != 200) fail(a);
        return true;
    }

    QString write(const QString &name, QIODevice &in, const QString &expected) override
    {
        const Http::Headers type{{"Content-Type", "application/octet-stream"}};
        Http::Headers headers = type;
        // A server without tags gives dates, which it cannot check for us.
        const bool tag = expected.startsWith('"');
        if (!expected.isEmpty() && !tag && version(name) != expected) return {};
        if (tag) headers.append({"If-Match", expected.toUtf8()});
        else if (!expected.isNull() && expected.isEmpty()) headers.emplaceBack("If-None-Match", "*");

        auto a = call("PUT", name, headers, &in);
        if (a.status == 409 || a.status == 404) { // the folder is not there
            makeFolder(name.contains('/') ? '/' + name.section('/', 0, -2) : QString());
            a = call("PUT", name, headers, &in);
        }
        if (a.status == 412) {
            // Changed by someone else; or a server that never lets its own tags match (weak ones, RFC 9110 8.8.3.2).
            if (version(name) != expected) return {};
            a = call("PUT", name, type, &in);
        }
        if (a.status != 200 && a.status != 201 && a.status != 204) fail(a);
        const QString now = a.etag.isEmpty() ? version(name) : tagged(QString::fromUtf8(a.etag));
        if (now.isEmpty()) throw Failure{"the server did not keep " + name};
        return now;
    }

    void remove(const QString &name) override
    {
        const auto a = call("DELETE", name, {});
        if (a.status != 200 && a.status != 204 && a.status != 404) fail(a);
    }

private:
    Http::Answer call(const QByteArray &method, const QString &name, Http::Headers headers, QIODevice *in = nullptr, QIODevice *out = nullptr)
    {
        headers.append({"Authorization", m_auth});
        const auto a = m_http.exchange(method, QUrl::fromEncoded((m_url + (name.startsWith('/') ? "" : "/") + name).toUtf8()), headers, in, out, method == "PROPFIND" ? 300000 : 60000); // a long list takes a while
        if (a.status == 401) throw Failure{"the server does not accept this user name and password"};
        if (a.status >= 300 && a.status < 400) throw Failure{"the server says that the folder is at another address: " + QString::fromUtf8(a.location)};
        return a;
    }
    [[noreturn]] void fail(const Http::Answer &a) const
    {
        throw Failure{QUrl(m_url).host() + (a.status == 403 ? " does not allow this" : a.status == 423 ? " has locked the file for now" : a.status == 507 ? " has no room left" : QString(" answered %1").arg(a.status))};
    }

    // Tags without quotation marks and weak ones happen. Apache's are weak for a second only: that is no change.
    static QString tagged(QString etag)
    {
        etag = etag.trimmed();
        if (etag.startsWith("W/")) etag.remove(0, 2);
        return etag.isEmpty() || etag.startsWith('"') ? etag : '"' + etag + '"';
    }
    QString version(const QString &name) { const auto one = find(name, 0); return one.isEmpty() ? QString() : *one.cbegin(); }

    // The files in the root, or the one called name, with their versions.
    QHash<QString, QString> find(const QString &name, int depth)
    {
        QBuffer body;
        body.setData("<?xml version=\"1.0\" encoding=\"utf-8\"?><d:propfind xmlns:d=\"DAV:\"><d:prop><d:getetag/><d:getlastmodified/><d:getcontentlength/><d:resourcetype/></d:prop></d:propfind>");
        body.open(QIODevice::ReadOnly);
        const auto a = call("PROPFIND", name, {{"Depth", QByteArray::number(depth)}, {"Content-Type", "application/xml"}}, &body);
        if (a.status == 404 || a.status == 409) return {};
        if (a.status == 200 || a.status == 405 || a.status == 501) throw Failure{"there is no WebDAV folder at " + m_url};
        if (a.status != 207) fail(a);

        QHash<QString, QString> out;
        QString href, etag, date, size;
        bool folder = false, any = false;
        QXmlStreamReader xml(a.body);
        while (!xml.atEnd()) {
            const auto token = xml.readNext();
            if (xml.namespaceUri() != u"DAV:") continue;
            const auto tag = xml.name();
            if (token == QXmlStreamReader::StartElement) {
                if (tag == u"multistatus") any = true;
                else if (tag == u"response") { href.clear(); etag.clear(); date.clear(); size.clear(); folder = false; }
                else if (tag == u"collection") folder = true;
                else if (tag == u"href" && href.isEmpty()) href = xml.readElementText();
                else if (tag == u"getetag") { if (const QString s = xml.readElementText(); !s.isEmpty()) etag = s; } // empty in the list of what a file does not have
                else if (tag == u"getlastmodified") { if (const QString s = xml.readElementText(); !s.isEmpty()) date = s; }
                else if (tag == u"getcontentlength") { if (const QString s = xml.readElementText(); !s.isEmpty()) size = s; }
            } else if (token == QXmlStreamReader::EndElement && tag == u"response" && !folder && !href.isEmpty()) {
                // ponytail: without a tag, two changes of the same length within a second look like one
                const QString v = etag.isEmpty() ? date + '|' + size : tagged(etag);
                if (v == "|") throw Failure{"the server does not say when a file was changed"};
                out.insert(QUrl::fromPercentEncoding(href.section('/', -1).toUtf8()), v);
            }
        }
        if (xml.hasError() || !any) throw Failure{"the server gave a list that cannot be read"};
        return out;
    }

    void makeFolder(const QString &path) // below the root; "" is the root itself
    {
        QString all = QUrl(m_url).path(QUrl::FullyEncoded) + path, server = m_url.chopped(QUrl(m_url).path(QUrl::FullyEncoded).size());
        QStringList missing;
        // From the inside out until one can be made, then back in. 405: it is there already.
        for (QString p = all; !p.isEmpty(); p = p.section('/', 0, -2)) {
            const int status = make(server + p);
            if (status == 201 || status == 200 || status == 405) break;
            if (status != 409 && status != 404) fail({status, {}, {}, {}});
            missing.prepend(p);
        }
        for (const QString &p : std::as_const(missing)) if (const int status = make(server + p); status != 201 && status != 200 && status != 405) fail({status, {}, {}, {}});
    }
    int make(const QString &url) { return m_http.exchange("MKCOL", QUrl::fromEncoded((url + '/').toUtf8()), {{"Authorization", m_auth}}).status; }

    QString m_url;
    QByteArray m_auth;
    Http::Client m_http;
};
}

std::unique_ptr<Joplin::Target> target(const Login &l) { return std::make_unique<DavTarget>(l); }
}
