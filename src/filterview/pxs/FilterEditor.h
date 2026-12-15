#pragma once

#include <Interactions.h>
#include <QString>
#include <QStringList>
#include <QWidget>

class QLineEdit;
#include <cmath>
#include <functional>
#include <vector>

class QContextMenuEvent;
class QKeyEvent;
class QLabel;
class QMenu;
class QProgressBar;
class QHBoxLayout;
class QPushButton;
class QToolButton;

namespace pxs { class ChainCardList; }

namespace pxs::curveview {
class AdsrCurve;
class CurveLane;
}

namespace pxs::filterview {

using FilterChain = std::vector<pxs::core::interaction::Stage>;

// The mini documentation of a filter, to choose one: its group (Smooth, Time, Trigger, Shape), what it does in a line, and when to use it
struct FilterInfo {
  QString group, summary, detail;
};
FilterInfo filterInfo(interaction::InteractionFilter kind);
QStringList filterGroups(); // in the order the menus list them

// The filters in a menu: a search field first (typing lists the filters whose name, group or description match; Return adds the
// first), then by group, each with what it does in a line and, in its tooltip, when to use it
void addFilterActions(QMenu *menu, const std::vector<interaction::InteractionFilter> &kinds, const std::function<void(interaction::InteractionFilter)> &chosen);
// A menu made here is handed to this function first: an application shows the tooltips of menu entries in its status bar there
void setMenuWatcher(std::function<void(QMenu *)> watcher);

// What the editor needs to know about the signal it edits
struct Signal {
  QString title;                                  // shown over the bars (an address, a name)
  QString tooltip;                                // what kind of signal it is
  double lo = 0, hi = 1;                          // the range of its bars
  std::function<double(double)> sent;             // what a value becomes when it is sent: a switch is 0 or 1, a count is rounded (none: as is)
  std::function<QString(double)> text;            // a value as text, in the bars
  std::vector<interaction::InteractionFilter> offered;         // the filters worth adding to it (empty: all of them)
  // An application can attach to each control of a card (the key: a, b, c, d for the settings, "op" for a Math's operation, "enable" for its box;
  // the label is null for the last two): a preset, a link…
  std::function<void(int index, const QString &key, QWidget *label, QWidget *field)> decorate;
  // And add something under the settings of a card (it takes the widget)
  std::function<QWidget *(int index, const pxs::core::interaction::Stage &stage)> extra;
  bool unfolded = false;                          // the cards of an existing chain start with their settings shown
  double targetLo = NAN, targetHi = NAN;          // what a Remap writes to (default: the range of the signal)
  FilterChain invert;                             // what "Invert" adds, for this signal (empty: no Invert in the menu)
  QString otherSide;                              // the menu entry that sends the selected filters to the chain on the other side ("Move to Target filters"; empty: none)
};

// The chain of filters of one signal. A fixed bar above the list shows its input. Each card shows its own output.
// "Add filter" puts one at the end, a filter is folded to its name, its settings
// follow, and a card dragged by its handle goes to another place. Every change is told to whoever holds the chain.
class FilterEditor : public QWidget {
  Q_OBJECT
public:
  explicit FilterEditor(QWidget *parent = nullptr);

  // Shows the chain of a signal; clearSignal(): nothing selected
  void setSignal(const Signal &signal, const FilterChain &chain);
  void clearSignal();
  bool hasSignal() const { return active; }
  const FilterChain &chain() const { return filters; }
  // The live value of the signal as it comes in, and after each filter of its chain (`available` false: the signal is not there)
  void setTrace(bool available, double input, const std::vector<double> &afterEach);
  // Changes the chain from outside, as an edit (the signals tell it): `merge` joins a drag's steps into one undo step
  void editStage(int index, const std::function<void(pxs::core::interaction::Stage &)> &fn, const QString &text, const QString &merge = {}, bool final = true);
  // The list as high as its cards, with no scroll bar of its own: for an editor inside a panel that scrolls
  void setFitContent(bool on);
  // The whole list of filters folds under its title (the group arrow); a search narrows the cards to the names it matches
  void setGroupFolded(bool unfolded);
  void renameFilter(int index, const QString &name);
  // The range of the signal after the first `count` filters: a Remap writes its Out range, a Clamp its ends, a curve or a threshold 0 to 1
  // The selection: a click on a card selects it, Ctrl/⌘+click adds or removes one, Shift+click selects up to it. Copy, Cut, Paste, Select All and
  // Delete (keys, or the right-click menu) work on it; a paste goes after the last selected filter (none: at the end) and is selected.
  // The clipboard holds the filters as JSON text, so they go from one chain to another, and from one application to another.
  std::vector<int> selection() const;
  void selectAll();
  void clearSelection();
  void copySelection() const;
  void cutSelection();
  void pasteFromClipboard();
  void removeSelection();
  bool clipboardHasFilters() const;
  static std::pair<double, double> spanAfter(const FilterChain &chain, double lo, double hi, size_t count);

signals:
  // `final`: the end of a change (a drag of a setting is not)
  void chainChanged(const pxs::filterview::FilterChain &chain, bool final);
  // The same, with what was done ("Move Filter", "Edit Curve"…) and a key that joins the steps of a drag: for an undo stack
  void chainEdited(const pxs::filterview::FilterChain &chain, const QString &text, const QString &merge);
  // "Move to the other side" was chosen for the selected filters (their places in this chain): whoever holds both chains takes them out
  // of this one and puts them in the other, in one change. Only offered when the signal has an `otherSide`.
  void moveToOtherSideRequested(const std::vector<int> &indices);

protected:
  void resizeEvent(QResizeEvent *event) override;
  bool eventFilter(QObject *watched, QEvent *event) override;
  bool event(QEvent *event) override;
  void keyPressEvent(QKeyEvent *event) override;
  void contextMenuEvent(QContextMenuEvent *event) override;

private:
  void rebuild();
  void addCard(int index);
  void edited(bool final, const QString &text = QStringLiteral("Edit Filters"), const QString &merge = {});
  std::pair<double, double> spanBefore(int index) const;
  void fitItems();
  void alignInputBar();
  void addFilter(interaction::InteractionFilter kind);
  void showInput(bool available, double value);
  void clickCard(int index, Qt::KeyboardModifiers modifiers);
  void applySelection();
  void insertStages(const FilterChain &stages, int at, const QString &text);

  Signal spec;
  bool active = false;
  FilterChain filters;
  std::vector<int> picked; // the selected cards, sorted
  int anchor = -1;         // where a Shift+click starts from
  std::vector<bool> open; // which cards are unfolded, in the order of the chain
  QLabel *title;
  QProgressBar *input;
  QHBoxLayout *inputRow;
  QPushButton *add;
  QToolButton *clear, *groupFold;
  QLineEdit *search;
  bool groupUnfolded = true;
  void applySearch();
  ChainCardList *list;
  bool rebuilding = false, fitContent = false;
  std::vector<std::pair<int, curveview::AdsrCurve *>> envelopeCurves; // an Envelope card's editor, with its place in the chain
  std::vector<std::pair<int, curveview::CurveLane *>> curveLanes; // a Curve card's editor, with its place in the chain
};

} // namespace pxs::filterview
