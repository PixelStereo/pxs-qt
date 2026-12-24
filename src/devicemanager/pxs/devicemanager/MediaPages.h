// The pages that need audio: Timecode and Audio.
#pragma once
#include <pxs/devicemanager/ListPage.h>
#include <pxs/devicemanager/StandardPages.h>
#include <pxs/devicemanager/TimecodeOutputsPage.h>
#include <pxs/devicemanager/Timecodes.h>

#include <QMediaDevices>
#include <optional>
#include <set>
#include <vector>

namespace pxs::devicemanager {

class TimecodePage : public TimecodeOutputsPage
{
    Q_OBJECT
public:
    TimecodePage(Context &context, Timecodes &timecodes);

    // What the choices and the boxes of the page do; each one step to undo
    void setSource(quint64 id, const std::optional<Endpoint> &from); // none: made here

protected:
    std::vector<Row> list() const override;
    QWidget *inspect(quint64 id) override;
    QString signature(quint64 id) const override;
    QString offered(quint64 id) const override;
    QString outputState(quint64 id, const pxs::core::device::Patch &patch) const override;

private:
    Timecodes &m_timecodes;
};

class AudioPage : public ListPage
{
    Q_OBJECT
public:
    explicit AudioPage(Context &context);

protected:
    std::vector<Row> list() const override;
    quint64 create() override;
    void destroy(quint64 id) override;
    QWidget *inspect(quint64 id) override;
    QString signature(quint64 id) const override;
    QString offered(quint64 id) const override;
    bool removable(quint64 id) const override; // not while something is connected to it

private:
    bool there(const Endpoint &e) const;
    QMediaDevices m_media;
};

// The standard pages that need audio (StandardPages.h)
namespace pages {
Manager::Page timecode(Context &context, Timecodes &timecodes);
Manager::Page audio(Context &context); // the machine's sound cards are listed to the devices, unless the application already does
// The log, hearing the DMX network and the timecodes too
Manager::Page log(Context &context, DmxPage &dmx, Timecodes &timecodes);
} // namespace pages

// What the manager keeps of its own: the devices, the clocks, the DMX outputs and inputs
QJsonObject save(const Context &context, const DmxPage &dmx, const Timecodes &timecodes);
void load(const QJsonObject &json, Context &context, DmxPage &dmx, Timecodes &timecodes);
// For an application with no project file: loaded now from its QSettings under `key`, written there when it quits
void keepInSettings(Context &context, DmxPage &dmx, Timecodes &timecodes, const QString &key = QStringLiteral("devicemanager"));

} // namespace pxs::devicemanager
