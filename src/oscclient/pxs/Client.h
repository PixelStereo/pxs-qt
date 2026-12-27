#pragma once
// A client of one OSCQuery device, with Qt's signals: reads its description (HOST_INFO, then the tree), follows the values it is asked to
// (LISTEN over the device's WebSocket; on a device that does not push, the values are asked for a few times a second) and writes to it
// over OSC (UDP, to the OSC_PORT its HOST_INFO gives). The tree and the values are pxs-core's own (tree()).
//
// What does it is pxs-core's net::OscQueryClient, on the loop the application runs (pxs::LoopPump, or pxs::App's own): its sockets, its
// WebSocket, its polling. This turns its callbacks into signals; nothing of the tree is kept or converted here.
#include <pxs/core/net/client.h>

#include <QObject>
#include <QHash>
#include <QSet>
#include <QString>
#include <QStringList>

#include <functional>
#include <map>

namespace pxs::oscquery {

class Client : public QObject {
    Q_OBJECT
public:
    using State = pxs::core::net::OscQueryClient::State;

    // `loop` outlives the client; the signals come from it, on the thread that runs it
    explicit Client(pxs::core::net::Loop &loop, QObject *parent = nullptr);
    ~Client() override;

    // `host`: a name or an address; the device's OSCQuery HTTP port. The tree arrives with ready()
    void open(const QString &host, quint16 httpPort);
    void close();
    State state() const { return m_core.state(); }
    const pxs::core::oscquery::RemoteTree &tree() const { return m_core.tree(); }
    QString name() const;                          // HOST_INFO NAME
    QString host() const { return m_host; }
    quint16 oscPort() const { return m_core.oscPort(); }
    bool pushes() const { return m_core.pushes(); } // the device sends the values it is asked to listen to (else they are polled)

    // The values of these addresses are followed: valueChanged() says each change
    void listen(const QString &path);
    void ignore(const QString &path);
    // Writes: the arguments of a node, over OSC (false: no such leaf, not writable, or not ready)
    bool write(const QString &path, const pxs::core::ValueList &values);
    void watchRows(const QObject *view, const QSet<QString> &paths);
    void refresh(); // the tree again
    // The values of these addresses, asked of the device now: tree() holds what it had when it was read, or last pushed. `done` says those
    // that did not come within two and a half seconds; at once when there is nothing to ask. Those already followed are up to date
    void readValues(const QStringList &paths, std::function<void(const QSet<QString> &missing)> done);

signals:
    void ready();                                                  // the tree is here
    void treeChanged();                                            // and it changed
    void valueChanged(const QString &path, const pxs::core::ValueList &value);
    void written(const QString &path); // write() sent: tree() has the value, the device may tell nothing of it
    void failed(const QString &reason);

private:
    struct Reading {
        QSet<QString> missing;
        std::function<void(const QSet<QString> &)> done;
    };
    bool followed(const QString &path) const;
    void askNext();
    void arrived(const QString &path);
    void end(quint64 reading);
    void endReadings();

    std::map<quint64, Reading> m_readings;
    quint64 m_nextReading = 1;
    QStringList m_toAsk;
    QSet<QString> m_asked; // listened to until their value comes
    pxs::core::net::OscQueryClient m_core;
    QString m_host;
    QHash<const QObject *, QSet<QString>> m_views;
    QSet<QString> m_explicit;
};

} // namespace pxs::oscquery
