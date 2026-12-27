#include "pxs/Client.h"

#include <pxs/Convert.h>

#include <QPointer>
#include <QTimer>

#include <algorithm>
#include <utility>
#include <vector>

namespace pxs::oscquery {

Client::Client(pxs::core::net::Loop &loop, QObject *parent) : QObject(parent), m_core(loop)
{
    m_core.ready = [this] { emit ready(); };
    m_core.treeChanged = [this] { emit treeChanged(); };
    m_core.valueChanged = [this](const std::string &path, const core::ValueList &value) {
        const QString at = convert::fromUtf8(path);
        const QPointer<Client> alive(this);
        emit valueChanged(at, value);
        if (alive) arrived(at);
    };
    m_core.failed = [this](const std::string &reason) {
        const QPointer<Client> alive(this);
        endReadings();
        if (alive) emit failed(convert::fromUtf8(reason));
    };
}

Client::~Client() { m_core.close(); }

void Client::open(const QString &host, quint16 httpPort)
{
    m_views.clear();
    m_explicit.clear();
    endReadings();
    m_host = host;
    m_core.open(convert::toUtf8(host), httpPort);
}

void Client::close()
{
    m_core.close();
    endReadings();
}

bool Client::followed(const QString &path) const
{
    return m_explicit.contains(path) || std::any_of(m_views.begin(), m_views.end(), [&path](const auto &rows) { return rows.contains(path); });
}

void Client::readValues(const QStringList &paths, std::function<void(const QSet<QString> &)> done)
{
    if (state() != State::Ready) return done(QSet<QString>(paths.begin(), paths.end()));
    Reading reading;
    for (const auto &path : paths)
        if (!followed(path) || m_asked.contains(path)) reading.missing.insert(path);
    if (reading.missing.isEmpty()) return done({});
    for (const auto &path : std::as_const(reading.missing))
        if (!m_asked.contains(path) && !m_toAsk.contains(path)) m_toAsk.append(path);
    reading.done = std::move(done);
    const quint64 id = m_nextReading++;
    m_readings.emplace(id, std::move(reading));
    QTimer::singleShot(2500, this, [this, id] { end(id); });
    askNext();
}

// pxs-core asks a value once when it starts to follow it. A few at a time: it follows a bounded number of them, and the views need theirs
void Client::askNext()
{
    while (m_asked.size() < 32 && !m_toAsk.isEmpty()) {
        const QString path = m_toAsk.takeFirst();
        if (followed(path)) { // by a view, since: pxs-core has asked for it
            arrived(path);
            continue;
        }
        m_asked.insert(path);
        m_core.listen(convert::toUtf8(path));
    }
}

void Client::arrived(const QString &path)
{
    if (m_asked.remove(path) && !followed(path)) m_core.ignore(convert::toUtf8(path));
    std::vector<quint64> complete;
    for (auto &[id, reading] : m_readings)
        if (reading.missing.remove(path) && reading.missing.isEmpty()) complete.push_back(id);
    const QPointer<Client> alive(this);
    for (const quint64 id : complete) {
        end(id);
        if (!alive) return;
    }
    if (!m_toAsk.isEmpty()) askNext();
}

void Client::end(quint64 id)
{
    const auto it = m_readings.find(id);
    if (it == m_readings.end()) return;
    const Reading reading = std::move(it->second);
    m_readings.erase(it);
    for (const auto &path : reading.missing) { // given up, unless another reading waits for it
        if (std::any_of(m_readings.begin(), m_readings.end(), [&path](const auto &r) { return r.second.missing.contains(path); })) continue;
        m_toAsk.removeAll(path);
        if (m_asked.remove(path) && !followed(path)) m_core.ignore(convert::toUtf8(path));
    }
    reading.done(reading.missing);
}

void Client::endReadings()
{
    const QPointer<Client> alive(this);
    while (alive && !m_readings.empty()) end(m_readings.begin()->first);
}

QString Client::name() const { return convert::fromUtf8(m_core.name()); }

void Client::listen(const QString &path)
{
    m_explicit.insert(path);
    m_core.listen(convert::toUtf8(path));
}

void Client::ignore(const QString &path)
{
    m_explicit.remove(path);
    for (const auto &rows : std::as_const(m_views)) if (rows.contains(path)) return;
    m_core.ignore(convert::toUtf8(path));
}

void Client::watchRows(const QObject *view, const QSet<QString> &paths)
{
    if (m_views.value(view) == paths) return;
    const auto previous = m_views.take(view);
    if (!paths.isEmpty()) m_views.insert(view, paths);
    for (const auto &path : previous)
        if (!paths.contains(path) && !m_explicit.contains(path)) ignore(path);
    for (const auto &rows : std::as_const(m_views))
        for (const auto &path : rows) m_core.listen(convert::toUtf8(path));
}
void Client::refresh() { m_core.refresh(); }

bool Client::write(const QString &path, const core::ValueList &values)
{
    if (!m_core.write(convert::toUtf8(path), values)) return false;
    emit written(path);
    return true;
}

} // namespace pxs::oscquery
