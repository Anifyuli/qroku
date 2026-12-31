// An HTTP server for the tests: one answer for each connection.
#pragma once
#include "../src/connection.h"
#include <QHash>
#include <QTcpServer>
#include <QTcpSocket>
#include <cassert>
#include <memory>

class Server : public QTcpServer {
public:
    using Headers = QHash<QByteArray, QByteArray>;
    struct Reply { int status; QByteArray headers, body; };
    int cut = 0; // that many answers end halfway

    Server()
    {
        assert(listen(QHostAddress::LocalHost));
        connect(this, &QTcpServer::newConnection, this, [this] {
            while (auto *s = nextPendingConnection()) {
                auto data = std::make_shared<QByteArray>();
                connect(s, &QTcpSocket::disconnected, s, &QObject::deleteLater);
                connect(s, &QTcpSocket::readyRead, s, [this, s, data] {
                    *data += s->readAll();
                    const qsizetype head = data->indexOf("\r\n\r\n");
                    if (head < 0) return;
                    QHash<QByteArray, QByteArray> headers;
                    const auto lines = data->left(head).split('\n');
                    for (const QByteArray &l : lines.mid(1)) headers[l.left(l.indexOf(':')).trimmed().toLower()] = l.mid(l.indexOf(':') + 1).trimmed();
                    if (data->size() - head - 4 < headers["content-length"].toLongLong()) return;
                    const auto [status, type, body] = answer(lines[0].split(' ')[0], lines[0].split(' ')[1], headers, data->mid(head + 4));
                    data->clear();
                    s->write("HTTP/1.1 " + QByteArray::number(status) + " X\r\nConnection: close\r\nContent-Length: " + QByteArray::number(body.size()) + "\r\n" + type + "\r\n" + (cut ? body.left(body.size() / 2) : body));
                    if (cut) --cut;
                    s->disconnectFromHost();
                });
            }
        });
    }
    QString address(const QString &path) const { return "http://127.0.0.1:" + QString::number(serverPort()) + path; }

protected:
    virtual Reply answer(const QByteArray &method, const QByteArray &target, const Headers &headers, const QByteArray &body) = 0;
};

template <typename Work> static QString failure(const Work &work)
{
    try { work(); } catch (const Joplin::Failure &f) { return f.message; }
    return {};
}
