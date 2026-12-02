#include <pxs/DeviceTargetMenu.h>
#include <pxs/Devices.h>

#include <QMenu>
#include <algorithm>

namespace pxs::devices {

namespace {

void addDeviceParameters(QMenu *menu, const Devices &devices, QObject *context,
                      const std::function<void(quint64, const ParamInfo &)> &select,
                      quint64 selectedDevice, const QString &selectedPath, bool input)
{
    using namespace pxs::core::device;
    for (const auto *device : devices.all()) {
        const auto receives = [](const Patch &p) { return p.direction == Direction::In; };
        if (input && ((device->kind != Kind::Midi && device->kind != Kind::Osc && device->kind != Kind::Dmx) ||
            std::none_of(device->patches.begin(), device->patches.end(), receives))) continue;
        const quint64 id = device->id;
        auto *sub = menu->addMenu(devices.nameOf(id));
        const bool online = !input ? devices.online(id) :
            std::any_of(device->patches.begin(), device->patches.end(), [&](const Patch &p) { return receives(p) && devices.patchOnline(p); });
        if (!online) sub->setTitle(sub->title() + QStringLiteral(" (offline)"));
        const auto params = devices.params(id);
        if (params.empty()) {
            sub->addAction(input ? QStringLiteral("No declared addresses") : QStringLiteral("No writable parameters"))->setEnabled(false);
            continue;
        }

        std::vector<std::string> paths;
        paths.reserve(params.size());
        for (const auto &p : params) paths.push_back(p.path.toStdString());

        const auto addParameter = [&](QMenu *into, QString title, std::size_t index) {
            const auto &p = params[index];
            auto *action = into->addAction(title, context, [select, id, p] { select(id, p); });
            action->setCheckable(true);
            action->setChecked(id == selectedDevice && p.path == selectedPath);
        };
        const auto addBranch = [&](const auto &self, QMenu *into, const ParameterNode &node) -> void {
            if (node.parameter) addParameter(into, params[*node.parameter].path, *node.parameter);
            for (const auto &[segment, child] : node.children) {
                const auto title = segment.empty() ? QStringLiteral("/") : QString::fromStdString(segment);
                if (child.children.empty() && child.parameter)
                    addParameter(into, title, *child.parameter);
                else
                    self(self, into->addMenu(title), child);
            }
        };
        addBranch(addBranch, sub, parameterTree(paths));
    }
    if (menu->isEmpty())
        menu->addAction(input ? QStringLiteral("Patch a device on an input") : QStringLiteral("Add a device in Devices"))->setEnabled(false);
}

} // namespace

void addDeviceTargets(QMenu *menu, const Devices &devices, QObject *context,
                      const std::function<void(quint64, const ParamInfo &)> &select,
                      quint64 selectedDevice, const QString &selectedPath)
{
    addDeviceParameters(menu, devices, context, select, selectedDevice, selectedPath, false);
}

void addDeviceSources(QMenu *menu, const Devices &devices, QObject *context,
                      const std::function<void(quint64, const ParamInfo &)> &select,
                      quint64 selectedDevice, const QString &selectedPath)
{
    addDeviceParameters(menu, devices, context, select, selectedDevice, selectedPath, true);
}

} // namespace pxs::devices
