// The Model Context Protocol, for AI apps: they start "qroku --mcp" and talk to it over its input and output.
// It is a process of its own that opens no window and no network connection, and the app itself carries
// nothing of it. Settings → AI apps switches it off; one that is running then ends by itself.
#pragma once
#include <QByteArray>
#include <QJsonObject>
#include <functional>

class Store;

class Mcp {
public:
    // mayWrite is asked anew every time; wrote() tells that notes have changed.
    Mcp(Store &store, const std::function<bool()> &mayWrite, const std::function<void()> &wrote) : m_store(store), m_mayWrite(mayWrite), m_wrote(wrote) {}
    QByteArray answer(const QByteArray &line); // a message in JSON; "" if it wants no answer
private:
    QJsonArray tools() const;
    QString call(const QString &tool, const QJsonObject &args); // throws Trouble
    QJsonObject folder(const QString &nameOrId);
    Store &m_store;
    std::function<bool()> m_mayWrite;
    std::function<void()> m_wrote;
};
