#pragma once
// PresetView: manage and recall presets on a pxs::core::Tree (and optional scopes).
// Left pane: library of presets (create, delete, duplicate, recall).
// Right pane: captured parameter rows, always editable (values, timing, membership) unless locked: a preset can be locked, or all of
// them. The view is the same locked or not; a lock only takes the editing away (name, fade, update, rows, delete).
#include <pxs/core/tree/preset.h>
#include <pxs/core/tree/model.h>

#include <QWidget>
#include <QElapsedTimer>

#include <functional>
#include <QStringList>
#include <memory>
#include <set>
#include <string>
#include <utility>
#include <vector>

class QComboBox;
class QTimer;
class QLabel;
class QDoubleSpinBox;
class QLineEdit;
class QListWidget;
class QPushButton;
class QSplitter;
class QTreeWidget;
class QTreeWidgetItem;
class QUndoStack;

namespace pxs::presetview {

struct CustomScope {
    QString id, name;
    QStringList paths;
};

class PresetHost
{
public:
    virtual ~PresetHost() = default;
    // Returns available capture scopes: pair of (prefix path, display label)
    virtual std::vector<std::pair<QString, QString>> scopes() const
    {
        return {{QStringLiteral("/"), QStringLiteral("All parameters")}};
    }
    // A readable label for a stored value whose payload is managed by the host.
    // A null string leaves the standard value editor in place.
    virtual QString presetValueLabel(const std::string &, const std::string &) const { return {}; }
};

// The editors of the columns of a row. The value is edited with the widgets of its type when the tree says what it is (`coreTree`, whose node
// at `path` describes it); else it is a line of JSON arguments.
void addParameterEditors(QTreeWidget &tree, QTreeWidgetItem &item, const std::string &path,
                         const pxs::core::tree::Preset &base, pxs::core::tree::Preset &edits,
                         double fadeOverride, bool step, const std::function<void()> &changed,
                         const pxs::core::tree::Tree *coreTree = nullptr, bool editValue = true, bool compact = true);

class PresetView : public QWidget
{
    Q_OBJECT
public:
    PresetView(pxs::core::tree::Tree &tree, QUndoStack *undo = nullptr, PresetHost *host = nullptr, QWidget *parent = nullptr);
    ~PresetView() override;

    const std::vector<pxs::core::tree::Preset> &presets() const { return m_presets; }
    void setRecaller(std::function<bool(int)> recall) { m_recall = std::move(recall); }
    void rebuildScopes();
    void setDefaultFade(double seconds) { m_defaultFade = seconds; }
    void setCustomScopes(std::vector<CustomScope> scopes);
    const std::vector<CustomScope> &customScopes() const { return m_customScopes; }
    QWidget *inspector() const { return m_inspector; }
    void setPresets(const std::vector<pxs::core::tree::Preset> &presets);

    int currentPresetIndex() const;
    void selectPreset(int index);

    // Capture state under the currently selected scope into a new preset
    void captureCurrent(const QString &name = QString());
    // Recall a preset by index
    bool recallPreset(int index);

    // Locks: a locked preset cannot be edited (its name, fade, rows, update, deletion); recalling it is not editing. `setAllLocked` locks
    // them all whatever each one says. The application keeps them with its presets: the ids of the locked ones, and the lock of all.
    bool isLocked(int index) const;
    void setLocked(int index, bool locked);
    bool allLocked() const { return m_allLocked; }
    void setAllLocked(bool locked);
    std::vector<std::string> lockedIds() const { return {m_locked.begin(), m_locked.end()}; }
    void setLockedIds(const std::vector<std::string> &ids);

signals:
    void presetsChanged();
    void customScopesChanged();
    void presetSelected();
    void presetRecalled(int index, const QString &name);
    void lockChanged(); // a preset was locked or unlocked, or all of them

private:
    void refreshPresetsList();
    void removePreset(int row);
    void showPresetDetails(int index);
    void updateActivePresetFromLive();
    void createPreset(pxs::core::tree::Preset preset, const QString &name = {});
    void chooseParameter();
    void showScopeMenu(QWidget *anchor);
    void editScope(int index);
    void updateScopeSummary();
    bool confirmUnlink(const pxs::core::tree::Preset &preset);
    std::vector<std::string> pathsInScope(const std::string &scope) const;
    void removeSelectedParameter();

    pxs::core::tree::Tree &m_tree;
    QUndoStack *m_undo;
    PresetHost *m_host;
    std::vector<pxs::core::tree::Preset> m_presets;
    std::vector<CustomScope> m_customScopes;
    double m_defaultFade = 0.;
    QString m_captureScope;

    std::function<bool(int)> m_recall;
    pxs::core::tree::PresetPlayback m_playback;
    QElapsedTimer m_recallClock;
    QTimer *m_playbackTimer;
    QWidget *m_inspector;
    QDoubleSpinBox *m_fade;
    QComboBox *m_scopeCombo;
    QPushButton *m_captureBtn;
    QPushButton *m_deleteBtn;
    QListWidget *m_presetList;

    QLineEdit *m_nameEdit;
    QPushButton *m_updateBtn;
    QPushButton *m_recallBtn;
    QLabel *m_statusLabel;
    QLabel *m_scopeSummary;
    QTreeWidget *m_paramsTree;
    QPushButton *m_lockBtn;    // locks the preset that is shown
    QPushButton *m_lockAllBtn; // locks all of them
    std::set<std::string> m_locked; // ids of the locked presets
    bool m_allLocked = false;
    QPushButton *m_addParameter;
    QPushButton *m_removeParameter;
    bool m_compact; // the values in their compact form (the default), or with sliders and color pickers in their rows
};

} // namespace pxs::presetview
