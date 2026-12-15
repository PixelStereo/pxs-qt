#pragma once

#include <pxs/FieldBinder.h>
#include <pxs/core/tree/display_range.h>

#include <QJsonArray>
#include <QWidget>
#include <functional>
#include <optional>
#include <utility>
#include <vector>

class QCheckBox;
class QContextMenuEvent;
class QKeyEvent;

namespace pxs
{
class ChainCardList;
struct EffectField
{
    QString name, suffix;
    double minimum{}, maximum{}, value{}, step{};
    core::tree::DisplayScale displayScale{core::tree::DisplayScale::Linear};
    QString path; // the address of the number, for a FieldBinder (an animation…); empty: none
    std::optional<double> initial; // its default: a double click on its name brings it back; none: no reset
};

struct ResponseHandle
{
    int frequencyField{-1}, gainField{-1};
    double frequency{};
    bool logarithmicGain{};
};

struct EffectEditor
{
    QString name;
    bool enabled{};
    std::vector<EffectField> fields;
    double maximumHz{};
    std::vector<ResponseHandle> handles;
    std::function<std::vector<double>()> response;
    QString id;
    std::function<float()> takeOutputPeak;
};

class EffectsHost
{
public:
    virtual ~EffectsHost() = default;
    virtual bool effectsEnabled() const = 0;
    // The address of the chain's switch, for a FieldBinder (an animation…); empty: none
    virtual QString effectsEnabledPath() const { return {}; }
    virtual void setEffectsEnabled(bool enabled) = 0;
    virtual int effectCount() const = 0;
    virtual EffectEditor effect(int row) const = 0;
    virtual std::vector<std::pair<QString, QString>> effectCatalog() const = 0;
    virtual bool addEffect(const QString& key) = 0;
    virtual void removeEffect(int row) = 0;
    // Move to the final row, keeping the relative order of the other effects.
    virtual void moveEffect(int row, int target) = 0;
    virtual void setEffectEnabled(int row, bool enabled) = 0;
    virtual void setEffectValue(int row, int field, double value) = 0;
    // Copy and paste: the effects at these rows as the application saves them (empty: it cannot copy), and effects made from such entries,
    // put before `at` (the end: effectCount()), as one change; false: refused. The entries go to the clipboard as JSON, so they
    // can be pasted in another chain, or in another project.
    virtual QJsonArray exportEffects(const std::vector<int> &rows) const
    {
        Q_UNUSED(rows);
        return {};
    }
    virtual bool importEffects(const QJsonArray &entries, int at)
    {
        Q_UNUSED(entries);
        Q_UNUSED(at);
        return false;
    }
};

class EffectsView : public QWidget
{
public:
    explicit EffectsView(EffectsHost& host, QWidget* parent = nullptr);
    void refresh(int selected = -1);
    // Optional: each field that has an address is handed over when it is made (the cards are made again when the chain changes)
    void setFieldBinder(FieldBinder* binder);
    // The chain's own switch above the cards; hidden when the application switches the chain elsewhere (it is still the one handed to the binder)
    void setChainSwitchVisible(bool visible);

    // The selection: a click on a card selects it, Ctrl/⌘+click adds or removes one, Shift+click selects up to it. Copy, Cut, Paste, Select All
    // and Delete (keys, or the right-click menu) work on it; a paste goes after the last selected effect (none: at the end) and is selected.
    std::vector<int> selection() const { return m_picked; }
    void selectAll();
    void clearSelection();
    void copySelection() const;
    void cutSelection();
    void pasteFromClipboard();
    void removeSelection();
    bool clipboardHasEffects() const;

protected:
    bool event(QEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void contextMenuEvent(QContextMenuEvent *event) override;

private:
    void clickCard(int row, Qt::KeyboardModifiers modifiers);
    void applySelection();
    bool canCopy() const;
    struct Card;
    void addCard(int row, const EffectEditor& editor);
    void showCard(int row);
    void updateMeters();
    EffectsHost& m_host;
    FieldBinder* m_binder{};
    QCheckBox* m_enabled{};
    ChainCardList* m_list{};
    std::vector<Card*> m_cards;
    QString m_openId;
    std::vector<int> m_picked, m_pendingPick; // the selected rows, sorted; what the next rebuild of the cards selects
    int m_anchor{-1};
};
}
