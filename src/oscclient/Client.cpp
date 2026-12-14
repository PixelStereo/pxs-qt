#include "pxs/Client.h"

#include <pxs/Convert.h>

namespace pxs::oscquery {

Client::Client(pxs::core::net::Loop &loop, QObject *parent) : QObject(parent), m_core(loop)
{
    m_core.ready = [this] { emit ready(); };
    m_core.treeChanged = [this] { emit treeChanged(); };
    m_core.valueChanged = [this](const std::string &path, const core::ValueList &value) {
        emit valueChanged(convert::fromUtf8(path), value);
    };
    m_core.failed = [this](const std::string &reason) { emit failed(convert::fromUtf8(reason)); };
}

Client::~Client() { m_core.close(); }

void Client::open(const QString &host, quint16 httpPort)
{
    m_host = host;
    m_core.open(convert::toUtf8(host), httpPort);
}

void Client::close()
{
    m_core.close();
}

QString Client::name() const { return convert::fromUtf8(m_core.name()); }

void Client::listen(const QString &path) { m_core.listen(convert::toUtf8(path)); }
void Client::ignore(const QString &path) { m_core.ignore(convert::toUtf8(path)); }
void Client::refresh() { m_core.refresh(); }

bool Client::write(const QString &path, const core::ValueList &values)
{
    return m_core.write(convert::toUtf8(path), values);
}

} // namespace pxs::oscquery
