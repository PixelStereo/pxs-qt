#pragma once
// A device's parameters as the controls' views see them (pxs/ControlList.h): a control bound to an address of the device reads
// the value last known (Client::listen keeps it up) and writes over OSC. One device per source: the scope is not used.
#include "Client.h"

#include <pxs/Convert.h>
#include <pxs/ControlList.h>

namespace pxs::oscquery {

class RemoteSource final : public controls::ParameterSource {
public:
    explicit RemoteSource(Client *client) : m_client(client) {}

    bool info(quint64, const QString &path, controls::ParamInfo *out) const override
    {
        const auto *n = m_client->tree().find(convert::toUtf8(path));
        return n && n->toParamInfo(out);
    }
    QJsonValue value(quint64, const QString &path) const override
    {
        const auto *n = m_client->tree().find(convert::toUtf8(path));
        return n && !n->value.empty() ? convert::toJson(n->value[0]) : QJsonValue(QJsonValue::Undefined);
    }
    quint64 received(quint64, const QString &path) const override
    {
        const auto *n = m_client->tree().find(convert::toUtf8(path));
        return n ? n->hits : 0;
    }
    bool setNumber(quint64, const QString &path, double v) override { return m_client->write(path, {core::Value(v)}); }
    bool setJson(quint64, const QString &path, const QJsonValue &v) override
    {
        const auto *n = m_client->tree().find(convert::toUtf8(path));
        if (n && core::oscquery::isMomentaryAction(n->type, n->access)) return m_client->write(path, {});
        return m_client->write(path, {convert::fromJson(v)});
    }

private:
    Client *m_client;
};

} // namespace pxs::oscquery
