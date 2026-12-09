// A page of the manager: the list of what there is of a kind, with + and −, and beside it the page of the selected row. The page of a row
// stays as it is (with what is being typed in it) until another row is chosen, an undo changes what it shows, or its signature changes.
#pragma once
#include <pxs/devicemanager/Context.h>

#include <QPointer>
#include <QString>
#include <QWidget>
#include <functional>
#include <optional>
#include <vector>

class QFormLayout;
class QLineEdit;
class QPushButton;
class QVBoxLayout;

namespace pxs::devicemanager {

namespace rows { class List; }

class ListPage : public QWidget
{
    Q_OBJECT
public:
    struct Row {
        quint64 id = 0;
        QString name, subtitle;
        bool online = false;
        bool absent = false; // what the subtitle names is not there
        bool operator==(const Row &o) const { return id == o.id && name == o.name && subtitle == o.subtitle && online == o.online && absent == o.absent; }
    };

    quint64 current() const;
    void select(quint64 id);
    void refresh(); // the list from the devices; the page of the row when its signature changed
    void remake();  // the page of the row, again

    // What the + and the − do
    void add();
    void removeCurrent();

protected:
    // `kind`: the colour of the rows' bar; none: the page lists several kinds, and the bar is not drawn
    ListPage(Context &context, std::optional<Kind> kind, const QString &emptyHint, QWidget *parent = nullptr);
    void setAddable(bool on); // a page whose rows are not made by the user has no +
    void showEvent(QShowEvent *event) override;

    virtual std::vector<Row> list() const = 0;
    virtual quint64 create() = 0;           // one step to undo; its id, 0: none
    virtual void destroy(quint64 id) = 0;   // one step to undo
    virtual QWidget *inspect(quint64 id) = 0;
    virtual QString signature(quint64) const { return {}; }
    virtual bool removable(quint64) const { return true; }

    // A name field that follows the name while it is not typed in
    QLineEdit *nameField(QFormLayout *form, std::function<QString()> name, std::function<void(const QString &)> rename);
    // The state of a device, followed
    void stateRow(QFormLayout *form, quint64 device);
    // The rows of the devices of a kind
    std::vector<Row> deviceRows(Kind kind, const std::function<QString(const Device &, bool &absent)> &subtitle) const;
    // Renames a device, and the virtual MIDI port that carries its name with it (others see the port by that name)
    void renameDevice(quint64 id, const QString &name);

    Context &m_context;

private:
    void build();
    bool m_remaking = false, m_again = false;
    rows::List *m_list = nullptr;
    QVBoxLayout *m_inspector = nullptr;
    QPushButton *m_remove = nullptr, *m_add = nullptr;
    QPointer<QWidget> m_page;
    quint64 m_shown = 0;
    QString m_signature;
    std::vector<Row> m_rows;
};

} // namespace pxs::devicemanager
