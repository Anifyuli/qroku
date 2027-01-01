// The web clipper: Joplin's browser extension finds this service as it finds Joplin's, and sends pages to it.
// It listens on this computer only. Web pages cannot use it, only browser extensions and programs here,
// and those only with the token they get once the user has allowed them.
#pragma once
#include <QDeadlineTimer>
#include <QHash>
#include <QNetworkAccessManager>
#include <QObject>
#include <QTcpServer>
#include <memory>

class QTcpSocket;
class Store;

class Clipper : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool on READ on WRITE setOn NOTIFY changed)
    Q_PROPERTY(int port READ port NOTIFY changed) // 0: none was free
    Q_PROPERTY(bool second READ second NOTIFY changed) // another program, most likely Joplin, is found before this one
    Q_PROPERTY(bool trusting READ trusting NOTIFY changed) // some browser has been allowed
public:
    Clipper(Store &store, const QString &secret, QObject *parent = nullptr); // secret: the file for the token
    bool on() const { return m_on; }
    void setOn(bool on);
    int port() const { return m_server.serverPort(); }
    bool second() const { return port() > kPort; }
    bool trusting() const { return !m_token.isEmpty(); }
    Q_INVOKABLE void answer(bool allow); // to asked()
    Q_INVOKABLE void forget(); // every browser has to ask again

signals:
    void changed();
    void asked(); // an extension wants to be allowed
    void clipped(const QString &id); // a new note

private:
    static constexpr quint16 kPort = 41184, kPorts = 10; // where the extension looks
    struct Request;
    struct Clip;
    void serve(QTcpSocket *socket);
    void read(QTcpSocket *socket, Request &r);
    void route(QTcpSocket *socket, const Request &r);
    void clip(QTcpSocket *socket, const QByteArray &body);
    void finish(const std::shared_ptr<Clip> &clip);

    Store &m_store;
    QString m_secret, m_token;
    QString m_ask; // the one that waits for answer(), and what came of it
    enum { Waiting, Accepted, Rejected } m_answer = Waiting;
    QDeadlineTimer m_askUntil;
    QHash<QString, QByteArray> m_nonces; // the extension sends some clips twice
    bool m_on = false;
    QTcpServer m_server;
    QNetworkAccessManager m_net;
};
