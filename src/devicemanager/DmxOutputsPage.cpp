#include <pxs/devicemanager/DmxOutputsPage.h>

#include <pxs/devicemanager/SideFrame.h>

#include <QListWidget>
#include <QScrollArea>
#include <QSignalBlocker>

namespace pxs::devicemanager {

namespace {

std::vector<pxs::dmx::Output> asVector(const QList<pxs::dmx::Output> &list) { return {list.begin(), list.end()}; }

} // namespace

DmxOutputsPage::DmxOutputsPage(Context &context, QWidget *parent) : QWidget(parent), m_context(context)
{
    m_panel = new DmxOutputs(this);
    m_panel->setDefaultSourceName(context.appName);
    auto *devices = &context.devices;
    m_panel->setStateSource([devices](quint64 id) { return devices->dmxOutputState(id); });
    auto *scroll = new QScrollArea;
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidgetResizable(true);
    scroll->setWidget(m_panel->form());
    auto *column = sideFrame(this, scroll);
    column->addWidget(m_panel->side(), 1);
    load();

    // The devices keep the outputs: what the user edits is theirs from then on, and one step of the history undoes it
    connect(m_panel, &DmxOutputs::outputsChanged, this, [this, devices](const QList<pxs::dmx::Output> &list, const QString &what, const QString &) {
        if (m_context.history.restoring()) return;
        QList<pxs::dmx::Output> after = list;
        const bool renamed = numbered(after);
        const std::vector<pxs::dmx::Output> before = devices->dmxOutputs(), now = asVector(after);
        if (before == now) return;
        devices->setDmxOutputs(now);
        m_context.history.step(what, [devices, before] { devices->setDmxOutputs(before); }, [devices, now] { devices->setDmxOutputs(now); });
        if (renamed) QMetaObject::invokeMethod(this, [this] { load(); }, Qt::QueuedConnection);
    });
    // Whoever changes them: a project loaded, an undo, the host
    connect(devices, &dev::Devices::outputsChanged, this, [this] { load(); });
}

void DmxOutputsPage::load()
{
    const auto &outputs = m_context.devices.dmxOutputs();
    const QList<pxs::dmx::Output> list(outputs.begin(), outputs.end());
    if (list == m_panel->outputs()) return;
    m_panel->setOutputs(list);
}

void DmxOutputsPage::select(quint64 output)
{
    auto *list = m_panel->side()->findChild<QListWidget *>(QStringLiteral("dmxOutputs"));
    if (!list) return;
    const auto outputs = m_panel->outputs();
    for (int i = 0; i < outputs.size(); ++i)
        if (outputs[i].id == output) list->setCurrentRow(i);
}

} // namespace pxs::devicemanager
