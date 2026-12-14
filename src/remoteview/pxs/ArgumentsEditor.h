#pragma once
// The widgets of the arguments of a node, one for each, whatever its type tags say: a number (slider, box, menu), a switch, text, a colour, a
// point, a MIDI message, binary data, a time tag. Used by NodeEditor for what is not one plain parameter, and alone where the value is not
// a live parameter: a stored one, as a preset keeps it (`read` gives it, `write` is told the whole message).
#include <pxs/core/oscquery/remote.h>

#include <QJsonArray>
#include <QJsonObject>
#include <QLabel>
#include <QStringList>
#include <QWidget>
#include <functional>
#include <vector>

namespace pxs::remoteview {

class ArgumentsEditor : public QWidget
{
    Q_OBJECT
public:
    // Several arguments, an array, a type that is no parameter, or numbers to choose among
    static bool wanted(const core::oscquery::RemoteNode &node);

    // `compact`: for a row among many: a number dragged or typed without its bar, a color as its square, a point as two numbers, the
    // arguments side by side, no reset button
    ArgumentsEditor(const core::oscquery::RemoteNode &node, std::function<QJsonArray()> read, std::function<void(const QJsonArray &)> write,
                    QWidget *parent = nullptr, bool compact = false);
    void refresh();
    void setNameVisible(bool visible); // its name above them, as a plain parameter's: shown, unless the row already says it

private:
    void send();
    void showAll();
    QWidget *editor(int index);
    QWidget *colorEditor(int count, double full);
    QWidget *colorWidget(bool alpha, std::function<void(const QColor &)> write, std::function<QColor()> read);

    QString m_tags; // the type tags without the brackets of the arrays
    // For each of those tags: its range, its unit and what it is said to be. The device tells them by argument, an array being one
    std::vector<QJsonObject> m_ranges;
    QStringList m_units, m_kinds;
    core::oscquery::RemoteNode m_node;
    std::function<QJsonArray()> m_read;
    std::function<void(const QJsonArray &)> m_write;
    QJsonArray m_held; // one entry for each tag
    std::vector<std::function<void()>> m_show;
    QLabel *m_name = nullptr;
    bool m_compact = false;
};

} // namespace pxs::remoteview
