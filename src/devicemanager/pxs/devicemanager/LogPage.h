// The Log page: the table of an EventLog, shown at most 10 times a second whatever the traffic, and beside it one control a protocol:
// its button shows or hides it at a click, IN and OUT do so for one direction, the gear chooses which of its devices are shown. It follows the end only while the view is at the end.
#pragma once
#include <pxs/devicemanager/Context.h>
#include <pxs/devicemanager/EventLog.h>

#include <QAbstractTableModel>
#include <QTimer>
#include <QWidget>
#include <vector>

class QLabel;
class QPushButton;
class QTableView;

namespace pxs::devicemanager {

// The rows: a model over the ring, updated by sequence number (added at the end, removed at the start)
class LogModel : public QAbstractTableModel
{
    Q_OBJECT
public:
    explicit LogModel(QObject *parent = nullptr) : QAbstractTableModel(parent) {}
    int rowCount(const QModelIndex &parent = {}) const override { return parent.isValid() ? 0 : int(m_rows.size()); }
    int columnCount(const QModelIndex &parent = {}) const override { return parent.isValid() ? 0 : 3; }
    static QColor channelColor(int channel); // its protocol's colour
    QVariant data(const QModelIndex &index, int role) const override;
    QVariant headerData(int section, Qt::Orientation o, int role) const override;
    bool update(const std::vector<EventLog::Entry> &now); // true: rows were added

private:
    std::vector<EventLog::Entry> m_rows;
};

class LogPage : public QWidget
{
    Q_OBJECT
public:
    // `context` names the devices the filters list
    explicit LogPage(Context &context, EventLog &log = EventLog::instance(), QWidget *parent = nullptr);
    EventLog &log() { return m_log; }
    void showKeyboard(); // the filter of the keys, for an application that logs them
    void refresh();      // what the ring holds now (the timer does)

private:
    struct Protocol {
        QString name;
        std::vector<int> channels;
        QPushButton *button = nullptr, *gear = nullptr;
        std::vector<QPushButton *> ways; // IN, then OUT when there is one, as `channels`
        QPushButton *none = nullptr;     // the place of an OUT that is not logged
        std::vector<int> last; // what was shown when it was last switched off
    };
    QStringList devices(int channel) const;
    void openFilter(size_t protocol);
    void setShown(size_t protocol, bool on);
    void showKeys(bool on);
    void showState(const Protocol &p);

    Context &m_context;
    EventLog &m_log;
    LogModel *m_model;
    QTableView *m_view;
    QLabel *m_status;
    std::vector<Protocol> m_protocols;
    QTimer m_timer;
    quint64 m_seen = ~0ull; // the ring's generation shown
};

} // namespace pxs::devicemanager
