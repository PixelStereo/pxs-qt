#include "pxs/Client.h"

#include <pxs/Convert.h>

namespace pxs::oscquery {

namespace {
namespace oq = core::oscquery;

// What a node is for a write: pxs-core's shape of it, with what the decision looks at
core::oscquery::RemoteNode portable(const RemoteNode &n)
{
    core::oscquery::RemoteNode c;
    c.path = convert::toUtf8(n.path);
    c.type = n.type.toLatin1().toStdString();
    c.access = n.access;
    if (!n.children.empty()) c.children[std::string()] = {};
    return c;
}

core::ValueList values(const QJsonArray &a)
{
    core::ValueList out;
    for (const QJsonValue &v : a) out.push_back(convert::fromJson(v));
    return out;
}

QJsonArray jsonOf(const core::ValueList &list)
{
    QJsonArray out;
    for (const core::Value &v : list) out.append(convert::toJson(v));
    return out;
}
} // namespace

Client::Client(pxs::core::net::Loop &loop, QObject *parent) : QObject(parent), m_core(loop)
{
    m_core.ready = [this] {
        syncTree();
        emit ready();
    };
    m_core.treeChanged = [this] {
        syncTree();
        emit treeChanged();
    };
    m_core.valueChanged = [this](const std::string &path, const core::ValueList &value) {
        const QString qpath = convert::fromUtf8(path);
        const QJsonArray told = jsonOf(value);
        if (m_tree.setValue(qpath, told)) emit valueChanged(qpath, told);
    };
    m_core.failed = [this](const std::string &reason) { emit failed(convert::fromUtf8(reason)); };
}

Client::~Client() { m_core.close(); }

void Client::syncTree() { m_tree.assign(m_core.tree()); }

void Client::open(const QString &host, quint16 httpPort)
{
    m_tree.clear();
    m_host = host;
    m_core.open(convert::toUtf8(host), httpPort);
}

void Client::close()
{
    m_core.close();
    m_tree.clear();
}

Client::State Client::state() const
{
    switch (m_core.state()) {
    case core::net::OscQueryClient::State::Idle: return State::Idle;
    case core::net::OscQueryClient::State::Connecting: return State::Connecting;
    case core::net::OscQueryClient::State::Ready: return State::Ready;
    case core::net::OscQueryClient::State::Failed: return State::Failed;
    }
    return State::Idle;
}

QString Client::name() const { return convert::fromUtf8(m_core.name()); }

void Client::listen(const QString &path) { m_core.listen(convert::toUtf8(path)); }
void Client::ignore(const QString &path) { m_core.ignore(convert::toUtf8(path)); }
void Client::refresh() { m_core.refresh(); }

bool Client::write(const QString &path, const QJsonArray &arguments)
{
    const std::string where = convert::toUtf8(path);
    if (!m_core.write(where, values(arguments))) return false;
    // What it holds now, as far as this client knows (a device that pushes will confirm): pxs-core has put it in its tree
    if (const oq::RemoteNode *n = m_core.tree().find(where); n && !n->value.empty()) {
        const QJsonArray held = jsonOf(n->value);
        const RemoteNode *mine = m_tree.find(path);
        if (mine && mine->value != held) m_tree.setValue(path, held);
    }
    return true;
}

QJsonArray Client::toJson(const osc::Message &m)
{
    // A message has one argument for each tag, with or without data; the brackets of an array are not values
    QJsonArray out;
    for (const core::Value &v : oq::fromMessage(convert::toCore(m))) out.append(convert::toJson(v));
    return out;
}

osc::Message Client::toMessage(const RemoteNode &node, const QJsonArray &arguments)
{
    return convert::fromCore(oq::toMessage(portable(node), values(arguments)));
}

} // namespace pxs::oscquery
