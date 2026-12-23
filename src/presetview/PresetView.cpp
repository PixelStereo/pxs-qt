#include <QCoreApplication>
#include <pxs/Convert.h>
#include <pxs/Theme.h>
#include <pxs/Popup.h>
#include "pxs/PresetView.h"

#include <pxs/ArgumentsEditor.h>
#include <pxs/core/oscquery/description.h>

#include <ColorPicker.h>
#include <Fields.h>

#include <QApplication>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QSpinBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QMessageBox>
#include <pxs/core/tree/parameter.h>
#include <QMimeData>
#include <QSettings>
#include <QTimer>
#include <QSignalBlocker>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QPainter>
#include <QPushButton>
#include <QSplitter>
#include <QTreeWidget>
#include <QTreeWidgetItem>
#include <QTreeWidgetItemIterator>
#include <QVBoxLayout>
#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

namespace pxs::presetview {

namespace {

class PresetList : public QListWidget {
    QMimeData *mimeData(const QList<QListWidgetItem *> &items) const override
    {
        auto *mime = new QMimeData;
        if (!items.empty()) mime->setData("application/x-pxs-preset", items.front()->data(Qt::UserRole).toByteArray());
        return mime;
    }
};

QString formatJsonValue(const std::string &jsonText)
{
    if (jsonText.empty() || jsonText == "[]") return QString();
    const QJsonDocument doc = QJsonDocument::fromJson(QByteArray::fromStdString(jsonText));
    if (doc.isArray()) {
        const QJsonArray arr = doc.array();
        if (arr.size() == 1) {
            const QJsonValue v = arr.first();
            if (v.isBool()) return v.toBool() ? QStringLiteral("true") : QStringLiteral("false");
            if (v.isDouble()) return QString::number(v.toDouble(), 'g', 4);
            if (v.isString()) return v.toString();
            return QString::fromUtf8(QJsonDocument(v.toObject()).toJson(QJsonDocument::Compact));
        }
        QStringList parts;
        for (const QJsonValue &v : arr) {
            if (v.isDouble()) parts << QString::number(v.toDouble(), 'g', 4);
            else if (v.isString()) parts << v.toString();
            else if (v.isBool()) parts << (v.toBool() ? QStringLiteral("true") : QStringLiteral("false"));
            else parts << QString::fromUtf8(QJsonDocument(v.toObject()).toJson(QJsonDocument::Compact));
        }
        return parts.join(QStringLiteral(", "));
    }
    return QString::fromStdString(jsonText);
}

QString labelFor(const pxs::core::tree::Tree &tree, const std::string &path)
{
    if (const auto *node = tree.find(path); node && !node->label.empty())
        return QString::fromStdString(node->label);
    auto text = QString::fromStdString(path.substr(path.rfind('/') + 1)).replace(QLatin1Char('-'), QLatin1Char(' '));
    if (!text.isEmpty()) text[0] = text[0].toUpper();
    return text;
}

QIcon scopeIcon(const QString &symbol, const QColor &color)
{
    QPixmap pixmap(32, 32);
    pixmap.setDevicePixelRatio(2);
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    auto font = painter.font();
    font.setPixelSize(pxs::tokens::kBody);
    painter.setFont(font);
    painter.setPen(color);
    painter.drawText(QRect(0, 0, 16, 16), Qt::AlignCenter, symbol);
    painter.end();
    return QIcon(pixmap);
}

bool filterScopeTree(QTreeWidgetItem *item, const QString &filter, bool ancestorMatches = false)
{
    const bool matches = ancestorMatches || item->text(0).contains(filter, Qt::CaseInsensitive)
        || item->text(1).contains(filter, Qt::CaseInsensitive);
    bool visible = matches;
    for (int i = 0; i < item->childCount(); ++i)
        visible = filterScopeTree(item->child(i), filter, matches) || visible;
    item->setHidden(!visible);
    if (visible && !filter.isEmpty()) item->setExpanded(true);
    return visible;
}

// A preset keeps a color of the tree as its channels, "…/color/r": which one a path is (0 to 3), -1 when it is none, and its full scale
int colorChannel(const pxs::core::tree::Tree &tree, const std::string &path, double *full, bool *whole)
{
    core::oscquery::RemoteNode node;
    if (!core::oscquery::describeNode(tree, path, &node) || !node.hasValue() || node.type.size() != 1 || node.extendedType.empty())
        return -1;
    const std::string &kind = node.extendedType[0];
    if (kind.rfind("color.rgb.", 0) != 0 || kind.size() != 11) return -1;
    const double max = node.range.empty() || !node.range[0].max ? 1.0 : node.range[0].max->number().value_or(1.0);
    *full = max > 1 ? max : 1;
    *whole = node.type == "i" || node.type == "h";
    return int(std::string("rgba").find(kind.back()));
}

struct Channel {
    std::string path;
    double full = 1;
    bool whole = false;
};

// The color of a group's row, from the stored channels under it; what is picked is written to all of them at once
ColorChip *colorChip(const std::array<Channel, 4> &channels, const std::function<pxs::core::tree::Preset *()> &edits,
                     const std::function<void()> &changed)
{
    const bool alpha = !channels[3].path.empty();
    auto *chip = new ColorChip(alpha);
    chip->setObjectName(QStringLiteral("presetColor"));
    const auto *shown = edits();
    const auto level = [shown, &channels](int k) {
        if (!shown) return 0.f;
        const auto at = shown->values.find(channels[size_t(k)].path);
        if (at == shown->values.end()) return 0.f;
        const double v = QJsonDocument::fromJson(QByteArray::fromStdString(at->second)).array().at(0).toDouble();
        return float(std::clamp(v / channels[size_t(k)].full, 0.0, 1.0));
    };
    chip->setColor(QColor::fromRgbF(level(0), level(1), level(2), alpha ? level(3) : 1.f));
    QObject::connect(chip, &ColorChip::colorEdited, chip, [channels, edits, changed](const QColor &c) {
        auto *preset = edits();
        if (!preset) return;
        const std::array<double, 4> levels{c.redF(), c.greenF(), c.blueF(), c.alphaF()};
        for (size_t k = 0; k < 4; ++k) {
            const Channel &channel = channels[k];
            if (channel.path.empty()) continue;
            const double v = channel.whole ? std::round(levels[k] * channel.full) : levels[k] * channel.full;
            preset->values[channel.path] = QJsonDocument(QJsonArray{v}).toJson(QJsonDocument::Compact).toStdString();
        }
        changed();
    });
    return chip;
}

} // namespace

QStringList curveNames()
{
    return {QStringLiteral("Linear"), QStringLiteral("Ease in"), QStringLiteral("Ease out"),
            QStringLiteral("Ease in/out"), QStringLiteral("Cubic in"), QStringLiteral("Cubic out")};
}

void addParameterEditors(QTreeWidget &tree, QTreeWidgetItem &item, const std::string &path, const pxs::core::tree::Preset &base,
                         const std::function<pxs::core::tree::Preset *()> &edits, double fadeOverride, bool step,
                         const std::function<void()> &changed, const pxs::core::tree::Tree *coreTree, bool editValue, bool compact)
{
    const auto *shown = edits();
    if (!shown) return;
    const bool group = !base.values.count(path);
    const auto storedValue = shown->values.find(path);
    // The value, with the widgets its type has (the ones of an OSCQuery device's parameters), on what the preset stores of it: as JSON arguments
    core::oscquery::RemoteNode node;
    if (editValue && !group && !step && storedValue != shown->values.end() && coreTree &&
        core::oscquery::describeNode(*coreTree, path, &node) && node.hasValue() && !node.type.empty()) {
        const auto stored = [path, edits] {
            const auto *preset = edits();
            if (!preset) return QJsonArray();
            const auto at = preset->values.find(path);
            return at == preset->values.end() ? QJsonArray() : QJsonDocument::fromJson(QByteArray::fromStdString(at->second)).array();
        };
        const auto commit = [path, edits, changed](const QJsonArray &args) {
            auto *preset = edits();
            if (!preset) return;
            preset->values[path] = QJsonDocument(args).toJson(QJsonDocument::Compact).toStdString();
            changed();
        };
        auto *editor = new remoteview::ArgumentsEditor(node, stored, commit, nullptr, compact);
        editor->setObjectName(QStringLiteral("presetValue"));
        editor->setNameVisible(false); // the row says it
        tree.setItemWidget(&item, 1, editor);
        item.setText(1, {}); // the widgets say it, nothing is written behind them
    }
    for (int column = !editValue || group || tree.itemWidget(&item, 1) ? 2 : 1; column <= 3; ++column) {
        auto *edit = new QLineEdit;
        const auto &numbers = column == 2 ? shown->times : shown->delays;
        const double inherited = column == 2 ? base.timeAt(path, fadeOverride) : base.delayAt(path);
        const auto value = shown->values.find(path);
        const auto number = numbers.find(path);
        QJsonValue scalar;
        if (column == 1) {
            const auto stored = value == shown->values.end() ? QString() : QString::fromStdString(value->second);
            const auto args = QJsonDocument::fromJson(stored.toUtf8()).array();
            if (!step && args.size() == 1 && (args[0].isBool() || args[0].isDouble() || args[0].isString())) scalar = args[0];
            edit->setText(scalar.isString() ? scalar.toString() : scalar.isDouble() ? QString::number(scalar.toDouble(), 'g', 17)
                : scalar.isBool() ? (scalar.toBool() ? QStringLiteral("true") : QStringLiteral("false")) : stored);
            edit->setPlaceholderText(QString::fromStdString(base.values.at(path)));
            if (step) edit->setToolTip(QCoreApplication::translate("pxs", "Values as JSON arguments. Clear to inherit."));
        } else {
            if (number != numbers.end()) edit->setText(QString::number(number->second));
            edit->setPlaceholderText(QCoreApplication::translate("pxs", "%1 · inherited").arg(inherited));
            edit->setToolTip(QCoreApplication::translate("pxs", "Seconds. Clear to inherit; zero is explicit."));
        }
        tree.setItemWidget(&item, column, edit);
        QObject::connect(edit, &QLineEdit::editingFinished, edit, [edit, path, column, step, scalar, edits, changed] {
            auto *preset = edits();
            if (!preset) return;
            auto &target = column == 2 ? preset->times : preset->delays;
            const QString text = edit->text().trimmed();
            if (column == 1) {
                if (text.isEmpty() && step) preset->values.erase(path);
                else {
                    QJsonArray args;
                    if (scalar.isString()) args.append(edit->text());
                    else if (scalar.isDouble()) {
                        const auto parsed = convert::numberTyped(text);
                        if (!parsed) return;
                        args.append(*parsed);
                    } else if (scalar.isBool()) {
                        if (text != QStringLiteral("true") && text != QStringLiteral("false")) return;
                        args.append(text == QStringLiteral("true"));
                    } else args = QJsonDocument::fromJson(text.toUtf8()).array();
                    if (args.isEmpty()) return;
                    preset->values[path] = QJsonDocument(args).toJson(QJsonDocument::Compact).toStdString();
                }
            } else if (text.isEmpty()) target.erase(path);
            else {
                const auto seconds = convert::numberTyped(text);
                if (!seconds || *seconds < 0 || *seconds > 3600) return;
                target[path] = *seconds;
            }
            changed();
        });
    }
    auto *curve = new QComboBox;
    const auto curves = curveNames();
    curve->addItem(QStringLiteral("Inherited · %1").arg(curves.value(base.curveAt(path))));
    curve->addItems(curves);
    if (const auto found = shown->curves.find(path); found != shown->curves.end()) curve->setCurrentIndex(found->second + 1);
    if (compact) {
        curve->setFrame(false);
        curve->setProperty("compact", true);
    }
    tree.setItemWidget(&item, 4, curve);
    QObject::connect(curve, &QComboBox::currentIndexChanged, curve, [path, edits, changed](int index) {
        auto *preset = edits();
        if (!preset) return;
        if (index <= 0) preset->curves.erase(path);
        else preset->curves[path] = index - 1;
        changed();
    });
}

PresetView::PresetView(pxs::core::tree::Tree &tree, QUndoStack *undo, PresetHost *host, QWidget *parent)
    : PresetView(tree, nullptr, undo, host, parent)
{
}

PresetView::PresetView(pxs::core::tree::Tree &tree, pxs::core::tree::PresetLibrary &library, QUndoStack *undo, PresetHost *host,
                       QWidget *parent)
    : PresetView(tree, &library, undo, host, parent)
{
    refresh();
}

void PresetView::refresh()
{
    rebuildScopes();
    refreshPresetsList();
}

PresetView::PresetView(pxs::core::tree::Tree &tree, pxs::core::tree::PresetLibrary *shared, QUndoStack *undo, PresetHost *host,
                       QWidget *parent)
    : QWidget(parent), m_tree(tree), m_undo(undo), m_host(host),
      m_owned(shared ? nullptr : std::make_unique<pxs::core::tree::PresetLibrary>()), m_library(shared ? *shared : *m_owned)
{
    auto *outer = new QVBoxLayout(this);
    outer->setContentsMargins(pxs::tokens::kSpaceM, pxs::tokens::kSpaceM, pxs::tokens::kSpaceM, pxs::tokens::kSpaceM);
    outer->setSpacing(pxs::tokens::kSpaceS);

    auto *splitter = new QSplitter(Qt::Horizontal, this);

    // ================= Left Pane (Presets Library) =================
    auto *leftWidget = new QWidget(splitter);
    auto *leftLayout = new QVBoxLayout(leftWidget);
    leftLayout->setContentsMargins(0, 0, 0, 0);
    leftLayout->setSpacing(pxs::tokens::kSpaceS);

    m_scopeCombo = new QComboBox;
    m_scopeCombo->setObjectName(QStringLiteral("presetScope"));
    m_scopeCombo->setAccessibleName(QCoreApplication::translate("pxs", "Capture scope"));
    m_scopeCombo->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    m_scopeCombo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    m_scopeCombo->setMinimumContentsLength(12);
    connect(m_scopeCombo, &QComboBox::currentIndexChanged, this, [this](int index) {
        const auto picked = m_scopeCombo->itemData(index);
        if (picked.isValid()) m_captureScope = picked.toString();
    });
    connect(m_scopeCombo, &QComboBox::activated, this, [this](int index) {
        if (m_scopeCombo->itemData(index).isValid()) return;
        m_scopeCombo->setCurrentIndex(m_scopeCombo->findData(m_captureScope));
        showScopeMenu(m_scopeCombo);
    });

    auto *leftToolbar = new QHBoxLayout;
    m_captureBtn = new QPushButton(QStringLiteral("+"));
    m_captureBtn->setObjectName(QStringLiteral("accent"));
    m_captureBtn->setFixedWidth(32);
    m_captureBtn->setAccessibleName(QCoreApplication::translate("pxs", "Create preset"));
    m_captureBtn->setToolTip(QCoreApplication::translate("pxs", "Create a preset using the selected scope"));

    m_deleteBtn = new QPushButton(QStringLiteral("−"));
    m_deleteBtn->setFixedWidth(32);
    m_deleteBtn->setAccessibleName(QCoreApplication::translate("pxs", "Delete preset"));
    m_deleteBtn->setToolTip(QCoreApplication::translate("pxs", "Delete selected preset"));

    leftToolbar->addWidget(m_captureBtn);
    leftToolbar->addWidget(m_deleteBtn);
    leftToolbar->addWidget(m_scopeCombo, 1);
    leftLayout->addLayout(leftToolbar);

    m_presetList = new PresetList;
    auto *timer = new QTimer(this);
    timer->setInterval(16);
    connect(timer, &QTimer::timeout, this, [this, timer] {
        const double seconds = m_recallClock.tick();
        m_playback.advance(m_tree, seconds);
        if (!m_playback.active()) timer->stop();
    });
    m_playbackTimer = timer;
    m_presetList->setDragDropMode(QAbstractItemView::DragOnly);
    m_presetList->setSelectionMode(QAbstractItemView::SingleSelection);
    leftLayout->addWidget(m_presetList, 1);

    splitter->addWidget(leftWidget);

    // ================= Right Pane (Preset & Scope Inspector) =================
    auto *rightWidget = new QWidget(splitter);
    m_inspector = rightWidget;
    auto *rightLayout = new QVBoxLayout(rightWidget);
    rightLayout->setContentsMargins(0, 0, 0, 0);
    rightLayout->setSpacing(pxs::tokens::kSpaceS);

    auto *rightHeader = new QHBoxLayout;
    m_nameEdit = new QLineEdit;
    m_nameEdit->setPlaceholderText(QCoreApplication::translate("pxs", "Preset name..."));
    m_nameEdit->setEnabled(false);

    m_updateBtn = new QPushButton(QCoreApplication::translate("pxs", "Update Preset"));
    m_updateBtn->setObjectName(QStringLiteral("updatePreset"));
    m_updateBtn->setToolTip(QCoreApplication::translate("pxs", "Read the saved parameter rows again from the current show"));
    m_updateBtn->setEnabled(false);

    m_recallBtn = new QPushButton(QCoreApplication::translate("pxs", "▶ Recall"));
    m_recallBtn->setObjectName(QStringLiteral("go"));
    m_recallBtn->setToolTip(QCoreApplication::translate("pxs", "Recall this preset onto the tree"));
    m_recallBtn->setEnabled(false);

    m_fade = new QDoubleSpinBox;
    m_fade->setRange(0, 3600);
    m_fade->setDecimals(3);
    m_fade->setSuffix(QStringLiteral(" s"));
    m_fade->setAccessibleName(QCoreApplication::translate("pxs", "Fade time"));
    m_scopeSummary = new QLabel;
    m_scopeSummary->setObjectName(QStringLiteral("presetScopeSummary"));
    m_scopeSummary->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    rightHeader->addWidget(m_nameEdit, 2);
    rightHeader->addWidget(m_scopeSummary, 1);
    rightHeader->addWidget(m_recallBtn);
    m_compact = QSettings().value(QStringLiteral("presets/compact"), true).toBool();
    auto *compact = new QPushButton(QCoreApplication::translate("pxs", "Compact"));
    compact->setObjectName(QStringLiteral("compactValues"));
    compact->setCheckable(true);
    compact->setChecked(m_compact);
    compact->setToolTip(QCoreApplication::translate("pxs", "One line for each value: numbers dragged or typed, colors as squares"));
    connect(compact, &QPushButton::toggled, this, [this](bool on) {
        m_compact = on;
        QSettings().setValue(QStringLiteral("presets/compact"), on);
        showPresetDetails(currentPresetIndex());
    });
    rightHeader->addWidget(compact);
    rightHeader->addWidget(m_updateBtn);
    rightHeader->addWidget(new QLabel(QCoreApplication::translate("pxs", "Fade")));
    rightHeader->addWidget(m_fade);
    rightLayout->addLayout(rightHeader);
    connect(m_fade, &QDoubleSpinBox::editingFinished, this, [this] {
        const int row = currentPresetIndex();
        auto *preset = row < 0 ? nullptr : m_library.at(size_t(row));
        if (!preset || preset->fade == m_fade->value()) return;
        preset->fade = m_fade->value();
        emit presetsChanged();
    });

    m_paramsTree = new QTreeWidget;
    m_paramsTree->setHeaderLabels({QStringLiteral("Parameter"), QStringLiteral("Value"), QStringLiteral("Time (s)"), QStringLiteral("Delay (s)"), QStringLiteral("Curve")});
    m_paramsTree->header()->setSectionResizeMode(QHeaderView::Interactive);
    m_paramsTree->header()->setStretchLastSection(false);
    m_paramsTree->header()->setCascadingSectionResizes(false);
    m_paramsTree->header()->resizeSection(0, 140);
    for (int i = 1; i <= 3; ++i) m_paramsTree->header()->resizeSection(i, 72);
    rightLayout->addWidget(m_paramsTree, 1);

    auto *bottomRight = new QHBoxLayout;
    m_lockBtn = new QPushButton(QCoreApplication::translate("pxs", "Lock"));
    m_lockBtn->setObjectName(QStringLiteral("lockPreset"));
    m_lockBtn->setCheckable(true);
    m_lockBtn->setToolTip(QCoreApplication::translate("pxs", "Lock this preset: it can be recalled, not edited"));
    m_lockAllBtn = new QPushButton(QCoreApplication::translate("pxs", "Lock all"));
    m_lockAllBtn->setObjectName(QStringLiteral("lockAllPresets"));
    m_lockAllBtn->setCheckable(true);
    m_lockAllBtn->setToolTip(QCoreApplication::translate("pxs", "Lock every preset: none can be edited, whatever its own lock says"));
    m_addParameter = new QPushButton(QCoreApplication::translate("pxs", "Add Parameter"));
    m_addParameter->setObjectName(QStringLiteral("addPresetParameter"));
    m_removeParameter = new QPushButton(QCoreApplication::translate("pxs", "Remove Parameter"));
    m_removeParameter->setObjectName(QStringLiteral("removePresetParameter"));
    m_statusLabel = new QLabel;
    m_statusLabel->setObjectName(QStringLiteral("caption"));

    bottomRight->addWidget(m_addParameter);
    bottomRight->addWidget(m_removeParameter);
    bottomRight->addSpacing(pxs::tokens::kSpaceM);
    bottomRight->addWidget(m_statusLabel, 1);
    bottomRight->addWidget(m_lockBtn);
    bottomRight->addWidget(m_lockAllBtn);
    rightLayout->addLayout(bottomRight);

    splitter->addWidget(rightWidget);
    splitter->setStretchFactor(0, 1);
    splitter->setStretchFactor(1, 2);

    outer->addWidget(splitter, 1);

    // Context menu on presets list
    m_presetList->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(m_presetList, &QListWidget::customContextMenuRequested, this, [this](const QPoint &pos) {
        const auto id = currentPresetId();
        if (id.empty()) return;
        const Popup<QMenu> popup(this);
        QMenu &menu = *popup;
        menu.addAction(QCoreApplication::translate("pxs", "Recall"), this, [this, id] { recallPreset(indexOf(id)); });
        menu.addSeparator();
        menu.addAction(QCoreApplication::translate("pxs", "Duplicate"), this, [this, id] {
            const auto copy = m_library.duplicate(m_library.indexOf(id));
            if (copy >= m_library.size()) return;
            refreshPresetsList();
            selectPreset(int(copy));
            emit presetsChanged();
        });
        auto *del = menu.addAction(QCoreApplication::translate("pxs", "Delete"), this, [this, id] { removePreset(indexOf(id)); });
        del->setEnabled(!isLocked(indexOf(id)));
        menu.exec(m_presetList->viewport()->mapToGlobal(pos));
    });

    // Connections
    rebuildScopes();

    connect(m_captureBtn, &QPushButton::clicked, this, [this] { captureCurrent(); });
    connect(m_deleteBtn, &QPushButton::clicked, this, [this] {
        const int row = m_presetList->currentRow();
        if (row >= 0 && size_t(row) < m_library.size() && !isLocked(row)) removePreset(row);
    });

    connect(m_presetList, &QListWidget::currentRowChanged, this, [this](int row) { showPresetDetails(row); });
    connect(m_presetList, &QListWidget::itemClicked, this, [this] { emit presetSelected(); });
    connect(m_presetList, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem *) {
        recallPreset(m_presetList->currentRow());
    });

    connect(m_nameEdit, &QLineEdit::textEdited, this, [this](const QString &text) {
        const int row = m_presetList->currentRow();
        if (auto *preset = row < 0 ? nullptr : m_library.at(size_t(row))) {
            preset->name = text.toStdString();
            if (auto *item = m_presetList->item(row)) item->setText(text);
            emit presetsChanged();
        }
    });

    connect(m_updateBtn, &QPushButton::clicked, this, &PresetView::updateActivePresetFromLive);
    connect(m_recallBtn, &QPushButton::clicked, this, [this] { recallPreset(m_presetList->currentRow()); });

    connect(m_lockBtn, &QPushButton::clicked, this, [this](bool on) { setLocked(currentPresetIndex(), on); });
    connect(m_lockAllBtn, &QPushButton::clicked, this, [this](bool on) { setAllLocked(on); });
    connect(m_addParameter, &QPushButton::clicked, this, &PresetView::chooseParameter);
    connect(m_removeParameter, &QPushButton::clicked, this, &PresetView::removeSelectedParameter);
    connect(m_paramsTree, &QTreeWidget::currentItemChanged, this, [this](const QTreeWidgetItem *item) {
        m_removeParameter->setEnabled(item && item->data(0, Qt::UserRole).isValid() && !isLocked(currentPresetIndex()));
    });
    showPresetDetails(-1);
}

PresetView::~PresetView()
{
    // What is still being typed is entered while the view and its library are whole: a widget destroyed with the focus enters it too late
    auto *focus = QApplication::focusWidget();
    if (focus && (isAncestorOf(focus) || (m_inspector && m_inspector->isAncestorOf(focus)))) focus->clearFocus();
    if (m_inspector) m_paramsTree->clear();
}

void PresetView::rebuildScopes()
{
    const auto previous = m_scopeCombo->currentData();
    const auto color = palette().color(QPalette::ButtonText);
    const auto allIcon = scopeIcon(QStringLiteral("◉"), color);
    const auto customIcon = scopeIcon(QStringLiteral("◆"), color);
    const auto emptyIcon = scopeIcon(QStringLiteral("∅"), color);
    m_scopeCombo->clear();
    const auto scopes = m_host ? m_host->scopes() : std::vector<std::pair<QString, QString>>{{QStringLiteral("/"), QStringLiteral("All parameters")}};
    for (const auto &[prefix, label] : scopes) {
        const auto address = prefix.isEmpty() ? QStringLiteral("/") : prefix;
        m_scopeCombo->addItem(address == "/" ? allIcon : QIcon{}, label, address);
    }
    for (const auto &scope : m_library.customScopes())
        m_scopeCombo->addItem(customIcon, QString::fromStdString(scope.name), QString::fromStdString(scope.id));
    m_scopeCombo->addItem(emptyIcon, QStringLiteral("Empty"), QStringLiteral(""));
    m_scopeCombo->insertSeparator(m_scopeCombo->count());
    m_scopeCombo->addItem(QStringLiteral("Edit scopes…"));
    const int index = m_scopeCombo->findData(previous);
    if (previous.isValid() && index >= 0) m_scopeCombo->setCurrentIndex(index);
    updateScopeSummary();
}

void PresetView::setCustomScopes(std::vector<CustomScope> scopes)
{
    m_library.setCustomScopes(std::move(scopes));
    rebuildScopes();
}

void PresetView::updateScopeSummary()
{
    const int row = currentPresetIndex();
    const auto *shown = row < 0 ? nullptr : m_library.at(size_t(row));
    if (!shown) return;
    const auto scope = QString::fromStdString(shown->scope);
    const int index = m_scopeCombo->findData(scope);
    const auto label = scope.isEmpty() ? QStringLiteral("None")
        : index >= 0 ? m_scopeCombo->itemText(index) : scope;
    m_scopeSummary->setText(QCoreApplication::translate("pxs", "Scope: %1").arg(label));
    m_scopeSummary->setToolTip(m_scopeSummary->text());
}

bool PresetView::confirmUnlink(const pxs::core::tree::Preset &preset)
{
    return preset.scope.empty() || ask(this, QStringLiteral("Unlink preset from scope?"),
        QStringLiteral("Adding or removing a parameter unlinks this preset from its scope. Its other parameters stay in the preset."),
        QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel) == QMessageBox::Yes;
}

void PresetView::showScopeMenu(QWidget *anchor)
{
    const Popup<QMenu> popup(this);
    QMenu &menu = *popup;
    menu.addAction(QCoreApplication::translate("pxs", "New custom scope…"), this, [this] { editScope({}); });
    for (const auto &scope : m_library.customScopes()) { // by its id: the scopes may change while the menu is open
        auto *entry = menu.addMenu(QString::fromStdString(scope.name));
        entry->addAction(QCoreApplication::translate("pxs", "Edit or rename…"), this, [this, id = scope.id] { editScope(id); });
        entry->addAction(QCoreApplication::translate("pxs", "Delete…"), this, [this, id = scope.id] {
            if (ask(this, QStringLiteral("Delete custom scope?"),
                    QStringLiteral("Presets linked to this scope will keep their parameters and become unlinked."),
                    QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel) != QMessageBox::Yes) return;
            m_library.removeCustomScope(id); // the presets that followed it are unlinked
            rebuildScopes();
            emit customScopesChanged();
            emit presetsChanged();
        });
    }
    menu.exec(anchor->mapToGlobal(QPoint(0, anchor->height())));
}

void PresetView::editScope(const std::string &id)
{
    const bool creating = id.empty();
    CustomScope scope{pxs::core::tree::PresetLibrary::newScopeId(), {}, {}};
    if (!creating) {
        const auto &scopes = m_library.customScopes();
        const auto found = std::find_if(scopes.begin(), scopes.end(), [&](const CustomScope &s) { return s.id == id; });
        if (found == scopes.end()) return;
        scope = *found;
    }
    const Popup<QDialog> popup(this);
    QDialog &dialog = *popup;
    dialog.setWindowTitle(creating ? QStringLiteral("New custom scope") : QStringLiteral("Edit custom scope"));
    auto *layout = new QVBoxLayout(&dialog);
    auto *name = new QLineEdit(QString::fromStdString(scope.name));
    name->setPlaceholderText(QCoreApplication::translate("pxs", "Scope name"));
    auto *search = new QLineEdit;
    search->setPlaceholderText(QCoreApplication::translate("pxs", "Filter parameters"));
    auto *parameters = new QTreeWidget;
    parameters->setHeaderLabels({QStringLiteral("Parameter"), QStringLiteral("Address")});
    parameters->header()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    parameters->setUniformRowHeights(true);
    QStringList paths;
    for (const auto &path : scope.paths) paths.append(QString::fromStdString(path));
    const QStringList held = paths;
    for (const auto &path : pxs::core::tree::presetParameters(m_tree, {}))
        paths.append(QString::fromStdString(path));
    paths.removeDuplicates();
    paths.sort();
    auto *root = new QTreeWidgetItem(parameters, {QStringLiteral("All parameters"), QStringLiteral("/")});
    root->setFlags(root->flags() | Qt::ItemIsAutoTristate);
    root->setCheckState(0, Qt::Unchecked);
    std::map<QString, QTreeWidgetItem *> groups{{QStringLiteral("/"), root}};
    for (const auto &path : paths) {
        auto *parent = root;
        for (auto end = path.indexOf('/', 1); end >= 0; end = path.indexOf('/', end + 1)) {
            const auto prefix = path.left(end);
            auto &group = groups[prefix];
            if (!group) {
                group = new QTreeWidgetItem(parent, {labelFor(m_tree, prefix.toStdString()), prefix});
                group->setFlags(group->flags() | Qt::ItemIsAutoTristate);
                group->setCheckState(0, Qt::Unchecked);
            }
            parent = group;
        }
    }
    for (const auto &path : paths) {
        const auto group = groups.find(path);
        const auto slash = path.lastIndexOf('/');
        const auto parentPath = slash > 0 ? path.left(slash) : QStringLiteral("/");
        auto *parent = group != groups.end() ? group->second : groups.at(parentPath);
        const auto label = group != groups.end() ? QStringLiteral("Value") : labelFor(m_tree, path.toStdString());
        auto *item = new QTreeWidgetItem(parent, {label, path});
        item->setData(0, Qt::UserRole, path);
        item->setCheckState(0, held.contains(path) ? Qt::Checked : Qt::Unchecked);
    }
    parameters->expandToDepth(1);
    connect(search, &QLineEdit::textChanged, &dialog, [parameters](const QString &filter) {
        filterScopeTree(parameters->topLevelItem(0), filter);
    });
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, [&] {
        scope.name = name->text().trimmed().toStdString();
        scope.paths.clear();
        for (QTreeWidgetItemIterator it(parameters, QTreeWidgetItemIterator::Checked); *it; ++it) {
            const auto path = (*it)->data(0, Qt::UserRole);
            if (path.isValid()) scope.paths.push_back(path.toString().toStdString());
        }
        if (scope.name.empty() || scope.paths.empty()) {
            tell(&dialog, dialog.windowTitle(), QStringLiteral("Enter a name and select at least one parameter."));
            return;
        }
        dialog.accept();
    });
    layout->addWidget(name);
    layout->addWidget(search);
    layout->addWidget(parameters);
    layout->addWidget(buttons);
    dialog.resize(540, 520);
    if (dialog.exec() != QDialog::Accepted) return;
    m_library.setCustomScope(scope);
    rebuildScopes();
    m_scopeCombo->setCurrentIndex(m_scopeCombo->findData(QString::fromStdString(scope.id)));
    emit customScopesChanged();
}

void PresetView::setPresets(const std::vector<pxs::core::tree::Preset> &presets)
{
    const int selected = currentPresetIndex();
    m_paramsTree->clear();
    m_library.setPresets(presets);
    refreshPresetsList();
    if (m_library.size() > 0) selectPreset(std::clamp(selected, 0, int(m_library.size()) - 1));
}

int PresetView::currentPresetIndex() const
{
    return m_presetList->currentRow();
}

std::string PresetView::currentPresetId() const
{
    const int row = currentPresetIndex();
    const auto *preset = row < 0 ? nullptr : m_library.at(size_t(row));
    return preset ? preset->id : std::string();
}

int PresetView::indexOf(const std::string &id) const
{
    const auto at = m_library.indexOf(id);
    return at < m_library.size() ? int(at) : -1;
}

void PresetView::selectPreset(int index)
{
    if (index >= 0 && index < m_presetList->count()) m_presetList->setCurrentRow(index);
}

void PresetView::refreshPresetsList()
{
    const int row = m_presetList->currentRow();
    const auto id = m_presetList->currentItem() ? m_presetList->currentItem()->data(Qt::UserRole).toByteArray().toStdString() : std::string();
    m_presetList->clear();
    for (size_t i = 0; i < m_library.size(); ++i) {
        const auto &p = m_library.presets()[i];
        const QString name = p.name.empty() ? QStringLiteral("Preset %1").arg(i + 1) : QString::fromStdString(p.name);
        auto *item = new QListWidgetItem(name);
        item->setToolTip(QCoreApplication::translate("pxs", "%1 parameters").arg(p.values.size()));
        item->setData(Qt::UserRole, QByteArray::fromStdString(p.id));
        m_presetList->addItem(item);
    }
    // The same preset, wherever it is now; gone, the one that took its row
    const int kept = id.empty() ? -1 : indexOf(id);
    if (m_presetList->count() > 0) m_presetList->setCurrentRow(kept >= 0 ? kept : std::clamp(row, 0, m_presetList->count() - 1));
    else showPresetDetails(-1);
}

bool PresetView::isLocked(int index) const
{
    return index >= 0 && m_library.isLocked(size_t(index));
}

void PresetView::setLocked(int index, bool locked)
{
    if (index < 0) return;
    const auto before = m_library.lockedIds();
    if (!m_library.setLocked(size_t(index), locked) || m_library.lockedIds() == before) return;
    showPresetDetails(currentPresetIndex());
    emit lockChanged();
}

void PresetView::setAllLocked(bool locked)
{
    if (m_library.allLocked() == locked) return;
    m_library.setAllLocked(locked);
    showPresetDetails(currentPresetIndex());
    emit lockChanged();
}

void PresetView::setLockedIds(const std::vector<std::string> &ids)
{
    m_library.setLockedIds(ids);
    showPresetDetails(currentPresetIndex());
    emit lockChanged();
}

void PresetView::removePreset(int row)
{
    if (row < 0 || !m_library.remove(size_t(row))) return;
    refreshPresetsList();
    emit presetsChanged();
}

void PresetView::captureCurrent(const QString &customName)
{
    const auto selected = m_scopeCombo->currentData();
    if (!selected.isValid()) return;
    const auto got = m_library.capture(m_tree, selected.toString().toStdString(), customName.toStdString(),
                                       m_scopeCombo->currentText().toStdString());
    using Capture = pxs::core::tree::PresetLibrary::Capture;
    if (got.result == Capture::NoParameters) {
        m_statusLabel->setText(QCoreApplication::translate("pxs", "No parameters in this scope"));
        return;
    }
    if (got.result == Capture::NoValues) {
        m_statusLabel->setText(QCoreApplication::translate("pxs", "No values available in this scope"));
        return;
    }
    presetCreated(got.index);
}

void PresetView::presetCreated(size_t index)
{
    const auto &p = m_library.presets()[index];
    const auto name = QString::fromStdString(p.name);
    refreshPresetsList();
    selectPreset(int(index));
    m_statusLabel->setText(p.isEmpty() ? QStringLiteral("Created %1").arg(name) : QStringLiteral("Captured %1").arg(name));
    emit presetsChanged();
    emit presetSelected();
}

bool PresetView::recallPreset(int index)
{
    const auto *shown = index < 0 ? nullptr : m_library.at(size_t(index));
    if (!shown) return false;
    const auto &p = *shown;
    const auto name = QString::fromStdString(p.name);
    if (m_recall) {
        if (!m_recall(index)) {
            m_statusLabel->setText(QCoreApplication::translate("pxs", "Recall failed"));
            return false;
        }
    } else {
        m_playback.start(m_tree, p);
        if (m_playback.active() && !m_playbackTimer->isActive()) {
            m_recallClock.start();
            m_playbackTimer->start();
        }
    }
    m_statusLabel->setText(QCoreApplication::translate("pxs", "Recall: %1").arg(name));
    emit presetRecalled(index, name);
    return true;
}

void PresetView::showPresetDetails(int index)
{
    m_paramsTree->clear();
    const bool selected = index >= 0 && size_t(index) < m_library.size();
    const bool locked = selected && isLocked(index);
    const bool editing = selected && !locked;
    m_nameEdit->setEnabled(selected);
    m_nameEdit->setReadOnly(locked);
    m_fade->setEnabled(editing);
    m_updateBtn->setEnabled(editing);
    m_recallBtn->setEnabled(selected);
    m_deleteBtn->setEnabled(editing);
    {
        const QSignalBlocker block(m_lockBtn);
        m_lockBtn->setChecked(locked);
        m_lockBtn->setEnabled(selected && !m_library.allLocked()); // all locked: the lock of one says nothing more
        m_lockBtn->setText(locked ? QStringLiteral("Locked") : QStringLiteral("Lock"));
    }
    {
        const QSignalBlocker block(m_lockAllBtn);
        m_lockAllBtn->setChecked(m_library.allLocked());
        m_lockAllBtn->setText(m_library.allLocked() ? QStringLiteral("All locked") : QStringLiteral("Lock all"));
    }
    m_addParameter->setEnabled(false);
    m_removeParameter->setEnabled(false);
    if (!selected) {
        m_nameEdit->clear();
        m_scopeSummary->clear();
        m_scopeSummary->setToolTip({});
        return;
    }
    auto &preset = *m_library.at(size_t(index));
    // The rows' editors find their preset again by its id when what is typed is entered: the presets move when the library changes
    if (preset.id.empty() || m_library.indexOf(preset.id) != size_t(index)) preset.id = pxs::core::tree::PresetLibrary::newId();
    const auto edits = [this, id = preset.id] { return m_library.at(m_library.indexOf(id)); };
    m_fade->setValue(preset.fade);
    m_nameEdit->setText(QString::fromStdString(preset.name));
    updateScopeSummary();
    m_addParameter->setEnabled(editing);

    // The channels of each color, by the address above them: in compact, their group's row shows the color
    struct Color {
        std::array<Channel, 4> channels;
        QTreeWidgetItem *row = nullptr;
    };
    std::map<std::string, Color> colors;
    if (m_compact)
        for (const auto &[path, value] : preset.values) {
            double full = 1;
            bool whole = false;
            const int k = colorChannel(m_tree, path, &full, &whole);
            if (k >= 0) colors[path.substr(0, path.rfind('/'))].channels[size_t(k)] = {path, full, whole};
        }
    for (auto it = colors.begin(); it != colors.end();) {
        const auto &c = it->second.channels;
        if (it->first.empty() || c[0].path.empty() || c[1].path.empty() || c[2].path.empty()) it = colors.erase(it);
        else ++it;
    }

    std::map<std::string, QTreeWidgetItem *> groups;
    for (const auto &[path, value] : preset.values) {
        QTreeWidgetItem *parent = m_paramsTree->invisibleRootItem();
        for (size_t end = path.find('/', 1); end != std::string::npos; end = path.find('/', end + 1)) {
            const auto prefix = path.substr(0, end);
            const bool color = colors.count(prefix);
            if (!color && !preset.scope.empty() && pxs::core::tree::isInPresetScope(preset.scope, prefix)) continue;
            auto &branch = groups[prefix];
            if (!branch) {
                branch = new QTreeWidgetItem(parent, {labelFor(m_tree, prefix)});
                // A color is folded: its square says it, the channels are there to be opened
                branch->setExpanded(!color && parent == m_paramsTree->invisibleRootItem());
                if (editing)
                    addParameterEditors(*m_paramsTree, *branch, prefix, preset, edits, -1, false, [this] { emit presetsChanged(); });
                if (color) colors[prefix].row = branch;
            }
            parent = branch;
        }
        const auto label = m_host ? m_host->presetValueLabel(path, value) : QString{};
        auto *leaf = new QTreeWidgetItem(parent, {labelFor(m_tree, path), label.isNull() ? formatJsonValue(value) : label});
        leaf->setData(0, Qt::UserRole, QString::fromStdString(path));
        leaf->setToolTip(0, QString::fromStdString(path));
        if (editing) {
            addParameterEditors(
                *m_paramsTree, *leaf, path, preset, edits, -1, false, [this] { emit presetsChanged(); }, &m_tree, label.isNull(),
                m_compact);
        } else {
            leaf->setText(2, QString::number(preset.timeAt(path)));
            leaf->setText(3, QString::number(preset.delayAt(path)));
        }
    }

    // The squares, and what keeps each one and its channels' rows saying the same
    for (const auto &[prefix, color] : colors) {
        if (!color.row) continue;
        QTreeWidgetItem *row = color.row;
        const auto channels = color.channels;
        auto *chip = colorChip(channels, edits, [this, row] {
            for (int i = 0; i < row->childCount(); ++i)
                if (auto *editor = qobject_cast<remoteview::ArgumentsEditor *>(m_paramsTree->itemWidget(row->child(i), 1)))
                    editor->refresh();
            emit presetsChanged();
        });
        chip->setReadOnly(!editing);
        m_paramsTree->setItemWidget(row, 1, chip);
        for (int i = 0; i < row->childCount(); ++i) {
            auto *editor = qobject_cast<remoteview::ArgumentsEditor *>(m_paramsTree->itemWidget(row->child(i), 1));
            if (!editor) continue;
            for (auto *field : editor->findChildren<SliderField *>())
                connect(field, &SliderField::valueEdited, chip, [chip, field, channels, i, row] {
                    const std::string path = row->child(i)->data(0, Qt::UserRole).toString().toStdString();
                    QColor c = chip->color();
                    for (size_t k = 0; k < 4; ++k) {
                        if (channels[k].path != path) continue;
                        const float v = float(std::clamp(field->value() / channels[k].full, 0.0, 1.0));
                        if (k == 0) c.setRedF(v);
                        else if (k == 1) c.setGreenF(v);
                        else if (k == 2) c.setBlueF(v);
                        else c.setAlphaF(v);
                    }
                    chip->setColor(c);
                });
        }
    }
}

void PresetView::updateActivePresetFromLive()
{
    const int row = currentPresetIndex();
    const auto *preset = row < 0 ? nullptr : m_library.at(size_t(row));
    if (!preset || isLocked(row) || preset->values.empty()) return;
    if (!m_library.updateFromLive(m_tree, size_t(row))) {
        m_statusLabel->setText(QCoreApplication::translate("pxs", "No captured targets are available"));
        return;
    }
    showPresetDetails(row);
    m_statusLabel->setText(QCoreApplication::translate("pxs", "Updated %1").arg(QString::fromStdString(preset->name)));
    emit presetsChanged();
}

void PresetView::chooseParameter()
{
    const int row = currentPresetIndex();
    const auto id = currentPresetId();
    if (id.empty() || isLocked(row)) return;
    const Popup<QMenu> popup(this);
    QMenu &menu = *popup;
    std::map<std::string, QMenu *> groups;
    for (const auto &path : pxs::core::tree::presetParameters(m_tree, {})) {
        if (m_library.at(size_t(row))->values.count(path)) continue;
        auto *parent = &menu;
        for (size_t end = path.find('/', 1); end != std::string::npos; end = path.find('/', end + 1)) {
            const auto prefix = path.substr(0, end);
            auto &branch = groups[prefix];
            if (!branch) branch = parent->addMenu(labelFor(m_tree, prefix));
            parent = branch;
        }
        auto *action = parent->addAction(labelFor(m_tree, path));
        action->setData(QString::fromStdString(path));
    }
    if (menu.isEmpty()) menu.addAction(QCoreApplication::translate("pxs", "No more parameters to add"))->setEnabled(false);
    const auto *chosen = menu.exec(m_addParameter->mapToGlobal(QPoint(0, m_addParameter->height())));
    if (!chosen) return;
    const auto path = chosen->data().toString().toStdString();
    if (path.empty()) return;
    if (pxs::core::tree::capture(m_tree, {path}).values.empty()) return;
    // The library may have changed under the menu, and under the question
    const auto *asked = m_library.at(m_library.indexOf(id));
    if (!asked || !confirmUnlink(*asked) || isLocked(indexOf(id))) return;
    if (!m_library.addParameter(m_tree, m_library.indexOf(id), path)) return;
    showPresetDetails(currentPresetIndex());
    emit presetsChanged();
}

void PresetView::removeSelectedParameter()
{
    const auto id = currentPresetId();
    const auto *item = m_paramsTree->currentItem();
    if (id.empty() || isLocked(currentPresetIndex()) || !item) return;
    const auto path = item->data(0, Qt::UserRole).toString().toStdString();
    if (path.empty() || !confirmUnlink(*m_library.at(m_library.indexOf(id)))) return;
    const int row = indexOf(id); // the library may have changed under the question
    if (row < 0 || isLocked(row)) return;
    m_library.removeParameter(size_t(row), path);
    showPresetDetails(currentPresetIndex());
    emit presetsChanged();
}

} // namespace pxs::presetview
