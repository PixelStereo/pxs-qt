// Devices: what comes in: the receivers of OSC, MIDI and DMX, and the routing of pxs-core over the devices.
#include <pxs/Devices.h>

#include <pxs/Client.h>
#include <pxs/DmxNet.h>
#include <pxs/Midi.h>
#include <pxs/core/dmx/frame.h>

#include <QHostInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QNetworkDatagram>
#include <QNetworkInterface>
#include <QPointer>
#include <QTimer>

#include <algorithm>
#include <cmath>
#include <tuple>
#include <type_traits>
#include "DevicesInternal.h"
#include "Transports.h"
#include "DmxBoard.h"
#include "Receivers.h"
#include "SendState.h"

namespace pxs::devices {

namespace {
// pxs-core's patching and routing over these devices: what they change goes through the same calls as a change of the user's
class DevicesStore : public core::Store
{
public:
    explicit DevicesStore(Devices &devices) : m_devices(devices) {}
    const core::Device *device(std::uint64_t id) const override { return m_devices.find(id); }
    const core::Endpoint *endpoint(std::uint64_t id) const override { return m_devices.endpoint(id); }
    std::vector<const core::Device *> devices() const override { return m_devices.all(); }
    std::vector<const core::Endpoint *> endpoints() const override { return m_devices.endpoints(); }
    std::uint64_t addEndpoint(core::Endpoint endpoint) override { return m_devices.addEndpoint(std::move(endpoint)); }
    bool setEndpoint(const core::Endpoint &endpoint) override { return m_devices.setEndpoint(endpoint); }
    void removeEndpoint(std::uint64_t id) override { m_devices.removeEndpoint(id); }
    bool setDevice(const core::Device &device) override { return m_devices.set(device); }
    void removeDevice(std::uint64_t id) override { m_devices.remove(id); }

private:
    Devices &m_devices;
};
} // namespace

void Devices::setMuted(Kind kind, bool muted)
{
    if (m_mute.set(kind, muted)) emit muteChanged();
}

Devices::Devices(pxs::core::net::Loop &loop, const QString &selfName, quint16 selfPort, QObject *parent)
    : QObject(parent), m_loop(loop), m_selfName(selfName), m_selfPort(selfPort), m_store(std::make_unique<DevicesStore>(*this))
{
    m_board = std::make_unique<DmxBoard>();
    m_transports = std::make_unique<Transports>();
    m_receivers = std::make_unique<Receivers>(Receivers::Host{
        m_registry, m_transports->virtualIn, [this](quint64 id) { return endpointAt(id); }, [this]() -> const auto & { return m_board->outputs(); },
        [this] { return m_selfOscPort; }, [this](quint16 port) { return m_transports->sends(port); },
        [this](const pxs::dmx::Frame &frame, const QHostAddress &from, quint16 port) { return ownsDmxFrame(frame, from, port); }});
    connect(m_receivers.get(), &Receivers::received, this, &Devices::received, Qt::DirectConnection);
    connect(m_receivers.get(), &Receivers::timecodeReceived, this, &Devices::timecodeReceived, Qt::DirectConnection);
    connect(this, &Devices::changed, m_receivers.get(), &Receivers::sync, Qt::DirectConnection);
    m_memory = std::make_unique<SendState>();
    m_lookAgain.setSingleShot(true);
    m_lookAgain.setInterval(2000);
    connect(&m_lookAgain, &QTimer::timeout, this, &Devices::lookAgain);
    m_lookAgain.start();
}

Devices::~Devices() { m_receivers.reset(); } // before what it reads

void Devices::setOwnOscPort(quint16 port)
{
    m_selfOscPort = port;
    emit changed();
}

} // namespace pxs::devices
