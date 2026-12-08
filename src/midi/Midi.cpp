#include "pxs/Midi.h"

#include <QRegularExpression>

#include <map>
#include <mutex>
#include <set>

namespace {

// ALSA names its ports "Client:Port 20:0": the numbers change from a boot to the next, the names do not
QString baseName(const QString &port)
{
    static const QRegularExpression numbers(QStringLiteral("\\s+\\d+:\\d+$"));
    return QString(port).remove(numbers);
}

// The virtual ports this application made, by the name it gave them
std::mutex &ownMutex()
{
    static std::mutex m;
    return m;
}
std::multiset<QString> &ownNames()
{
    static std::multiset<QString> names;
    return names;
}
[[maybe_unused]] void addOwn(const QString &name)
{
    std::lock_guard<std::mutex> lock(ownMutex());
    ownNames().insert(name);
}
[[maybe_unused]] void removeOwn(const QString &name)
{
    std::lock_guard<std::mutex> lock(ownMutex());
    const auto it = ownNames().find(name);
    if (it != ownNames().end()) ownNames().erase(it);
}

} // namespace

// As a port list names it: its name, with ALSA's numbers, or after its client's name ("NyxMap:NyxMap Midi Out 128:0")
bool pxs::midi::isOwnPort(const QString &port)
{
    const QString base = baseName(port);
    std::lock_guard<std::mutex> lock(ownMutex());
    for (const QString &own : ownNames())
        if (base == own || base.endsWith(QLatin1Char(':') + own)) return true;
    return false;
}

#ifdef PXS_HAS_RTMIDI
#include <RtMidi.h>

namespace {
QByteArray &clientName()
{
    static QByteArray name = "pxs"; // the name other software sees
    return name;
}
} // namespace
#define kClient clientName().constData()

// Errors are told by the calls' results; RtMidi's warnings (no port…) are not printed
static void quiet(RtMidiError::Type, const std::string &, void *) {}
// An error a call reports through the callback only (a virtual port: isPortOpen() stays false even when it is made)
static void record(RtMidiError::Type t, const std::string &m, void *error)
{
    if (t != RtMidiError::WARNING && t != RtMidiError::DEBUG_WARNING) *static_cast<std::string *>(error) = m;
}

template <class Port> static std::unique_ptr<Port> makePort()
{
    auto p = std::make_unique<Port>(RtMidi::UNSPECIFIED, kClient);
    p->setErrorCallback(&quiet);
    return p;
}

template <class Port> static QStringList portNames()
{
    QStringList out;
    try {
        auto p = makePort<Port>();
        const unsigned n = p->getPortCount();
        for (unsigned i = 0; i < n; ++i) {
            const QString name = QString::fromStdString(p->getPortName(i));
            if (!name.isEmpty() && !name.startsWith(QLatin1String(kClient) + QLatin1Char(':')) && !pxs::midi::isOwnPort(name))
                out << name; // not ours
        }
    } catch (const RtMidiError &) {
    }
    return out;
}

// The port of that name (empty: the first one; else the same name but its numbers), -1 when there is none
template <class Port> static int portIndex(Port &p, const QString &name)
{
    const unsigned n = p.getPortCount();
    if (n == 0) return -1;
    if (name.isEmpty()) return 0;
    for (unsigned i = 0; i < n; ++i)
        if (QString::fromStdString(p.getPortName(i)) == name) return int(i);
    for (unsigned i = 0; i < n; ++i)
        if (baseName(QString::fromStdString(p.getPortName(i))) == baseName(name)) return int(i);
    return -1;
}

// What the user reads: no MIDI system (Linux without the ALSA sequencer), else RtMidi's words
static QString message(const RtMidiError &e)
{
    if (e.getType() == RtMidiError::DRIVER_ERROR) return QStringLiteral("no MIDI system on this machine");
    return QString::fromStdString(e.getMessage());
}

bool pxs::midi::available() { return true; }
void pxs::midi::setClientName(const QString &name) { clientName() = name.toUtf8(); }

bool pxs::midi::virtualPorts()
{
#if defined(__APPLE__) || defined(__linux__)
    return true;
#else
    return false;
#endif
}
QStringList pxs::midi::outputNames() { return portNames<RtMidiOut>(); }
QStringList pxs::midi::inputNames() { return portNames<RtMidiIn>(); }

struct pxs::midi::Output::Impl {
    std::mutex sending; // the devices and the timecode's MTC may send on one virtual port from two threads
    std::unique_ptr<RtMidiOut> port;
    QString name;
    bool own = false; // a virtual port: its name is ours
    ~Impl()
    {
        if (own) removeOwn(name);
    }
};

pxs::midi::Output::Output() : d(std::make_unique<Impl>()) {}
pxs::midi::Output::~Output() = default;

bool pxs::midi::Output::open(const QString &name, QString *err)
{
    try {
        d->port = makePort<RtMidiOut>();
        const int i = portIndex(*d->port, name);
        if (i < 0) {
            if (err) *err = name.isEmpty() ? QStringLiteral("no MIDI output") : QStringLiteral("MIDI output \"%1\" not found").arg(name);
            d->port.reset();
            return false;
        }
        d->name = QString::fromStdString(d->port->getPortName(unsigned(i)));
        d->port->openPort(unsigned(i), kClient);
        if (!d->port->isPortOpen()) {
            if (err) *err = QStringLiteral("MIDI output \"%1\" refused").arg(d->name);
            d->port.reset();
            return false;
        }
        return true;
    } catch (const RtMidiError &e) {
        if (err) *err = message(e);
        d->port.reset();
        return false;
    }
}

bool pxs::midi::Output::openVirtual(const QString &name, QString *err)
{
    if (!virtualPorts()) {
        if (err) *err = QStringLiteral("no virtual MIDI ports on this system");
        return false;
    }
    try {
        d->port = makePort<RtMidiOut>();
        // RtMidi never counts a virtual port as open (isPortOpen() is about connections to others' ports): a failure
        // is only reported to the error callback
        std::string failed;
        d->port->setErrorCallback(&record, &failed);
        d->port->openVirtualPort(name.toStdString());
        d->port->setErrorCallback(&quiet);
        if (!failed.empty()) {
            if (err) *err = QStringLiteral("cannot make the virtual port \"%1\": %2").arg(name, QString::fromStdString(failed));
            d->port.reset();
            return false;
        }
        d->name = name;
        d->own = true;
        addOwn(name);
        return true;
    } catch (const RtMidiError &e) {
        if (err) *err = message(e);
        d->port.reset();
        return false;
    }
}

void pxs::midi::Output::send(const std::vector<uint8_t> &msg)
{
    std::lock_guard<std::mutex> lock(d->sending);
    if (!d->port) return;
    try {
        d->port->sendMessage(msg.data(), msg.size());
    } catch (const RtMidiError &) {
    }
}

QString pxs::midi::Output::name() const { return d->name; }

struct pxs::midi::Input::Impl {
    std::unique_ptr<RtMidiIn> port;
    Callback cb;
    QString name;
    bool own = false; // a virtual port: its name is ours
    static void received(double, std::vector<unsigned char> *msg, void *self)
    {
        auto *impl = static_cast<Impl *>(self);
        if (msg && !msg->empty() && impl->cb) impl->cb(msg->data(), msg->size());
    }
};

pxs::midi::Input::Input() : d(std::make_unique<Impl>()) {}
pxs::midi::Input::~Input()
{
    if (d->port) {
        try {
            d->port->cancelCallback();
            d->port->closePort();
        } catch (const RtMidiError &) {
        }
    }
    if (d->own) removeOwn(d->name);
}

bool pxs::midi::Input::open(const QString &name, Callback cb, QString *err)
{
    try {
        d->port = makePort<RtMidiIn>();
        const int i = portIndex(*d->port, name);
        if (i < 0) {
            if (err) *err = name.isEmpty() ? QStringLiteral("no MIDI input") : QStringLiteral("MIDI input \"%1\" not found").arg(name);
            d->port.reset();
            return false;
        }
        d->cb = std::move(cb);
        d->port->openPort(unsigned(i), kClient);
        d->port->ignoreTypes(false, false, true); // SysEx (MTC full frames) and time code kept, active sensing not
        d->port->setCallback(&Impl::received, d.get());
        d->name = QString::fromStdString(d->port->getPortName(unsigned(i)));
        return true;
    } catch (const RtMidiError &e) {
        if (err) *err = message(e);
        d->port.reset();
        return false;
    }
}

bool pxs::midi::Input::openVirtual(const QString &name, Callback cb, QString *err)
{
    if (!virtualPorts()) {
        if (err) *err = QStringLiteral("no virtual MIDI ports on this system");
        return false;
    }
    try {
        d->port = makePort<RtMidiIn>();
        std::string failed; // told through the error callback only, as for an output
        d->port->setErrorCallback(&record, &failed);
        d->port->openVirtualPort(name.toStdString());
        d->port->setErrorCallback(&quiet);
        if (!failed.empty()) {
            if (err) *err = QStringLiteral("cannot make the virtual port \"%1\": %2").arg(name, QString::fromStdString(failed));
            d->port.reset();
            return false;
        }
        d->cb = std::move(cb);
        d->port->ignoreTypes(false, false, true);
        d->port->setCallback(&Impl::received, d.get());
        d->name = name;
        d->own = true;
        addOwn(name);
        return true;
    } catch (const RtMidiError &e) {
        if (err) *err = message(e);
        d->port.reset();
        return false;
    }
}

QString pxs::midi::Input::name() const { return d->name; }

#else // no MIDI backend

bool pxs::midi::available() { return false; }
void pxs::midi::setClientName(const QString &) {}
bool pxs::midi::virtualPorts() { return false; }
QStringList pxs::midi::outputNames() { return {}; }
QStringList pxs::midi::inputNames() { return {}; }
struct pxs::midi::Output::Impl {};
pxs::midi::Output::Output() : d(std::make_unique<Impl>()) {}
pxs::midi::Output::~Output() = default;
bool pxs::midi::Output::open(const QString &, QString *err)
{
    if (err) *err = QStringLiteral("built without MIDI");
    return false;
}
bool pxs::midi::Output::openVirtual(const QString &, QString *err)
{
    if (err) *err = QStringLiteral("built without MIDI");
    return false;
}
void pxs::midi::Output::send(const std::vector<uint8_t> &) {}
QString pxs::midi::Output::name() const { return {}; }
struct pxs::midi::Input::Impl {};
pxs::midi::Input::Input() : d(std::make_unique<Impl>()) {}
pxs::midi::Input::~Input() = default;
bool pxs::midi::Input::open(const QString &, Callback, QString *err)
{
    if (err) *err = QStringLiteral("built without MIDI");
    return false;
}
bool pxs::midi::Input::openVirtual(const QString &, Callback, QString *err)
{
    if (err) *err = QStringLiteral("built without MIDI");
    return false;
}
QString pxs::midi::Input::name() const { return {}; }

#endif

// ---- the application's own ports, shared

struct pxs::midi::SharedInput::Impl {
    std::mutex listening;
    std::map<int, Callback> listeners;
    int next = 1;
    Input port; // last: closed first, before the listeners go
};

pxs::midi::SharedInput::SharedInput() : d(std::make_unique<Impl>()) {}
pxs::midi::SharedInput::~SharedInput() = default;

int pxs::midi::SharedInput::listen(Callback cb)
{
    std::lock_guard<std::mutex> lock(d->listening);
    const int token = d->next++;
    d->listeners[token] = std::move(cb);
    return token;
}

void pxs::midi::SharedInput::stop(int token)
{
    std::lock_guard<std::mutex> lock(d->listening);
    d->listeners.erase(token);
}

QString pxs::midi::SharedInput::name() const { return d->port.name(); }

bool pxs::midi::SharedInput::open(const QString &name, bool virtualPort, QString *error)
{
    const auto dispatch = [impl = d.get()](const uint8_t *msg, size_t len) {
        std::lock_guard<std::mutex> listening(impl->listening);
        for (const auto &listener : impl->listeners) listener.second(msg, len);
    };
    return virtualPort ? d->port.openVirtual(name, dispatch, error) : d->port.open(name, dispatch, error);
}

namespace {
std::mutex &poolMutex()
{
    static std::mutex m;
    return m;
}
std::map<QString, std::weak_ptr<pxs::midi::SharedInput>> &virtualInputPool()
{
    static std::map<QString, std::weak_ptr<pxs::midi::SharedInput>> pool;
    return pool;
}

// The pool's port of that name, else a new one `open` opens. The lock is never held while a port opens: on macOS RtMidi turns
// the main run loop then, where a queued call or a timer may ask for a port again (or another thread may). Who comes second
// takes the port already pooled, and its own is closed.
template <class Port, class Open>
std::shared_ptr<Port> pooled(std::map<QString, std::weak_ptr<Port>> &pool, const QString &name, QString *err, Open open)
{
    {
        std::lock_guard<std::mutex> lock(poolMutex());
        const auto it = pool.find(name);
        if (it != pool.end())
            if (auto held = it->second.lock()) return held;
    }
    auto port = std::make_shared<Port>(); // before the lock: a port not kept is closed once it is released
    QString failure;
    const bool opened = open(*port, &failure);
    std::lock_guard<std::mutex> lock(poolMutex());
    auto &entry = pool[name];
    if (auto held = entry.lock()) return held; // even when ours was refused (a port that opens only once)
    if (!opened) {
        pool.erase(name);
        if (err) *err = failure;
        return {};
    }
    entry = port;
    return port;
}
} // namespace

std::shared_ptr<pxs::midi::Output> pxs::midi::virtualOutput(const QString &name, QString *err)
{
    static std::map<QString, std::weak_ptr<Output>> pool;
    return pooled(pool, name, err, [&](Output &out, QString *failure) { return out.openVirtual(name, failure); });
}

std::shared_ptr<pxs::midi::SharedInput> pxs::midi::virtualInput(const QString &name, QString *err)
{
    return pooled(virtualInputPool(), name, err,
                  [&](SharedInput &in, QString *failure) { return in.open(name, true, failure); });
}

std::shared_ptr<pxs::midi::SharedInput> pxs::midi::openInput(const QString &name, QString *err)
{
    const auto portName = name.isEmpty() ? inputNames().value(0) : name;
    if (portName.isEmpty() || isOwnPort(portName)) {
        if (err) *err = QStringLiteral("No matching hardware MIDI input");
        return {};
    }
    static std::map<QString, std::weak_ptr<SharedInput>> pool;
    return pooled(pool, portName, err,
                  [&](SharedInput &in, QString *failure) { return in.open(portName, false, failure); });
}

std::vector<std::shared_ptr<pxs::midi::SharedInput>> pxs::midi::openVirtualInputs()
{
    std::vector<std::shared_ptr<SharedInput>> inputs;
    std::lock_guard<std::mutex> lock(poolMutex());
    auto &pool = virtualInputPool();
    for (auto it = pool.begin(); it != pool.end();) {
        if (auto input = it->second.lock()) {
            inputs.push_back(std::move(input));
            ++it;
        } else {
            it = pool.erase(it);
        }
    }
    return inputs;
}
