// The standard pages of the device manager, declared once: name, tip, icon, muted text, badge and dot are the same in every
// application. An application takes the ones it wants, in its order, beside its own: manager.addPage(pages::osc(context)).
// A Page is a value: what an application knows better (a dot lit by its own engine) is set on it before it is added.
// MediaPages.h has those that need audio: timecode (clocks made or read here) and audio.
#pragma once
#include <pxs/devicemanager/DmxPage.h>
#include <pxs/devicemanager/Manager.h>

#include <QPlainTextEdit>

namespace pxs::devicemanager {

// What the manager says it does, line by line (none is merged with another)
class LogPage : public QPlainTextEdit
{
    Q_OBJECT
public:
    explicit LogPage(QWidget *parent = nullptr);
    void say(const QString &line) { appendPlainText(line); }
};

namespace pages {

Manager::Page osc(Context &context);
Manager::Page oscQuery(Context &context);
Manager::Page midi(Context &context);
// The page sends through `sender`, which outlives it, and can be muted; without one the application sends its own DMX
Manager::Page dmx(Context &context, pxs::dmx::Sender &sender); // widget: a DmxPage
Manager::Page dmx(Context &context);
Manager::Page fixtures(Context &context);
// For an application with its own clocks: where its timecodes are sent (widget: a TimecodeOutputsPage)
Manager::Page timecodeOutputs(Context &context, const QString &emptyHint = {});
Manager::Page ports(Context &context);
// Takes the hooks of the context and of its router: an application that listens to them itself writes its own log
Manager::Page log(Context &context); // widget: a LogPage

// How many devices of a kind there are, and whether one of them is there: the badge and the dot of a page of that kind
std::function<int()> count(Context &context, Kind kind);
std::function<bool()> online(Context &context, Kind kind);

} // namespace pages
} // namespace pxs::devicemanager
