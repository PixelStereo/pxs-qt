#pragma once
// The arguments of a node that is not one plain parameter, a widget for each (NodeEditor.h)
#include <pxs/RemoteTree.h>

#include <QJsonArray>
#include <QJsonObject>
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
    static bool wanted(const oscquery::RemoteNode &node);

    ArgumentsEditor(const oscquery::RemoteNode &node, std::function<QJsonArray()> read, std::function<void(const QJsonArray &)> write,
                    QWidget *parent = nullptr);
    void refresh();

private:
    void send();
    void showAll();
    QWidget *editor(int index);
    QWidget *colorEditor(int count, double full);

    QString m_tags; // the type tags without the brackets of the arrays
    // For each of those tags: its range, its unit and what it is said to be. The device tells them by argument, an array being one
    std::vector<QJsonObject> m_ranges;
    QStringList m_units, m_kinds;
    oscquery::RemoteNode m_node;
    std::function<QJsonArray()> m_read;
    std::function<void(const QJsonArray &)> m_write;
    QJsonArray m_held; // one entry for each tag
    std::vector<std::function<void()>> m_show;
};

} // namespace pxs::remoteview
