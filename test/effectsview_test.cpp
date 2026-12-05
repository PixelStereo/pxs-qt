#include <pxs/EffectsView.h>
#include <pxs/ChainCards.h>
#include <SliderField.h>

#include <QLabel>
#include <QProgressBar>
#include <QStringList>
#include <QToolButton>
#include <QtTest/QTest>

namespace {

class TestHost : public pxs::EffectsHost {
public:
    QStringList names{"First", "Second", "Third"};
    bool effectsEnabled() const override { return true; }
    void setEffectsEnabled(bool) override {}
    int effectCount() const override { return int(names.size()); }
    pxs::EffectEditor effect(int row) const override
    {
        pxs::EffectEditor editor;
        editor.id = editor.name = names.at(row);
        editor.enabled = true;
        editor.fields.push_back({QStringLiteral("Wet"), {}, 0., 1., 0.5, 0.1});
        editor.takeOutputPeak = [peak = editor.id == "Third" ? 0.5f : 0.25f] { return peak; };
        return editor;
    }
    std::vector<std::pair<QString, QString>> effectCatalog() const override { return {}; }
    bool addEffect(const QString &) override { return false; }
    void removeEffect(int row) override { names.removeAt(row); }
    void moveEffect(int row, int target) override { names.move(row, target); }
    void setEffectEnabled(int, bool) override {}
    void setEffectValue(int, int, double) override {}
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
            auto *grip = card(row)->findChild<QLabel *>("chainGrip");
            QVERIFY(grip);
            QTest::keyClick(grip, Qt::Key_Up);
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
