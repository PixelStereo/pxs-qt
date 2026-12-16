#include <pxs/devicemanager/StandardPages.h>

#include <pxs/devicemanager/Fixtures.h>
#include <pxs/devicemanager/Pages.h>
#include <pxs/devicemanager/PortsPage.h>
#include <pxs/devicemanager/RailIcons.h>
#include <pxs/devicemanager/TimecodeOutputsPage.h>

#include <QCoreApplication>
#include <QJsonDocument>

namespace pxs::devicemanager {

namespace pages {

static QString text(const char *source) { return QCoreApplication::translate("pxs", source); }

std::function<int()> count(Context &context, Kind kind)
{
    return [&devices = context.devices, kind] {
        int n = 0;
        for (const auto *d : devices.all()) n += d->kind == kind;
        return n;
    };
}

std::function<bool()> online(Context &context, Kind kind)
{
    return [&devices = context.devices, kind] {
        for (const auto *d : devices.all()) {
            if (d->kind != kind) continue;
            if (devices.online(d->id)) return true; // which looks at the first output only
            for (const auto &p : d->patches)
                if (devices.patchOnline(p)) return true;
        }
        return false;
    };
}

Manager::Page osc(Context &context)
{
    return {text("OSC"), text("Receivers to send messages to"), railicons::osc, new OscPage(context), Kind::Osc,
            text("Nothing is sent to an OSC device."), count(context, Kind::Osc), online(context, Kind::Osc)};
}

Manager::Page oscQuery(Context &context)
{
    return {text("OSCQuery"), text("Servers found on the network, their values and controls"), railicons::oscquery,
            new OscQueryPage(context), Kind::OscQuery, text("The trees of the servers are not shown, and nothing is written to them."),
            count(context, Kind::OscQuery), online(context, Kind::OscQuery)};
}

Manager::Page midi(Context &context)
{
    return {text("MIDI"), text("Devices, the ports they are on, and what comes in"), railicons::midi, new MidiPage(context), Kind::Midi,
            text("Nothing is sent to MIDI (MTC included), and no input is heard. The ports stay declared."), count(context, Kind::Midi),
            online(context, Kind::Midi)};
}

static Manager::Page dmxPage(Context &context, DmxPage *page, std::optional<Kind> mutes)
{
    auto &devices = context.devices;
    return {text("DMX"), text("Art-Net and sACN outputs and inputs, and the network monitor"), railicons::dmx, page, mutes,
            mutes ? text("No DMX is sent (the outputs stop, as when they are switched off) and the network is not heard.") : QString(),
            [&devices] { return int(devices.dmxOutputs().size()); },
            [&devices] {
                for (const auto &o : devices.dmxOutputs())
                    if (o.enabled) return true;
                return false;
            }};
}

Manager::Page dmx(Context &context, pxs::dmx::Sender &sender) { return dmxPage(context, new DmxPage(context, sender), Kind::Dmx); }
Manager::Page dmx(Context &context) { return dmxPage(context, new DmxPage(context), std::nullopt); }

Manager::Page fixtures(Context &context)
{
    return {text("Fixtures"), text("The DMX fixtures, their circuits and where they are patched"), railicons::fixture, new FixturePage(context),
            std::nullopt, QString(), count(context, Kind::Dmx), online(context, Kind::Dmx)};
}

Manager::Page timecodeOutputs(Context &context, const QString &emptyHint)
{
    return {text("Timecode"), text("Where the timecodes are sent: MTC on MIDI ports, LTC on audio channels"), railicons::timecode,
            new TimecodeOutputsPage(context, emptyHint), std::nullopt, QString(), count(context, Kind::Timecode), {}};
}

Manager::Page ports(Context &context)
{
    return {text("Ports"), text("Every port, and the devices patched on it"), railicons::ports, new PortsPage(context), std::nullopt,
            QString(), {}, {}};
}

Manager::Page log(Context &context)
{
    auto *page = new LogPage(context);
    EventLog *events = &page->log();
    const auto values = [](const QJsonArray &v) { return QString::fromUtf8(QJsonDocument(v).toJson(QJsonDocument::Compact)); };
    context.remoteWrote = [events, values](const QString &server, const QString &path, const QJsonArray &v) {
        events->append(EventLog::OscOut, path + " = " + values(v), {server});
    };
    context.remoteReceived = [events, values](const QString &server, const QString &path, const QJsonArray &v) {
        events->append(EventLog::OscIn, path + " = " + values(v), {server});
    };
    context.router.sentOsc = [events](const auto &, const QString &path, double v) {
        events->append(EventLog::OscOut, path + " = " + QString::number(v));
    };
    context.router.sentMidi = [events](const QString &port, const std::vector<uint8_t> &m) {
        events->append(EventLog::MidiOut,
                       port + "  " + QByteArray(reinterpret_cast<const char *>(m.data()), qsizetype(m.size())).toHex(' '));
    };
    // What the devices receive (patched IN), on the channel of their kind
    QObject::connect(&context.devices, &dev::Devices::received, page,
                     [events, &devices = context.devices](quint64 id, const QString &path, double v) {
                         const auto *d = devices.find(id);
                         if (!d) return;
                         const int channel = d->kind == Kind::Midi ? EventLog::MidiIn
                                             : d->kind == Kind::Dmx ? EventLog::DmxIn
                                             : d->kind == Kind::Timecode ? EventLog::TimecodeIn : EventLog::OscIn;
                         const QStringList name{QString::fromStdString(d->name)};
                         if (events->wants(channel, name)) events->append(channel, path + " = " + QString::number(v), name);
                     });
    return {text("Log"), text("What is sent and heard"), railicons::log, page, std::nullopt, QString(), {}, {}};
}

} // namespace pages
} // namespace pxs::devicemanager
