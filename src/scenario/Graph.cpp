#include <pxs/Scenario.h>
#include <pxs/Theme.h>

#include <QtWidgets>

#include <cmath>
#include <utility>

namespace pxs::scenario {
namespace {

enum class Kind { Sensor, Rule, Timeline, Target };

struct Node : QGraphicsRectItem {
    Node(Kind type, quint64 identity, const QString &title, const QString &detail, QPointF position)
        : QGraphicsRectItem(0, 0, 208, 58), label(title), kind(type), index(identity)
    {
        const auto palette = current();
        const auto accent = kind == Kind::Timeline ? palette.secondaryAccent
                         : kind == Kind::Rule ? palette.warn : palette.live;
        setBrush(palette.alternate);
        setPen(QPen(accent, 1));
        setPos(position);
        setFlag(ItemIsMovable, kind == Kind::Rule || kind == Kind::Timeline);
        setFlag(ItemIsSelectable);
        setZValue(1);
        setToolTip(title + "\n" + detail);
        auto *heading = new QGraphicsSimpleTextItem(this);
        auto font = heading->font();
        font.setBold(true);
        heading->setFont(font);
        heading->setText(QFontMetrics(font).elidedText(title, Qt::ElideRight, 186));
        heading->setBrush(palette.text);
        heading->setPos(10, 7);
        caption = new QGraphicsSimpleTextItem(this);
        idleCaption = detail;
        caption->setText(QFontMetrics(caption->font()).elidedText(detail, Qt::ElideRight, 186));
        caption->setBrush(palette.muted);
        caption->setPos(10, 32);
        if (kind != Kind::Target) {
            auto *port = new QGraphicsEllipseItem(200, 21, 16, 16, this);
            port->setBrush(accent);
            port->setPen(QPen(palette.canvas, 2));
        }
    }

    QPointF input() const { return pos() + QPointF(0, 29); }
    QPointF output() const { return pos() + QPointF(208, 29); }
    QGraphicsSimpleTextItem *caption;
    QString idleCaption, label;
    Kind kind;
    quint64 index;
};

QPainterPath wire(QPointF from, QPointF to)
{
    QPainterPath path(from);
    const double arc = std::max(34.0, std::abs(to.x() - from.x()) * 0.45);
    path.cubicTo(from + QPointF(arc, 0), to - QPointF(arc, 0), to);
    return path;
}

class GraphView final : public QGraphicsView {
public:
    GraphView(Scenario &scenario, QUndoStack *undo, QWidget *parent)
        : QGraphicsView(parent), m_scenario(scenario), m_undo(undo)
    {
        setScene(new QGraphicsScene(this));
        setBackgroundBrush(current().canvas);
        setRenderHint(QPainter::Antialiasing);
        setDragMode(ScrollHandDrag);
        setTransformationAnchor(AnchorUnderMouse);
        connect(&scenario, &Scenario::changed, this, [this] {
            m_dirty = true;
            QMetaObject::invokeMethod(this, &GraphView::rebuild, Qt::QueuedConnection);
        });
        connect(&scenario, &Scenario::graphLayoutChanged, this, &GraphView::rebuild, Qt::QueuedConnection);
        auto *timer = new QTimer(this);
        connect(timer, &QTimer::timeout, this, [this] {
            if (!isVisible()) return;
            for (auto *node : m_timelines) {
                const auto *a = m_scenario.animation(node->index);
                if (!a) continue;
                const bool playing = a->state == core::timeline::State::Playing;
                const bool paused = a->state == core::timeline::State::Paused;
                const auto text = playing || paused
                    ? tr("%1 · %2 s").arg(playing ? tr("Playing") : tr("Paused")).arg(a->position(), 0, 'f', 1)
                    : node->idleCaption;
                if (text == node->caption->text()) continue;
                node->caption->setText(text);
                node->caption->setBrush(playing ? current().live : paused ? current().warn : current().muted);
                node->setPen(QPen(playing ? current().live : current().secondaryAccent, playing ? 2 : 1));
            }
        });
        timer->start(100);
        rebuild();
    }

    void fit()
    {
        m_autoFit = true;
        if (scene()->items().isEmpty()) return;
        fitInView(sceneRect(), Qt::KeepAspectRatio);
        if (transform().m11() > 1.1) resetTransform();
        centerOn(sceneRect().center());
    }
    void edit()
    {
        if (m_dirty) return;
        if (auto *node = selected(); node && node->kind == Kind::Rule)
            m_scenario.editRule(this, int(node->index));
    }

    void remove()
    {
        if (m_dirty) return;
        auto *node = selected();
        if (!node || node->kind != Kind::Rule) return;
        auto rules = m_scenario.triggers();
        rules.removeAt(qsizetype(node->index));
        apply(std::move(rules), tr("Remove rule"));
    }

protected:
    // The left button only: the others select, move and connect nothing
    void mouseDoubleClickEvent(QMouseEvent *event) override
    {
        if (event->button() != Qt::LeftButton) return event->ignore();
        if (m_dirty) return;
        auto *node = at(event->position().toPoint());
        if (node && node->kind == Kind::Rule) m_scenario.editRule(this, int(node->index));
        else if (node && node->kind == Kind::Timeline) {
            m_scenario.setCurrentTimeline(node->index);
            emit m_scenario.timelineEditorRequested();
        }
        else QGraphicsView::mouseDoubleClickEvent(event);
    }

    void mousePressEvent(QMouseEvent *event) override
    {
        if (event->button() != Qt::LeftButton) return event->ignore();
        if (m_dirty) return;
        auto *node = at(event->position().toPoint());
        if (node && node->kind != Kind::Target
            && QLineF(mapToScene(event->position().toPoint()), node->output()).length() <= 12) {
            m_origin = node;
            m_preview = scene()->addPath(wire(node->output(), node->output()), QPen(current().warn, 2, Qt::DashLine));
            event->accept();
            return;
        }
        m_moved = node && node->flags().testFlag(QGraphicsItem::ItemIsMovable) ? node : nullptr;
        if (m_moved) m_start = m_moved->pos();
        QGraphicsView::mousePressEvent(event);
    }

    void mouseMoveEvent(QMouseEvent *event) override
    {
        if (m_origin) {
            m_preview->setPath(wire(m_origin->output(), mapToScene(event->position().toPoint())));
            return;
        }
        QGraphicsView::mouseMoveEvent(event);
        for (const auto &edge : m_edges) edge.path->setPath(wire(edge.from->output(), edge.to->input()));
    }

    void mouseReleaseEvent(QMouseEvent *event) override
    {
        if (event->button() != Qt::LeftButton) return event->ignore();
        if (m_dirty) {
            if (!m_origin) QGraphicsView::mouseReleaseEvent(event);
            m_origin = m_moved = nullptr;
            m_preview = nullptr;
            rebuild();
            return;
        }
        if (auto *origin = std::exchange(m_origin, nullptr)) {
            delete std::exchange(m_preview, nullptr);
            auto *destination = at(event->position().toPoint());
            if (!destination) return;
            auto rules = m_scenario.triggers();
            if (origin->kind == Kind::Rule && destination->kind == Kind::Timeline) {
                auto &rule = rules[qsizetype(origin->index)];
                rule.timeline = destination->index;
                if (rule.other == rule.timeline) rule.mode = Trigger::Mode::Parallel;
            } else if (origin->kind == Kind::Sensor && destination->kind == Kind::Rule) {
                auto &rule = rules[qsizetype(destination->index)];
                rule.source = rules[qsizetype(origin->index)].source;
                rule.completed = 0;
            } else if (origin->kind == Kind::Timeline && destination->kind == Kind::Rule) {
                auto &rule = rules[qsizetype(destination->index)];
                if (!rule.timeline) return;
                rule.completed = origin->index;
            } else return;
            apply(std::move(rules), tr("Connect graph nodes"));
            return;
        }
        QGraphicsView::mouseReleaseEvent(event);
        auto *node = std::exchange(m_moved, nullptr);
        if (!node || node->pos() == m_start) return;
        if (node->kind == Kind::Rule) m_scenario.setRulePosition(int(node->index), node->pos());
        if (node->kind == Kind::Timeline) m_scenario.setTimelinePosition(node->index, node->pos());
    }

    void resizeEvent(QResizeEvent *event) override
    {
        QGraphicsView::resizeEvent(event);
        if (m_autoFit) QTimer::singleShot(0, this, [this] { if (m_autoFit) fit(); });
    }

public:
    void actualSize()
    {
        m_autoFit = false;
        resetTransform();
        if (auto *node = selected()) centerOn(node);
        else centerOn(sceneRect().center());
    }

protected:
    void wheelEvent(QWheelEvent *event) override
    {
        event->accept();
        const int turned = event->angleDelta().y();
        if (!turned) return; // sideways, or a trackpad's gesture that starts or ends
        m_autoFit = false;
        const double factor = std::pow(1.15, turned / 120.0);
        if (transform().m11() * factor >= 0.3 && transform().m11() * factor <= 2.4) scale(factor, factor);
    }

private:
    struct Connection { Node *from, *to; QGraphicsPathItem *path; };

    Node *at(QPoint point) const
    {
        auto *item = itemAt(point);
        while (item && item->parentItem()) item = item->parentItem();
        return dynamic_cast<Node *>(item);
    }
    Node *selected() const
    {
        const auto items = scene()->selectedItems();
        return items.isEmpty() ? nullptr : dynamic_cast<Node *>(items.front());
    }
    void apply(QList<Trigger> rules, const QString &text)
    {
        if (!m_undo) { m_scenario.setTriggers(std::move(rules)); return; }
        class Edit final : public QUndoCommand {
        public:
            Edit(Scenario &scenario, QList<Trigger> replacement, const QString &text)
                : QUndoCommand(text), model(&scenario), revision(scenario.sequencer().documentRevision()), before(scenario.triggers()), after(std::move(replacement)) {}
            void undo() override { if (model && model->sequencer().documentRevision() == revision) model->setTriggers(before); }
            void redo() override { if (model && model->sequencer().documentRevision() == revision) model->setTriggers(after); }
        private:
            QPointer<Scenario> model;
            quint64 revision;
            QList<Trigger> before, after;
        };
        m_undo->push(new Edit(m_scenario, std::move(rules), text));
    }

    void rebuild()
    {
        if (m_origin || m_moved) {
            m_dirty = true;
            return;
        }
        m_dirty = false;
        m_timelines.clear();
        // What is selected stays so, unless a rule came or went: the rules are numbered
        struct {
            Kind kind;
            quint64 index;
            QString label;
        } kept{Kind::Target, 0, {}};
        const auto count = m_scenario.triggers().size();
        const bool numbered = std::exchange(m_rules, count) == count;
        if (const auto *node = selected(); node && (node->kind == Kind::Timeline || (node->kind == Kind::Rule && numbered)))
            kept = {node->kind, node->index, node->label};
        scene()->clear();
        m_edges.clear();
        std::map<quint64, Node *> timelines;
        const auto append = [this, &kept](Kind kind, quint64 id, const QString &title, const QString &detail, QPointF pos) {
            auto *item = new Node(kind, id, title, detail, pos);
            scene()->addItem(item);
            if (kind != Kind::Target && kind == kept.kind && id == kept.index && title == kept.label) item->setSelected(true);
            if (kind == Kind::Timeline) m_timelines.append(item);
            return item;
        };
        const auto connectNodes = [this](Node *from, Node *to, const QColor &color) {
            if (from && to) m_edges.push_back({from, to, scene()->addPath(wire(from->output(), to->input()), QPen(color, 2))});
        };

        int row = 0;
        for (const auto &[id, name] : m_scenario.timelines()) {
            const auto *a = m_scenario.animation(id);
            const auto loops = a->loop == core::timeline::Loop::Once ? QStringLiteral("×1")
                : a->repeat ? QStringLiteral("×%1").arg(a->repeat) : QStringLiteral("∞");
            timelines.emplace(id, append(Kind::Timeline, id, name, tr("Timeline  %1").arg(loops),
                m_scenario.timelinePosition(id).value_or(QPointF(540, row++ * 82))));
        }
        const auto &rules = m_scenario.triggers();
        std::map<std::pair<quint64, QString>, Node *> sensors;
        for (int i = 0; i < rules.size(); ++i) {
            const auto &rule = rules.at(i);
            const QString mode[] = {tr("In parallel"), tr("Replace"), tr("Wait for completion")};
            auto *gate = append(Kind::Rule, quint64(i), rule.name,
                rule.completed ? tr("On completion · %1").arg(mode[int(rule.mode)])
                : rule.timeline ? tr("%1 %2 · %3").arg(rule.edge == Trigger::Edge::Rising ? "↑" : "↓")
                        .arg(rule.threshold).arg(mode[int(rule.mode)]) : tr("Relay value"),
                rule.graphPosition.value_or(QPointF(268, i * 82)));
            Node *input = nullptr;
            if (rule.completed) {
                const auto found = timelines.find(rule.completed);
                if (found != timelines.end()) input = found->second;
            } else {
                auto [sensor, inserted] = sensors.try_emplace({rule.source.device, rule.source.path}, nullptr);
                if (inserted)
                    sensor->second = append(Kind::Sensor, quint64(i), m_scenario.addressName(rule.source),
                                             tr("Signal"), QPointF(0, i * 82));
                input = sensor->second;
            }
            connectNodes(input, gate, current().warn);
            if (rule.timeline) {
                const auto found = timelines.find(rule.timeline);
                if (found != timelines.end()) connectNodes(gate, found->second, current().secondaryAccent);
            } else {
                auto *target = append(Kind::Target, quint64(i), m_scenario.addressName(rule.target),
                                      tr("Destination"), QPointF(810, i * 82));
                connectNodes(gate, target, current().live);
            }
        }
        scene()->setSceneRect(scene()->itemsBoundingRect().adjusted(-36, -34, 36, 34));
        if (m_autoFit && isVisible()) fit();
    }

    Scenario &m_scenario;
    QUndoStack *m_undo;
    bool m_autoFit = true;
    QList<Node *> m_timelines;
    qsizetype m_rules = 0;
    QList<Connection> m_edges;
    bool m_dirty = false;
    Node *m_origin = nullptr, *m_moved = nullptr;
    QPointF m_start;
    QGraphicsPathItem *m_preview = nullptr;
};

} // namespace

QWidget *Scenario::graphView(QUndoStack *undo, QWidget *parent)
{
    auto *panel = new QWidget(parent);
    auto *root = new QVBoxLayout(panel);
    root->setContentsMargins(tokens::kSpaceS, tokens::kSpaceS, tokens::kSpaceS, tokens::kSpaceS);
    auto *toolbar = new QHBoxLayout;
    auto *add = new QPushButton(tr("+ Rule"), panel);
    auto *addTimeline = new QPushButton(tr("+ Timeline"), panel);
    auto *edit = new QPushButton(tr("Edit rule"), panel);
    auto *remove = new QPushButton(tr("Remove rule"), panel);
    auto *fit = new QPushButton(tr("Fit"), panel);
    auto *actual = new QPushButton(tr("100%"), panel);
    actual->setToolTip(tr("Show actual size around the selected node"));
    for (auto *button : {add, addTimeline, edit, remove, fit, actual}) toolbar->addWidget(button);
    toolbar->addStretch();
    auto *hint = new QLabel(tr("Drag an output port to connect nodes"), panel);
    hint->setObjectName("caption");
    hint->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    hint->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    hint->setToolTip(hint->text());
    toolbar->addWidget(hint, 1);
    root->addLayout(toolbar);
    auto *graph = new GraphView(*this, undo, panel);
    root->addWidget(graph, 1);
    const auto selection = [graph, edit, remove] {
        const auto items = graph->scene()->selectedItems();
        const auto *node = items.size() == 1 ? dynamic_cast<Node *>(items.first()) : nullptr;
        const bool rule = node && node->kind == Kind::Rule;
        edit->setEnabled(rule);
        remove->setEnabled(rule);
    };
    connect(graph->scene(), &QGraphicsScene::selectionChanged, panel, selection);
    selection();
    connect(add, &QPushButton::clicked, panel, [this, panel] { editRule(panel, -1); });
    connect(addTimeline, &QPushButton::clicked, panel, [this, panel] {
        const auto name = QInputDialog::getText(panel, tr("New timeline"), tr("Name")).trimmed();
        if (!name.isEmpty()) this->addTimeline(name);
    });
    connect(edit, &QPushButton::clicked, graph, &GraphView::edit);
    connect(remove, &QPushButton::clicked, graph, &GraphView::remove);
    connect(fit, &QPushButton::clicked, graph, &GraphView::fit);
    connect(actual, &QPushButton::clicked, graph, &GraphView::actualSize);
    QTimer::singleShot(0, graph, &GraphView::fit);
    return panel;
}

} // namespace pxs::scenario
