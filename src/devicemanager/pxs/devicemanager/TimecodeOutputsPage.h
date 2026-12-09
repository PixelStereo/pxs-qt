// The timecode devices' outputs: where each one is sent (MTC on MIDI ports, LTC on channels of audio outputs). No clock here: it is the host's
// (Synop's TimecodePage makes its own, NyxMap's Timecode generators are its clocks). The page only lists the Timecode devices and patches their
// Out side, so a host with its own clocks has the same outputs as any other.
#pragma once
#include <pxs/devicemanager/ListPage.h>

#include <functional>
#include <set>
#include <vector>

namespace pxs::devicemanager {

class TimecodeOutputsPage : public ListPage
{
    Q_OBJECT
public:
    explicit TimecodeOutputsPage(Context &context, const QString &emptyHint = {});

    // Switches an output on or off (one step to undo); an audio output takes a channel
    void setOutput(quint64 id, const Endpoint &to, bool on, int channel = 1);

    // The host says what makes a timecode (a layer, a clock): empty, nothing does; such a timecode is not removed from here
    std::function<QString(quint64 id)> drivenBy;

protected:
    std::vector<Row> list() const override;
    quint64 create() override;
    void destroy(quint64 id) override;
    bool removable(quint64 id) const override;
    QWidget *inspect(quint64 id) override;
    QString signature(quint64 id) const override;
    virtual QString outputState(quint64 id, const pxs::core::device::Patch &patch) const; // how an Out patch is doing: empty here

    std::vector<Endpoint> midiPorts(bool inputs) const;
    std::vector<Endpoint> audioPorts(bool inputs) const;
    // Connects a timecode; an audio port made for it is remembered, and goes when the timecode leaves it with nothing else on it
    void connectClock(quint64 id, const Endpoint &to, Direction direction, int channel = 1);
    void forget(quint64 endpoint);
    // The "Sends to" lines (one for MTC, one for LTC) in `v`; `sends` is their layout; what it returns follows the devices (call it on a beat)
    std::function<void()> addOutputs(QVBoxLayout *v, QWidget *page, quint64 id, QVBoxLayout **sends);

private:
    std::set<quint64> m_made;
};

} // namespace pxs::devicemanager
