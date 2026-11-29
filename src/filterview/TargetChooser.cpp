#include <pxs/TargetChooser.h>

#include <QComboBox>
#include <QSignalBlocker>
#include <algorithm>
#include <QHBoxLayout>
#include <QMenu>
#include <QPushButton>
#include <QStringList>

namespace pxs::filterview {

TargetChooser::TargetChooser(QWidget *parent) : QWidget(parent)
{
    auto *row = new QHBoxLayout(this);
    row->setContentsMargins(0, 0, 0, 0);
    m_chain = new QComboBox;
    m_chain->setObjectName(QStringLiteral("targetChooser"));
    m_add = new QPushButton(QStringLiteral("Add Target…"));
    m_add->setObjectName(QStringLiteral("addTarget"));
    m_remove = new QPushButton(QStringLiteral("Remove Target"));
    m_remove->setObjectName(QStringLiteral("removeTarget"));
    row->addWidget(m_chain, 1);
    row->addWidget(m_add);
    row->addWidget(m_remove);
    connect(m_chain, qOverload<int>(&QComboBox::activated), this, [this](int index) { emit selected(index); });
    connect(m_add, &QPushButton::clicked, this, [this] {
        if (!m_build) return;
        auto *menu = new QMenu(m_add);
        menu->setAttribute(Qt::WA_DeleteOnClose);
        m_build(menu);
        if (menu->isEmpty()) menu->addAction(QStringLiteral("No available targets"))->setEnabled(false);
        menu->popup(m_add->mapToGlobal(QPoint(0, m_add->height())));
    });
    connect(m_remove, &QPushButton::clicked, this, [this] {
        const int index = m_chain->currentIndex();
        if (m_removableFrom >= 0 && index >= m_removableFrom) emit removeRequested(index);
    });
}

void TargetChooser::setEntries(const QStringList &labels, int current)
{
    QSignalBlocker block(m_chain);
    m_chain->clear();
    m_chain->addItems(labels);
    m_chain->setCurrentIndex(std::clamp(current, 0, std::max<int>(0, int(labels.size()) - 1)));
    m_remove->setEnabled(m_removableFrom >= 0 && m_chain->currentIndex() >= m_removableFrom);
}

int TargetChooser::current() const { return m_chain->currentIndex(); }

void TargetChooser::setRemovableFrom(int first)
{
    m_removableFrom = first;
    m_remove->setVisible(first >= 0);
    m_remove->setEnabled(first >= 0 && m_chain->currentIndex() >= first);
}

void TargetChooser::setAddMenu(std::function<void(QMenu *)> build) { m_build = std::move(build); }

void TargetChooser::setAddLabel(const QString &text) { m_add->setText(text); }

} // namespace pxs::filterview
