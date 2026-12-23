#include <pxs/PresetView.h>
#include <pxs/core/tree/model.h>
#include <pxs/core/tree/parameter.h>

#include <ColorPicker.h>

#include <QApplication>
#include <QClipboard>
#include <array>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QSettings>
#include <QListWidget>
#include <QTimer>
#include <QTest>
#include <QTreeWidget>
#include <QTreeWidgetItemIterator>
#include <cstdio>
#include <memory>

using namespace pxs;

using namespace pxs::core;
using namespace pxs::core::tree;
using Type = ParamInfo::Type;

namespace {

int failures = 0;
void check(bool ok, const char *what)
{
    if (!ok) {
        std::fprintf(stderr, "FAIL %s\n", what);
        ++failures;
    }
}

struct Cell {
    Value value;
    int writes = 0;
};

std::unique_ptr<Parameter> makeParam(Cell &cell, const std::string &path, Type type)
{
    auto p = std::make_unique<Parameter>(path, path, type);
    p->bind([&cell] { return cell.value; }, [&cell](const Value &v) { cell.value = v; ++cell.writes; });
    return p;
}

class TimelineHost : public pxs::presetview::PresetHost
{
public:
    std::vector<std::pair<QString, QString>> scopes() const override
    {
        return {{QStringLiteral("/timelines"), QStringLiteral("All timelines")},
                {QStringLiteral("/timelines/lighting"), QStringLiteral("Lighting")}};
    }

    QString presetValueLabel(const std::string &path, const std::string &) const override
    {
        return path == "/effects/chain" ? QStringLiteral("1 effect") : QString{};
    }
};

// The "Time" field of the preset shown, being typed in: what is written is not entered yet
QLineEdit *typeTime(pxs::presetview::PresetView &view, const char *text)
{
    view.resize(900, 600);
    view.show();
    view.activateWindow();
    QApplication::processEvents();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete); // the editors of rows shown before
    auto *details = view.inspector()->findChild<QTreeWidget *>();
    for (auto *edit : details->findChildren<QLineEdit *>()) {
        if (!edit->placeholderText().contains(QStringLiteral("inherited"))) continue;
        edit->setFocus();
        QApplication::processEvents();
        check(edit->hasFocus(), "the field being typed in has the focus");
        edit->selectAll();
        edit->insert(QString::fromUtf8(text));
        return edit;
    }
    check(false, "a time field");
    return nullptr;
}

double timeOf(const Preset &preset, const std::string &path)
{
    const auto at = preset.times.find(path);
    return at == preset.times.end() ? -1 : at->second;
}

// The library changes, or the view goes, under an editor that is still being typed in: what was typed goes to its preset, if it is still there
void editorsOutliveNothing()
{
    Tree tree;
    Cell level{Value(1.0)};
    tree.add("/level", makeParam(level, "Level", Type::Float));
    {
        pxs::presetview::PresetView view(tree);
        view.captureCurrent(QStringLiteral("one"));
        typeTime(view, "2");
        view.captureCurrent(QStringLiteral("two")); // the presets move in memory
        check(view.presets().size() == 2 && timeOf(view.presets()[0], "/level") == 2, "typed before a capture: kept in its preset");
        check(timeOf(view.presets()[1], "/level") == -1, "and only there");
    }
    {
        auto view = std::make_unique<pxs::presetview::PresetView>(tree);
        view->captureCurrent(QStringLiteral("one"));
        typeTime(*view, "3");
        view.reset(); // closed while typing
    }
    {
        PresetLibrary library;
        library.capture(tree, "/", "one");
        auto view = std::make_unique<pxs::presetview::PresetView>(tree, library);
        typeTime(*view, "4");
        library.capture(tree, "/", "stored by the application");
        view->refresh();
        check(timeOf(library.presets()[0], "/level") == 4, "typed before the application stored a preset: kept");

        view->selectPreset(1);
        typeTime(*view, "5");
        library.remove(1); // the preset being typed in goes
        view->refresh();
        check(library.size() == 1 && timeOf(library.presets()[0], "/level") == 4, "typed in a removed preset: dropped");

        typeTime(*view, "6");
        view.reset();
        check(timeOf(library.presets()[0], "/level") == 6, "typed before the view closed: kept in the application's library");
    }
    {
        PresetLibrary library;
        library.capture(tree, "/", "one");
        auto view = std::make_unique<pxs::presetview::PresetView>(tree, library);
        view->resize(900, 600);
        view->show();
        view->activateWindow();
        QApplication::processEvents();
        auto *details = view->inspector()->findChild<QTreeWidget *>();
        QDoubleSpinBox *fade = nullptr;
        for (auto *box : view->inspector()->findChildren<QDoubleSpinBox *>())
            if (box->accessibleName() == QStringLiteral("Fade time") && !details->isAncestorOf(box)) fade = box;
        check(fade, "the fade of the preset");
        if (fade) {
            fade->setFocus();
            QApplication::processEvents();
            fade->selectAll();
            fade->findChild<QLineEdit *>()->insert(QStringLiteral("7"));
        }
        view.reset();
        check(library.presets()[0].fade == 7, "a fade typed before the view closed is kept");
    }
    {
        pxs::presetview::PresetView view(tree);
        view.captureCurrent(QStringLiteral("one"));
        auto copies = view.presets();
        copies.push_back(copies[0]); // what an application gives may repeat an id
        view.setPresets(copies);
        view.selectPreset(1);
        auto *edit = typeTime(view, "8");
        if (edit) emit edit->editingFinished();
        check(timeOf(view.presets()[1], "/level") == 8 && timeOf(view.presets()[0], "/level") == -1,
              "typed in the second of two presets with one id: written there only");
    }
}

// The application changes its library while a menu or a question of the view is open: what is chosen is for the preset it was asked about
void asksAboutOnePreset()
{
    Tree tree;
    Cell level{Value(1.0)}, pan{Value(0.0)};
    tree.add("/level", makeParam(level, "Level", Type::Float));
    PresetLibrary library;
    for (const char *name : {"one", "two", "three"}) library.capture(tree, "/", name);
    tree.add("/pan", makeParam(pan, "Pan", Type::Float));
    pxs::presetview::PresetView view(tree, library);
    view.resize(900, 600);
    view.show();
    const auto names = [&] {
        std::string all;
        for (const auto &preset : library.presets()) all += preset.name + " ";
        return all;
    };
    const auto withoutFirst = [&] {
        library.remove(0);
        view.refresh();
    };
    const auto inMenu = [&](const char *entry) {
        QTimer::singleShot(0, [&, entry] {
            auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
            check(menu, "the view's menu");
            if (!menu) return;
            withoutFirst();
            for (auto *action : menu->actions())
                if (action->text() == QLatin1String(entry)) {
                    menu->setActiveAction(action);
                    QTest::keyClick(menu, Qt::Key_Return);
                    return;
                }
            check(false, entry);
            menu->close();
        });
    };
    auto *list = view.findChild<QListWidget *>();
    view.selectPreset(1);
    inMenu("Delete");
    emit list->customContextMenuRequested(QPoint(5, 5));
    QApplication::processEvents();
    check(names() == "three ", "Delete is for the preset whose menu it is");

    library.setPresets({});
    for (const char *name : {"one", "two", "three"}) {
        library.capture(tree, "/", name);
        library.removeParameter(library.size() - 1, "/pan");
    }
    view.refresh();
    view.selectPreset(1);
    inMenu("Pan");
    view.inspector()->findChild<QPushButton *>(QStringLiteral("addPresetParameter"))->click();
    check(library.size() == 2 && !library.presets()[1].values.count("/pan"), "a parameter is not added to the preset that took the row");

    library.setPresets({});
    for (const char *name : {"one", "two", "three"}) library.capture(tree, "/", name);
    view.refresh();
    view.selectPreset(1);
    auto *details = view.inspector()->findChild<QTreeWidget *>();
    for (QTreeWidgetItemIterator it(details); *it; ++it)
        if ((*it)->data(0, Qt::UserRole).toString() == QStringLiteral("/pan")) details->setCurrentItem(*it);
    QTimer::singleShot(0, [&] {
        auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
        check(box, "unlinking asks for confirmation");
        if (!box) return;
        withoutFirst();
        box->button(QMessageBox::Yes)->click();
    });
    view.inspector()->findChild<QPushButton *>(QStringLiteral("removePresetParameter"))->click();
    check(library.size() == 2 && !library.presets()[0].values.count("/pan") && library.presets()[1].values.count("/pan"),
          "a parameter is removed from the preset that was asked about");
}

// The view goes while its question is open (its panel is made again when a device changes)
void goneUnderItsQuestion()
{
    Tree tree;
    Cell level{Value(1.0)};
    tree.add("/level", makeParam(level, "Level", Type::Float));
    PresetLibrary library;
    library.capture(tree, "/", "one");
    auto view = std::make_unique<pxs::presetview::PresetView>(tree, library);
    view->show();
    auto *details = view->inspector()->findChild<QTreeWidget *>();
    details->setCurrentItem(details->topLevelItem(0));
    QTimer::singleShot(0, [&] {
        check(qobject_cast<QMessageBox *>(QApplication::activeModalWidget()), "unlinking asks for confirmation");
        view.reset();
    });
    auto *remove = view->inspector()->findChild<QPushButton *>(QStringLiteral("removePresetParameter"));
    QMetaObject::invokeMethod(remove, &QPushButton::click);
    check(!view && library.presets()[0].values.count("/level"), "a question whose view is gone is a no");
}

// A scope goes while the menu of the scopes is open: "Edit or rename" is still for the one it is written under
void editsTheScopeOfItsMenu()
{
    Tree tree;
    Cell level{Value(1.0)};
    tree.add("/level", makeParam(level, "Level", Type::Float));
    PresetLibrary library;
    library.setCustomScopes({{"/@scope/a", "A", {"/level"}}, {"/@scope/b", "B", {"/level"}}, {"/@scope/c", "C", {"/level"}}});
    pxs::presetview::PresetView view(tree, library);
    view.show();
    auto *scopes = view.findChild<QComboBox *>(QStringLiteral("presetScope"));
    int manage = scopes->count() - 1;
    while (manage >= 0 && (scopes->itemData(manage).isValid() || scopes->itemText(manage).isEmpty())) --manage;
    check(manage >= 0, "the scopes have a menu");
    QString asked;
    QTimer::singleShot(0, [&] {
        auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
        check(menu && menu->actions().size() == 4, "the menu has each scope");
        if (!menu || menu->actions().size() != 4) return;
        auto *edit = menu->actions()[2]->menu()->actions().front(); // B's
        library.removeCustomScope("/@scope/a");
        QTimer::singleShot(0, [&] {
            if (auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget())) {
                asked = dialog->findChild<QLineEdit *>()->text();
                dialog->reject();
            }
        });
        menu->close();
        edit->trigger();
    });
    emit scopes->activated(manage);
    check(asked == QLatin1String("B"), "the scope edited is the one that was chosen");
}

void answerUnlink(QMessageBox::StandardButton answer)
{
    QTimer::singleShot(0, [answer] {
        auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
        check(box && box->button(answer), "unlinking asks for confirmation");
        if (box && box->button(answer)) box->button(answer)->click();
    });
}

} // namespace

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    QCoreApplication::setOrganizationName(QStringLiteral("pxs-qt-tests"));
    QCoreApplication::setApplicationName(QStringLiteral("presetview-test"));
    QSettings().remove(QStringLiteral("presets/compact"));

    Tree tree;
    Cell speed;
    speed.value = Value(0.25);
    auto p = makeParam(speed, "speed", Type::Float);
    tree.add("/generator/speed", std::move(p));

    pxs::presetview::PresetView view(tree);
    check(view.presets().empty(), "initially empty");

    // Capture current state of the tree
    view.captureCurrent(QStringLiteral("My Test Preset"));
    check(view.presets().size() == 1, "preset captured");
    check(view.presets()[0].name == "My Test Preset", "preset name set");
    check(view.presets()[0].values.find("/generator/speed") != view.presets()[0].values.end(), "value captured");

    // Change live value
    speed.value = Value(0.85);
    check(speed.value.number().value_or(0) == 0.85, "value modified live");

    // Recall preset
    bool recalled = view.recallPreset(0);
    check(recalled, "recall succeeded");
    check(speed.value.number().value_or(0) == 0.25, "value restored to 0.25 from preset");

    TimelineHost host;
    Cell duration{Value(0.5)}, level{Value(0.25)}, external{Value(0.75)};
    tree.add("/timelines/lighting/settings/duration", makeParam(duration, "Duration", Type::Float));
    tree.add("/timelines/lighting/tracks/opacity/level", makeParam(level, "Level", Type::Float));
    tree.add("/devices/millumin/opacity", makeParam(external, "Opacity", Type::Float));
    pxs::presetview::PresetView timelines(tree, nullptr, &host);
    auto *scope = timelines.findChild<QComboBox *>("presetScope");
    auto *update = timelines.findChild<QPushButton *>("updatePreset");
    auto *lock = timelines.inspector()->findChild<QPushButton *>("lockPreset");
    auto *lockAll = timelines.inspector()->findChild<QPushButton *>("lockAllPresets");
    auto *remove = timelines.inspector()->findChild<QPushButton *>("removePresetParameter");
    auto *details = timelines.inspector()->findChild<QTreeWidget *>();
    check(scope && update && lock && lockAll && remove && details && scope->count() == 5,
          "timeline scopes, empty preset and scope management are offered");
    if (scope && update && lock && lockAll && remove && details) {
        const std::string path = "/timelines/lighting/tracks/opacity/level";
        scope->setCurrentIndex(scope->findData("/timelines/lighting"));
        timelines.captureCurrent(QStringLiteral("Lighting"));
        check(timelines.presets().size() == 1 && timelines.presets().front().values.size() == 2, "timeline parameters only");
        if (!timelines.presets().empty()) {
            const auto id = timelines.presets().front().id;
            auto saved = timelines.presets().front();
            saved.delays[path] = 1;
            timelines.setPresets({saved});
            check(!timelines.isLocked(0) && !lock->isChecked(), "a preset is editable without asking for it");
            const auto rows = details->findItems("Level", Qt::MatchExactly | Qt::MatchRecursive);
            check(!rows.empty(), "parameter tree uses the short label");
            if (!rows.empty()) {
                details->setCurrentItem(rows.front());
                answerUnlink(QMessageBox::Cancel);
                remove->click();
                check(timelines.presets().front().scope == "/timelines/lighting"
                          && timelines.presets().front().values.count(path) == 1,
                      "cancel keeps the scope and parameter");
                answerUnlink(QMessageBox::Yes);
                remove->click();
            }
            check(timelines.presets().front().scope.empty() && timelines.presets().front().values.count(path) == 0
                      && timelines.presets().front().delays.count(path) == 0,
                  "removing a row unlinks the preset and clears the value and timing");
            duration.value = Value(0.8);
            level.value = Value(0.6);
            update->click();
            check(timelines.presets().front().id == id && timelines.presets().front().values.size() == 1,
                  "update keeps the preset identity and membership");
            duration.value = Value(0.4);
            check(timelines.recallPreset(0) && duration.value.number() == 0.8 && level.value.number() == 0.6,
                  "recall changes only the remaining row");

            // A locked preset can be recalled, not edited: neither its rows nor its update
            lock->click();
            check(timelines.isLocked(0) && lock->isChecked() && !timelines.allLocked(), "the lock button locks the preset");
            check(!update->isEnabled() && !remove->isEnabled(), "a locked preset cannot be updated or lose a row");
            duration.value = Value(0.1);
            update->click();
            check(timelines.presets().front().values.size() == 1, "update does nothing on a locked preset");
            check(timelines.recallPreset(0) && duration.value.number() == 0.8, "a locked preset is recalled all the same");
            lock->click();
            check(!timelines.isLocked(0) && update->isEnabled(), "unlocking gives the editing back");

            // All of them: whatever each preset says
            lockAll->click();
            check(timelines.allLocked() && timelines.isLocked(0) && !lock->isEnabled() && !update->isEnabled(), "lock all locks every preset");
            lockAll->click();
            check(!timelines.allLocked() && !timelines.isLocked(0), "and lets go of them");

            // The application keeps the locks with its presets
            timelines.setLocked(0, true);
            const auto ids = timelines.lockedIds();
            check(ids.size() == 1 && ids.front() == id, "the locked ids are the preset ids");
            timelines.setLockedIds({});
            check(!timelines.isLocked(0), "setLockedIds replaces them");
        }

        Cell mode{Value("loop")};
        auto modeParameter = makeParam(mode, "Mode", Type::Choice);
        modeParameter->choices({"loop", "once"});
        tree.add("/generator/mode", std::move(modeParameter));
        timelines.setDefaultFade(1.25);
        timelines.setCustomScopes({{"/@scope/performance", "Performance",
            {"/generator/mode", "/devices/millumin/opacity", "/missing"}}});
        scope->setCurrentIndex(scope->findData("/@scope/performance"));
        timelines.captureCurrent("Performance setup");
        const auto &preset = timelines.presets().back();
        check(preset.scope == "/@scope/performance" && preset.fade == 1.25
                  && preset.values.size() == 2 && preset.values.count("/generator/mode") == 1
                  && preset.values.count("/devices/millumin/opacity") == 1,
              "custom capture uses available paths across groups and the configured fade");
        const auto modes = details->findItems("Mode", Qt::MatchExactly | Qt::MatchRecursive);
        auto *modeWidgets = modes.empty() ? nullptr : details->itemWidget(modes.front(), 1);
        auto *modeEditor = modeWidgets ? modeWidgets->findChild<QComboBox *>() : nullptr;
        check(modeEditor && modeEditor->currentText() == "loop", "choice editor displays the captured choice");
        if (modeEditor) {
            modeEditor->setCurrentIndex(modeEditor->findData("once"));
            emit modeEditor->activated(modeEditor->currentIndex());
            check(preset.values.at("/generator/mode") == "[\"once\"]", "choice editor stores the selected value");
        }
        // A number: the widget of its type, in a row that already says its name, and what is typed is what is stored
        const auto opacities = details->findItems("Opacity", Qt::MatchExactly | Qt::MatchRecursive);
        auto *opacityWidgets = opacities.empty() ? nullptr : details->itemWidget(opacities.front(), 1);
        auto *opacityBox = opacityWidgets ? opacityWidgets->findChild<QDoubleSpinBox *>() : nullptr;
        check(opacityBox, "a number has a number field");
        if (opacityBox) {
            opacityBox->setValue(0.5);
            check(preset.values.at("/devices/millumin/opacity") == "[0.5]", "number editor stores the typed value");
            bool named = false;
            for (auto *label : opacityWidgets->findChildren<QLabel *>()) named = named || label->isVisibleTo(opacityWidgets);
            check(!named, "the row's name is not repeated in its value");
        }
        auto *summary = timelines.inspector()->findChild<QLabel *>("presetScopeSummary");
        check(summary && summary->text() == "Scope: Performance", "inspector shows the preset's custom scope");
        check(!scope->itemIcon(scope->currentIndex()).isNull(), "custom scopes have an icon");

        scope->setCurrentIndex(scope->findData(QStringLiteral("")));
        check(!scope->itemIcon(scope->currentIndex()).isNull(), "empty scope has an icon");
        timelines.captureCurrent("Built by hand");
        check(timelines.presets().back().isEmpty() && timelines.presets().back().scope.empty()
                  && summary && summary->text() == "Scope: None",
              "empty scope creates an unlinked preset and the inspector reflects it");

        const int editScopes = scope->count() - 1;
        check(scope->itemText(editScopes) == QStringLiteral("Edit scopes…")
                  && scope->itemText(editScopes - 1).isEmpty(), "scope management follows a separator");
        QTimer::singleShot(0, [&] {
            auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
            check(menu && !menu->actions().isEmpty(), "scope selector opens the management menu");
            if (!menu || menu->actions().isEmpty()) return;
            check(scope->currentText() == "Empty", "management preserves the capture selection");
            auto *create = menu->actions().front();
            menu->close();
            QTimer::singleShot(0, [&] {
                auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
                check(dialog != nullptr, "new scope opens the editor");
                if (!dialog) return;
                auto *parameters = dialog->findChild<QTreeWidget *>();
                auto *name = dialog->findChild<QLineEdit *>();
                auto *buttons = dialog->findChild<QDialogButtonBox *>();
                if (!parameters || !name || !buttons) {
                    check(false, "scope editor exposes its name and parameter tree");
                    dialog->reject();
                    return;
                }
                const auto branches = parameters->findItems("/timelines", Qt::MatchExactly | Qt::MatchRecursive, 1);
                const auto leaves = parameters->findItems("/timelines/lighting/tracks/opacity/level",
                                                           Qt::MatchExactly | Qt::MatchRecursive, 1);
                if (branches.isEmpty() || leaves.isEmpty()) {
                    check(false, "scope editor exposes groups and nested parameters");
                    dialog->reject();
                    return;
                }
                auto *branch = branches.front();
                auto *leaf = leaves.front();
                branch->setCheckState(0, Qt::Checked);
                check(leaf->checkState(0) == Qt::Checked, "checking a node selects nested parameters");
                leaf->setCheckState(0, Qt::Unchecked);
                check(branch->checkState(0) == Qt::PartiallyChecked, "a partial selection updates ancestors");
                branch->setCheckState(0, Qt::Unchecked);
                check(leaf->checkState(0) == Qt::Unchecked, "unchecking a node clears nested parameters");
                branch->setCheckState(0, Qt::Checked);
                name->setText("Timelines");
                buttons->button(QDialogButtonBox::Save)->click();
            });
            create->trigger();
        });
        scope->setCurrentIndex(editScopes);
        emit scope->activated(editScopes);
        check(timelines.customScopes().size() == 2 && timelines.customScopes().back().paths.size() == 2
                  && scope->currentText() == "Timelines", "saving a group scope stores its two parameters");

        Preset snapshot;
        snapshot.values["/effects/chain"] = R"(["{\"enabled\":true}"])";
        timelines.setPresets({snapshot});
        const auto chains = details->findItems("Chain", Qt::MatchExactly | Qt::MatchRecursive);
        auto *chain = chains.isEmpty() ? nullptr : chains.front();
        check(chain && chain->text(1) == "1 effect" && !details->itemWidget(chain, 1)
                  && details->itemWidget(chain, 2), "host-managed payloads show a label and keep editable timing");
        check(timelines.presets().front().values == snapshot.values, "display labels leave the stored payload intact");
    }

    // A color kept as its channels: one square on their group's row, the channels folded under it, what is put on it written to all
    {
        Tree colorTree;
        std::array<Cell, 3> cells{Cell{Value(1.0)}, Cell{Value(0.0)}, Cell{Value(0.0)}};
        for (int k = 0; k < 3; ++k) {
            const std::string name(1, "rgb"[k]);
            auto channel = makeParam(cells[size_t(k)], name, Type::Float);
            channel->range(0, 1).colorComponent(k);
            colorTree.add("/layer/tint/" + name, std::move(channel));
        }
        pxs::presetview::PresetView colorView(colorTree);
        colorView.captureCurrent("Colors");
        auto *colorDetails = colorView.inspector()->findChild<QTreeWidget *>();
        auto *compact = colorView.findChild<QPushButton *>("compactValues");
        check(compact && compact->isChecked(), "the values are compact unless chosen otherwise");
        const auto groups = colorDetails->findItems("Tint", Qt::MatchExactly | Qt::MatchRecursive);
        check(!groups.empty() && !groups.front()->isExpanded() && groups.front()->childCount() == 3, "a color's channels are folded");
        auto *chip = groups.empty() ? nullptr : qobject_cast<ColorChip *>(colorDetails->itemWidget(groups.front(), 1));
        check(chip && chip->color() == QColor(255, 0, 0), "its group's row shows the color");
        if (chip) {
            int changes = 0;
            QObject::connect(&colorView, &pxs::presetview::PresetView::presetsChanged, [&] { ++changes; });
            QGuiApplication::clipboard()->setText(QStringLiteral("#0000FF"));
            check(chip->paste() && changes == 1, "a paste is one change");
            const auto &values = colorView.presets().front().values;
            check(values.at("/layer/tint/r") == "[0]" && values.at("/layer/tint/b") == "[1]", "all the channels are written");
            auto *red = colorDetails->itemWidget(groups.front()->child(2), 1); // sorted: b, g, r
            auto *field = red ? red->findChild<QDoubleSpinBox *>() : nullptr;
            check(field && field->value() == 0.0, "the channels' rows follow the square");
            if (field) {
                field->setValue(1.0);
                check(chip->color() == QColor(255, 0, 255), "and the square follows them");
            }
        }
        if (compact) compact->click();
        const auto full = colorDetails->findItems("Tint", Qt::MatchExactly | Qt::MatchRecursive);
        check(!full.empty() && !colorDetails->itemWidget(full.front(), 1), "not compact: the channels are rows of their own");
        if (compact) compact->click();
    }

    // On the application's library: what the application stores is listed after refresh(), and what the view does is the application's
    {
        pxs::core::tree::Tree libraryTree;
        Cell cell;
        cell.value = pxs::core::Value(0.5);
        auto levelParam = makeParam(cell, "Level", Type::Float);
        levelParam->range(0, 1);
        libraryTree.add("/level", std::move(levelParam));
        pxs::core::tree::PresetLibrary library;
        library.capture(libraryTree, "/", "From the app");
        pxs::presetview::PresetView libraryView(libraryTree, library);
        check(libraryView.presets().size() == 1 && libraryView.currentPresetIndex() == 0, "a view on a library lists what it holds");
        library.capture(libraryTree, "/", "Stored later");
        libraryView.refresh();
        auto *list = libraryView.findChild<QListWidget *>();
        check(list && list->count() == 2, "refresh() lists what the application stored since");
        libraryView.captureCurrent("From the view");
        check(library.size() == 3 && library.presets().back().name == "From the view", "the view's capture is in the application's library");
        libraryView.setLocked(0, true);
        check(library.isLocked(0), "and so is a lock");
        libraryView.selectPreset(2);
        library.remove(1);
        libraryView.refresh();
        check(library.size() == 2 && libraryView.currentPresetIndex() == 1, "the preset chosen stays so when one before it goes");
        library.remove(1);
        libraryView.refresh();
        check(library.size() == 1 && libraryView.currentPresetIndex() == 0, "the last one gone, the one before it is chosen");
    }

    editorsOutliveNothing();
    asksAboutOnePreset();
    goneUnderItsQuestion();
    editsTheScopeOfItsMenu();

    if (failures) std::fprintf(stderr, "presetview: %d failure(s)\n", failures);
    else std::puts("presetview: ok");
    return failures ? 1 : 0;
}
