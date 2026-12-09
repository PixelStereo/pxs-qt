#include <pxs/devicemanager/TimecodeOutputsPage.h>
#include <pxs/devicemanager/Absent.h>

#include <pxs/Midi.h>

#include <QCheckBox>
#include <QFormLayout>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QSpinBox>
#include <QTimer>
#include <QVBoxLayout>
#include <memory>
#include <string>

namespace pxs::devicemanager {

TimecodeOutputsPage::TimecodeOutputsPage(Context &context, const QString &emptyHint)
    : ListPage(context, Kind::Timecode, emptyHint.isEmpty() ? tr("No timecode output yet.\nPress + to make one: it is sent on MIDI ports (MTC) and audio channels (LTC).") : emptyHint)
{
}

std::vector<ListPage::Row> TimecodeOutputsPage::list() const
{
    std::vector<Row> out;
    for (const Device *d : m_context.devices.all()) {
        if (d->kind != Kind::Timecode) continue;
        int mtc = 0, ltc = 0;
        for (const Patch &p : d->patches)
            if (p.direction == Direction::Out)
                if (const Endpoint *e = m_context.devices.endpoint(p.endpoint)) (e->kind == Kind::Midi ? mtc : ltc)++;
        QStringList sends;
        if (mtc) sends << tr("MTC %1").arg(mtc);
        if (ltc) sends << tr("LTC %1").arg(ltc);
        const QString by = drivenBy ? drivenBy(d->id) : QString();
        QString where = sends.isEmpty() ? tr("No output") : sends.join(QStringLiteral(" · "));
        if (drivenBy) where += by.isEmpty() ? tr("  ·  nothing drives it") : tr("  ·  %1").arg(by);
        out.push_back({d->id, qs(d->name), where, drivenBy ? !by.isEmpty() : true, false});
    }
    return out;
}

quint64 TimecodeOutputsPage::create()
{
    quint64 id = 0;
    m_context.history.edit(tr("New Timecode"), [&] { id = m_context.devices.add(Kind::Timecode); });
    return id;
}

bool TimecodeOutputsPage::removable(quint64 id) const { return !drivenBy || drivenBy(id).isEmpty(); }

QString TimecodeOutputsPage::outputState(quint64, const Patch &) const { return {}; }

void TimecodeOutputsPage::destroy(quint64 id)
{
    m_context.history.edit(tr("Remove Timecode"), [&] {
        const Device *d = m_context.devices.find(id);
        if (!d) return;
        const std::vector<Patch> patches = d->patches;
        ports::removeDevice(m_context.devices, id);
        for (const Patch &p : patches) forget(p.endpoint);
    });
}

// The MIDI ports offered: the machine's, and the virtual ones (the application's, and any there is)
std::vector<Endpoint> TimecodeOutputsPage::midiPorts(bool inputs) const
{
    std::vector<Endpoint> out;
    std::set<std::string> keys;
    const auto offer = [&](const Endpoint &e) { if (keys.insert(e.key()).second) out.push_back(e); };
    for (const QString &name : inputs ? pxs::midi::inputNames() : pxs::midi::outputNames()) offer(ports::midi(name));
    for (const Endpoint *e : m_context.devices.endpoints())
        if (e->kind == Kind::Midi) offer(*e); // the virtual ones, and the ports that are used but not here now
    offer(ports::virtualMidi(m_context.appName + QStringLiteral(" Midi")));
    return out;
}

std::vector<Endpoint> TimecodeOutputsPage::audioPorts(bool inputs) const
{
    std::vector<Endpoint> out;
    std::set<std::string> keys;
    const auto offer = [&](const Endpoint &e) { if (keys.insert(e.key()).second) out.push_back(e); };
    offer(ports::audio(QStringLiteral("@default")));
    for (const QString &name : m_context.devices.audioDeviceNames(inputs)) offer(ports::audio(name));
    return out;
}

void TimecodeOutputsPage::connectClock(quint64 id, const Endpoint &to, Direction direction, int channel)
{
    const bool existed = ports::find(m_context.devices, to) != 0;
    if (ports::connect(m_context.devices, id, to, direction, channel) && !existed && to.kind == Kind::Audio)
        m_made.insert(ports::find(m_context.devices, to));
}

void TimecodeOutputsPage::forget(quint64 endpoint)
{
    const Endpoint *e = m_context.devices.endpoint(endpoint);
    if (!e || !m_made.count(endpoint) || !ports::users(m_context.devices, endpoint).empty()) return;
    if (e->name == ports::audio(qs(e->audioDevice)).name) m_context.devices.removeEndpoint(endpoint); // one that was named is kept
}

void TimecodeOutputsPage::setOutput(quint64 id, const Endpoint &to, bool on, int channel)
{
    m_context.history.edit(tr("Edit Timecode"), [&] {
        const Device *d = m_context.devices.find(id);
        if (!d) return;
        const quint64 eid = ports::find(m_context.devices, to);
        std::vector<Patch> there;
        for (const Patch &p : d->patches)
            if (p.direction == Direction::Out && eid && p.endpoint == eid) there.push_back(p);
        // The new one first: its port is then used, and is not removed between the two
        if (on) connectClock(id, to, Direction::Out, channel);
        for (const Patch &p : there)
            if (!on || p.channel != channel) ports::disconnect(m_context.devices, id, p);
        if (!on) forget(eid);
    });
    refresh();
}

QString TimecodeOutputsPage::signature(quint64 id) const
{
    const Device *d = m_context.devices.find(id);
    if (!d) return {};
    QStringList parts;
    for (const bool inputs : {true, false}) {
        for (const Endpoint &e : midiPorts(inputs)) parts << qs(e.key());
        for (const Endpoint &e : audioPorts(inputs)) parts << qs(e.key());
    }
    return parts.join(QLatin1Char(';'));
}

std::function<void()> TimecodeOutputsPage::addOutputs(QVBoxLayout *v, QWidget *page, quint64 id, QVBoxLayout **sends)
{
    // Where it is sent: MTC on MIDI ports, LTC on a channel of audio outputs, and what the host adds
    auto *title = new QLabel(tr("Sends to"));
    QFont bold = title->font();
    bold.setBold(true);
    title->setFont(bold);
    v->addWidget(title);
    auto *sendsLayout = new QVBoxLayout;
    v->addLayout(sendsLayout);
    *sends = sendsLayout;
    // One line for each kind of timecode: what it is sent to, summed up on the button that opens the outputs to switch on, and how it goes
    struct OutputsRow {
        Kind kind;
        QLabel *dot, *state;
        QPushButton *button;
    };
    auto rows = std::make_shared<std::vector<OutputsRow>>();
    const auto same = [](const Endpoint &a, const Endpoint &b) { return a.kind == b.kind && a.key() == b.key(); };
    for (const Kind kind : {Kind::Midi, Kind::Audio}) {
        auto *line = new QHBoxLayout;
        auto *dot = new QLabel(QStringLiteral("●"));
        auto *type = new QLabel(kind == Kind::Midi ? tr("MTC") : tr("LTC"));
        QFont kf = type->font();
        kf.setBold(true);
        type->setFont(kf);
        type->setMinimumWidth(40);
        type->setToolTip(kind == Kind::Midi ? tr("MIDI Time Code, on MIDI ports") : tr("Linear Time Code, on a channel of audio outputs"));
        auto *button = new QPushButton;
        button->setObjectName(kind == Kind::Midi ? QStringLiteral("outputsMtc") : QStringLiteral("outputsLtc"));
        button->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        button->setStyleSheet(QStringLiteral("text-align:left;"));
        auto *state = new QLabel;
        state->setStyleSheet(QStringLiteral("color:#888;"));
        line->addWidget(dot);
        line->addWidget(type);
        line->addWidget(button, 1);
        line->addWidget(state);
        sendsLayout->addLayout(line);
        rows->push_back({kind, dot, state, button});
        // The outputs of this kind: those of the machine, and those it is patched on that are not there now. Built when it opens, from what is
        connect(button, &QPushButton::clicked, page, [this, id, kind, button, same] {
            std::vector<Endpoint> outputs = kind == Kind::Midi ? midiPorts(false) : audioPorts(false);
            const Device *dev = m_context.devices.find(id);
            if (!dev) return;
            for (const Patch &p : dev->patches)
                if (const Endpoint *e = m_context.devices.endpoint(p.endpoint); e && p.direction == Direction::Out && e->kind == kind) {
                    bool listed = false;
                    for (const Endpoint &o : outputs) listed = listed || same(o, *e);
                    if (!listed) outputs.push_back(*e);
                }
            auto *popup = new QFrame(button, Qt::Popup);
            popup->setObjectName(QStringLiteral("outputsPopup"));
            popup->setAttribute(Qt::WA_DeleteOnClose);
            popup->setFrameShape(QFrame::StyledPanel);
            auto *column = new QVBoxLayout(popup);
            if (outputs.empty()) column->addWidget(new QLabel(tr("No output on this machine")));
            for (const Endpoint &o : outputs) {
                const quint64 eid = ports::find(m_context.devices, o);
                Patch patch;
                bool on = false;
                for (const Patch &p : dev->patches)
                    if (eid && p.direction == Direction::Out && p.endpoint == eid) { patch = p; on = true; }
                auto *row = new QHBoxLayout;
                auto *box = new QCheckBox(ports::describe(m_context.devices, o) + (ports::missing(m_context.devices, o) ? tr(" (not here)") : QString()));
                box->setObjectName(QStringLiteral("outputBox"));
                box->setChecked(on);
                if (ports::missing(m_context.devices, o)) absent::mark(box);
                row->addWidget(box, 1);
                QSpinBox *channel = nullptr;
                if (kind == Kind::Audio) {
                    channel = new QSpinBox;
                    channel->setObjectName(QStringLiteral("outputChannel"));
                    channel->setRange(1, 64);
                    channel->setPrefix(tr("Channel "));
                    channel->setValue(on ? patch.channel : 1);
                    row->addWidget(channel);
                }
                column->addLayout(row);
                connect(box, &QCheckBox::toggled, popup, [this, id, o, channel](bool checked) { setOutput(id, o, checked, channel ? channel->value() : 1); });
                if (channel)
                    connect(channel, &QSpinBox::editingFinished, popup, [this, id, o, box, channel, was = patch.channel] {
                        if (box->isChecked() && channel->value() != was) setOutput(id, o, true, channel->value());
                    });
            }
            popup->adjustSize();
            popup->move(button->mapToGlobal(QPoint(0, button->height())));
            popup->show();
        });
    }
    // The summary, the dot and the state follow what is connected, whoever changed it (an undo too)
    std::function<void()> follow = [this, id, rows, same] {
        const Device *dev = m_context.devices.find(id);
        for (const OutputsRow &row : *rows) {
            QStringList names;
            bool gone = false;
            QString state;
            if (dev)
                for (const Patch &p : dev->patches)
                    if (const Endpoint *e = m_context.devices.endpoint(p.endpoint); e && p.direction == Direction::Out && e->kind == row.kind) {
                        const bool missing = ports::missing(m_context.devices, *e);
                        gone = gone || missing;
                        names << ports::describe(m_context.devices, *e) + (missing ? tr(" (not here)") : QString());
                        if (state.isEmpty()) state = outputState(id, p);
                    }
            row.button->setText((names.isEmpty() ? tr("Off") : names.join(QStringLiteral(", "))) + QStringLiteral("  ▾"));
            row.dot->setStyleSheet(QStringLiteral("color:%1;").arg(names.isEmpty() ? QStringLiteral("#777") : gone ? QStringLiteral("#e0625c") : QStringLiteral("#4cc38a")));
            row.state->setText(state);
        }
    };
    follow();
    return follow;
}

QWidget *TimecodeOutputsPage::inspect(quint64 id)
{
    const Device *d = m_context.devices.find(id);
    if (!d) return nullptr;
    auto *page = new QWidget;
    auto *v = new QVBoxLayout(page);
    auto *form = new QFormLayout;
    nameField(form, [this, id] { return m_context.devices.nameOf(id); }, [this, id](const QString &name) { renameDevice(id, name); });
    if (drivenBy) {
        auto *by = new QLabel;
        by->setObjectName(QStringLiteral("drivenBy"));
        form->addRow(tr("Driven by"), by);
        auto show = [this, id, by] { const QString s = drivenBy(id); by->setText(s.isEmpty() ? tr("Nothing: it sends nothing until a clock drives it") : s); };
        show();
        auto *beat = new QTimer(page);
        connect(beat, &QTimer::timeout, page, show);
        beat->start(250);
    }
    v->addLayout(form);
    QVBoxLayout *sends = nullptr;
    const auto follow = addOutputs(v, page, id, &sends);
    v->addStretch(1);
    auto *beat = new QTimer(page);
    connect(beat, &QTimer::timeout, page, follow);
    beat->start(200);
    return page;
}

} // namespace pxs::devicemanager
