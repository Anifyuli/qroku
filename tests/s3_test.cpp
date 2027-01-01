// S3: the signature against Amazon's own example, and the target against a server of our own, or a real one:
//   s3_test <address> <bucket that may be emptied> <access key> <secret key>
#include "../src/s3.h"
#include "server.h"
#include "target.h"
#include <QCryptographicHash>
#include <QGuiApplication>
#include <QMap>
#include <QThread>
#include <QUrl>
#include <QUrlQuery>

class Fake : public Server {
public:
    // Deaf: knows no conditions and says nothing; Strict: knows none and refuses them; Far: wants another region.
    enum Habit { Modern, Deaf, Strict, Far } habit = Modern;
    QMap<QString, QByteArray> files;

protected:
    static QByteArray tag(const QByteArray &bytes) { return '"' + QCryptographicHash::hash(bytes, QCryptographicHash::Md5).toHex() + '"'; }
    static Reply error(int status, const QByteArray &code, const QByteArray &more = {}) { return {status, {}, "<?xml version=\"1.0\"?><Error><Code>" + code + "</Code><Message>Why</Message>" + more + "</Error>"}; }
    Reply answer(const QByteArray &method, const QByteArray &target, const Headers &headers, const QByteArray &body) override
    {
        const QUrl url = QUrl::fromEncoded(target);
        const QByteArray region = habit == Far ? "far-1" : "us-east-1", auth = headers["authorization"];
        if (!auth.contains('/' + region + "/s3/")) return error(400, "AuthorizationHeaderMalformed", "<Region>" + region + "</Region>");
        if (auth != S3::signature(method, url, {{"host", headers["host"]}, {"x-amz-date", headers["x-amz-date"]}, {"x-amz-content-sha256", headers["x-amz-content-sha256"]}},
                                  QCryptographicHash::hash(body, QCryptographicHash::Sha256).toHex(), headers["x-amz-date"], {{}, {}, region, "KEY", "s/ecret", false})) return error(403, "SignatureDoesNotMatch");
        if (!url.path().startsWith("/notes/")) return error(404, "NoSuchBucket");
        const QString name = url.path().mid(7);
        if (name.isEmpty()) {
            const QUrlQuery q(url);
            assert(q.queryItemValue("list-type") == "2" && q.queryItemValue("delimiter", QUrl::FullyDecoded) == "/");
            const QString after = q.queryItemValue("continuation-token", QUrl::FullyDecoded).section("+/=", 1);
            QByteArray xml = "<ListBucketResult xmlns=\"http://s3.amazonaws.com/doc/2006-03-01/\">", last;
            int n = 0;
            bool more = false;
            for (auto it = files.upperBound(after); it != files.end(); ++it) {
                if (it.key().contains('/')) continue;
                if (n++ == 3) { more = true; break; }
                last = it.key().toUtf8();
                xml += "<Contents><Key>" + last + "</Key><ETag>" + tag(*it).replace('"', "&quot;") + "</ETag></Contents>";
            }
            return {200, {}, xml + "<IsTruncated>" + (more ? "true</IsTruncated><NextContinuationToken>+/=" + last + "</NextContinuationToken>" : QByteArray("false</IsTruncated>")) + "</ListBucketResult>"};
        }
        const bool have = files.contains(name);
        if (method == "DELETE") { files.remove(name); return {204, {}, {}}; }
        if (method == "PUT") {
            const bool conditions = headers.contains("if-match") || headers.contains("if-none-match");
            if (conditions && habit == Strict) return error(501, "NotImplemented");
            if (habit != Deaf && ((headers.contains("if-none-match") && have) || (headers.contains("if-match") && headers["if-match"] != tag(files.value(name))))) return error(412, "PreconditionFailed");
            files[name] = body;
        } else if (!have) return method == "HEAD" ? Reply{404, {}, {}} : error(404, "NoSuchKey");
        return {200, "ETag: " + tag(files[name]) + "\r\n", method == "GET" ? files[name] : QByteArray()};
    }
};

int main(int argc, char *argv[])
{
    QGuiApplication app(argc, argv);
    const auto args = app.arguments();
    if (args.size() == 5) { check([&] { return S3::target({args[1], args[2], {}, args[3], args[4], true}); }); puts("ok"); return 0; }

    const QByteArray none = "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855", time = "20130524T000000Z";
    assert(S3::signature("GET", QUrl("https://examplebucket.s3.amazonaws.com/test.txt"), {{"Range", "bytes=0-9"}, {"x-amz-date", time}, {"Host", "examplebucket.s3.amazonaws.com"}, {"x-amz-content-sha256", none}}, none, time,
                         {{}, {}, "us-east-1", "AKIAIOSFODNN7EXAMPLE", "wJalrXUtnFEMI/K7MDENG/bPxRfiCYEXAMPLEKEY", false}).endsWith("Signature=f0e8bdb87c964420e857bd35b5d6ed310bd44f0170aba48dd91039c6036bdb41"));
    assert(S3::region("https://s3.eu-west-1.amazonaws.com") == "eu-west-1" && S3::region("https://s3.fr-par.scw.cloud") == "fr-par" && S3::region("https://s3.tebi.io") == "us-east-1" && S3::region("http://127.0.0.1:9000") == "us-east-1");
    assert(S3::address("s3.amazonaws.com/", "notes") == "https://s3.amazonaws.com" && S3::address("https://notes.s3.fr-par.scw.cloud", "notes") == "https://s3.fr-par.scw.cloud");
    assert(S3::address("s3.amazonaws.com", "a/b").isEmpty() && S3::address("", "notes").isEmpty());

    QThread thread;
    auto *fake = new Fake;
    fake->moveToThread(&thread);
    thread.start();
    const S3::Login login{fake->address(""), "notes", {}, "KEY", "s/ecret", false};
    for (const auto habit : {Fake::Modern, Fake::Deaf, Fake::Strict, Fake::Far}) {
        fake->habit = habit;
        check([&] { return S3::target(login); });
    }
    fake->habit = Fake::Modern;
    const auto broken = [&](S3::Login l) { return failure([&] { S3::target(l)->list(); }); };
    assert(broken({login.url, "other", {}, "KEY", "s/ecret", false}).contains("no bucket") && broken({login.url, "notes", {}, "KEY", "wrong", false}).contains("secret key"));
    fake->cut = 1;
    assert(!broken(login).isEmpty());
    QMetaObject::invokeMethod(fake, [=] { delete fake; }, Qt::BlockingQueuedConnection);
    thread.quit();
    thread.wait();
    puts("ok");
}
