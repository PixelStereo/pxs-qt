#pragma once
// A client of one OSCQuery device, in Qt's types and signals: reads its description (HOST_INFO, then the tree), follows the values it is
// asked to (LISTEN over the device's WebSocket; on a device that does not push, the values are asked for a few times a second) and writes to
// it over OSC (UDP, to the OSC_PORT its HOST_INFO gives). The tree and the values are in tree().
//
// What does it is pxs-core's net::OscQueryClient, on the loop the application runs (pxs::LoopPump, or pxs::App's own): its sockets, its
// WebSocket, its polling. This keeps the tree in Qt's types and turns its callbacks into signals.
#include "RemoteTree.h"

#include <OscCodec.h>

#include <pxs/core/net/client.h>

#include <QJsonArray>
#include <QObject>
#include <QString>

namespace pxs::oscquery {

class Client : public QObject {
    Q_OBJECT
public:
    enum class State { Idle, Connecting, Ready, Failed };

    // `loop` outlives the client; the signals come from it, on the thread that runs it
    explicit Client(pxs::core::net::Loop &loop, QObject *parent = nullptr);
    ~Client() override;

    // `host`: a name or an address; the device's OSCQuery HTTP port. The tree arrives with ready()
    void open(const QString &host, quint16 httpPort);
    void close();
    State state() const;
    const RemoteTree &tree() const { return m_tree; }
    QString name() const;                          // HOST_INFO NAME
    QString host() const { return m_host; }
    quint16 oscPort() const { return m_core.oscPort(); }
    bool pushes() const { return m_core.pushes(); } // the device sends the values it is asked to listen to (else they are polled)

    // The values of these addresses are followed: valueChanged() says each change
    void listen(const QString &path);
    void ignore(const QString &path);
    // Writes: the arguments of a node, over OSC (false: no such leaf, not writable, or not ready)
    bool write(const QString &path, const QJsonArray &values);
    void refresh(); // the tree again

    // The values of a node's arguments as OSC arguments of its type tags, and back (public for tests)
    static osc::Message toMessage(const RemoteNode &node, const QJsonArray &values);
    static QJsonArray toJson(const osc::Message &message);

signals:
    void ready();                                                  // the tree is here
    void treeChanged();                                            // and it changed
    void valueChanged(const QString &path, const QJsonArray &value);
    void failed(const QString &reason);

private:
    void syncTree();

    pxs::core::net::OscQueryClient m_core;
    RemoteTree m_tree; // pxs-core's, converted: what the signals have said
    QString m_host;
};

} // namespace pxs::oscquery
