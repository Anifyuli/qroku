#include "crypt.h"
#include <QBuffer>
#include <QDateTime>
#include <QJsonDocument>
#include <QRegularExpression>
#include <memory>
#include <openssl/evp.h>
#include <openssl/rand.h>

// Everything encrypted is a header, "JED01", the length of what follows it, a method and a key's id, and then
// chunks, each with its length before it: numbers in hexadecimal, contents in JSON.

namespace Joplin {
namespace {
enum Method { Sjcl = 1, Sjcl2, Sjcl3, Sjcl4, Sjcl1a, Custom, Sjcl1b, KeyV1, FileV1, StringV1 };
constexpr int kHeader = 45, kTag = 16;
constexpr int kKeyRounds = 220000, kDataRounds = 3; // a master key is random, it needs no slow derivation

[[noreturn]] void damaged() { throw Failure{"encrypted data is damaged, or its key is wrong"}; }

QByteArray random(int size)
{
    QByteArray out(size, Qt::Uninitialized);
    if (RAND_bytes(reinterpret_cast<unsigned char *>(out.data()), size) != 1) throw Failure{"no random numbers"};
    return out;
}

const unsigned char *bytes(const QByteArray &b) { return reinterpret_cast<const unsigned char *>(b.constData()); }

QByteArray derive(const QString &password, const QByteArray &salt, int rounds, int size, const EVP_MD *digest)
{
    const QByteArray secret = password.toUtf8();
    QByteArray out(size, Qt::Uninitialized);
    if (PKCS5_PBKDF2_HMAC(secret.constData(), int(secret.size()), bytes(salt), int(salt.size()), rounds, digest, size, reinterpret_cast<unsigned char *>(out.data())) != 1)
        throw Failure{"the key could not be derived"};
    return out;
}

// data: with the tag at its end when decrypting; the result has it there when encrypting.
QByteArray aes(bool encrypt, const EVP_CIPHER *cipher, const QByteArray &key, const QByteArray &iv, QByteArray data, int tagSize)
{
    const std::unique_ptr<EVP_CIPHER_CTX, decltype(&EVP_CIPHER_CTX_free)> c(EVP_CIPHER_CTX_new(), EVP_CIPHER_CTX_free);
    if (!c || (!encrypt && data.size() < tagSize)) damaged();
    QByteArray tag(tagSize, 0);
    if (!encrypt) { tag = data.last(tagSize); data.chop(tagSize); }
    const bool ccm = EVP_CIPHER_get_mode(cipher) == EVP_CIPH_CCM_MODE;
    QByteArray out(data.size() + kTag, Qt::Uninitialized);
    auto *to = reinterpret_cast<unsigned char *>(out.data());
    int size = 0, rest = 0;
    bool ok = EVP_CipherInit_ex(c.get(), cipher, nullptr, nullptr, nullptr, encrypt) == 1
           && EVP_CIPHER_CTX_ctrl(c.get(), EVP_CTRL_AEAD_SET_IVLEN, int(iv.size()), nullptr) == 1
           && (encrypt || EVP_CIPHER_CTX_ctrl(c.get(), EVP_CTRL_AEAD_SET_TAG, tagSize, tag.data()) == 1)
           && EVP_CipherInit_ex(c.get(), nullptr, nullptr, bytes(key), bytes(iv), encrypt) == 1
           && EVP_CipherUpdate(c.get(), to, &size, bytes(data), int(data.size())) == 1;
    // CCM has checked the tag by now; GCM does so here.
    if (ok && !ccm) ok = EVP_CipherFinal_ex(c.get(), to + size, &rest) == 1;
    if (ok && encrypt) ok = EVP_CIPHER_CTX_ctrl(c.get(), EVP_CTRL_AEAD_GET_TAG, tagSize, tag.data()) == 1;
    if (!ok) damaged();
    out.resize(size + rest);
    return encrypt ? out + tag : out;
}

QByteArray base64(const QJsonObject &o, const char *name) { return QByteArray::fromBase64(o[QLatin1String(name)].toString().toLatin1()); }
QString base64(const QByteArray &b) { return QString::fromLatin1(b.toBase64()); }

QByteArray seal(const QString &password, const QByteArray &data, int rounds)
{
    const QByteArray salt = random(32), iv = random(12);
    const QByteArray sealed = aes(true, EVP_aes_256_gcm(), derive(password, salt, rounds, 32, EVP_sha512()), iv, data, kTag);
    return QJsonDocument(QJsonObject{{"salt", base64(salt)}, {"iv", base64(iv)}, {"ct", base64(sealed)}}).toJson(QJsonDocument::Compact);
}
QByteArray unseal(const QString &password, const QByteArray &chunk, int rounds)
{
    const auto o = QJsonDocument::fromJson(chunk).object();
    const QByteArray iv = base64(o, "iv");
    if (iv.size() != 12) damaged();
    return aes(false, EVP_aes_256_gcm(), derive(password, base64(o, "salt"), rounds, 32, EVP_sha512()), iv, base64(o, "ct"), kTag);
}

// What Joplin before 3.2 wrote, with the Stanford JavaScript Crypto Library.
QByteArray unsealOld(const QString &password, const QByteArray &chunk)
{
    const auto o = QJsonDocument::fromJson(chunk).object();
    // ponytail: OCB2, which Joplin gave up in 2020 because it was broken, is not in OpenSSL. Write it here if anyone still has such notes.
    if (o["mode"].toString() == "ocb2") throw Failure{"it was encrypted by a Joplin from before 2020, in a way that is no longer safe"};
    const int rounds = o["iter"].toInt(), keySize = o["ks"].toInt() / 8, tagSize = o["ts"].toInt() / 8;
    const auto *cipher = keySize == 16 ? EVP_aes_128_ccm() : keySize == 32 ? EVP_aes_256_ccm() : nullptr;
    if (!cipher || o["mode"].toString() != "ccm" || o["cipher"].toString() != "aes" || !o["adata"].toString().isEmpty() || rounds < 1 || rounds > 1000000 || tagSize < 8 || tagSize > 16) damaged();
    const QByteArray data = base64(o, "ct"), iv = base64(o, "iv");
    const qsizetype size = data.size() - tagSize;
    if (size < 0 || iv.size() < 8) damaged();
    // CCM shares 15 bytes between the length of the data and the IV; the IV gets what is left.
    int length = 2;
    while (length < 4 && size >> (8 * length)) ++length;
    return aes(false, cipher, derive(password, base64(o, "salt"), rounds, 32, EVP_sha256()).first(keySize), iv.first(qMin<qsizetype>(iv.size(), 15 - length)), data, tagSize);
}

// JavaScript's unescape(): %E9 and %u65E5.
QString unescaped(const QString &s)
{
    QString out;
    out.reserve(s.size());
    for (qsizetype i = 0; i < s.size(); ++i) {
        const bool wide = s[i] == '%' && i + 1 < s.size() && s[i + 1] == 'u';
        const int from = wide ? 2 : 1, digits = wide ? 4 : 2;
        bool ok = false;
        const ushort code = s[i] == '%' && i + from + digits <= s.size() ? s.mid(i + from, digits).toUShort(&ok, 16) : 0;
        out += ok ? QChar(code) : s[i];
        if (ok) i += from + digits - 1;
    }
    return out;
}

QString openOldText(int method, const QString &password, const QByteArray &chunk)
{
    const QString text = QString::fromUtf8(unsealOld(password, chunk));
    return method == Sjcl1a || method == Sjcl1b ? unescaped(text) : text;
}

QByteArray header(Method method, const QString &id) { return "JED01000022" + QByteArray::number(method, 16).rightJustified(2, '0') + id.toLatin1(); }
QByteArray framed(const QByteArray &chunk) { return QByteArray::number(chunk.size(), 16).rightJustified(6, '0') + chunk; }

QByteArray exactly(QIODevice &in, qsizetype size)
{
    QByteArray out;
    while (out.size() < size) {
        const QByteArray part = in.read(size - out.size());
        if (part.isEmpty()) break;
        out += part;
    }
    return out;
}
void put(QIODevice &out, const QByteArray &b) { if (out.write(b) != b.size()) throw Failure{out.errorString()}; }

// Calls each(method, chunk) for every chunk.
template <typename Key, typename Each> void unframe(QIODevice &in, const Key &key, const Each &each)
{
    const QByteArray start = exactly(in, kHeader);
    const QString id = Keys::keyOf(start);
    if (id.isEmpty()) damaged();
    const int method = start.mid(11, 2).toInt(nullptr, 16);
    const QString secret = key(id);
    for (;;) {
        const QByteArray digits = exactly(in, 6);
        if (digits.isEmpty()) return;
        bool ok = false;
        const int size = digits.toInt(&ok, 16);
        if (!ok || digits.size() != 6) damaged();
        const QByteArray chunk = exactly(in, size);
        if (chunk.size() != size) damaged();
        if (size) each(method, secret, chunk);
    }
}
}

QString Keys::keyOf(const QByteArray &start)
{
    static const QRegularExpression re("\\AJED01000022[0-9a-f]{2}([0-9a-f]{32})");
    return re.match(QString::fromLatin1(start.first(qMin<qsizetype>(start.size(), kHeader)))).captured(1);
}

void Keys::open(const QJsonArray &masterKeys, const QString &password)
{
    static const QRegularExpression hex("\\A[0-9a-fA-F]+\\z");
    for (const auto &v : masterKeys) {
        const auto k = v.toObject();
        const QString id = k["id"].toString();
        if (password.isEmpty()) { m_shut[id] = "it needs the master password"; continue; }
        const QByteArray content = k["content"].toString().toUtf8();
        const int method = k["encryption_method"].toInt();
        try {
            const QString key = method == KeyV1 ? QString::fromLatin1(unseal(password, content, kKeyRounds).toHex()) : openOldText(method, password, content);
            if (!hex.match(key).hasMatch()) damaged();
            m_open[id] = key;
        } catch (const Failure &f) {
            m_shut[id] = f.message.startsWith("it was") ? "its key is from a Joplin from before 2020. Choose “Upgrade” for the key in Joplin's encryption settings" : "the master password does not fit";
        }
    }
}

QString Keys::opened() const
{
    QStringList ids = m_open.keys();
    ids.sort();
    return ids.join(',');
}

QString Keys::key(const QString &id) const
{
    if (!has(id)) throw Failure{why(id)};
    return m_open[id];
}

QJsonObject Keys::make(const QString &password)
{
    const double t = QDateTime::currentMSecsSinceEpoch();
    return {{"id", QUuid::createUuid().toString(QUuid::Id128)}, {"encryption_method", KeyV1}, {"checksum", ""}, {"content", QString::fromUtf8(seal(password, random(256), kKeyRounds))},
            {"created_time", t}, {"updated_time", t}, {"source_application", "io.github.anifyuli.qroku"}, {"hasBeenUsed", true}};
}

QString Keys::encrypt(const QString &text, const QString &id) const
{
    const QString secret = key(id);
    QByteArray out = header(StringV1, id);
    for (qsizetype i = 0; i < text.size(); i += 65536) { // UTF-16, little-endian on every system
        const QString part = text.mid(i, 65536);
        QByteArray data(part.size() * 2, Qt::Uninitialized);
        for (qsizetype n = 0; n < part.size(); ++n) { data[2 * n] = char(part[n].cell()); data[2 * n + 1] = char(part[n].row()); }
        out += framed(seal(secret, data, kDataRounds));
    }
    return QString::fromLatin1(out);
}

QString Keys::decrypt(const QString &text) const
{
    QBuffer in;
    in.setData(text.toLatin1());
    in.open(QIODevice::ReadOnly);
    QString out;
    unframe(in, [this](const QString &id) { return key(id); }, [&](int method, const QString &secret, const QByteArray &chunk) {
        if (method != StringV1) { out += openOldText(method, secret, chunk); return; }
        const QByteArray data = unseal(secret, chunk, kDataRounds);
        for (qsizetype n = 0; n + 1 < data.size(); n += 2) out += QChar(uchar(data[n]), uchar(data[n + 1]));
    });
    return out;
}

void Keys::encrypt(QIODevice &in, QIODevice &out, const QString &id) const
{
    const QString secret = key(id);
    put(out, header(FileV1, id));
    for (;;) {
        const QByteArray part = exactly(in, 131072);
        if (part.isEmpty()) return;
        put(out, framed(seal(secret, part, kDataRounds)));
    }
}

void Keys::decrypt(QIODevice &in, QIODevice &out) const
{
    unframe(in, [this](const QString &id) { return key(id); }, [&](int method, const QString &secret, const QByteArray &chunk) {
        put(out, method == FileV1 ? unseal(secret, chunk, kDataRounds) : QByteArray::fromBase64(openOldText(method, secret, chunk).toLatin1()));
    });
}
}
