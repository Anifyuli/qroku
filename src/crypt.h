// Joplin's end-to-end encryption, written from its specification (readme/dev/spec/e2ee) and tried both ways
// with the real Joplin. A password opens the master keys in the target's info.json; those open the data.
#pragma once
#include "connection.h"
#include <QHash>
#include <QJsonArray>
#include <QJsonObject>

class QIODevice;

namespace Joplin {
class Keys {
public:
    void open(const QJsonArray &masterKeys, const QString &password); // those that the password opens; has() tells which
    bool has(const QString &id) const { return m_open.contains(id); }
    bool knows(const QString &id) const { return m_open.contains(id) || m_shut.contains(id); }
    QString why(const QString &id) const { return m_shut.value(id, "its key is not on the target"); } // it is not open
    QString opened() const; // tells whether there are others than the last time

    // All of these throw Failure: without the key, or when what they are given is damaged or not genuine.
    QString encrypt(const QString &text, const QString &id) const;
    QString decrypt(const QString &text) const;
    void encrypt(QIODevice &in, QIODevice &out, const QString &id) const; // files: other data, the same frame
    void decrypt(QIODevice &in, QIODevice &out) const;

    static QString keyOf(const QByteArray &start); // the key's id if this is how something encrypted begins, or ""
    static QJsonObject make(const QString &password); // a new master key, as info.json holds it
private:
    QString key(const QString &id) const;
    QHash<QString, QString> m_open, m_shut; // id → the key; id → why not
};
}
