#pragma once
// A device's parameters as the controls' views see them (pxs-core's controls list): a control bound to an address of the device reads
// the value last known (Client::listen keeps it up) and writes over OSC. One device per source: the scope is not used.
#include "Client.h"

#include <pxs/Convert.h>
#include <pxs/core/controls/list.h>

namespace pxs::oscquery {

class RemoteSource final : public core::controls::ParameterSource {
public:
    explicit RemoteSource(Client *client) : m_client(client) {}

    bool info(std::uint64_t, const std::string &path, core::controls::ParamInfo *out) const override
    {
        const auto *n = m_client->tree().find(path);
        return n && n->toParamInfo(out);
    }
    core::Value value(std::uint64_t, const std::string &path) const override
    {
        const auto *n = m_client->tree().find(path);
        return n && !n->value.empty() ? n->value[0] : core::Value();
    }
    std::uint64_t received(std::uint64_t, const std::string &path) const override
    {
        const auto *n = m_client->tree().find(path);
        return n ? n->hits : 0;
    }
    bool setNumber(std::uint64_t, const std::string &path, double v) override
    {
        return m_client->write(convert::fromUtf8(path), {core::Value(v)});
    }
    bool setValue(std::uint64_t, const std::string &path, const core::Value &v) override
    {
        const auto *n = m_client->tree().find(path);
        if (n && core::oscquery::isMomentaryAction(n->type, n->access)) return m_client->write(convert::fromUtf8(path), {});
        return m_client->write(convert::fromUtf8(path), {v});
    }

private:
    Client *m_client;
};

} // namespace pxs::oscquery
