#include <pxs/devicemanager/OscQueryView.h>

#include <pxs/Convert.h>
#include <pxs/NodeEditor.h>
#include <pxs/RemoteSource.h>

#include <QCoreApplication>
#include <QEvent>
#include <QHeaderView>
#include <QJsonDocument>
#include <QLabel>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSettings>
#include <QScrollBar>
#include <QStyledItemDelegate>
#include <QVBoxLayout>
#include <QWheelEvent>
#include <functional>

namespace pxs::devicemanager {

class OscQueryView::Source final : public pxs::core::controls::ParameterSource {
public:
    Source(OscQueryView &view, Context &context) : remote(view.m_client.get()), m_view(view), m_context(context) {}
    bool info(std::uint64_t s, const std::string &p, pxs::core::controls::ParamInfo *out) const override { return remote.info(s, p, out); }
    pxs::core::Value value(std::uint64_t s, const std::string &p) const override { return remote.value(s, p); }
    std::uint64_t received(std::uint64_t s, const std::string &p) const override { return remote.received(s, p); }
    bool setNumber(std::uint64_t s, const std::string &p, double v) override
    {
        return !m_view.m_readOnly && told(remote.setNumber(s, p, v), pxs::convert::fromUtf8(p), QJsonArray{v});
    }
    bool setValue(std::uint64_t s, const std::string &p, const pxs::core::Value &v) override
    {
        return !m_view.m_readOnly && told(remote.setValue(s, p, v), pxs::convert::fromUtf8(p), QJsonArray{pxs::convert::toJson(v)});
    }
    bool told(bool ok, const QString &path, const QJsonArray &v)
    {
        if (ok && m_context.remoteWrote) m_context.remoteWrote(m_view.m_label, path, v);
        return ok;
    }
    pxs::oscquery::RemoteSource remote;

private:
    OscQueryView &m_view;
    Context &m_context;
};

static constexpr int kRowMargin = 2; // above and below what a row holds

namespace {
// A hairline under each row: what tells them apart, without room between them
class RowLines final : public QStyledItemDelegate
{
public:
    using QStyledItemDelegate::QStyledItemDelegate;
    void paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const override
    {
        QStyledItemDelegate::paint(painter, option, index);
        QColor line = option.palette.color(QPalette::Text);
        line.setAlpha(28);
        painter->fillRect(QRect(option.rect.left(), option.rect.bottom(), option.rect.width(), 1), line);
    }
};
} // namespace

// A colour published one node for each channel
static bool startsWith(const std::string &s, const char *prefix)
{
    return s.rfind(prefix, 0) == 0;
}
static bool channel(const pxs::core::oscquery::RemoteNode &node)
{
    return node.hasValue() && node.type.size() == 1 && !node.extendedType.empty() && startsWith(node.extendedType[0], "color.rgb.");
}

static QString shown(const QJsonArray &v) { return v.isEmpty() ? QString() : QString::fromUtf8(QJsonDocument(v).toJson(QJsonDocument::Compact)); }

OscQueryView::OscQueryView(Context &context, const QString &host, quint16 port, QWidget *parent,
                           std::shared_ptr<pxs::oscquery::Client> client)
    : QWidget(parent), m_client(client ? client : std::make_shared<pxs::oscquery::Client>(context.devices.loop())), m_source(std::make_unique<Source>(*this, context)), m_label(dev::hostPort(host, port))
{
    auto *l = new QVBoxLayout(this);
    l->setContentsMargins(0, 0, 0, 0);
    m_search = new QLineEdit;
    m_search->setObjectName(QStringLiteral("search"));
    m_search->setPlaceholderText(tr("Search addresses"));
    m_search->setClearButtonEnabled(true);
    m_compact = QSettings().value(QStringLiteral("oscquery/compact"), false).toBool();
    auto *compact = new QPushButton(tr("Compact"));
    compact->setObjectName(QStringLiteral("compactRows"));
    compact->setCheckable(true);
    compact->setChecked(m_compact);
    compact->setToolTip(tr("One line for each value: numbers dragged or typed, colors as squares"));
    connect(compact, &QPushButton::toggled, this, [this](bool on) {
        m_compact = on;
        QSettings().setValue(QStringLiteral("oscquery/compact"), on);
        if (loaded()) fill();
    });
    m_tree = new QTreeWidget;
    connect(m_tree, &QTreeWidget::itemChanged, this, [this](QTreeWidgetItem *item, int column) {
        if (column || !m_checkState || !item->data(0, Qt::CheckStateRole).isValid()) return;
        const auto path = item->data(0, Qt::UserRole).toString();
        const auto old = m_checkState(path);
        const bool checked = item->checkState(0) == Qt::Checked;
        if (old && *old != checked) emit pathChecked(path, checked);
    });
    m_tree->setItemDelegate(new RowLines(m_tree));
    m_tree->setHeaderLabels({tr("Address"), tr("Type"), tr("Value")});
    m_tree->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel); // rows can be tall: a colour, a pad
    m_tree->setMinimumHeight(220);
    m_tree->header()->setStretchLastSection(true);
    m_tree->setColumnWidth(0, 180);
    m_tree->setColumnWidth(1, 60);
    auto *bar = new QHBoxLayout;
    bar->addWidget(m_search, 1);
    bar->addWidget(compact);
    l->addLayout(bar);
    l->addWidget(m_tree, 1);

    auto *pages = new QHBoxLayout;
    m_previous = new QPushButton(tr("Previous"));
    m_next = new QPushButton(tr("Next"));
    m_next->setObjectName(QStringLiteral("nextPage"));
    m_range = new QLabel;
    pages->addWidget(m_previous);
    pages->addWidget(m_range, 1, Qt::AlignCenter);
    pages->addWidget(m_next);
    l->addLayout(pages);
    m_range->hide();
    m_previous->hide();
    m_next->hide();
    connect(m_previous, &QPushButton::clicked, this, [this] { --m_page; fill(); });
    connect(m_next, &QPushButton::clicked, this, [this] { ++m_page; fill(); });
    auto *delay = new QTimer(this);
    delay->setSingleShot(true);
    connect(m_search, &QLineEdit::textChanged, delay, [delay] { delay->start(120); });
    connect(delay, &QTimer::timeout, this, [this] { m_page = 0; fill(); });
    connect(m_client.get(), &pxs::oscquery::Client::ready, this, [this] { fill(); });
    connect(m_client.get(), &pxs::oscquery::Client::treeChanged, this, [this] { fill(); });
    connect(m_client.get(), &pxs::oscquery::Client::failed, this, [this](const QString &why) {
        m_items.clear();
        m_editors.clear();
        m_tree->clear();
        m_tree->addTopLevelItem(new QTreeWidgetItem(QStringList{why}));
    });
    connect(m_client.get(), &pxs::oscquery::Client::valueChanged, this,
            [this, &context](const QString &path, const pxs::core::ValueList &value) {
                if (!isVisible()) return;
                const QJsonArray v = pxs::convert::toJsonArray(value);
                m_dirty[path] = v;
                if (context.remoteReceived) context.remoteReceived(m_label, path, v);
            });
    // A cue, a rule, another view of the same device: a server that is polled tells nothing of what it was sent
    connect(m_client.get(), &pxs::oscquery::Client::written, this, [this](const QString &path) {
        if (isVisible()) readAgain(path);
    });
    m_timer.setInterval(33);
    connect(&m_timer, &QTimer::timeout, this, [this] { flush(); });
    if (!client) m_client->open(host, port);
    else if (loaded()) fill();
}

OscQueryView::~OscQueryView()
{
    m_client->watchRows(this, {});
    m_client->disconnect(this);
    delete m_tree; // its widgets, before the source and the client they read
}

void OscQueryView::setReadOnly(bool readOnly)
{
    m_readOnly = readOnly;
    for (auto editor : std::as_const(m_editors))
        if (editor) editor->setDisabled(readOnly);
}

void OscQueryView::setCheckStateProvider(CheckState provider)
{
    m_checkState = std::move(provider);
    refreshChecks();
}

void OscQueryView::refreshChecks()
{
    const QSignalBlocker block(m_tree);
    for (auto it = m_items.cbegin(); it != m_items.cend(); ++it) {
        const auto state = m_checkState ? m_checkState(it.key()) : std::nullopt;
        if (state) it.value()->setCheckState(0, *state ? Qt::Checked : Qt::Unchecked);
        else it.value()->setData(0, Qt::CheckStateRole, QVariant());
    }
}

void OscQueryView::fill()
{
    if (!isVisible()) { m_pending = true; return; }
    m_pending = false;
    m_dirty.clear();
    m_seen = 0;
    // A tree that changed keeps the selection and where it was scrolled to
    const QString selected = m_tree->currentItem() ? m_tree->currentItem()->data(0, Qt::UserRole).toString() : QString();
    const int scrolled = m_tree->verticalScrollBar()->value();
    m_tree->clear();
    m_items.clear();
    m_editors.clear();
    add(m_client->tree().root(), m_tree->invisibleRootItem());
    if (m_checkState) refreshChecks();
    m_tree->expandAll();
    const bool more = m_seen > (m_page + 1) * pageSize;
    if (m_page && m_items.isEmpty()) { m_page = 0; fill(); return; }
    m_previous->setVisible(m_page || more);
    m_range->setVisible(m_page || more);
    m_next->setVisible(m_page || more);
    m_previous->setEnabled(m_page > 0);
    m_next->setEnabled(more);
    m_range->setText(tr("Page %1").arg(m_page + 1));
    if (auto *item = m_items.value(selected)) m_tree->setCurrentItem(item);
    furnish();
    m_tree->verticalScrollBar()->setValue(scrolled);
}

void OscQueryView::add(const pxs::core::oscquery::RemoteNode &node, QTreeWidgetItem *parent)
{
    const auto needle = m_search->text().trimmed();
    const auto visit = [&](const auto &entry) {
        const auto &[name, child] = entry;
        const QString path = pxs::convert::fromUtf8(child.path);
        const bool edited = channel(child) && parent != m_tree->invisibleRootItem() &&
            (node.type.empty() || (!node.extendedType.empty() && startsWith(node.extendedType[0], "color.rgb")));
        if (edited && !m_checkState) return;
        bool match = needle.isEmpty() || path.contains(needle, Qt::CaseInsensitive);
        if (!match) {
            for (const auto &[key, part] : child.children)
                if (channel(part) && pxs::convert::fromUtf8(part.path).contains(needle, Qt::CaseInsensitive)) match = true;
        }
        const bool include = match && m_seen++ >= m_page * pageSize && m_seen <= (m_page + 1) * pageSize;
        if (!include && child.children.empty()) return;
        auto item = std::make_unique<QTreeWidgetItem>();
        add(child, item.get());
        if (!include && !item->childCount()) return;
        item->setText(0, pxs::convert::fromUtf8(name));
        item->setText(1, pxs::convert::fromUtf8(child.type) + (child.access == 2 ? tr(" (write only)") : QString()));
        item->setText(2, shown(pxs::convert::toJsonArray(child.value)));
        item->setData(0, Qt::UserRole, path);
        QStringList channels;
        QString firstChannel;
        for (const auto &[key, part] : child.children) {
            if (!channel(part)) continue;
            const auto partPath = pxs::convert::fromUtf8(part.path);
            if (firstChannel.isEmpty()) firstChannel = partPath;
            if (part.access & 1) channels.append(partPath);
        }
        if (!firstChannel.isEmpty()) item->setData(0, Qt::UserRole + 2, firstChannel);
        item->setData(0, Qt::UserRole + 1, channels);
        item->setSizeHint(0, QSize(0, m_tree->fontMetrics().height() + 2 * kRowMargin + 2));
        item->setToolTip(0, pxs::convert::fromUtf8(child.description));
        m_items[path] = item.get();
        parent->addChild(item.release());
    };
    const auto enable = node.children.find("enable");
    if (enable != node.children.end()) visit(*enable);
    for (const auto &entry : node.children) {
        if (m_seen > (m_page + 1) * pageSize) break;
        if (entry.first != "enable") visit(entry);
    }
}

bool OscQueryView::select(const QString &path)
{
    QTreeWidgetItem *item = m_items.value(path);
    if (!item && m_client->tree().find(pxs::convert::toUtf8(path))) {
        const QSignalBlocker block(m_search);
        m_search->setText(path);
        m_page = 0;
        fill();
        item = m_items.value(path);
    }
    if (!item) return false;
    m_tree->setCurrentItem(item);
    m_tree->scrollToItem(item);
    furnish(item);
    return true;
}

QWidget *OscQueryView::editorAt(const QString &path) const { return m_editors.value(path); }

void OscQueryView::showEvent(QShowEvent *)
{
    if (m_pending) fill();
    else
        for (auto it = m_items.constBegin(); it != m_items.constEnd(); ++it) readAgain(it.key()); // what changed while it was hidden
    m_timer.start();
}

void OscQueryView::readAgain(const QString &path)
{
    if (const auto *node = m_client->tree().find(pxs::convert::toUtf8(path))) m_dirty[path] = pxs::convert::toJsonArray(node->value);
}

void OscQueryView::hideEvent(QHideEvent *)
{
    m_timer.stop();
    m_dirty.clear();
    m_client->watchRows(this, {});
}

void OscQueryView::flush()
{
    for (auto it = m_dirty.constBegin(); it != m_dirty.constEnd(); ++it)
        if (auto *item = m_items.value(it.key()); item && !m_editors.contains(it.key())) item->setText(2, shown(it.value()));
    for (auto e = m_editors.constBegin(); e != m_editors.constEnd() && !m_dirty.isEmpty(); ++e) {
        if (!e.value()) continue;
        // A color's channels are told one by one, at their own addresses
        const QString bound = e.value()->bound();
        bool changed = m_dirty.contains(e.key());
        for (auto it = m_dirty.constBegin(); !changed && !bound.isEmpty() && it != m_dirty.constEnd(); ++it)
            changed = it.key() == bound || it.key().startsWith(bound + QLatin1Char('/'));
        if (changed) e.value()->refresh();
    }
    m_dirty.clear();
    furnish();
}

void OscQueryView::furnish()
{
    if (!isVisible()) return;
    const int bottom = m_tree->viewport()->height();
    QSet<QString> visible;
    for (auto *item = m_tree->itemAt(0, 0); item && m_tree->visualItemRect(item).top() < bottom; item = m_tree->itemBelow(item)) {
        const auto path = item->data(0, Qt::UserRole).toString();
        const auto *node = m_client->tree().find(pxs::convert::toUtf8(path));
        if (!node) continue;
        if (node->hasValue() && node->kind != "action" && (node->access & 1)) visible.insert(path);
        for (const auto &part : item->data(0, Qt::UserRole + 1).toStringList()) visible.insert(part);
        furnish(item);
    }
    m_client->watchRows(this, visible);
}

void OscQueryView::furnish(QTreeWidgetItem *item)
{
    const QString row = item->data(0, Qt::UserRole).toString();
    if (m_editors.contains(row)) return;
    const auto *node = m_client->tree().find(pxs::convert::toUtf8(row));
    if (!node) return;
    // Such a colour is one picker, in the row above its channels, which keep their numbers
    if (channel(*node) && item->parent()) return;
    if (!node->hasValue()) {
        const auto firstChannel = item->data(0, Qt::UserRole + 2).toString();
        if (firstChannel.isEmpty()) return;
        node = m_client->tree().find(pxs::convert::toUtf8(firstChannel));
    }
    if (!node) return;
    const QString path = pxs::convert::fromUtf8(node->path);
    std::function<void(const QJsonArray &)> write;
    if (node->access & 2)
        write = [this, path](const QJsonArray &v) {
            if (!m_readOnly) m_source->told(m_client->write(path, pxs::convert::fromJsonArray(v)), path, v);
        };
    const auto read = [this, path] {
        const auto *now = m_client->tree().find(pxs::convert::toUtf8(path));
        return now ? pxs::convert::toJsonArray(now->value) : QJsonArray();
    };
    auto *editor = new pxs::remoteview::NodeEditor(*m_source, *node, read, write, nullptr, m_compact);
    editor->setDisabled(m_readOnly);
    editor->layout()->setContentsMargins(0, kRowMargin, kRowMargin, kRowMargin);
    // The row is already named: the editor's own name, its first label, is not repeated
    auto *name = editor->findChild<QLabel *>(QString(), Qt::FindDirectChildrenOnly);
    if (!name)
        if (auto *inner = editor->findChild<QWidget *>(QString(), Qt::FindDirectChildrenOnly)) name = inner->findChild<QLabel *>(QString(), Qt::FindDirectChildrenOnly);
    if (name) name->hide();
    for (auto *text : editor->findChildren<QPlainTextEdit *>()) { // one line in a row; Shift+Enter still makes more
        text->setObjectName(QStringLiteral("rowText"));
        text->setFixedHeight(text->fontMetrics().lineSpacing() + 12);
        text->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    }
    // The wheel scrolls the tree: it does not move a value passing under it
    editor->installEventFilter(this);
    for (auto *w : editor->findChildren<QWidget *>())
        if (w->window() == editor->window()) w->installEventFilter(this); // not those of a menu's list
    m_editors.insert(row, editor);
    item->setText(2, QString());
    m_tree->setItemWidget(item, 2, editor);
}

bool OscQueryView::eventFilter(QObject *watched, QEvent *event)
{
    // A row whose editor changes height (the colour picker's wheel): the tree measures it again
    if (event->type() == QEvent::LayoutRequest && watched->parent() == m_tree->viewport())
        QMetaObject::invokeMethod(m_tree, "doItemsLayout", Qt::QueuedConnection);
    if (event->type() != QEvent::Wheel) return QWidget::eventFilter(watched, event);
    const auto *wheel = static_cast<QWheelEvent *>(event);
    QWidget *view = m_tree->viewport();
    QWheelEvent copy(view->mapFromGlobal(wheel->globalPosition()), wheel->globalPosition(), wheel->pixelDelta(), wheel->angleDelta(),
                     wheel->buttons(), wheel->modifiers(), wheel->phase(), wheel->inverted(), wheel->source());
    QCoreApplication::sendEvent(view, &copy);
    event->accept();
    return true;
}

} // namespace pxs::devicemanager
