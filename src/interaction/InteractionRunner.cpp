// The interactions run by pxs-core, for an application written on Qt types (pxs/InteractionRunner.h)
#include <pxs/InteractionRunner.h>

#include <pxs/Convert.h>
#include <pxs/InteractionCore.h>

namespace pxs::interaction {

namespace core = pxs::core::interaction;
using pxs::convert::fromUtf8;
using pxs::convert::toUtf8;
using namespace pxs::interaction;

namespace {

// The application's host, as pxs-core asks it
class CoreHost final : public core::Host
{
public:
    explicit CoreHost(InteractionHost &host) : m_host(host) {}

    bool info(std::uint64_t holder, const std::string &path, core::Info *out) const override
    {
        ParamInfo declared;
        if (!m_host.parameterInfo(holder, fromUtf8(path), &declared)) return false;
        *out = toCore(declared);
        return true;
    }
    bool read(std::uint64_t holder, const std::string &path, double *value) const override
    {
        return m_host.readNumber(holder, fromUtf8(path), value);
    }
    bool write(std::uint64_t holder, const std::string &path, const pxs::core::Value &value) override
    {
        return m_host.writeValue(holder, fromUtf8(path), toVariant(value));
    }
    bool writable(std::uint64_t holder) const override { return m_host.holderWritable(holder); }
    void written(std::uint64_t holder, const std::string &path) override { m_host.written(holder, fromUtf8(path)); }
    bool writeOutput(const std::string &path, double value, bool action) override { return m_host.writeOutput(fromUtf8(path), value, action); }
    bool rewritesEachFrame(const std::string &path) const override { return m_host.rewritesEachFrame(fromUtf8(path)); }
    void runConsequence(const core::Consequence &c, double sourceValue) override
    {
        if (!c.sendsOsc() && m_host.runConsequence(fromCore(c), sourceValue)) return;
        Host::runConsequence(c, sourceValue);
    }
    void sendOsc(const core::Consequence &c, double sourceValue) override { m_host.sendOsc(fromCore(c), sourceValue); }
    double audioBand(bool input, double low, double high) override { return m_host.audioBand(input, low, high); }
    double audioLevel(bool input) override { return m_host.audioLevel(input); }
    double audioOnset(bool input) override { return m_host.audioOnset(input); }
    core::OnsetFlux audioFlux(bool input) override { return toCore(m_host.audioFlux(input)); }
    bool adsr(const std::string &key, std::array<double, 4> *out) const override { return m_host.adsr(fromUtf8(key), out); }
    void fired(std::uint64_t interaction, bool met) override { m_host.fired(interaction, met); }

private:
    InteractionHost &m_host;
};

std::vector<core::Interaction> toCoreList(const std::vector<Interaction> &list)
{
    std::vector<core::Interaction> out;
    out.reserve(list.size());
    for (const Interaction &it : list) out.push_back(pxs::interaction::toCore(it));
    return out;
}

} // namespace

struct InteractionRunner::Private {
    explicit Private(InteractionHost &h) : host(h), runner(host) {}
    CoreHost host;
    core::Runner runner;
};

InteractionRunner::InteractionRunner(InteractionHost &host) : d(std::make_unique<Private>(host)) {}
InteractionRunner::~InteractionRunner() = default;

std::vector<Interaction> InteractionRunner::interactions() const
{
    std::vector<Interaction> out;
    out.reserve(d->runner.interactions().size());
    for (const core::Interaction &it : d->runner.interactions()) out.push_back(fromCore(it));
    return out;
}

std::vector<InteractionGroup> InteractionRunner::groups() const
{
    std::vector<InteractionGroup> out;
    for (const core::Group &g : d->runner.groups()) out.push_back(fromCore(g));
    return out;
}

void InteractionRunner::setInteractions(const std::vector<Interaction> &list) { d->runner.setInteractions(toCoreList(list)); }

void InteractionRunner::setInteractions(const std::vector<Interaction> &list, const std::vector<InteractionGroup> &groups)
{
    std::vector<core::Group> g;
    for (const InteractionGroup &x : groups) g.push_back(pxs::interaction::toCore(x));
    d->runner.setInteractions(toCoreList(list), g);
}

quint64 InteractionRunner::addInteraction(const Interaction &it) { return d->runner.addInteraction(pxs::interaction::toCore(it)); }
bool InteractionRunner::setInteraction(const Interaction &it) { return d->runner.setInteraction(pxs::interaction::toCore(it)); }
bool InteractionRunner::removeInteraction(quint64 id) { return d->runner.removeInteraction(id); }

void InteractionRunner::configureTarget(Interaction &it, quint64 holder, const QString &path) const
{
    core::Interaction c = pxs::interaction::toCore(it);
    d->runner.configureTarget(c, holder, toUtf8(path));
    it = fromCore(c);
}

InteractionGraph InteractionRunner::graph() const { return fromCore(d->runner.graph()); }

bool InteractionRunner::setGraph(const InteractionGraph &graph, QString *error)
{
    std::string why;
    const bool ok = d->runner.setGraph(pxs::interaction::toCore(graph), &why);
    if (error) *error = ok ? QString() : fromUtf8(why);
    return ok;
}

QByteArray InteractionRunner::toJson() const { return QByteArray::fromStdString(d->runner.toJson()); }

bool InteractionRunner::load(const QByteArray &json, QString *error)
{
    std::string why;
    const bool ok = d->runner.load(std::string_view(json.constData(), std::size_t(json.size())), &why);
    if (error) *error = ok ? QString() : fromUtf8(why);
    return ok;
}

void InteractionRunner::feed(const InteractionEvent &e) { d->runner.feed(pxs::interaction::toCore(e)); }

void InteractionRunner::setLearning(bool on, std::optional<InteractionSource> kind)
{
    d->runner.setLearning(on, kind ? std::optional<core::Source>(core::Source(int(*kind))) : std::nullopt);
}

bool InteractionRunner::learning() const { return d->runner.learning(); }

std::vector<InteractionEvent> InteractionRunner::takeLearned(double settleSeconds)
{
    std::vector<InteractionEvent> out;
    for (const core::Event &e : d->runner.takeLearned(settleSeconds)) out.push_back(fromCore(e));
    return out;
}

std::uint64_t InteractionRunner::droppedEvents() const { return d->runner.droppedEvents(); }
void InteractionRunner::feedControlAction(const QString &path, double value) { d->runner.feedControlAction(toUtf8(path), value); }
void InteractionRunner::step(double dt) { d->runner.step(dt); }
void InteractionRunner::reset() { d->runner.reset(); }
void InteractionRunner::invalidateOutputs(const QString &prefix) { d->runner.invalidateOutputs(toUtf8(prefix)); }
void InteractionRunner::remapControlEvents(const std::function<void(QString &)> &remap)
{
    d->runner.remapControlEvents([&](std::string &address) {
        auto path = fromUtf8(address);
        remap(path);
        address = toUtf8(path);
    });
}

bool InteractionRunner::levels(quint64 id, double *level, double *output, double *curveIn) const
{
    return d->runner.levels(id, level, output, curveIn);
}

void InteractionRunner::sampleLevels(std::vector<InteractionTelemetry> *out) const
{
    if (!out) return;
    std::vector<core::Telemetry> levels;
    d->runner.sampleLevels(&levels);
    out->clear();
    out->reserve(levels.size());
    for (const core::Telemetry &t : levels) out->push_back(fromCore(t));
}

bool InteractionRunner::oscAddressClaimed(const QString &address) const { return d->runner.oscAddressClaimed(toUtf8(address)); }
bool InteractionRunner::wantsMidi() const { return d->runner.wantsMidi(); }
std::optional<double> InteractionRunner::lastOutput(quint64 id) const { return d->runner.lastOutput(id); }
std::optional<double> InteractionRunner::sharedOutput(quint64 id) const { return d->runner.sharedOutput(id); }

} // namespace pxs::interaction
