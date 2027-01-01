#include "s3.h"
#include "webdav.h"
#include <QCryptographicHash>
#include <QDateTime>
#include <QHostAddress>
#include <QMessageAuthenticationCode>
#include <QRegularExpression>
#include <QTimeZone>
#include <QUrl>
#include <QXmlStreamReader>

// https://docs.aws.amazon.com/AmazonS3/latest/developerguide/sig-v4-header-based-auth.html

namespace S3 {
using Joplin::Failure;

Login login(const QString &file)
{
    const auto o = Http::loadSecret(file);
    return {o["url"].toString(), o["bucket"].toString(), o["region"].toString(), o["key"].toString(), o["secret"].toString(), o["pathStyle"].toBool()};
}
void save(const QString &file, const Login &l) { Http::saveSecret(file, {{"url", l.url}, {"bucket", l.bucket}, {"region", l.region}, {"key", l.key}, {"secret", l.secret}, {"pathStyle", l.pathStyle}}); }

QString address(const QString &typed, const QString &bucket)
{
    static const QRegularExpression name("^[A-Za-z0-9][A-Za-z0-9._-]{1,61}[A-Za-z0-9]$");
    if (!name.match(bucket).hasMatch()) return {};
    QUrl url(WebDav::address(typed, false));
    if (url.host().startsWith(bucket + '.', Qt::CaseInsensitive)) url.setHost(url.host().mid(bucket.size() + 1)); // the bucket's own address
    return url.toString(QUrl::FullyEncoded);
}

QString region(const QString &url)
{
    static const QRegularExpression known("^s3[.-]([a-z]+-[a-z0-9-]+)\\.[^.]+\\.");
    const auto m = known.match(QUrl(url).host());
    return m.hasMatch() ? m.captured(1) : "us-east-1"; // what most others take for "any"
}

QByteArray signature(const QByteArray &method, const QUrl &url, Http::Headers headers, const QByteArray &bodyHash, const QByteArray &time, const Login &l)
{
    const auto hmac = [](const QByteArray &key, const QByteArray &text) { return QMessageAuthenticationCode::hash(text, key, QCryptographicHash::Sha256); };
    for (auto &h : headers) h.first = h.first.toLower();
    std::sort(headers.begin(), headers.end());
    QByteArray lines, names;
    for (const auto &[name, value] : std::as_const(headers)) {
        lines += name + ':' + value.trimmed() + '\n';
        names += (names.isEmpty() ? "" : ";") + name;
    }
    auto query = url.query(QUrl::FullyEncoded).toUtf8().split('&');
    std::sort(query.begin(), query.end());
    const QByteArray path = url.path(QUrl::FullyEncoded).toUtf8();
    const QByteArray request = method + '\n' + (path.isEmpty() ? QByteArray("/") : path) + '\n' + query.join('&') + '\n' + lines + '\n' + names + '\n' + bodyHash;
    const QByteArray day = time.left(8), region = l.region.toUtf8(), scope = day + '/' + region + "/s3/aws4_request";
    const QByteArray text = "AWS4-HMAC-SHA256\n" + time + '\n' + scope + '\n' + QCryptographicHash::hash(request, QCryptographicHash::Sha256).toHex();
    const QByteArray key = hmac(hmac(hmac(hmac("AWS4" + l.secret.toUtf8(), day), region), "s3"), "aws4_request");
    return "AWS4-HMAC-SHA256 Credential=" + l.key.toUtf8() + '/' + scope + ",SignedHeaders=" + names + ",Signature=" + hmac(key, text).toHex();
}

namespace {
struct Said { QString code, message, region; };
Said said(const QByteArray &body)
{
    Said out;
    for (QXmlStreamReader xml(body); !xml.atEnd();) {
        if (xml.readNext() != QXmlStreamReader::StartElement) continue;
        if (xml.name() == u"Code") out.code = xml.readElementText();
        else if (xml.name() == u"Message") out.message = xml.readElementText();
        else if (xml.name() == u"Region") out.region = xml.readElementText();
    }
    return out;
}

class BucketTarget : public Joplin::Target {
public:
    explicit BucketTarget(const Login &l) : m_login(l)
    {
        QUrl url(l.url);
        // Such names cannot stand in front of the host, or no certificate covers them.
        const bool inPath = l.pathStyle || !QHostAddress(url.host()).isNull() || !url.host().contains('.') || l.bucket.contains('.');
        if (!inPath) url.setHost(l.bucket + '.' + url.host());
        m_url = url.toString(QUrl::FullyEncoded) + (inPath ? '/' + l.bucket : QString());
        if (m_login.region.isEmpty()) m_login.region = region(l.url);
    }

    QHash<QString, QString> list() override
    {
        QHash<QString, QString> out;
        for (QString next;;) {
            const auto a = call("GET", QByteArray("/?") + (next.isEmpty() ? QByteArray() : "continuation-token=" + QUrl::toPercentEncoding(next) + '&') + "delimiter=%2F&list-type=2");
            if (a.status != 200) fail(a);
            QString key, etag;
            bool any = false, more = false;
            next.clear();
            QXmlStreamReader xml(a.body);
            while (!xml.atEnd()) {
                const auto token = xml.readNext();
                const auto tag = xml.name();
                if (token == QXmlStreamReader::StartElement) {
                    if (tag == u"ListBucketResult") any = true;
                    else if (tag == u"Contents") { key.clear(); etag.clear(); }
                    else if (tag == u"Key") key = xml.readElementText();
                    else if (tag == u"ETag") etag = Http::tagged(xml.readElementText());
                    else if (tag == u"IsTruncated") more = xml.readElementText() == "true";
                    else if (tag == u"NextContinuationToken") next = xml.readElementText();
                } else if (token == QXmlStreamReader::EndElement && tag == u"Contents") {
                    if (etag.isEmpty()) throw Failure{"the server does not say when a file was changed"};
                    out.insert(key, etag);
                }
            }
            if (!any) throw Failure{"there is no S3 service at " + m_login.url};
            if (xml.hasError() || (more && next.isEmpty())) throw Failure{"the server gave a list that cannot be read"}; // half of one would look like deletions
            if (!more) return out;
        }
    }

    bool read(const QString &name, QIODevice &out) override
    {
        const auto a = call("GET", path(name), {}, nullptr, &out);
        if (a.status == 404 && said(a.body).code != "NoSuchBucket") return false;
        if (a.status != 200) fail(a);
        return true;
    }

    QString write(const QString &name, QIODevice &in, const QString &expected) override
    {
        Http::Headers only;
        if (!expected.isNull()) {
            // Looked at first as well: some services do not know these conditions and say nothing.
            if (version(name) != expected) return {};
            if (expected.isEmpty()) only.emplaceBack("If-None-Match", "*");
            else only.emplaceBack("If-Match", expected.toUtf8());
        }
        auto a = call("PUT", path(name), only, &in);
        if (!only.isEmpty() && (a.status == 501 || a.status == 400)) a = call("PUT", path(name), {}, &in);
        if (!only.isEmpty() && (a.status == 412 || a.status == 409 || (a.status == 404 && said(a.body).code != "NoSuchBucket"))) return {}; // someone else was faster
        if (a.status != 200) fail(a);
        const QString now = a.etag.isEmpty() ? version(name) : Http::tagged(QString::fromUtf8(a.etag));
        if (now.isEmpty()) throw Failure{"the server did not keep " + name};
        return now;
    }

    void remove(const QString &name) override
    {
        const auto a = call("DELETE", path(name));
        if (a.status != 200 && a.status != 204 && said(a.body).code != "NoSuchKey") fail(a);
    }

private:
    static QByteArray path(const QString &name) { return '/' + Http::encoded(name).toUtf8(); }
    QString version(const QString &name) // "" if there is none
    {
        const auto a = call("HEAD", path(name));
        if (a.status == 404) return "";
        if (a.status != 200) fail(a);
        return Http::tagged(QString::fromUtf8(a.etag));
    }

    Http::Answer call(const QByteArray &method, const QByteArray &path, const Http::Headers &extra = {}, QIODevice *in = nullptr, QIODevice *out = nullptr)
    {
        const QUrl url = QUrl::fromEncoded(m_url.toUtf8() + path);
        QCryptographicHash hash(QCryptographicHash::Sha256);
        if (in) { in->seek(0); hash.addData(in); }
        const QByteArray body = hash.result().toHex();
        for (bool again = false;; again = true) {
            const QByteArray time = QDateTime::currentDateTimeUtc().toString("yyyyMMdd'T'HHmmss'Z'").toLatin1();
            const Http::Headers amz{{"x-amz-content-sha256", body}, {"x-amz-date", time}};
            const QByteArray host = url.host(QUrl::FullyEncoded).toUtf8() + (url.port() > 0 ? ':' + QByteArray::number(url.port()) : QByteArray());
            Http::Headers headers = extra + amz;
            headers.emplaceBack("Authorization", signature(method, url, amz + Http::Headers{{"host", host}}, body, time, m_login));
            if (in) headers.emplaceBack("Content-Type", "application/octet-stream");
            const auto a = m_http.exchange(method, url, headers, in, out);
            if (a.status == 200 || again) return a;
            const QString right = said(a.body).region;
            if (a.status < 300 || right.isEmpty() || right == m_login.region) return a;
            m_login.region = right; // it told us
        }
    }
    [[noreturn]] void fail(const Http::Answer &a) const
    {
        const Said s = said(a.body);
        const QString host = QUrl(m_login.url).host();
        if (s.code == "InvalidAccessKeyId" || s.code == "SignatureDoesNotMatch") throw Failure{host + " does not accept this access key and secret key"};
        if (s.code == "RequestTimeTooSkewed") throw Failure{"the clock of this device is wrong"};
        if (s.code == "NoSuchBucket" || a.status == 404) throw Failure{QString("there is no bucket “%1” at %2").arg(m_login.bucket, host)};
        if (a.status >= 300 && a.status < 400) throw Failure{QString("the bucket “%1” is not at %2: its region has another address").arg(m_login.bucket, host)};
        if (a.status == 403) throw Failure{QString("this key may not use the bucket “%1”").arg(m_login.bucket)};
        const Failure f{host + (s.message.isEmpty() ? QString(" answered %1").arg(a.status) : ": " + s.message)};
        if (a.status == 413 || s.code == "EntityTooLarge") throw Joplin::Refused{f};
        throw f;
    }

    Login m_login;
    QString m_url; // the bucket's
    Http::Client m_http;
};
}

std::unique_ptr<Joplin::Target> target(const Login &l) { return std::make_unique<BucketTarget>(l); }
}
