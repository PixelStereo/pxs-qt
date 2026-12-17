#include <pxs/devicemanager/Manager.h>

#include <pxs/devicemanager/ProtocolColor.h>

#include <pxs/Midi.h>

#include <QAction>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QPushButton>
#include <QShortcut>
#include <QStackedWidget>
#include <QTimer>
#include <QVBoxLayout>
#include <memory>

namespace pxs::devicemanager {
namespace {

class PageStack final : public QStackedWidget
{
public:
    PageStack()
    {
        connect(this, &QStackedWidget::currentChanged, this, [this] { updateGeometry(); });
    }

    void setActiveSizing(bool enabled)
    {
        m_activeSizing = enabled;
        updateGeometry();
    }

    QSize sizeHint() const override
    {
        return m_activeSizing && currentWidget() ? currentWidget()->sizeHint() : QStackedWidget::sizeHint();
    }

    QSize minimumSizeHint() const override
    {
        return m_activeSizing && currentWidget()
            ? currentWidget()->minimumSizeHint().expandedTo(currentWidget()->minimumSize())
            : QStackedWidget::minimumSizeHint();
    }

private:
    bool m_activeSizing = false;
};

} // namespace

Manager::Manager(Context &context, QWidget *parent) : QWidget(parent), m_context(context)
{
    auto *layout = new QHBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    m_rail = new IconRail;
    m_stack = new PageStack;
    layout->addWidget(m_rail);
    layout->addWidget(m_stack, 1);
    m_rail->picked = [this](int row) { m_stack->setCurrentIndex(row); };
    m_rail->switchRequested = [this](int row) {
        if (const auto kind = m_pages[size_t(row)].page.kind) m_context.router.setMuted(*kind, !m_context.router.muted(*kind));
    };
    m_rail->menuRequested = [this](int row, const QPoint &at) { railMenu(row, at); };
    // On the application's own stack the application has the keys for it: two of them would be ambiguous
    auto *undoKey = new QShortcut(QKeySequence::Undo, this, [this] { m_context.history.stack().undo(); });
    auto *redoKey = new QShortcut(QKeySequence::Redo, this, [this] { m_context.history.stack().redo(); });
    const auto keys = [this, undoKey, redoKey] {
        undoKey->setEnabled(m_context.history.ownsStack());
        redoKey->setEnabled(m_context.history.ownsStack());
    };
    connect(&m_context.history, &History::stackChanged, this, keys);
    keys();
    connect(&m_context.router, &Router::muteChanged, this, [this] { applyMute(); });
    connect(&m_context.devices, &dev::Devices::changed, this, [this] { updateRail(); });
    connect(&m_context.history, &History::changed, this, [this] { updateRail(); });

    auto *beat = new QTimer(this);
    connect(beat, &QTimer::timeout, this, [this] { updateRail(); });
    beat->start(500);

    // A MIDI port plugged in again: the endpoints that wait for one are opened again, without the user doing anything
    auto *ports = new QTimer(this);
    connect(ports, &QTimer::timeout, this,
            [this, was = std::make_shared<QStringList>(pxs::midi::qtNames(pxs::midi::inputNames()) +
                                                       pxs::midi::qtNames(pxs::midi::outputNames()))] {
                const QStringList now = pxs::midi::qtNames(pxs::midi::inputNames()) + pxs::midi::qtNames(pxs::midi::outputNames());
                if (now == *was) return;
                *was = now;
                std::vector<quint64> waiting;
                for (const Endpoint *e : m_context.devices.endpoints())
                    if (e->kind == Kind::Midi && !e->isVirtual()) waiting.push_back(e->id);
                for (const quint64 id : waiting) m_context.devices.refreshEndpoint(id);
            });
    ports->start(2000);
}

void Manager::setCompact(bool compact)
{
    m_compact = compact;
    m_rail->setCompact(compact);
    static_cast<PageStack *>(m_stack)->setActiveSizing(compact);
    for (const Entry &entry : m_pages)
        static_cast<PageStack *>(entry.holder)->setActiveSizing(compact);
}

int Manager::addPage(Page page)
{
    auto *holder = new PageStack;
    holder->setActiveSizing(m_compact);
    holder->addWidget(page.widget);
    if (page.kind) {
        auto *muted = new QWidget;
        muted->setObjectName(QStringLiteral("mutedPage"));
        auto *v = new QVBoxLayout(muted);
        v->addStretch(1);
        auto *title = new QLabel(tr("%1 is muted").arg(page.name));
        QFont f = title->font();
        f.setPointSize(f.pointSize() + 6);
        f.setBold(true);
        title->setFont(f);
        title->setAlignment(Qt::AlignCenter);
        auto *text = new QLabel(page.mutedText);
        text->setWordWrap(true);
        text->setAlignment(Qt::AlignCenter);
        auto *unmute = new QPushButton(tr("Unmute"));
        const Kind kind = *page.kind;
        connect(unmute, &QPushButton::clicked, this, [this, kind] { m_context.router.setMuted(kind, false); });
        v->addWidget(title);
        v->addWidget(text);
        v->addWidget(unmute, 0, Qt::AlignCenter);
        v->addStretch(2);
        holder->addWidget(muted);
    }
    m_stack->addWidget(holder);
    m_pages.push_back({std::move(page), holder});
    std::vector<IconRail::Item> items;
    for (const Entry &e : m_pages) items.push_back({e.page.name, e.page.icon, e.page.kind.has_value(), e.page.tip, e.page.kind ? protocolColor(*e.page.kind) : QColor()});
    m_rail->setItems(items);
    applyMute();
    return int(m_pages.size()) - 1;
}

void Manager::showPage(int row)
{
    m_rail->setCurrent(row);
    m_stack->setCurrentIndex(row);
}

QWidget *Manager::page(int row) const
{
    return row >= 0 && row < pageCount() ? m_pages[size_t(row)].page.widget : nullptr;
}

void Manager::applyMute()
{
    for (const Entry &e : m_pages)
        if (e.page.kind) e.holder->setCurrentIndex(m_context.router.muted(*e.page.kind) ? 1 : 0);
    updateRail();
}

void Manager::updateRail()
{
    for (int row = 0; row < pageCount(); ++row) {
        const Page &p = m_pages[size_t(row)].page;
        m_rail->setBadge(row, p.count ? p.count() : 0);
        m_rail->setActive(row, p.active && p.active());
        m_rail->setOff(row, p.kind && m_context.router.muted(*p.kind));
    }
}

void Manager::railMenu(int row, const QPoint &at)
{
    QMenu menu;
    if (const auto kind = m_pages[size_t(row)].page.kind) {
        const bool muted = m_context.router.muted(*kind);
        const QString name = m_pages[size_t(row)].page.name;
        auto *mute = menu.addAction(muted ? tr("Unmute %1").arg(name) : tr("Mute %1").arg(name));
        connect(mute, &QAction::triggered, this, [this, kind, muted] { m_context.router.setMuted(*kind, !muted); });
    }
    bool any = false;
    for (const Entry &e : m_pages) any = any || (e.page.kind && m_context.router.muted(*e.page.kind));
    if (any) {
        auto *all = menu.addAction(tr("Unmute everything"));
        connect(all, &QAction::triggered, this, [this] {
            for (const Entry &e : m_pages)
                if (e.page.kind) m_context.router.setMuted(*e.page.kind, false);
        });
    }
    if (!menu.isEmpty()) menu.exec(at);
}

} // namespace pxs::devicemanager
