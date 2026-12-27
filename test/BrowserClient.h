// A browser for the tests of a controls server, here and in the applications that serve their own pages on it: one plain connection, HTTP
// and WebSocket, the replies as they come.
#pragma once

#include <QByteArray>
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QHostAddress>
#include <QJsonDocument>
#include <QJsonObject>
#include <QList>
#include <QTcpSocket>
#include <QtEndian>
#include <cmath>
#include <stdexcept>

inline void require(bool ok, const char *why)
{
    if (!ok) throw std::runtime_error(why);
}
inline bool near(double a, double b, double tol = 1e-6) { return std::abs(a - b) < tol; }

// A plain client: one connection, the replies as they come
struct Client {
    QTcpSocket socket;
    QByteArray in;
    bool connectTo(quint16 port)
    {
        socket.connectToHost(QHostAddress::LocalHost, port);
        return socket.waitForConnected(2000);
    }
    void pump(int ms = 400)
    {
        QElapsedTimer t;
        t.start();
        while (t.elapsed() < ms) {
            QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
            if (!socket.isOpen()) break;
            socket.waitForReadyRead(5);
            if (socket.bytesAvailable()) in += socket.readAll();
        }
    }
    template<class Predicate>
    void pumpUntil(Predicate ready, int timeoutMs = 2000)
    {
        QElapsedTimer deadline;
        deadline.start();
        while (!ready() && deadline.elapsed() < timeoutMs) pump(10);
    }
    QByteArray request(const QByteArray &text)
    {
        socket.write(text);
        socket.flush();
        in.clear();
        QElapsedTimer deadline;
        deadline.start();
        while (deadline.elapsed() < 5000) {
            pump(10);
            const int headerEnd = int(in.indexOf("\r\n\r\n"));
            if (headerEnd < 0) {
                if (socket.state() == QAbstractSocket::UnconnectedState) break;
                continue;
            }
            // Wait for the HTTP response, rather than assuming the runner
            // delivered it within a fixed sleep. WebSocket upgrades end here.
            if (in.startsWith("HTTP/1.1 101")) break;
            const QByteArray header = in.left(headerEnd).toLower();
            const int lengthAt = int(header.indexOf("\r\ncontent-length:"));
            if (lengthAt >= 0) {
                const int valueAt = lengthAt + int(sizeof("\r\ncontent-length:") - 1);
                const int lineEnd = int(header.indexOf("\r\n", valueAt));
                bool valid = false;
                const auto size = header.mid(valueAt, lineEnd < 0 ? -1 : lineEnd - valueAt).trimmed().toLongLong(&valid);
                if (valid && size >= 0 && in.size() - headerEnd - 4 >= size) break;
            }
            if (socket.state() == QAbstractSocket::UnconnectedState) break;
        }
        return in;
    }
    QByteArray upgrade(const QByteArray &path, const QByteArray &origin = {}, const QByteArray &host = "127.0.0.1")
    {
        QByteArray r = "GET " + path + " HTTP/1.1\r\nHost: " + host + "\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
                       "Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\nSec-WebSocket-Version: 13\r\n";
        if (!origin.isEmpty()) r += "Origin: " + origin + "\r\n";
        return request(r + "\r\n");
    }
    // A masked text frame, as a browser sends it
    void sendText(const QByteArray &payload)
    {
        const char mask[4] = {0x12, 0x34, 0x56, 0x78};
        QByteArray f;
        f.append(char(0x81));
        if (payload.size() < 126) {
            f.append(char(0x80 | payload.size()));
        } else { // a longer frame: its length in two more bytes, as a browser sends it
            f.append(char(0x80 | 126));
            f.append(char(payload.size() >> 8));
            f.append(char(payload.size() & 0xFF));
        }
        f.append(mask, 4);
        for (int i = 0; i < payload.size(); ++i) f.append(char(payload[i] ^ mask[i & 3]));
        socket.write(f);
        socket.flush();
    }
    // The server's text frames received so far, as JSON
    QList<QJsonObject> messages()
    {
        QList<QJsonObject> out;
        QByteArray rest = in;
        const int header = int(rest.indexOf("\r\n\r\n"));
        if (rest.startsWith("HTTP/1.1 101") && header >= 0) rest.remove(0, header + 4);
        while (rest.size() >= 2) {
            quint64 len = quint8(rest[1]) & 0x7F;
            int pos = 2;
            if (len == 126) {
                if (rest.size() < 4) break;
                len = qFromBigEndian<quint16>(rest.constData() + 2);
                pos = 4;
            } else if (len == 127) {
                if (rest.size() < 10) break;
                len = qFromBigEndian<quint64>(rest.constData() + 2);
                pos = 10;
            }
            if (quint64(rest.size()) < quint64(pos) + len) break;
            out << QJsonDocument::fromJson(rest.mid(pos, int(len))).object();
            rest.remove(0, pos + int(len));
        }
        return out;
    }
};
