#pragma once

#include <pxs/core/tree/display_range.h>

#include <QWidget>
#include <functional>
#include <utility>
#include <vector>

class QCheckBox;

namespace pxs
{
class ChainCardList;
struct EffectField
{
    QString name, suffix;
    double minimum{}, maximum{}, value{}, step{};
    core::tree::DisplayScale displayScale{core::tree::DisplayScale::Linear};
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
};

class EffectsView : public QWidget
{
public:
    explicit EffectsView(EffectsHost& host, QWidget* parent = nullptr);
    void refresh(int selected = -1);

private:
    struct Card;
    void addCard(int row, const EffectEditor& editor);
    void showCard(int row);
    void updateMeters();
    EffectsHost& m_host;
    QCheckBox* m_enabled{};
    ChainCardList* m_list{};
    std::vector<Card*> m_cards;
    QString m_openId;
};
}
