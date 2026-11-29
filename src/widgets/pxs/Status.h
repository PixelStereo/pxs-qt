#pragma once
// Small status pieces the Pixel Stereo applications share, styled by the shared sheet (see pxs::baseStyleSheet): a pill (a state), a chip (a
// name and a value), a role for any widget, and the 512 channels of a DMX universe. A widget's look comes from its role and state
// properties, never from a colour of its own.
#include <QLabel>
#include <QWidget>

#include <vector>

namespace pxs {

// A role for a widget: "card", "kicker", "title", "chip", "pill", "notice", "tab", "table"; and a state (in, out, ok, warn, bad)
void setRole(QWidget *widget, const QString &role, const QString &state = {});

// A pill: a short text with a state, drawn as a rounded outline in that state's colour
QLabel *pill(const QString &text, const QString &state = {}, QWidget *parent = nullptr);
void setPillState(QLabel *label, const QString &state);

// A chip: a name, then the value in bold ("Protocol  Art-Net"). The name is escaped; the value is shown as text
QLabel *chip(const QString &name, const QString &value, QWidget *parent = nullptr);

// The 512 channels of a universe as a grid: 32 columns and 16 rows of square cells, drawn at the width given. A cell is free, or owned by
// a group (its number chooses its hue), and a clash is an overlap (red). The owned cells of one group can be outlined (the selection).
class UniverseMap : public QWidget
{
public:
    explicit UniverseMap(QWidget *parent = nullptr);
    void setChannels(const std::vector<int> &owners, const std::vector<bool> &clashes); // 512 each, owners -1 for free
    void setHighlight(int owner); // -1: none
    bool hasHeightForWidth() const override { return true; }
    int heightForWidth(int width) const override;
    QSize sizeHint() const override;

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    std::vector<int> m_owners;
    std::vector<bool> m_clashes;
    int m_highlight = -1;
};

} // namespace pxs
