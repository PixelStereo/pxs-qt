#include <QCoreApplication>
#include <pxs/Theme.h>
#include <pxs/Popup.h>
#include "pxs/FilterEditor.h"

#include "Fields.h"
#include "pxs/ChainCards.h"
#include "pxs/CurveLane.h"
#include "pxs/AdsrCurve.h"

#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QContextMenuEvent>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QKeyEvent>
#include <QMimeData>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLineEdit>
#include <QSignalBlocker>
#include <QLabel>
#include <QMenu>
#include <QMouseEvent>
#include <QPointer>
#include <QProgressBar>
#include <QPushButton>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWidgetAction>
#include <algorithm>
#include <cmath>
#include <pxs/ResetLabel.h>
#include <tuple>

using namespace pxs;
using namespace pxs::interaction;

namespace pxs::filterview {

namespace {
using pxs::ResetLabel;

int signalLevel(double value, std::pair<double, double> span)
{
    const auto [low, high] = span;
    const double position = high > low ? (value - low) / (high - low) : 0.;
    return int(std::lround(1000 * std::clamp(position, 0., 1.)));
}

constexpr auto filtersMime = "application/x-pxs-filters";
constexpr int maxPastedFilters = 64;

// The filters as JSON text: {"pxsFilters": 1, "stages": [...]}, the same bytes as the clipboard's own format and as its plain text
QByteArray filtersToClipboard(const std::vector<pxs::core::interaction::Stage> &stages)
{
    QJsonArray array;
    for (const auto &stage : stages) {
        const auto doc = QJsonDocument::fromJson(QByteArray::fromStdString(pxs::core::interaction::toJson(stage)));
        if (doc.isObject()) array.append(doc.object());
    }
    QJsonObject root;
    root.insert(QStringLiteral("pxsFilters"), 1);
    root.insert(QStringLiteral("stages"), array);
    return QJsonDocument(root).toJson(QJsonDocument::Indented);
}

std::vector<pxs::core::interaction::Stage> filtersFromClipboard(const QMimeData *mime)
{
    std::vector<pxs::core::interaction::Stage> stages;
    if (!mime) return stages;
    const QByteArray raw = mime->hasFormat(filtersMime) ? mime->data(filtersMime) : mime->text().toUtf8();
    if (raw.isEmpty() || raw.size() > (4 << 20)) return stages;
    const auto doc = QJsonDocument::fromJson(raw);
    if (!doc.isObject() || !doc.object().contains(QStringLiteral("pxsFilters"))) return stages;
    for (const QJsonValue &value : doc.object().value(QStringLiteral("stages")).toArray()) {
        if (int(stages.size()) >= maxPastedFilters) break;
        if (!value.isObject()) continue;
        const auto text = QJsonDocument(value.toObject()).toJson(QJsonDocument::Compact);
        if (auto stage = pxs::core::interaction::stageFromJson(std::string_view(text.constData(), size_t(text.size()))))
            stages.push_back(*stage);
    }
    return stages;
}

class FilterCard : public ChainCard {
public:
    using ChainCard::body;
    using ChainCard::enabled;
    using ChainCard::fold;
    using ChainCard::name;
    using ChainCard::remove;
    QProgressBar *level;
    int rows = 0, extras = 0, extraHeight = 0;
    std::function<void()> rename;

    FilterCard(const pxs::core::interaction::Stage &stage, bool open)
        : ChainCard(stage.name.empty() ? interactionStageName(stage)
                                       : QStringLiteral("%1 (%2)").arg(QString::fromStdString(stage.name), interactionFilterName(stage.kind)))
    {
        enabled->setChecked(stage.enabled);
        enabled->setToolTip("This filter on or off");
        enabled->setAccessibleName("Filter on");
        name->setToolTip("Double-click to rename");
        remove->setToolTip("Remove this filter");
        remove->setAccessibleName("Remove filter");
        level = addMeter(QStringLiteral("filterLevel"), QStringLiteral("The signal after this filter"));
        setExpanded(open);
        const auto info = filterInfo(stage.kind);
        setToolTip(QStringLiteral("%1. %2").arg(info.summary, info.detail));
    }

    // The existing filter controls keep their sizing when embedded in a panel.
    int chainHeight() const override
    {
        const auto *outer = static_cast<QVBoxLayout *>(layout());
        const auto *inner = static_cast<QVBoxLayout *>(body->layout());
        int total = outer->contentsMargins().top() + outer->contentsMargins().bottom()
                    + outer->itemAt(0)->sizeHint().height() + outer->spacing() + level->height();
        const int items = rows + extras;
        if (expanded() && items > 0) total += outer->spacing() + rows * 26 + extraHeight + (items - 1) * inner->spacing();
        return total;
    }

protected:
    void mouseDoubleClickEvent(QMouseEvent *event) override
    {
        if (event->button() == Qt::LeftButton && name->geometry().contains(event->position().toPoint()) && rename)
            QTimer::singleShot(0, this, rename); // it waits for a dialog, and the card may go meanwhile
        else ChainCard::mouseDoubleClickEvent(event);
    }
};
}

QStringList filterGroups() { return {QStringLiteral("Smooth"), QStringLiteral("Time"), QStringLiteral("Trigger"), QStringLiteral("Shape")}; }

FilterInfo filterInfo(InteractionFilter kind)
{
    using F = InteractionFilter;
    const auto make = [](const char *group, const char *summary, const char *detail) {
        return FilterInfo{QString::fromUtf8(group), QString::fromUtf8(summary), QString::fromUtf8(detail)};
    };
    switch (kind) {
    case F::Average: return make("Smooth", "mean of the last moments", "Calms a jittery signal: the longer the window, the smoother and the later. On a switch it is a vote: on when it was on most of the window.");
    case F::WeightedAverage: return make("Smooth", "smooths, reacts at once", "A gentle smoothing that starts moving immediately. The setting is about the time it takes to arrive. The first one to try on an expression.");
    case F::AttackRelease: return make("Smooth", "its own speed up and down", "Rises and falls at different speeds: quick to rise and slow to fall makes a blink or a smile linger. Good for expressions and gestures.");
    case F::Damper: return make("Smooth", "a spring, may overshoot", "Follows like a spring: lively and natural. Damping 1 never overshoots, lower swings past the value.");
    case F::Delay: return make("Time", "the value of N seconds ago", "Waits before passing the value on. Works on switches and counts: a gesture that starts a second later.");
    case F::Hold: return make("Time", "keeps a fall for N seconds", "A rise goes through at once, a fall waits: a switch stays on a moment after it went off, a measure holds its peak. Keeps a lost hand from flickering.");
    case F::Debounce: return make("Time", "ignores what does not last", "A change is followed only once it has stayed for N seconds. Removes the flicker of a switch or a count that the tracking hesitates on.");
    case F::AutoReturn: return make("Time", "back to rest after N seconds", "Goes back to off (or 0, or the value you set) after a while, even if the signal stays up. It is armed again when the signal is at rest.");
    case F::Envelope: return make("Trigger", "a hit becomes a fading pulse", "Each rise starts an attack / decay / sustain / release shape. Turns a gesture or a blink into a flash that fades by itself.");
    case F::PulseDetection: return make("Trigger", "a pulse at each sudden rise", "Fires 1 when the value jumps up quickly, then decays. Reacts to the movement, not to the level.");
    case F::Toggle: return make("Trigger", "flips on / off at each rise", "Each time the value goes up past the threshold the output changes: on, then off at the next one. A gesture as a push button.");
    case F::Threshold: return make("Trigger", "on or off around a level", "Gives 0 or 1 depending on a level, with a margin so it does not flicker around it.");
    case F::Math: return make("Shape", "add, multiply, round, power…", "An operation on the value: x + a, x × a, absolute value, 1 − x, rounding to a step…");
    case F::Remap: return make("Shape", "one range onto another", "Maps In Min..In Max to Out Min..Out Max. Use it to widen a small range (a mouth that barely opens) to 0..1.");
    case F::Clamp: return make("Shape", "keeps between two values", "Cuts what is below Min or above Max.");
    case F::Steps: return make("Shape", "only a few levels", "Rounds the value to N levels between 0 and 1: a staircase instead of a slope.");
    case F::Speed: return make("Shape", "how fast it moves", "Gives 0..1 from the speed of the signal, whatever its level: still is 0, a quick move is 1.");
    case F::Curve: return make("Shape", "a drawn curve", "A curve from 0..1 to 0..1.");
    default: break;
    }
    return make("Shape", "", "");
}

namespace {
std::function<void(QMenu *)> menuWatcher;
}
void setMenuWatcher(std::function<void(QMenu *)> watcher) { menuWatcher = std::move(watcher); }

void addFilterActions(QMenu *menu, const std::vector<InteractionFilter> &kinds, const std::function<void(InteractionFilter)> &chosen)
{
    if (menuWatcher) menuWatcher(menu);
    // A search field at the top: typing narrows the filters to those whose name, group or description holds the text, in one flat list
    // (Return adds the first one); empty, the groups are back
    auto *search = new QLineEdit(menu);
    search->setObjectName(QStringLiteral("filterMenuSearch"));
    search->setPlaceholderText(QCoreApplication::translate("pxs", "Search filters"));
    search->setClearButtonEnabled(true);
    auto *field = new QWidgetAction(menu);
    field->setDefaultWidget(search);
    menu->addAction(field);
    menu->addSeparator();
    std::vector<QAction *> groups;
    std::vector<std::pair<QAction *, QString>> found; // each filter once more, flat, with the text it is found by
    for (const auto &group : filterGroups()) {
        QMenu *sub = nullptr;
        for (auto kind : kinds) {
            const auto info = filterInfo(kind);
            if (info.group != group) continue;
            if (!sub) {
                sub = menu->addMenu(group);
                groups.push_back(sub->menuAction());
                if (menuWatcher) menuWatcher(sub);
            }
            const QString tip = QStringLiteral("%1. %2").arg(info.summary, info.detail);
            auto *action = sub->addAction(interactionFilterName(kind));
            action->setToolTip(tip);
            QObject::connect(action, &QAction::triggered, menu, [chosen, kind] { chosen(kind); });
            auto *flat = menu->addAction(interactionFilterName(kind));
            flat->setObjectName(QStringLiteral("filterMenuResult"));
            flat->setToolTip(tip);
            flat->setVisible(false);
            QObject::connect(flat, &QAction::triggered, menu, [chosen, kind] { chosen(kind); });
            found.push_back({flat, interactionFilterName(kind) + QLatin1Char(' ') + info.group + QLatin1Char(' ') + info.summary});
        }
    }
    QObject::connect(search, &QLineEdit::textChanged, menu, [groups, found](const QString &text) {
        const QString wanted = text.trimmed();
        for (QAction *group : groups) group->setVisible(wanted.isEmpty());
        for (const auto &[flat, words] : found) flat->setVisible(!wanted.isEmpty() && words.contains(wanted, Qt::CaseInsensitive));
    });
    QObject::connect(search, &QLineEdit::returnPressed, menu, [menu, found] {
        for (const auto &[flat, words] : found)
            if (flat->isVisible()) {
                menu->close();
                flat->trigger();
                return;
            }
    });
    // Typed at once: the field has the keys as the menu opens
    QObject::connect(menu, &QMenu::aboutToShow, search, [search] {
        search->clear();
        QTimer::singleShot(0, search, [search] { search->setFocus(Qt::PopupFocusReason); });
    });
}

FilterEditor::FilterEditor(QWidget *parent) : QWidget(parent)
{
    auto *column = new QVBoxLayout(this);
    column->setContentsMargins(pxs::tokens::kSpaceS, 0, 0, 0);
    title = new QLabel;
    QFont bold = title->font();
    bold.setBold(true);
    title->setFont(bold);
    title->setTextInteractionFlags(Qt::TextSelectableByMouse);
    // The group: its arrow folds the whole list of filters under the title, as a card folds its settings
    groupFold = new QToolButton;
    groupFold->setAutoRaise(true);
    groupFold->setArrowType(Qt::DownArrow);
    groupFold->setObjectName(QStringLiteral("filtersGroupFold"));
    groupFold->setToolTip("Show or hide the filters");
    connect(groupFold, &QToolButton::clicked, this, [this] { setGroupFolded(!groupUnfolded); });
    auto *head = new QHBoxLayout;
    head->addWidget(groupFold);
    head->addWidget(title, 1);
    column->addLayout(head);
    auto *tools = new QHBoxLayout;
    add = new QPushButton(QCoreApplication::translate("pxs", "Add filter"));
    add->setObjectName("addFilter");
    add->setToolTip("Add a filter at the end of the chain");
    clear = new QToolButton;
    clear->setText(QCoreApplication::translate("pxs", "Clear"));
    clear->setToolTip("Remove every filter");
    search = new QLineEdit;
    search->setObjectName(QStringLiteral("filterSearch"));
    search->setPlaceholderText(QCoreApplication::translate("pxs", "Search filters"));
    search->setClearButtonEnabled(true);
    search->setMaximumWidth(160);
    connect(search, &QLineEdit::textChanged, this, [this] { applySearch(); });
    tools->addWidget(add);
    tools->addWidget(clear);
    tools->addStretch();
    tools->addWidget(search); // at the right: it narrows the cards by their names
    column->addLayout(tools);
    input = ChainCard::createMeter(QStringLiteral("signalValue"), QStringLiteral("The signal as it comes in, before the filters"));
    inputRow = new QHBoxLayout;
    inputRow->addWidget(input);
    column->addLayout(inputRow);
    list = new ChainCardList;
    list->viewport()->installEventFilter(this);
    column->addWidget(list, 1);
    setFocusPolicy(Qt::ClickFocus);
    connect(clear, &QToolButton::clicked, this, [this] {
        picked.clear();
        anchor = -1;
        filters.clear();
        open.clear();
        rebuild();
        edited(true, "Clear Filters");
    });
    list->moveCard = [this](int from, int to) {
        const auto stage = filters[size_t(from)];
        const bool unfolded = open[size_t(from)];
        filters.erase(filters.begin() + from);
        open.erase(open.begin() + from);
        filters.insert(filters.begin() + to, stage);
        open.insert(open.begin() + to, unfolded);
        picked = {to}; // the card that was moved stays selected
        anchor = to;
        rebuild();
        edited(true, "Move Filter");
    };
    clearSignal();
}

void FilterEditor::clearSignal()
{
    active = false;
    spec = {};
    filters.clear();
    picked.clear();
    anchor = -1;
    open.clear();
    title->clear();
    title->setToolTip({});
    add->setEnabled(false);
    clear->setEnabled(false);
    list->setVisible(false);
    input->setVisible(false);
    rebuild();
}

void FilterEditor::setSignal(const Signal &signal, const FilterChain &chain)
{
    active = true;
    spec = signal;
    filters = chain;
    picked.clear();
    anchor = -1;
    open.assign(filters.size(), spec.unfolded);
    title->setText(spec.title);
    title->setToolTip(spec.tooltip);
    add->setEnabled(true);
    clear->setEnabled(true);
    list->setVisible(groupUnfolded);
    input->setVisible(true);
    showInput(false, 0);
    auto *menu = new QMenu(add);
    if (!spec.invert.empty()) {
        auto *invert = menu->addAction("Invert", this, [this] {
            for (const auto &stage : spec.invert) {
                filters.push_back(stage);
                open.push_back(false);
            }
            rebuild();
            edited(true, "Add Filter");
        });
        invert->setToolTip("Flips the signal");
        if (menuWatcher) menuWatcher(menu);
        menu->addSeparator();
    }
    std::vector<InteractionFilter> kinds = spec.offered;
    if (kinds.empty())
        for (int k = 0; k < kInteractionFilterCount; ++k) kinds.push_back(InteractionFilter(k));
    addFilterActions(menu, kinds, [this](InteractionFilter filter) { addFilter(filter); });
    delete add->menu();
    add->setMenu(menu);
    rebuild();
}

void FilterEditor::showInput(bool available, double value)
{
    if (!available) {
        input->setFormat(QStringLiteral("—"));
        input->setValue(input->minimum());
        return;
    }
    const double sent = spec.sent ? spec.sent(value) : value;
    input->setFormat(spec.text ? spec.text(sent) : QString::number(sent, 'f', 3));
    input->setValue(signalLevel(sent, {spec.lo, spec.hi}));
}

void FilterEditor::setTrace(bool available, double value, const std::vector<double> &afterEach)
{
    showInput(available, value);
    // Each card's own bar: the signal after its filter
    std::pair<double, double> span{spec.lo, spec.hi};
    for (int row = 0; row < list->count(); ++row) {
        auto *card = dynamic_cast<FilterCard *>(list->itemWidget(list->item(row)));
        if (!card) continue;
        const size_t index = size_t(row);
        span = interactionStageSpan(filters[index], span);
        const double v = index < afterEach.size() ? afterEach[index] : value;
        const bool last = index + 1 == filters.size();
        const double sent = last && spec.sent ? spec.sent(v) : v;
        const auto text = last && spec.text ? spec.text(sent) : QString::number(sent, 'f', 3);
        card->level->setFormat(available ? text : QStringLiteral("—"));
        card->level->setValue(available ? signalLevel(sent, span) : 0);
    }
    // A curve's own square shows where the signal that goes into it stands
    for (const auto &[index, lane] : curveLanes) {
        const double in = index == 0 ? value : index - 1 < int(afterEach.size()) ? afterEach[size_t(index - 1)] : value;
        lane->setPlayhead(in, available);
        // and what the curve makes of it: the signal after this filter
        lane->setProbe(index < int(afterEach.size()) ? afterEach[size_t(index)] : in, available);
    }
    // An envelope shows the signal going into it and the level it gives
    for (const auto &[index, curve] : envelopeCurves) {
        const double in = index == 0 ? value : index - 1 < int(afterEach.size()) ? afterEach[size_t(index - 1)] : value;
        curve->setLive(in, index < int(afterEach.size()) ? afterEach[size_t(index)] : in, available);
    }
}

void FilterEditor::addFilter(InteractionFilter kind)
{
    const auto [lo, hi] = spanAfter(filters, spec.lo, spec.hi, filters.size());
    const double tgtLo = std::isnan(spec.targetLo) ? spec.lo : spec.targetLo, tgtHi = std::isnan(spec.targetHi) ? spec.hi : spec.targetHi;
    filters.push_back(kind == InteractionFilter::Remap ? pxs::core::interaction::Stage::remap(lo, hi, tgtLo, tgtHi) : pxs::core::interaction::Stage::made(kind));
    open.push_back(true);
    rebuild();
    edited(true, "Add Filter");
}

void FilterEditor::edited(bool final, const QString &text, const QString &merge)
{
    emit chainEdited(filters, text, merge);
    emit chainChanged(filters, final);
}

void FilterEditor::fitItems()
{
    alignInputBar();
    list->fitCards();
    if (fitContent) { // the list as high as its cards: the one that holds the editor scrolls
        int total = 2 * list->frameWidth() + list->spacing();
        for (int row = 0; row < list->count(); ++row) total += list->item(row)->sizeHint().height() + list->spacing();
        list->setFixedHeight(std::max(total, 4));
        updateGeometry();
    }
}

void FilterEditor::alignInputBar()
{
    const auto viewport = list->viewport()->geometry();
    const int inset = list->spacing() + ChainCard::sideMargin;
    inputRow->setContentsMargins(viewport.left() + inset, 0, list->width() - viewport.right() - 1 + inset, 0);
}

bool FilterEditor::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == list->viewport() && event->type() == QEvent::Resize) fitItems();
    return QWidget::eventFilter(watched, event);
}

void FilterEditor::setGroupFolded(bool unfolded)
{
    groupUnfolded = unfolded;
    groupFold->setArrowType(unfolded ? Qt::DownArrow : Qt::RightArrow);
    list->setVisible(unfolded && active);
}

// The cards whose name holds the search text stay; the others are hidden (not removed: their settings and order stay)
void FilterEditor::applySearch()
{
    const QString text = search->text().trimmed();
    for (int row = 0; row < list->count(); ++row) {
        const auto *card = dynamic_cast<const FilterCard *>(list->itemWidget(list->item(row)));
        list->item(row)->setHidden(!text.isEmpty() && !(card && card->name->text().contains(text, Qt::CaseInsensitive)));
    }
}

void FilterEditor::setFitContent(bool on)
{
    fitContent = on;
    if (!on) {
        list->setMinimumHeight(0);
        list->setMaximumHeight(QWIDGETSIZE_MAX);
    }
    fitItems();
}

void FilterEditor::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    fitItems();
}

void FilterEditor::rebuild()
{
    rebuilding = true;
    list->clear();
    curveLanes.clear();
    envelopeCurves.clear();
    for (size_t i = 0; i < filters.size(); ++i) addCard(int(i));
    picked.erase(std::remove_if(picked.begin(), picked.end(), [this](int row) { return row < 0 || row >= int(filters.size()); }),
                 picked.end());
    fitItems();
    applySearch();
    applySelection();
    rebuilding = false;
}

void FilterEditor::addCard(int index)
{
    auto *card = new FilterCard(filters[size_t(index)], open[size_t(index)]);
    card->setObjectName("filterCard");
    card->clicked = [this, index](Qt::KeyboardModifiers modifiers) { clickCard(index, modifiers); };
    card->name->setObjectName(QStringLiteral("filterName%1").arg(index));
    card->enabled->setObjectName(QStringLiteral("filterOn%1").arg(index));
    card->remove->setObjectName(QStringLiteral("removeFilter%1").arg(index));
    list->addCard(card);
    connect(card->fold, &QToolButton::clicked, this, [this, card, index](bool unfolded) {
        open[size_t(index)] = unfolded;
        card->setExpanded(unfolded);
        fitItems();
    });
    if (spec.decorate) spec.decorate(index, "enable", nullptr, card->enabled);
    connect(card->enabled, &QCheckBox::toggled, this, [this, index](bool on) {
        filters[size_t(index)].enabled = on;
        edited(true, "Change Filter");
    });
    connect(card->remove, &QToolButton::clicked, this, [this, index] {
        QTimer::singleShot(0, this, [this, index] {
            if (index >= int(filters.size())) return;
            picked.clear();
            anchor = -1;
            filters.erase(filters.begin() + index);
            open.erase(open.begin() + index);
            rebuild();
            edited(true, "Remove Filter");
        });
    });
    card->rename = [this, index] {
        if (index >= int(filters.size())) return;
        const auto asked = filters[size_t(index)];
        bool ok = false;
        const QPointer<FilterEditor> guard(this);
        const QString text = QInputDialog::getText(this, "Rename Filter", "Name (empty: its type)", QLineEdit::Normal, QString::fromStdString(asked.name), &ok);
        if (guard && ok && index < int(filters.size()) && filters[size_t(index)] == asked) renameFilter(index, text.trimmed()); // still this one
    };
    const auto &stage = filters[size_t(index)];
    auto *body = static_cast<QVBoxLayout *>(card->body->layout());
    const auto addRow = [&](QWidget *label, QWidget *field) {
        card->addSettingRow(label, field);
        ++card->rows;
    };
    const auto addExtra = [&](QWidget *widget, int height) {
        body->addWidget(widget);
        ++card->extras;
        card->extraHeight += height;
    };
    if (stage.kind == InteractionFilter::Math) {
        auto *operation = new QComboBox;
        for (int op = 0; op < kMathOpCount; ++op) operation->addItem(mathOpName(MathOp(op)), op);
        operation->setCurrentIndex(int(stage.op));
        operation->setObjectName(QStringLiteral("filterOp%1").arg(index));
        addRow(new QLabel("Operation"), operation);
        if (spec.decorate) spec.decorate(index, "op", nullptr, operation);
        connect(operation, &QComboBox::activated, this, [this, index, operation](int) {
            filters[size_t(index)].op = MathOp(operation->currentData().toInt());
            edited(true, "Change Filter");
            QTimer::singleShot(0, this, [this] { rebuild(); }); // its value is there only for the operations that use one
        });
    }
    const auto [srcLo, srcHi] = spanBefore(index);
    const double tgtLo = std::isnan(spec.targetLo) ? spec.lo : spec.targetLo, tgtHi = std::isnan(spec.targetHi) ? spec.hi : spec.targetHi;
    for (int k = 0; k < kFilterSettingCount; ++k) {
        const auto setting = interactionFilterSetting(stage.kind, k);
        if (setting.name.isEmpty()) continue;
        if (stage.kind == InteractionFilter::Math && !mathOpUsesValue(stage.op)) continue;
        // A Remap's In slides over the range of what comes in, its Out over the signal's own range
        const bool remap = stage.kind == InteractionFilter::Remap;
        const double from = remap ? (k < 2 ? srcLo : tgtLo) : setting.min, to = remap ? (k < 2 ? srcHi : tgtHi) : setting.max;
        auto *field = new SliderField;
        field->setMutedFill(true);
        field->setDecimals(stage.kind == InteractionFilter::Steps ? 0 : 3);
        field->setRange(std::min(from, to), std::max(from, to));
        field->setTypedRange(-1e6, 1e6); // any value can be typed: a filter's setting has no limit of its own
        field->setSingleStep(std::max(0.001, std::abs(to - from) / 100));
        field->setSuffix(setting.suffix);
        field->setValue(stage.value(k));
        field->setObjectName(QStringLiteral("filter%1%2").arg(index).arg(QChar('a' + k)));
        const double def = !remap ? setting.def : k == 0 ? srcLo : k == 1 ? srcHi : k == 2 ? tgtLo : tgtHi;
        auto *label = new ResetLabel(setting.name);
        label->setReset([this, index, k, def, field] {
            field->setValue(def);
            editStage(index, [k, def](pxs::core::interaction::Stage &s) { s.value(k) = def; }, "Reset Filter", {}, true);
        });
        addRow(label, field);
        if (spec.decorate) spec.decorate(index, QString(QChar('a' + k)), label, field);
        connect(field, &SliderField::valueEdited, this, [this, index, k](double v) {
            editStage(index, [k, v](pxs::core::interaction::Stage &s) { s.value(k) = v; }, "Change Filter", QStringLiteral("filter%1/%2").arg(index).arg(k), false);
        });
        connect(field, &SliderField::editingFinished, this, [this, index, k](double v) {
            editStage(index, [k, v](pxs::core::interaction::Stage &s) { s.value(k) = v; }, "Change Filter", QStringLiteral("filter%1/%2").arg(index).arg(k), true);
        });
    }
    if (stage.kind == InteractionFilter::Envelope) { // in the hand: the four settings above follow it
        auto *curve = new curveview::AdsrCurve;
        curve->longest = 5;
        curve->showScope = true;
        curve->setMinimumHeight(curve->minimumHeight() + 54);
        envelopeCurves.push_back({index, curve});
        curveview::AdsrCurve::Values shape;
        shape.attack = stage.a;
        shape.decay = stage.b;
        shape.sustain = stage.c;
        shape.release = stage.d;
        curve->setValues(shape);
        const auto write = [this, card, index](const curveview::AdsrCurve::Values &v, bool final) {
            const double values[4] = {v.attack, v.decay, v.sustain, v.release};
            for (int which = 0; which < 4; ++which)
                if (auto *field = card->body->findChild<SliderField *>(QStringLiteral("filter%1%2").arg(index).arg(QChar('a' + which)))) {
                    const QSignalBlocker quiet(field);
                    field->setValue(values[which]);
                }
            editStage(index, [v](pxs::core::interaction::Stage &s) {
                s.a = v.attack;
                s.b = v.decay;
                s.c = v.sustain;
                s.d = v.release;
            }, "Change Filter", QStringLiteral("filter%1/curve").arg(index), final);
        };
        curve->edited = [write](const curveview::AdsrCurve::Values &v) { write(v, false); };
        curve->finished = [write, curve] { write(curve->values(), true); };
        addExtra(curve, curve->minimumHeight());
    }
    if (stage.kind == InteractionFilter::Curve) {
        // The curve editor, its whole square shown (0..1 in, 0..1 out, a margin around); the signal that goes in marks it
        auto *straight = new QPushButton("Straight");
        straight->setToolTip("Back to a straight line");
        addExtra(straight, 26);
        connect(straight, &QPushButton::clicked, this, [this, index] {
            editStage(index, [](pxs::core::interaction::Stage &s) { s.curve = straightCurve(); }, "Reset Curve", {}, true);
            QTimer::singleShot(0, this, [this] { rebuild(); });
        });
        auto *lane = new curveview::CurveLane;
        lane->setObjectName(QStringLiteral("filterCurve%1").arg(index));
        pxs::core::animation::Track curveTrack; // the lane edits a track: the stage keeps only its keys
        curveTrack.keys = stage.curve;
        lane->setTrack(curveTrack, 1.0, 0.0, 1.0);
        lane->setView(-0.03, 1.03, -0.08, 1.08);
        lane->setOwnView(true); // the zoom and the pan are kept by the card
        lane->setFixedHeight(200);
        lane->setToolTip("Across: what comes in · up: what goes out. Click to add a key, drag it, "
                         "Ctrl/⌘+click or Shift+drag to select several, double-click to remove it; right-click: its curve (easing, Bézier, hold)");
        addExtra(lane, 200);
        // The value axis, its min and max: the wheel's zoom and the middle drag's pan move the same two numbers
        auto *range = new QWidget;
        auto *line = new QHBoxLayout(range);
        line->setContentsMargins(0, 0, 0, 0);
        auto *low = new QDoubleSpinBox;
        auto *high = new QDoubleSpinBox;
        low->setObjectName(QStringLiteral("filterCurveMin%1").arg(index));
        high->setObjectName(QStringLiteral("filterCurveMax%1").arg(index));
        for (QDoubleSpinBox *box : {low, high}) {
            box->setRange(-1e6, 1e6);
            box->setDecimals(3);
            box->setKeyboardTracking(false);
        }
        low->setToolTip("The lowest value shown");
        high->setToolTip("The highest value shown");
        const auto showRange = [lane, low, high] {
            const QSignalBlocker a(low), b(high);
            low->setValue(lane->visibleLo());
            high->setValue(lane->visibleHi());
        };
        showRange();
        const auto applyRange = [lane, low, high, showRange] {
            lane->setValueRange(low->value(), high->value());
            showRange(); // an empty range (min not below max) is refused: the lane's own shown
        };
        connect(low, qOverload<double>(&QDoubleSpinBox::valueChanged), lane, applyRange);
        connect(high, qOverload<double>(&QDoubleSpinBox::valueChanged), lane, applyRange);
        auto *fit = new QPushButton("Fit");
        fit->setObjectName(QStringLiteral("filterCurveFit%1").arg(index));
        fit->setToolTip("Show the whole curve: across 0..1, the values from the lowest key to the highest");
        line->addWidget(new QLabel("Min"));
        line->addWidget(low, 1);
        line->addWidget(new QLabel("Max"));
        line->addWidget(high, 1);
        line->addWidget(fit);
        addExtra(range, 26);
        connect(lane, &curveview::CurveLane::zoomValue, lane, [showRange](double, double) { showRange(); });
        connect(lane, &curveview::CurveLane::panValue, lane, [showRange](double) { showRange(); });
        connect(fit, &QPushButton::clicked, lane, [lane, showRange] {
            lane->fitView();
            showRange();
        });
        curveLanes.push_back({index, lane});
        connect(lane, &curveview::CurveLane::edited, this, [this, index](const pxs::core::animation::Track &t, int gesture) {
            editStage(index, [t](pxs::core::interaction::Stage &s) {
                s.curve = t.keys;
                for (pxs::core::timeline::Key &key : s.curve) key.t = std::clamp(key.t, 0.0, 1.0);
            }, "Edit Curve", gesture ? QStringLiteral("curve%1/%2").arg(index).arg(gesture) : QString(), true);
        });
    }
    if (spec.extra) {
        if (auto *widget = spec.extra(index, stage)) addExtra(widget, widget->sizeHint().height());
    }
    card->layout()->activate();
}

std::vector<int> FilterEditor::selection() const
{
    return picked;
}

void FilterEditor::applySelection()
{
    for (int row = 0; row < list->count(); ++row)
        if (auto *card = dynamic_cast<FilterCard *>(list->itemWidget(list->item(row))))
            card->setSelected(std::binary_search(picked.begin(), picked.end(), row));
}

void FilterEditor::clickCard(int index, Qt::KeyboardModifiers modifiers)
{
    if (index < 0 || index >= int(filters.size())) return;
    setFocus(Qt::MouseFocusReason);
    if ((modifiers & Qt::ShiftModifier) && anchor >= 0 && anchor < int(filters.size())) {
        picked.clear();
        for (int row = std::min(anchor, index); row <= std::max(anchor, index); ++row) picked.push_back(row);
    } else if (modifiers & (Qt::ControlModifier | Qt::MetaModifier)) {
        const auto at = std::find(picked.begin(), picked.end(), index);
        if (at != picked.end()) picked.erase(at);
        else picked.insert(std::upper_bound(picked.begin(), picked.end(), index), index);
        anchor = index;
    } else {
        picked = {index};
        anchor = index;
    }
    applySelection();
}

void FilterEditor::selectAll()
{
    picked.clear();
    for (int row = 0; row < int(filters.size()); ++row) picked.push_back(row);
    anchor = picked.empty() ? -1 : 0;
    applySelection();
}

void FilterEditor::clearSelection()
{
    picked.clear();
    anchor = -1;
    applySelection();
}

void FilterEditor::copySelection() const
{
    if (!active || picked.empty()) return;
    FilterChain stages;
    for (int row : picked)
        if (row >= 0 && row < int(filters.size())) stages.push_back(filters[size_t(row)]);
    const QByteArray json = filtersToClipboard(stages);
    auto *mime = new QMimeData;
    mime->setData(filtersMime, json);
    mime->setText(QString::fromUtf8(json));
    QGuiApplication::clipboard()->setMimeData(mime);
}

bool FilterEditor::clipboardHasFilters() const
{
    return !filtersFromClipboard(QGuiApplication::clipboard()->mimeData()).empty();
}

void FilterEditor::cutSelection()
{
    copySelection();
    removeSelection();
}

void FilterEditor::removeSelection()
{
    if (!active || picked.empty()) return;
    const bool several = picked.size() > 1;
    for (auto at = picked.rbegin(); at != picked.rend(); ++at) {
        if (*at < 0 || *at >= int(filters.size())) continue;
        filters.erase(filters.begin() + *at);
        open.erase(open.begin() + *at);
    }
    picked.clear();
    anchor = -1;
    rebuild();
    edited(true, several ? "Remove Filters" : "Remove Filter");
}

void FilterEditor::insertStages(const FilterChain &stages, int at, const QString &text)
{
    if (!active || stages.empty()) return;
    at = std::clamp(at, 0, int(filters.size()));
    filters.insert(filters.begin() + at, stages.begin(), stages.end());
    open.insert(open.begin() + at, stages.size(), spec.unfolded);
    picked.clear();
    for (int k = 0; k < int(stages.size()); ++k) picked.push_back(at + k);
    anchor = at;
    rebuild();
    edited(true, text);
}

void FilterEditor::pasteFromClipboard()
{
    if (!active) return;
    const auto stages = filtersFromClipboard(QGuiApplication::clipboard()->mimeData());
    insertStages(stages, picked.empty() ? int(filters.size()) : picked.back() + 1, stages.size() > 1 ? "Paste Filters" : "Paste Filter");
}

bool FilterEditor::event(QEvent *e)
{
    // The keys of the selection are the editor's own while it has the keyboard: a menu's Copy or Paste does not take them
    if (e->type() == QEvent::ShortcutOverride && active) {
        const auto *key = static_cast<QKeyEvent *>(e);
        const bool mine =
            (!picked.empty() && (key->matches(QKeySequence::Copy) || key->matches(QKeySequence::Cut) || key->key() == Qt::Key_Delete ||
                                 key->key() == Qt::Key_Backspace || key->key() == Qt::Key_Escape)) ||
            (!filters.empty() && key->matches(QKeySequence::SelectAll)) || (key->matches(QKeySequence::Paste) && clipboardHasFilters());
        if (mine) {
            e->accept();
            return true;
        }
    }
    return QWidget::event(e);
}

void FilterEditor::keyPressEvent(QKeyEvent *e)
{
    if (!active) return QWidget::keyPressEvent(e);
    if (e->matches(QKeySequence::Copy) && !picked.empty()) copySelection();
    else if (e->matches(QKeySequence::Cut) && !picked.empty()) cutSelection();
    else if (e->matches(QKeySequence::Paste) && clipboardHasFilters()) pasteFromClipboard();
    else if (e->matches(QKeySequence::SelectAll) && !filters.empty()) selectAll();
    else if ((e->key() == Qt::Key_Delete || e->key() == Qt::Key_Backspace) && !picked.empty()) removeSelection();
    else if (e->key() == Qt::Key_Escape && !picked.empty()) clearSelection();
    else return QWidget::keyPressEvent(e);
    e->accept();
}

void FilterEditor::contextMenuEvent(QContextMenuEvent *e)
{
    if (!active) return QWidget::contextMenuEvent(e);
    const auto *item = list->itemAt(list->viewport()->mapFrom(this, e->pos()));
    const int row = item ? list->row(item) : -1;
    if (row >= 0 && !std::binary_search(picked.begin(), picked.end(), row)) {
        picked = {row};
        anchor = row;
        applySelection();
    }
    const bool any = !picked.empty();
    const Popup<QMenu> popup(this);
    QMenu &menu = *popup;
    const auto entry = [&](const QString &text, const QString &name, bool enabled, const std::function<void()> &run,
                           const QKeySequence &keys = {}) {
        QAction *action = menu.addAction(text, this, run);
        action->setObjectName(name);
        action->setEnabled(enabled);
        action->setShortcut(keys);
        action->setShortcutVisibleInContextMenu(true);
        return action;
    };
    entry(any && picked.size() > 1 ? "Copy Filters" : "Copy Filter", "filterCopy", any, [this] { copySelection(); }, QKeySequence::Copy);
    entry(any && picked.size() > 1 ? "Cut Filters" : "Cut Filter", "filterCut", any, [this] { cutSelection(); }, QKeySequence::Cut);
    entry("Paste", "filterPaste", clipboardHasFilters(), [this] { pasteFromClipboard(); }, QKeySequence::Paste);
    entry("Duplicate", "filterDuplicate", any, [this] {
        if (picked.empty()) return; // the filters changed under the menu
        FilterChain stages;
        for (int at : picked) stages.push_back(filters[size_t(at)]);
        insertStages(stages, picked.back() + 1, stages.size() > 1 ? "Duplicate Filters" : "Duplicate Filter");
    });
    if (!spec.otherSide.isEmpty()) {
        menu.addSeparator();
        entry(spec.otherSide, "filterOtherSide", any, [this] { emit moveToOtherSideRequested(picked); });
    }
    menu.addSeparator();
    entry("Select All", "filterSelectAll", !filters.empty(), [this] { selectAll(); }, QKeySequence::SelectAll);
    entry(
        any && picked.size() > 1 ? "Delete Filters" : "Delete Filter", "filterDelete", any, [this] { removeSelection(); },
        QKeySequence::Delete);
    if (menuWatcher) menuWatcher(&menu);
    menu.exec(e->globalPos());
    e->accept();
}

void FilterEditor::editStage(int index, const std::function<void(pxs::core::interaction::Stage &)> &fn, const QString &text, const QString &merge, bool final)
{
    if (index < 0 || index >= int(filters.size())) return;
    fn(filters[size_t(index)]);
    edited(final, text, merge);
}

void FilterEditor::renameFilter(int index, const QString &name)
{
    if (index < 0 || index >= int(filters.size())) return;
    filters[size_t(index)].name = name.toStdString();
    rebuild();
    edited(true, "Rename Filter");
}

// What a filter does to the range of the signal: a Remap writes its Out range, a Clamp keeps its two ends, the filters that
// give 0 to 1 give that; the others leave it as it is
std::pair<double, double> FilterEditor::spanAfter(const FilterChain &chain, double lo, double hi, size_t count)
{
    std::pair<double, double> span{lo, hi};
    for (size_t k = 0; k < chain.size() && k < count; ++k)
        span = interactionStageSpan(chain[k], span);
    return span;
}

std::pair<double, double> FilterEditor::spanBefore(int index) const { return spanAfter(filters, spec.lo, spec.hi, size_t(index)); }

} // namespace pxs::filterview
