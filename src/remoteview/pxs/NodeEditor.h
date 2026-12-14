#pragma once
// The widgets of one node of an OSCQuery server, whatever it is. One plain parameter is a control as pxs's controls see it (its kind, range
// and choices from core::controls::forParameter, what is done to it through core::controls::setBound… to the ParameterSource): slider, number,
// switch, menu, button, text. Anything else has a widget for each of its arguments, as the server describes them: a colour ("r", or three
// or four numbers said to be one), a pad for two bounded numbers, choices among numbers, a MIDI message, a character, binary data, a time
// tag, an impulse; whatever is moved, the whole message is written.
#include <pxs/core/controls/list.h>
#include <pxs/core/oscquery/remote.h>

#include <QJsonArray>
#include <QWidget>
#include <QLabel>
#include <functional>

namespace pxs::remoteview {

class ArgumentsEditor;

class NodeEditor : public QWidget
{
    Q_OBJECT
public:
    // `read`: the node's arguments as last known; `write`: sends them all (oscquery::Client::write takes them), none: it cannot be written
    NodeEditor(core::controls::ParameterSource &source, const core::oscquery::RemoteNode &node, std::function<QJsonArray()> read,
               std::function<void(const QJsonArray &)> write, QWidget *parent = nullptr, bool compact = false); // see ArgumentsEditor
    void setNameVisible(bool visible); // the node's name before its widgets: shown, unless the row already says it
    void refresh(); // from the source or from `read`: what is being dragged or typed is not overwritten
    QString bound() const
    {
        return QString::fromStdString(m_control.boundParam);
    } // the address it is a view of: a whole colour for one of its channels

private:
    core::controls::ParameterSource &m_source;
    core::controls::Control m_control;
    std::function<void()> m_show;
    QLabel *m_name = nullptr;
    ArgumentsEditor *m_arguments = nullptr;
};

} // namespace pxs::remoteview
