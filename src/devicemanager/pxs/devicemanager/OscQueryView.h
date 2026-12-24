// The tree of an OSCQuery server with a search field, each parameter's widgets in its row (pxs::remoteview::NodeEditor, on
// oscquery::RemoteSource). A row gets them when it is first on screen, so that a large tree costs what is seen of it. The values pushed are
// collected and shown 30 times a second.
#pragma once
#include <pxs/devicemanager/Context.h>

#include <pxs/Client.h>

#include <QHash>
#include <QLineEdit>
#include <QPointer>
#include <QTimer>
#include <QPushButton>
#include <QLabel>
#include <QTreeWidget>
#include <memory>
#include <functional>
#include <optional>

namespace pxs::remoteview {
class NodeEditor;
}

namespace pxs::devicemanager {

class OscQueryView : public QWidget
{
    Q_OBJECT
public:
    OscQueryView(Context &context, const QString &host, quint16 port, QWidget *parent = nullptr,
                 std::shared_ptr<pxs::oscquery::Client> client = {});
    ~OscQueryView() override;

    // A missing state leaves the row without a checkbox.
    using CheckState = std::function<std::optional<bool>(const QString &)>;
    void setCheckStateProvider(CheckState provider);
    void refreshChecks();
    void setReadOnly(bool readOnly);
    QString searchText() const { return m_search->text().trimmed(); }

    bool loaded() const { return m_client->tree().loaded(); }
    bool select(const QString &path); // brings the row of an address on screen, with its widgets
    QWidget *editorAt(const QString &path) const; // the widgets in that row, none until it has been on screen

signals:
    void pathChecked(const QString &path, bool checked);

private:
    CheckState m_checkState;
    bool m_readOnly = false;
    void fill();
    void add(const pxs::core::oscquery::RemoteNode &node, QTreeWidgetItem *parent);
    void showEvent(QShowEvent *) override;
    void hideEvent(QHideEvent *) override;
    QPushButton *m_previous, *m_next;
    QLabel *m_range;
    int m_page = 0, m_seen = 0;
    bool m_pending = false;
    static constexpr int pageSize = 128;
    void readAgain(const QString &path); // its value in the tree, at the next flush
    void flush();
    void furnish(); // gives its widgets to every row on screen that has none yet
    void furnish(QTreeWidgetItem *item);
    bool eventFilter(QObject *watched, QEvent *event) override;

    class Source; // RemoteSource, telling the context what is written
    std::shared_ptr<pxs::oscquery::Client> m_client;
    std::unique_ptr<Source> m_source;
    QString m_label;
    QLineEdit *m_search;
    bool m_compact; // the rows' widgets in their compact form, as chosen by the button beside the search
    QTreeWidget *m_tree;
    QHash<QString, QPointer<pxs::remoteview::NodeEditor>> m_editors; // by the address of the row
    QHash<QString, QTreeWidgetItem *> m_items;
    QHash<QString, QJsonArray> m_dirty;
    QTimer m_timer;
};

} // namespace pxs::devicemanager
