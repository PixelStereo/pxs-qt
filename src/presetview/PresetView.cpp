#include "pxs/PresetView.h"

#include <pxs/ArgumentsEditor.h>
#include <pxs/RemoteTree.h>

#include <ColorPicker.h>
#include <Fields.h>

#include <QComboBox>
#include <QDoubleSpinBox>
#include <QSpinBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QMessageBox>
#include <pxs/core/tree/parameter.h>
#include <QMimeData>
#include <QRandomGenerator>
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
        auto *data = new QMimeData;
        if (!items.empty()) data->setData("application/x-pxs-preset", items.front()->data(Qt::UserRole).toByteArray());
        return data;
    }
};

std::string newPresetId()
{
    return std::to_string(QRandomGenerator::global()->generate64() | (quint64(1) << 63));
}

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
    font.setPixelSize(13);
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
    oscquery::RemoteNode node;
    if (!oscquery::describe(tree, QString::fromStdString(path), &node) || !node.isLeaf() || node.type.size() != 1) return -1;
    const QString kind = node.extendedType.value(0);
    if (!kind.startsWith(QLatin1String("color.rgb.")) || kind.size() != 11) return -1;
    const double max = node.range.at(0).toObject().value("MAX").toDouble(1);
    *full = max > 1 ? max : 1;
    *whole = node.type == QLatin1String("i") || node.type == QLatin1String("h");
    return int(QStringLiteral("rgba").indexOf(kind.back()));
}

struct Channel {
    std::string path;
    double full = 1;
    bool whole = false;
};

// The color of a group's row, from the stored channels under it; what is picked is written to all of them at once
ColorChip *colorChip(const std::array<Channel, 4> &channels, pxs::core::tree::Preset &preset, const std::function<void()> &changed)
{
    const bool alpha = !channels[3].path.empty();
    auto *chip = new ColorChip(alpha);
    chip->setObjectName(QStringLiteral("presetColor"));
    const auto level = [&preset, &channels](int k) {
        const auto at = preset.values.find(channels[size_t(k)].path);
        if (at == preset.values.end()) return 0.f;
        const double v = QJsonDocument::fromJson(QByteArray::fromStdString(at->second)).array().at(0).toDouble();
        return float(std::clamp(v / channels[size_t(k)].full, 0.0, 1.0));
    };
    chip->setColor(QColor::fromRgbF(level(0), level(1), level(2), alpha ? level(3) : 1.f));
    QObject::connect(chip, &ColorChip::colorEdited, chip, [channels, &preset, changed](const QColor &c) {
        const std::array<double, 4> levels{c.redF(), c.greenF(), c.blueF(), c.alphaF()};
        for (size_t k = 0; k < 4; ++k) {
            const Channel &channel = channels[k];
            if (channel.path.empty()) continue;
            const double v = channel.whole ? std::round(levels[k] * channel.full) : levels[k] * channel.full;
            preset.values[channel.path] = QJsonDocument(QJsonArray{v}).toJson(QJsonDocument::Compact).toStdString();
        }
        changed();
    });
    return chip;
}

} // namespace

void addParameterEditors(QTreeWidget &tree, QTreeWidgetItem &item, const std::string &path,
                         const pxs::core::tree::Preset &base, pxs::core::tree::Preset &edits,
                         double fadeOverride, bool step, const std::function<void()> &changed,
                         const pxs::core::tree::Tree *coreTree, bool editValue, bool compact)
{
    const bool group = !base.values.count(path);
    const auto storedValue = edits.values.find(path);
    // The value, with the widgets its type has (the ones of an OSCQuery device's parameters), on what the preset stores of it: as JSON arguments
    oscquery::RemoteNode node;
    if (editValue && !group && !step && storedValue != edits.values.end() && coreTree && oscquery::describe(*coreTree, QString::fromStdString(path), &node)
        && node.isLeaf() && !node.type.isEmpty()) {
        const auto stored = [path, &edits] {
            const auto at = edits.values.find(path);
            return at == edits.values.end() ? QJsonArray() : QJsonDocument::fromJson(QByteArray::fromStdString(at->second)).array();
        };
        const auto commit = [path, &edits, changed](const QJsonArray &args) {
            edits.values[path] = QJsonDocument(args).toJson(QJsonDocument::Compact).toStdString();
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
        auto &numbers = column == 2 ? edits.times : edits.delays;
        const double inherited = column == 2 ? base.timeAt(path, fadeOverride) : base.delayAt(path);
        const auto value = edits.values.find(path);
        const auto number = numbers.find(path);
        QJsonValue scalar;
        if (column == 1) {
            const auto stored = value == edits.values.end() ? QString() : QString::fromStdString(value->second);
            const auto args = QJsonDocument::fromJson(stored.toUtf8()).array();
            if (!step && args.size() == 1 && (args[0].isBool() || args[0].isDouble() || args[0].isString())) scalar = args[0];
            edit->setText(scalar.isString() ? scalar.toString() : scalar.isDouble() ? QString::number(scalar.toDouble(), 'g', 17)
                : scalar.isBool() ? (scalar.toBool() ? QStringLiteral("true") : QStringLiteral("false")) : stored);
            edit->setPlaceholderText(QString::fromStdString(base.values.at(path)));
            if (step) edit->setToolTip(QStringLiteral("Values as JSON arguments. Clear to inherit."));
        } else {
            if (number != numbers.end()) edit->setText(QString::number(number->second));
            edit->setPlaceholderText(QStringLiteral("%1 · inherited").arg(inherited));
            edit->setToolTip(QStringLiteral("Seconds. Clear to inherit; zero is explicit."));
        }
        tree.setItemWidget(&item, column, edit);
        QObject::connect(edit, &QLineEdit::editingFinished, edit, [edit, path, column, step, scalar, &edits, &numbers, changed] {
            const QString text = edit->text().trimmed();
            if (column == 1) {
                if (text.isEmpty() && step) edits.values.erase(path);
                else {
                    QJsonArray args;
                    if (scalar.isString()) args.append(edit->text());
                    else if (scalar.isDouble()) {
                        bool ok = false;
                        const double number = text.toDouble(&ok);
                        if (!ok || !std::isfinite(number)) return;
                        args.append(number);
                    } else if (scalar.isBool()) {
                        if (text != QStringLiteral("true") && text != QStringLiteral("false")) return;
                        args.append(text == QStringLiteral("true"));
                    } else args = QJsonDocument::fromJson(text.toUtf8()).array();
                    if (args.isEmpty()) return;
                    edits.values[path] = QJsonDocument(args).toJson(QJsonDocument::Compact).toStdString();
                }
            } else if (text.isEmpty()) numbers.erase(path);
            else {
                bool ok = false;
                const double seconds = text.toDouble(&ok);
                if (!ok || !(seconds >= 0 && seconds <= 3600)) return;
                numbers[path] = seconds;
            }
            changed();
        });
    }
    auto *curve = new QComboBox;
    const QStringList curves{QStringLiteral("Linear"), QStringLiteral("Ease in"), QStringLiteral("Ease out"),
                             QStringLiteral("Ease in/out"), QStringLiteral("Cubic in"), QStringLiteral("Cubic out")};
    curve->addItem(QStringLiteral("Inherited · %1").arg(curves.value(base.curveAt(path))));
    curve->addItems(curves);
    if (const auto found = edits.curves.find(path); found != edits.curves.end()) curve->setCurrentIndex(found->second + 1);
    if (compact) {
        curve->setFrame(false);
        curve->setProperty("compact", true);
    }
    tree.setItemWidget(&item, 4, curve);
    QObject::connect(curve, &QComboBox::currentIndexChanged, curve, [path, &edits, changed](int index) {
        if (index <= 0) edits.curves.erase(path);
        else edits.curves[path] = index - 1;
        changed();
    });
}

PresetView::PresetView(pxs::core::tree::Tree &tree, QUndoStack *undo, PresetHost *host, QWidget *parent)
    : QWidget(parent), m_tree(tree), m_undo(undo), m_host(host)
{
    auto *outer = new QVBoxLayout(this);
    outer->setContentsMargins(10, 10, 10, 10);
    outer->setSpacing(8);

    auto *splitter = new QSplitter(Qt::Horizontal, this);

    // ================= Left Pane (Presets Library) =================
    auto *leftWidget = new QWidget(splitter);
    auto *leftLayout = new QVBoxLayout(leftWidget);
    leftLayout->setContentsMargins(0, 0, 0, 0);
    leftLayout->setSpacing(6);

    m_scopeCombo = new QComboBox;
    m_scopeCombo->setObjectName(QStringLiteral("presetScope"));
    m_scopeCombo->setAccessibleName(QStringLiteral("Capture scope"));
    m_scopeCombo->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    m_scopeCombo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    m_scopeCombo->setMinimumContentsLength(12);
    connect(m_scopeCombo, &QComboBox::currentIndexChanged, this, [this](int index) {
        const auto data = m_scopeCombo->itemData(index);
        if (data.isValid()) m_captureScope = data.toString();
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
    m_captureBtn->setAccessibleName(QStringLiteral("Create preset"));
    m_captureBtn->setToolTip(QStringLiteral("Create a preset using the selected scope"));

    m_deleteBtn = new QPushButton(QStringLiteral("−"));
    m_deleteBtn->setFixedWidth(32);
    m_deleteBtn->setAccessibleName(QStringLiteral("Delete preset"));
    m_deleteBtn->setToolTip(QStringLiteral("Delete selected preset"));

    leftToolbar->addWidget(m_captureBtn);
    leftToolbar->addWidget(m_deleteBtn);
    leftToolbar->addWidget(m_scopeCombo, 1);
    leftLayout->addLayout(leftToolbar);

    m_presetList = new PresetList;
    auto *timer = new QTimer(this);
    timer->setInterval(16);
    connect(timer, &QTimer::timeout, this, [this, timer] {
        const double seconds = m_recallClock.restart() / 1000.0;
        m_playback.advance(m_tree, seconds);
        if (!m_playback.active()) timer->stop();
    });
    m_playbackTimer = timer;
    m_presetList->setDragDropMode(QAbstractItemView::DragOnly);
    m_presetList->setSelectionMode(QAbstractItemView::SingleSelection);
    leftLayout->addWidget(m_presetList, 1);

    splitter->addWidget(leftWidget);

    // ================= Right Pane (Preset & Scope Inspector) =================
    auto *rightWidget = m_inspector = new QWidget(splitter);
    auto *rightLayout = new QVBoxLayout(rightWidget);
    rightLayout->setContentsMargins(0, 0, 0, 0);
    rightLayout->setSpacing(6);

    auto *rightHeader = new QHBoxLayout;
    m_nameEdit = new QLineEdit;
    m_nameEdit->setPlaceholderText(QStringLiteral("Preset name..."));
    m_nameEdit->setEnabled(false);

    m_updateBtn = new QPushButton(QStringLiteral("Update Preset"));
    m_updateBtn->setObjectName(QStringLiteral("updatePreset"));
    m_updateBtn->setToolTip(QStringLiteral("Read the saved parameter rows again from the current show"));
    m_updateBtn->setEnabled(false);

    m_recallBtn = new QPushButton(QStringLiteral("▶ Recall"));
    m_recallBtn->setObjectName(QStringLiteral("go"));
    m_recallBtn->setToolTip(QStringLiteral("Recall this preset onto the tree"));
    m_recallBtn->setEnabled(false);

    m_fade = new QDoubleSpinBox;
    m_fade->setRange(0, 3600);
    m_fade->setDecimals(3);
    m_fade->setSuffix(QStringLiteral(" s"));
    m_fade->setAccessibleName(QStringLiteral("Fade time"));
    m_scopeSummary = new QLabel;
    m_scopeSummary->setObjectName(QStringLiteral("presetScopeSummary"));
    m_scopeSummary->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    rightHeader->addWidget(m_nameEdit, 2);
    rightHeader->addWidget(m_scopeSummary, 1);
    rightHeader->addWidget(m_recallBtn);
    m_compact = QSettings().value(QStringLiteral("presets/compact"), true).toBool();
    auto *compact = new QPushButton(QStringLiteral("Compact"));
    compact->setObjectName(QStringLiteral("compactValues"));
    compact->setCheckable(true);
    compact->setChecked(m_compact);
    compact->setToolTip(QStringLiteral("One line for each value: numbers dragged or typed, colors as squares"));
    connect(compact, &QPushButton::toggled, this, [this](bool on) {
        m_compact = on;
        QSettings().setValue(QStringLiteral("presets/compact"), on);
        showPresetDetails(currentPresetIndex());
    });
    rightHeader->addWidget(compact);
    rightHeader->addWidget(m_updateBtn);
    rightHeader->addWidget(new QLabel(QStringLiteral("Fade")));
    rightHeader->addWidget(m_fade);
    rightLayout->addLayout(rightHeader);
    connect(m_fade, &QDoubleSpinBox::editingFinished, this, [this] {
        const int row = currentPresetIndex();
        if (row < 0 || row >= int(m_presets.size()) || m_presets[row].fade == m_fade->value()) return;
        m_presets[row].fade = m_fade->value();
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
    m_lockBtn = new QPushButton(QStringLiteral("Lock"));
    m_lockBtn->setObjectName(QStringLiteral("lockPreset"));
    m_lockBtn->setCheckable(true);
    m_lockBtn->setToolTip(QStringLiteral("Lock this preset: it can be recalled, not edited"));
    m_lockAllBtn = new QPushButton(QStringLiteral("Lock all"));
    m_lockAllBtn->setObjectName(QStringLiteral("lockAllPresets"));
    m_lockAllBtn->setCheckable(true);
    m_lockAllBtn->setToolTip(QStringLiteral("Lock every preset: none can be edited, whatever its own lock says"));
    m_addParameter = new QPushButton(QStringLiteral("Add Parameter"));
    m_addParameter->setObjectName(QStringLiteral("addPresetParameter"));
    m_removeParameter = new QPushButton(QStringLiteral("Remove Parameter"));
    m_removeParameter->setObjectName(QStringLiteral("removePresetParameter"));
    m_statusLabel = new QLabel;
    m_statusLabel->setObjectName(QStringLiteral("caption"));

    bottomRight->addWidget(m_addParameter);
    bottomRight->addWidget(m_removeParameter);
    bottomRight->addSpacing(10);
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
        const int row = m_presetList->currentRow();
        if (row < 0 || row >= int(m_presets.size())) return;
        QMenu menu(this);
        menu.addAction(QStringLiteral("Recall"), this, [this, row] { recallPreset(row); });
        menu.addSeparator();
        menu.addAction(QStringLiteral("Duplicate"), this, [this, row] {
            pxs::core::tree::Preset copy = m_presets[size_t(row)];
            copy.id = newPresetId();
            copy.name += " (Copy)";
            m_presets.insert(m_presets.begin() + row + 1, copy);
            refreshPresetsList();
            selectPreset(row + 1);
            emit presetsChanged();
        });
        auto *del = menu.addAction(QStringLiteral("Delete"), this, [this, row] { removePreset(row); });
        del->setEnabled(!isLocked(row));
        menu.exec(m_presetList->viewport()->mapToGlobal(pos));
    });

    // Connections
    rebuildScopes();

    connect(m_captureBtn, &QPushButton::clicked, this, [this] { captureCurrent(); });
    connect(m_deleteBtn, &QPushButton::clicked, this, [this] {
        const int row = m_presetList->currentRow();
        if (row >= 0 && row < int(m_presets.size()) && !isLocked(row)) removePreset(row);
    });

    connect(m_presetList, &QListWidget::currentRowChanged, this, [this](int row) { showPresetDetails(row); });
    connect(m_presetList, &QListWidget::itemClicked, this, [this] { emit presetSelected(); });
    connect(m_presetList, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem *) {
        recallPreset(m_presetList->currentRow());
    });

    connect(m_nameEdit, &QLineEdit::textEdited, this, [this](const QString &text) {
        const int row = m_presetList->currentRow();
        if (row >= 0 && row < int(m_presets.size())) {
            m_presets[size_t(row)].name = text.toStdString();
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

PresetView::~PresetView() = default;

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
    for (const auto &scope : m_customScopes) m_scopeCombo->addItem(customIcon, scope.name, scope.id);
    m_scopeCombo->addItem(emptyIcon, QStringLiteral("Empty"), QStringLiteral(""));
    m_scopeCombo->insertSeparator(m_scopeCombo->count());
    m_scopeCombo->addItem(QStringLiteral("Edit scopes…"));
    const int index = m_scopeCombo->findData(previous);
    if (previous.isValid() && index >= 0) m_scopeCombo->setCurrentIndex(index);
    updateScopeSummary();
}

void PresetView::setCustomScopes(std::vector<CustomScope> scopes)
{
    m_customScopes = std::move(scopes);
    rebuildScopes();
}

std::vector<std::string> PresetView::pathsInScope(const std::string &scope) const
{
    const auto id = QString::fromStdString(scope);
    const auto custom = std::find_if(m_customScopes.begin(), m_customScopes.end(),
                                     [&](const CustomScope &entry) { return entry.id == id; });
    if (custom == m_customScopes.end()) return pxs::core::tree::presetParameters(m_tree, scope);
    std::vector<std::string> paths;
    for (const auto &path : custom->paths) {
        const auto address = path.toStdString();
        if (const auto *node = m_tree.find(address); node && pxs::core::tree::isPresetParameter(*node))
            paths.push_back(address);
    }
    return paths;
}

void PresetView::updateScopeSummary()
{
    const int row = currentPresetIndex();
    if (row < 0 || row >= int(m_presets.size())) return;
    const auto scope = QString::fromStdString(m_presets[size_t(row)].scope);
    const int index = m_scopeCombo->findData(scope);
    const auto label = scope.isEmpty() ? QStringLiteral("None")
        : index >= 0 ? m_scopeCombo->itemText(index) : scope;
    m_scopeSummary->setText(QStringLiteral("Scope: %1").arg(label));
    m_scopeSummary->setToolTip(m_scopeSummary->text());
}

bool PresetView::confirmUnlink(const pxs::core::tree::Preset &preset)
{
    return preset.scope.empty() || QMessageBox::question(this, QStringLiteral("Unlink preset from scope?"),
        QStringLiteral("Adding or removing a parameter unlinks this preset from its scope. Its other parameters stay in the preset."),
        QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel) == QMessageBox::Yes;
}

void PresetView::showScopeMenu(QWidget *anchor)
{
    QMenu menu(this);
    menu.addAction(QStringLiteral("New custom scope…"), this, [this] { editScope(-1); });
    for (int i = 0; i < int(m_customScopes.size()); ++i) {
        auto *entry = menu.addMenu(m_customScopes[size_t(i)].name);
        entry->addAction(QStringLiteral("Edit or rename…"), this, [this, i] { editScope(i); });
        entry->addAction(QStringLiteral("Delete…"), this, [this, i] {
            if (QMessageBox::question(this, QStringLiteral("Delete custom scope?"),
                    QStringLiteral("Presets linked to this scope will keep their parameters and become unlinked."),
                    QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel) != QMessageBox::Yes) return;
            const auto id = m_customScopes[size_t(i)].id.toStdString();
            m_customScopes.erase(m_customScopes.begin() + i);
            for (auto &preset : m_presets)
                if (preset.scope == id) preset.scope.clear();
            rebuildScopes();
            emit customScopesChanged();
            emit presetsChanged();
        });
    }
    menu.exec(anchor->mapToGlobal(QPoint(0, anchor->height())));
}

void PresetView::editScope(int index)
{
    const bool creating = index < 0;
    CustomScope scope = creating ? CustomScope{QStringLiteral("/@scope/") + QString::fromStdString(newPresetId()), {}, {}}
                                 : m_customScopes[size_t(index)];
    QDialog dialog(this);
    dialog.setWindowTitle(creating ? QStringLiteral("New custom scope") : QStringLiteral("Edit custom scope"));
    auto *layout = new QVBoxLayout(&dialog);
    auto *name = new QLineEdit(scope.name);
    name->setPlaceholderText(QStringLiteral("Scope name"));
    auto *search = new QLineEdit;
    search->setPlaceholderText(QStringLiteral("Filter parameters"));
    auto *parameters = new QTreeWidget;
    parameters->setHeaderLabels({QStringLiteral("Parameter"), QStringLiteral("Address")});
    parameters->header()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    parameters->setUniformRowHeights(true);
    QStringList paths = scope.paths;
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
        item->setCheckState(0, scope.paths.contains(path) ? Qt::Checked : Qt::Unchecked);
    }
    parameters->expandToDepth(1);
    connect(search, &QLineEdit::textChanged, &dialog, [parameters](const QString &filter) {
        filterScopeTree(parameters->topLevelItem(0), filter);
    });
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, [&] {
        scope.name = name->text().trimmed();
        scope.paths.clear();
        for (QTreeWidgetItemIterator it(parameters, QTreeWidgetItemIterator::Checked); *it; ++it) {
            const auto path = (*it)->data(0, Qt::UserRole);
            if (path.isValid()) scope.paths.append(path.toString());
        }
        if (scope.name.isEmpty() || scope.paths.isEmpty()) {
            QMessageBox::information(&dialog, dialog.windowTitle(), QStringLiteral("Enter a name and select at least one parameter."));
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
    if (creating) m_customScopes.push_back(scope);
    else m_customScopes[size_t(index)] = scope;
    rebuildScopes();
    m_scopeCombo->setCurrentIndex(m_scopeCombo->findData(scope.id));
    emit customScopesChanged();
}

void PresetView::setPresets(const std::vector<pxs::core::tree::Preset> &presets)
{
    const int selected = currentPresetIndex();
    m_paramsTree->clear();
    m_presets = presets;
    refreshPresetsList();
    if (!m_presets.empty()) selectPreset(std::clamp(selected, 0, int(m_presets.size()) - 1));
}

int PresetView::currentPresetIndex() const
{
    return m_presetList->currentRow();
}

void PresetView::selectPreset(int index)
{
    if (index >= 0 && index < m_presetList->count()) m_presetList->setCurrentRow(index);
}

void PresetView::refreshPresetsList()
{
    const int current = m_presetList->currentRow();
    m_presetList->clear();
    for (size_t i = 0; i < m_presets.size(); ++i) {
        const auto &p = m_presets[i];
        const QString name = p.name.empty() ? QStringLiteral("Preset %1").arg(i + 1) : QString::fromStdString(p.name);
        auto *item = new QListWidgetItem(name);
        item->setToolTip(QStringLiteral("%1 parameters").arg(p.values.size()));
        item->setData(Qt::UserRole, QByteArray::fromStdString(p.id));
        m_presetList->addItem(item);
    }
    if (current >= 0 && current < m_presetList->count()) m_presetList->setCurrentRow(current);
    else if (m_presetList->count() > 0) m_presetList->setCurrentRow(0);
    else showPresetDetails(-1);
}

bool PresetView::isLocked(int index) const
{
    if (index < 0 || index >= int(m_presets.size())) return false;
    return m_allLocked || m_locked.count(m_presets[size_t(index)].id) > 0;
}

void PresetView::setLocked(int index, bool locked)
{
    if (index < 0 || index >= int(m_presets.size())) return;
    const auto &id = m_presets[size_t(index)].id;
    if ((m_locked.count(id) > 0) == locked) return;
    if (locked) m_locked.insert(id);
    else m_locked.erase(id);
    showPresetDetails(currentPresetIndex());
    emit lockChanged();
}

void PresetView::setAllLocked(bool locked)
{
    if (m_allLocked == locked) return;
    m_allLocked = locked;
    showPresetDetails(currentPresetIndex());
    emit lockChanged();
}

void PresetView::setLockedIds(const std::vector<std::string> &ids)
{
    m_locked = {ids.begin(), ids.end()};
    showPresetDetails(currentPresetIndex());
    emit lockChanged();
}

void PresetView::removePreset(int row)
{
    if (row < 0 || row >= int(m_presets.size())) return;
    m_locked.erase(m_presets[size_t(row)].id);
    m_presets.erase(m_presets.begin() + row);
    refreshPresetsList();
    emit presetsChanged();
}

void PresetView::captureCurrent(const QString &customName)
{
    const auto selected = m_scopeCombo->currentData();
    if (!selected.isValid()) return;
    const auto scope = selected.toString().toStdString();
    if (scope.empty()) {
        createPreset({}, customName);
        return;
    }
    const auto paths = pathsInScope(scope);
    if (paths.empty()) {
        m_statusLabel->setText(QStringLiteral("No parameters in this scope"));
        return;
    }
    auto preset = pxs::core::tree::capture(m_tree, paths);
    if (preset.isEmpty()) {
        m_statusLabel->setText(QStringLiteral("No values available in this scope"));
        return;
    }
    preset.scope = scope;
    createPreset(std::move(preset), customName);
}

void PresetView::createPreset(pxs::core::tree::Preset p, const QString &customName)
{
    QString name = customName;
    if (name.isEmpty()) {
        name = QStringLiteral("Preset %1").arg(m_presets.size() + 1);
        if (!p.scope.empty()) name += QStringLiteral(" (%1)").arg(m_scopeCombo->currentText());
    }
    p.fade = m_defaultFade;
    p.name = name.toStdString();
    p.id = newPresetId();
    m_presets.push_back(p);
    refreshPresetsList();
    selectPreset(int(m_presets.size()) - 1);
    m_statusLabel->setText(p.isEmpty() ? QStringLiteral("Created %1").arg(name) : QStringLiteral("Captured %1").arg(name));
    emit presetsChanged();
    emit presetSelected();
}

bool PresetView::recallPreset(int index)
{
    if (index < 0 || index >= int(m_presets.size())) return false;
    const auto &p = m_presets[size_t(index)];
    const auto name = QString::fromStdString(p.name);
    if (m_recall) {
        if (!m_recall(index)) {
            m_statusLabel->setText(QStringLiteral("Recall failed"));
            return false;
        }
    } else {
        m_playback.start(m_tree, p);
        if (m_playback.active() && !m_playbackTimer->isActive()) {
            m_recallClock.start();
            m_playbackTimer->start();
        }
    }
    m_statusLabel->setText(QStringLiteral("Recall: %1").arg(name));
    emit presetRecalled(index, name);
    return true;
}

void PresetView::showPresetDetails(int index)
{
    m_paramsTree->clear();
    const bool selected = index >= 0 && index < int(m_presets.size());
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
        m_lockBtn->setEnabled(selected && !m_allLocked); // all locked: the lock of one says nothing more
        m_lockBtn->setText(locked ? QStringLiteral("Locked") : QStringLiteral("Lock"));
    }
    {
        const QSignalBlocker block(m_lockAllBtn);
        m_lockAllBtn->setChecked(m_allLocked);
        m_lockAllBtn->setText(m_allLocked ? QStringLiteral("All locked") : QStringLiteral("Lock all"));
    }
    m_addParameter->setEnabled(false);
    m_removeParameter->setEnabled(false);
    if (!selected) {
        m_nameEdit->clear();
        m_scopeSummary->clear();
        m_scopeSummary->setToolTip({});
        return;
    }
    auto &preset = m_presets[size_t(index)];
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
                    addParameterEditors(*m_paramsTree, *branch, prefix, preset, preset, -1, false, [this] { emit presetsChanged(); });
                if (color) colors[prefix].row = branch;
            }
            parent = branch;
        }
        const auto label = m_host ? m_host->presetValueLabel(path, value) : QString{};
        auto *leaf = new QTreeWidgetItem(parent, {labelFor(m_tree, path), label.isNull() ? formatJsonValue(value) : label});
        leaf->setData(0, Qt::UserRole, QString::fromStdString(path));
        leaf->setToolTip(0, QString::fromStdString(path));
        if (editing) {
            addParameterEditors(*m_paramsTree, *leaf, path, preset, preset, -1, false,
                                [this] { emit presetsChanged(); }, &m_tree, label.isNull(), m_compact);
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
        auto *chip = colorChip(channels, preset, [this, row] {
            for (int i = 0; i < row->childCount(); ++i)
                if (auto *editor = qobject_cast<remoteview::ArgumentsEditor *>(m_paramsTree->itemWidget(row->child(i), 1))) editor->refresh();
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
    if (row < 0 || row >= int(m_presets.size()) || isLocked(row)) return;
    auto &preset = m_presets[size_t(row)];
    std::vector<std::string> paths;
    for (const auto &entry : preset.values) paths.push_back(entry.first);
    if (paths.empty()) return;
    const auto captured = pxs::core::tree::capture(m_tree, paths);
    if (captured.values.empty()) {
        m_statusLabel->setText(QStringLiteral("No captured targets are available"));
        return;
    }
    for (const auto &[path, value] : captured.values) preset.values[path] = value;
    showPresetDetails(row);
    m_statusLabel->setText(QStringLiteral("Updated %1").arg(QString::fromStdString(preset.name)));
    emit presetsChanged();
}

void PresetView::chooseParameter()
{
    const int row = currentPresetIndex();
    if (row < 0 || row >= int(m_presets.size()) || isLocked(row)) return;
    const auto &preset = m_presets[size_t(row)];
    QMenu menu(this);
    std::map<std::string, QMenu *> groups;
    for (const auto &path : pxs::core::tree::presetParameters(m_tree, {})) {
        if (preset.values.count(path)) continue;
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
    if (menu.isEmpty()) menu.addAction(QStringLiteral("No more parameters to add"))->setEnabled(false);
    const auto *chosen = menu.exec(m_addParameter->mapToGlobal(QPoint(0, m_addParameter->height())));
    if (!chosen || row != currentPresetIndex()) return;
    const auto path = chosen->data().toString().toStdString();
    if (path.empty()) return;
    const auto capture = pxs::core::tree::capture(m_tree, {path});
    if (capture.values.empty() || !confirmUnlink(preset)) return;
    m_presets[size_t(row)].scope.clear();
    m_presets[size_t(row)].values.insert(capture.values.begin(), capture.values.end());
    showPresetDetails(row);
    emit presetsChanged();
}

void PresetView::removeSelectedParameter()
{
    const int row = currentPresetIndex();
    const auto *item = m_paramsTree->currentItem();
    if (row < 0 || row >= int(m_presets.size()) || isLocked(row) || !item) return;
    const auto path = item->data(0, Qt::UserRole).toString().toStdString();
    if (path.empty() || !confirmUnlink(m_presets[size_t(row)])) return;
    m_presets[size_t(row)].scope.clear();
    m_presets[size_t(row)].removeParameter(path);
    showPresetDetails(row);
    emit presetsChanged();
}

} // namespace pxs::presetview
