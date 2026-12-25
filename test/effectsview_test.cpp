#include <pxs/EffectsView.h>
#include <pxs/ChainCards.h>
#include <SliderField.h>

#include <QApplication>
#include <QClipboard>
#include <QContextMenuEvent>
#include <QDoubleSpinBox>
#include <QGuiApplication>
#include <QJsonObject>
#include <QListWidget>
#include <QLabel>
#include <QLayout>
#include <QMenu>
#include <QProgressBar>
#include <QStringList>
#include <QTimer>
#include <QToolButton>
#include <QtTest/QTest>

using namespace pxs;

namespace {

class TestHost : public pxs::EffectsHost {
public:
    QStringList names{"First", "Second", "Third"};
    std::vector<pxs::EffectField> fields{{QStringLiteral("Wet"), QStringLiteral(" %"), 0., 100., 50., 1.}};
    bool effectsEnabled() const override { return true; }
    void setEffectsEnabled(bool) override {}
    int effectCount() const override { return int(names.size()); }
    pxs::EffectEditor effect(int row) const override
    {
        pxs::EffectEditor editor;
        editor.id = editor.name = names.at(row);
        editor.enabled = true;
        editor.fields = fields;
        editor.takeOutputPeak = [peak = editor.id == "Third" ? 0.5f : 0.25f] { return peak; };
        return editor;
    }
    std::vector<std::pair<QString, QString>> effectCatalog() const override { return {}; }
    bool addEffect(const QString &) override { return false; }
    void removeEffect(int row) override { names.removeAt(row); }
    void moveEffect(int row, int target) override { names.move(row, target); }
    void setEffectEnabled(int, bool) override {}
    void setEffectValue(int, int, double) override {}
    QJsonArray exportEffects(const std::vector<int> &rows) const override
    {
        QJsonArray out;
        for (int row : rows) out.append(QJsonObject{{"kind", names.at(row)}});
        return out;
    }
    bool importEffects(const QJsonArray &entries, int at) override
    {
        for (const auto &entry : entries) names.insert(at++, entry.toObject().value("kind").toString() + "*");
        return true;
    }
};

template <typename Widget>
Widget *named(QWidget *card, const QString &name)
{
    for (auto *widget : card->findChildren<Widget *>())
        if (widget->accessibleName() == name) return widget;
    return nullptr;
}

class EffectsViewTest : public QObject {
    Q_OBJECT
private slots:
    void selectCopyPaste()
    {
        TestHost host;
        pxs::EffectsView view(host);
        view.resize(640, 420);
        view.show();
        auto *list = view.findChild<QListWidget *>();
        const auto click = [&](int row, Qt::KeyboardModifiers mods = Qt::NoModifier) {
            QTest::mouseClick(list->itemWidget(list->item(row)), Qt::LeftButton, mods, QPoint(3, 3));
        };
        click(0);
        click(1, Qt::ControlModifier);
        QCOMPARE(view.selection(), (std::vector<int>{0, 1}));
        view.copySelection();
        QVERIFY(view.clipboardHasEffects());
        view.pasteFromClipboard(); // after the last selected one
        QCOMPARE(host.names, (QStringList{"First", "Second", "First*", "Second*", "Third"}));
        QCOMPARE(view.selection(), (std::vector<int>{2, 3}));
        view.cutSelection();
        QCOMPARE(host.names, (QStringList{"First", "Second", "Third"}));
        view.clearSelection();
        view.pasteFromClipboard(); // at the end
        QCOMPARE(host.names.size(), 5);
        QGuiApplication::clipboard()->setText("not effects");
        QVERIFY(!view.clipboardHasEffects());
    }
    void goneUnderItsMenu() // the effects change while the menu is open: nothing is selected any more
    {
        TestHost host;
        pxs::EffectsView view(host);
        view.resize(640, 420);
        view.show();
        view.selectAll();
        QTimer::singleShot(0, &view, [&] {
            auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
            QVERIFY(menu);
            host.names = {};
            view.refresh();
            menu->findChild<QAction *>(QStringLiteral("effectDuplicate"))->trigger();
            menu->close();
        });
        QContextMenuEvent event(QContextMenuEvent::Mouse, QPoint(10, 10), view.mapToGlobal(QPoint(10, 10)));
        QApplication::sendEvent(&view, &event);
        QVERIFY(host.names.isEmpty() && view.selection().empty());
    }
    void alignSliderTracks()
    {
        TestHost host;
        host.names = QStringList{QStringLiteral("First")};
        host.fields.push_back({QStringLiteral("Cutoff"), QStringLiteral(" Hz"), 20., 20000., 2000., 1.,
                               pxs::core::tree::DisplayScale::Logarithmic});
        host.fields.push_back({QStringLiteral("Filter resonance"), {}, 0.1, 10., 0.707, 0.001});
        pxs::EffectsView view(host);
        view.resize(640, 420);
        view.show();
        auto *list = view.findChild<QListWidget *>();
        QVERIFY(list);
        auto *card = dynamic_cast<pxs::ChainCard *>(list->itemWidget(list->item(0)));
        QVERIFY(card);
        card->setExpanded(true);
        // Give the card a deterministic width even on headless Qt platform plugins.
        card->resize(560, card->chainHeight());
        card->layout()->activate();

        const auto fields = card->findChildren<SliderField *>();
        QCOMPARE(fields.size(), 3);
        const auto *firstReadout = fields.front()->findChild<QDoubleSpinBox *>();
        QVERIFY(firstReadout);
        QVERIFY(firstReadout->x() > 0);
        for (auto *field : fields) {
            const auto *readout = field->findChild<QDoubleSpinBox *>();
            QVERIFY(readout);
            QCOMPARE(field->parentWidget(), fields.front()->parentWidget());
            QCOMPARE(field->x(), fields.front()->x());
            QCOMPARE(readout->x(), firstReadout->x());
            QCOMPARE(readout->width(), firstReadout->width());
        }
    }

    void reorderAndFold()
    {
        TestHost host;
        pxs::EffectsView view(host);
        view.resize(340, 480);
        view.show();
        auto *list = view.findChild<QListWidget *>();
        QVERIFY(list);
        auto card = [list](int row) { return list->itemWidget(list->item(row)); };
        auto field = [card](int row) { return card(row)->findChild<SliderField *>(); };
        auto *fold = named<QToolButton>(card(2), "Show or hide Third settings");
        QVERIFY(fold && field(2));
        QVERIFY(!field(2)->isVisible());
        QTest::mouseClick(fold, Qt::LeftButton);
        QVERIFY(field(2)->isVisible());
        QVERIFY(!field(0)->isVisible());

        for (int row = 2; row > 0; --row) {
            auto *target = card(row);
            QVERIFY(target);
            target->setFocus();
            QTest::keyClick(target, Qt::Key_Up);
            QTRY_COMPARE(host.names.at(row - 1), QStringLiteral("Third"));
        }
        QCOMPARE(host.names, (QStringList{"Third", "First", "Second"}));
        QTRY_VERIFY(field(0)->isVisible());
        QVERIFY(!field(1)->isVisible());
        auto *peak = named<QProgressBar>(card(0), "Third output level");
        auto *foldedPeak = named<QProgressBar>(card(1), "First output level");
        QVERIFY(peak && foldedPeak);
        QTRY_VERIFY(foldedPeak->isVisible() && foldedPeak->value() > 0);
        QVERIFY(peak->value() > foldedPeak->value());
    }
};

}

QTEST_MAIN(EffectsViewTest)
#include "effectsview_test.moc"
