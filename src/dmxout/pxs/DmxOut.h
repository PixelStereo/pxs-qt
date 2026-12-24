#pragma once
// The DMX outputs of an application, Art-Net and sACN, are pxs-core's: what an output is (its settings, checked and saved as JSON:
// pxs/core/dmx/output.h) and what streams them on a thread of its own (pxs/core/net/dmx_sender.h). Here are the names an application uses
// and what takes a Qt value.
// Universes are numbered from 1 everywhere in the application, as on the consoles; only the packets have the protocol's numbering
// (Art-Net from 0).
#include <pxs/Dmx.h>
#include <pxs/core/net/dmx_sender.h>

#include <QByteArray>
#include <QHostAddress>
#include <QJsonDocument>
#include <QJsonObject>

namespace pxs::dmx {

using pxs::core::dmx::Delivery;
using pxs::core::dmx::Output;
using pxs::core::dmx::Protocol;
using pxs::core::dmx::Transmission;
using pxs::core::dmx::Universes;
using Sender = pxs::core::net::DmxThread;
using OutputState = Sender::State;

inline QJsonObject outputToJson(const Output &output)
{
    return QJsonDocument::fromJson(QByteArray::fromStdString(pxs::core::dmx::toJson(output))).object();
}

inline Output outputFromJson(const QJsonObject &json)
{
    return pxs::core::dmx::outputFromJson(QJsonDocument(json).toJson(QJsonDocument::Compact).toStdString()).value_or(Output{});
}

// A frame heard from there is one the sender sent
inline bool ownsFrame(const Sender &sender, const Frame &frame, const QHostAddress &from, quint16 port)
{
    return sender.owns(frame, {.ip = from.toIPv4Address(), .port = port});
}

} // namespace pxs::dmx
