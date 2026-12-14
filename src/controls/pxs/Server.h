#pragma once
// The server of a controls page on Qt sockets: a small web server an application starts so that a phone, a tablet, a browser or one of its
// own windows can lay out and play its controls (ControlsPage.h), live both ways. All of it, the protocol, the code, the lock on wrong codes,
// the origin, undo, the clipboard and the physics, is pxs-core's (core::controls::Hub, whose header says it); what is here is a QTcpServer, the
// timers the hub asks for, and the page and its Content-Security-Policy. An application adds its own pages and messages through the hooks
// (servePage, message, tick), with a client named by its ClientId.
#include <pxs/core/controls/hub.h>

#include <QByteArray>
#include <QElapsedTimer>
#include <QHash>
#include <QJsonObject>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <memory>

class QTcpServer;
class QTcpSocket;

namespace pxs::controls {

using Backend = core::controls::Backend;
using ClientId = core::controls::ClientId;

class Server : public QObject
{
    Q_OBJECT
public:
    explicit Server(Backend *backend = nullptr, QObject *parent = nullptr);
    ~Server() override;

    // Port 0: chosen by the system. `pin` empty: no code asked. `listen`: the interface's address ("": all). False with status() when it cannot
    bool start(quint16 port, const QString &pin, const QString &listen = QString());
    void stop();
    bool isRunning() const;
    quint16 port() const;
    QString status() const { return m_status; }
    int clientCount() const { return m_hub.clientCount(); }
    virtual QStringList urls() const; // where to point a phone: one address per network interface
    static QString makePin(int digits = 6);
    static bool pinValid(const QString &pin); // 4 to 32 letters or digits (an empty one is "no code": start() takes it)
    void setName(const QString &name);        // what the status calls it ("Remote")
    void setPageTitle(const QString &title) { m_pageTitle = title; } // the page's title in a browser's tab
    // The controls page may be framed by a page of this same server (an application's front page with the page beside its own panel). Call before start()
    void setFrameable(bool on) { m_frameable = on; }
    // The size {w, h} in grid cells a control is given when it has no place yet, by widget ({"vfader": [2, 5], ...}); the page's own sizes for the others
    void setDefaultSizes(const QJsonObject &sizes);
    // How many words of an address (between slashes) a tile shows as its name: the last two by default, 1 to 4
    void setNameParts(int parts) { m_hub.setNameParts(parts); }
    // How the page behaves: "inspector" ("always": in edit mode the inspector is always there; "onDemand": it opens from a tile) and "physics" (the widget
    // a physics setting is given when it is added, an encoder by default)
    void setPageOptions(const QString &inspector, const QString &physicsWidget);
    // One current page for every client: a tab clicked on one page shows on all of them (off: each client has its own). The page is a top-level
    // Group's id; setCurrentPage tells everybody (an application's own command), pageShown says a client chose one
    void setSharedPage(bool on) { m_hub.setSharedPage(on); }
    bool sharedPage() const { return m_hub.sharedPage(); }
    quint64 currentPage() const { return m_hub.currentPage(); }
    void setCurrentPage(quint64 id);
    // The largest message a client may send (4 KB: a control's settings). An application that takes a whole document raises it
    void setMaxFrame(quint64 bytes) { m_hub.setMaxFrame(bytes); }
    // How long a connection may stay without having become a WebSocket (or a request answered): a socket that says nothing is dropped
    void setIdleTimeout(int ms) { m_hub.setIdleTimeout(ms); }

    // The controls page as served, and the policy that lets only its code run
    static QByteArray page(const QString &title);
    // `extra`: more directives (an application's page that frames this one: "frame-src 'self'")
    static QByteArray policy(const QByteArray &script, const QByteArray &style, const QByteArray &extra = {}, bool frameable = false);

signals:
    void clientsChanged(int count);
    void layoutEdited(); // a client laid the page out, set a tile or removed a control: the application is modified
    void controlMoved(); // a control was set from a client
    void pageShown(quint64 id); // the current page changed (a client chose it, or setCurrentPage)

protected:
    // Hooks: another page of the application (true: served as `html` under `csp`), another message of a client (true: taken), what to do
    // every 50 ms before the controls, a client gone
    virtual bool hasShowPage() const { return false; } // the application serves a /show page: the page links to it
    virtual bool servePage(const QString &path, QByteArray *html, QByteArray *csp);
    virtual bool message(ClientId client, const QString &type, const QJsonObject &o);
    virtual void tick();
    virtual void clientGone(ClientId client);
    void setBackend(Backend *backend) { m_hub.setBackend(backend); } // for an application that makes its backend after the server
    void sendText(ClientId client, const QByteArray &json);
    QList<ClientId> websockets() const;
    void checkpoint(const QString &what = QString()); // before a change of the page: what undo goes back to (the same `what` in a row: one step)
    bool undo();
    bool redo();
    void leaveControls(ClientId client); // this client has pages of its own: the controls are not pushed to it

private:
    struct Bridge;
    void onConnection();
    void flush(); // write what the hub has to say, close what it closed, start or stop the physics' timer
    qint64 now() const { return m_clock.elapsed(); }

    std::unique_ptr<Bridge> m_bridge;
    core::controls::Hub m_hub;
    QTcpServer *m_server = nullptr;
    QHash<ClientId, QTcpSocket *> m_sockets;
    QTimer m_timer, m_physics;
    QElapsedTimer m_clock;
    QString m_status, m_name = QStringLiteral("Remote"), m_pageTitle = QStringLiteral("Controls");
    bool m_frameable = false;
};

} // namespace pxs::controls
