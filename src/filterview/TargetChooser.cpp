#include <pxs/Theme.h>
#include <pxs/TargetChooser.h>

#include <QHBoxLayout>
#include <QSignalBlocker>
#include <QMenu>
#include <QTabBar>
#include <QToolButton>

#include <algorithm>

namespace pxs::filterview {

TargetChooser::TargetChooser(QWidget *parent) : QWidget(parent)
{
    auto *row = new QHBoxLayout(this);
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(pxs::tokens::kSpaceXs);
    m_tabs = new QTabBar;
    m_tabs->setObjectName(QStringLiteral("targetTabs"));
    m_tabs->setExpanding(false);
    m_tabs->setDrawBase(true);
    m_tabs->setContextMenuPolicy(Qt::CustomContextMenu);
    m_tabs->setToolTip(QStringLiteral("Right-click a target to add or remove one"));
    auto *plus = new QToolButton;
    plus->setObjectName(QStringLiteral("addTarget"));
    plus->setText(QStringLiteral("+"));
    plus->setAccessibleName(QStringLiteral("Add a target"));
    plus->setToolTip(QStringLiteral("Add a target"));
    plus->setAutoRaise(true);
    row->addWidget(m_tabs);
    row->addWidget(plus);
    row->addStretch(1);
    connect(m_tabs, &QTabBar::currentChanged, this, [this](int index) {
        if (index >= 0) emit selected(index);
    });
    connect(plus, &QToolButton::clicked, this, [this, plus] { showAddMenu(plus, QPoint(0, plus->height())); });
    connect(m_tabs, &QWidget::customContextMenuRequested, this, [this](const QPoint &pos) {
        const int index = m_tabs->tabAt(pos);
        if (index < 0) return;
        QMenu menu;
        if (m_build) {
            auto *add = menu.addMenu(QStringLiteral("Add Target"));
            m_build(add);
            if (add->isEmpty()) add->addAction(QStringLiteral("No available targets"))->setEnabled(false);
        }
        if (m_removableFrom >= 0 && index >= m_removableFrom)
            menu.addAction(QStringLiteral("Remove Target"), this, [this, index] { emit removeRequested(index); });
        menu.exec(m_tabs->mapToGlobal(pos));
    });
}

void TargetChooser::setEntries(const QStringList &labels, int current)
{
    QSignalBlocker block(m_tabs); // a reload is not a choice
    while (m_tabs->count() > 0) m_tabs->removeTab(0);
    for (const QString &label : labels) m_tabs->addTab(label);
    // -1: no tab chosen (the editor shows what no target owns)
    if (m_tabs->count() > 0) m_tabs->setCurrentIndex(current < 0 ? -1 : std::clamp(current, 0, m_tabs->count() - 1));
}

int TargetChooser::current() const { return m_tabs->currentIndex(); }

void TargetChooser::setRemovableFrom(int first) { m_removableFrom = first; }

void TargetChooser::setAddMenu(std::function<void(QMenu *)> build) { m_build = std::move(build); }

void TargetChooser::showAddMenu(QWidget *anchor, const QPoint &at)
{
    if (!m_build) return;
    QMenu menu;
    m_build(&menu);
    if (menu.isEmpty()) menu.addAction(QStringLiteral("No available targets"))->setEnabled(false);
    menu.exec(anchor->mapToGlobal(at));
}

} // namespace pxs::filterview
