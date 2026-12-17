#pragma once

#include <pxs/Sequencer.h>
#include <pxs/core/sequence/library.h>

#include <QImage>
#include <QWidget>
#include <functional>

class QLabel;
class QMenu;
class QLineEdit;
class QListWidget;
class QPushButton;
class QButtonGroup;
class QStackedWidget;

namespace pxs::sequenceview {

inline constexpr auto snapshotMime = "application/x-pxs-snapshot";
inline constexpr auto presetMime = "application/x-pxs-preset";
inline constexpr auto timelineMime = "application/x-pxs-timeline";
inline constexpr auto profileMime = "application/x-pxs-timing-profile";

class LibraryRail : public QWidget
{
    Q_OBJECT
public:
    enum Kind { Snapshots, Presets, Timelines, Profiles };
    struct Item {
        quint64 id;
        QString name;
        QString detail;
        QImage thumbnail;
    };
    using Catalog = std::function<std::vector<Item>(Kind)>;
    using Count = std::function<std::size_t(Kind)>;
    explicit LibraryRail(Sequencer &sequencer, Catalog catalog, Count count = {}, QWidget *parent = nullptr);
    Kind kind() const;
    static constexpr int kWidth = 440;
    QSize sizeHint() const override { return QSize(kWidth, 300); }
    QSize minimumSizeHint() const override { return QSize(0, 0); }
    void setKind(Kind kind);
    void setLibrary(QWidget *library);
    void addCueMenus(QMenu &menu, bool retarget, QObject *context,
                     const std::function<void(core::sequence::Asset)> &choose) const;
    static std::size_t usesOf(const Sequencer &sequencer, Kind kind, quint64 id);

public slots:
    void refresh();

signals:
    void profilePicked(quint64 id);
    void timelinePicked(quint64 id);
    void addStepRequested(int kind, quint64 id);
    void newProfileRequested();

private:
    void picked();
    Sequencer &m_sequencer;
    Catalog m_catalog;
    Count m_count;
    QButtonGroup *m_tabs;
    QLineEdit *m_search;
    QListWidget *m_list;
    QPushButton *m_add;
    QStackedWidget *m_pages;
    QWidget *m_libraryHolder;
    QLabel *m_hint;
    bool m_filling = false;
};

} // namespace pxs::sequenceview
