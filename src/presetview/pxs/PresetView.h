#pragma once
// PresetView: manage and recall presets on a pxs::core::Tree (and optional scopes).
// Left pane: library of presets (create, delete, duplicate, recall).
// Right pane: captured parameter rows, always editable (values, timing, membership) unless locked: a preset can be locked, or all of
// them. The view is the same locked or not; a lock only takes the editing away (name, fade, update, rows, delete).
#include <pxs/core/tree/preset.h>
#include <pxs/core/tree/preset_library.h>
#include <pxs/core/tree/model.h>

#include <QWidget>
#include <pxs/core/frame_clock.h>
#include <QPointer>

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

QStringList curveNames();

using CustomScope = pxs::core::tree::CustomScope;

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
// What is typed is written in the preset `edits` gives when it is entered, which can be long after the call (the rows going away enters it
// too): `edits` finds it each time, so that its owner may move it or drop it (null: what was typed is dropped). `base` is only read now.
void addParameterEditors(QTreeWidget &tree, QTreeWidgetItem &item, const std::string &path, const pxs::core::tree::Preset &base,
                         const std::function<pxs::core::tree::Preset *()> &edits, double fadeOverride, bool step,
                         const std::function<void()> &changed, const pxs::core::tree::Tree *coreTree = nullptr, bool editValue = true,
                         bool compact = true);

class PresetView : public QWidget
{
    Q_OBJECT
public:
    // With a library of its own, or on the application's (an `App`'s `library()`): then the presets are the application's, and `refresh()`
    // shows what the application changed in them (a preset it stored, a lock it set)
    PresetView(pxs::core::tree::Tree &tree, QUndoStack *undo = nullptr, PresetHost *host = nullptr, QWidget *parent = nullptr);
    PresetView(pxs::core::tree::Tree &tree, pxs::core::tree::PresetLibrary &library, QUndoStack *undo = nullptr, PresetHost *host = nullptr,
               QWidget *parent = nullptr);
    ~PresetView() override;
    void refresh();
    pxs::core::tree::PresetLibrary &library() { return m_library; }

    const std::vector<pxs::core::tree::Preset> &presets() const { return m_library.presets(); }
    void setRecaller(std::function<bool(int)> recall) { m_recall = std::move(recall); }
    void rebuildScopes();
    void setDefaultFade(double seconds) { m_library.setDefaultFade(seconds); }
    void setCustomScopes(std::vector<CustomScope> scopes);
    const std::vector<CustomScope> &customScopes() const { return m_library.customScopes(); }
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
    bool allLocked() const { return m_library.allLocked(); }
    void setAllLocked(bool locked);
    std::vector<std::string> lockedIds() const { return m_library.lockedIds(); }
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
    void presetCreated(size_t index);
    void chooseParameter();
    void showScopeMenu(QWidget *anchor);
    void editScope(const std::string &id); // empty: a new one
    void updateScopeSummary();
    bool confirmUnlink(const pxs::core::tree::Preset &preset);
    std::string currentPresetId() const;             // "" when none is selected
    int indexOf(const std::string &id) const; // -1 when it is gone
    void removeSelectedParameter();

    pxs::core::tree::Tree &m_tree;
    QUndoStack *m_undo;
    PresetHost *m_host;
    PresetView(pxs::core::tree::Tree &tree, pxs::core::tree::PresetLibrary *shared, QUndoStack *undo, PresetHost *host, QWidget *parent);
    std::unique_ptr<pxs::core::tree::PresetLibrary> m_owned;
    pxs::core::tree::PresetLibrary &m_library; // the presets, their scopes and their locks: the view shows and edits them
    QString m_captureScope;

    std::function<bool(int)> m_recall;
    pxs::core::tree::PresetPlayback m_playback;
    pxs::core::FrameClock m_recallClock;
    QTimer *m_playbackTimer;
    QPointer<QWidget> m_inspector; // the application may place it elsewhere, and destroy it first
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
    QPushButton *m_addParameter;
    QPushButton *m_removeParameter;
    bool m_compact; // the values in their compact form (the default), or with sliders and color pickers in their rows
};

} // namespace pxs::presetview
