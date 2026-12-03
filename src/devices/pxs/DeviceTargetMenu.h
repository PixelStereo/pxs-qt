#pragma once

#include <pxs/Parameter.h>
#include <pxs/core/device/device.h>

#include <functional>

class QMenu;
class QObject;
class QUndoStack;

namespace pxs::devices {

class Devices;

// Declares an address on a device, when the menu asks for a new one: true when it was added. The host does it with
// Devices::addAddress, inside its own undo step if it has one.
using DeclareAddress = std::function<bool(quint64 device, const pxs::core::device::Address &address)>;

// The usual `declare`: Devices::addAddress, one undo step on `undo` ("New Address") when there is a stack
DeclareAddress declareOnDevices(Devices *devices, QUndoStack *undo = nullptr);

// Adds a device submenu for each registered device, with writable parameters grouped by address.
// With `declare`, the submenu of an OSC or a MIDI device made by hand ends with "New address…" ("New message…"): an address asked for
// there is declared on the device and selected, so no visit to the manager comes first. Without it, the menu only lists.
void addDeviceTargets(QMenu *menu, const Devices &devices, QObject *context,
                      const std::function<void(quint64, const ParamInfo &)> &select,
                      quint64 selectedDevice = 0, const QString &selectedPath = {}, const DeclareAddress &declare = {});
void addDeviceSources(QMenu *menu, const Devices &devices, QObject *context,
                      const std::function<void(quint64, const ParamInfo &)> &select,
                      quint64 selectedDevice = 0, const QString &selectedPath = {}, const DeclareAddress &declare = {});

} // namespace pxs::devices
