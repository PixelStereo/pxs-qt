#include <pxs/AnimationBinder.h>
#include <pxs/EffectsView.h>

#include <QLabel>
#include <QMenu>
#include <QtTest/QTest>

namespace {

namespace anim = pxs::core::animation;
namespace tree = pxs::core::tree;

struct Fixture {
    tree::Tree tree;
    double level = 0.5, hidden = 1, edge = 0;
    Fixture()
    {
        add("/level", level, true);
        add("/hidden", hidden, false);
        add("/edge", edge, true);
    }
    void add(const std::string &path, double &cell, bool animatable)
    {
        auto p = std::make_unique<tree::Parameter>(path.substr(1), path.substr(1), tree::ParamInfo::Type::Float);
        p->range(0, 1).animatable(animatable).bind([&cell] { return pxs::core::Value(cell); },
                                                      [&cell](const pxs::core::Value &v) { cell = v.number().value_or(0); });
        tree.add(path, std::move(p));
    }
};

class Recorder : public pxs::EffectsHost {
public:
    bool effectsEnabled() const override { return true; }
    void setEffectsEnabled(bool) override {}
    int effectCount() const override { return 1; }
    pxs::EffectEditor effect(int) const override
    {
        pxs::EffectEditor editor;
        editor.id = editor.name = QStringLiteral("Filter");
        editor.enabled = true;
        pxs::EffectField wet{QStringLiteral("Wet"), {}, 0., 1., 0.5, 0.01};
        wet.path = QStringLiteral("/level");
        pxs::EffectField plain{QStringLiteral("Plain"), {}, 0., 1., 0.5, 0.01};
        editor.fields = {wet, plain};
        return editor;
    }
    std::vector<std::pair<QString, QString>> effectCatalog() const override { return {}; }
    bool addEffect(const QString &) override { return false; }
    void removeEffect(int) override {}
    void moveEffect(int, int) override {}
    void setEffectEnabled(int, bool) override {}
    void setEffectValue(int, int, double) override {}
};

class Spy : public pxs::FieldBinder {
public:
    QStringList addresses;
    void attach(QWidget *, QWidget *, const QString &address) override { addresses << address; }
};

class AnimViewTest : public QObject {
    Q_OBJECT
private slots:
    void aWaveAroundTheValue()
    {
        const auto middle = pxs::AnimationBinder::make({0, 1, 0.25}, int(pxs::core::timeline::Wave::Sine));
        const auto &t = middle.tracks.at(0);
        QVERIFY(t.oscillating);
        QCOMPARE(t.oscillator.center, 0.25);
        QCOMPARE(t.oscillator.amplitude, 0.25); // as far as the range allows each way
        QVERIFY(middle.state == pxs::core::timeline::State::Playing);
        const auto edge = pxs::AnimationBinder::make({0, 1, 0}, 0);
        QCOMPARE(edge.tracks.at(0).oscillator.center, 0.5); // at a bound: the whole range
        QCOMPARE(edge.tracks.at(0).oscillator.amplitude, 0.5);
        const auto keys = pxs::AnimationBinder::make({0, 1, 0.25}, -1);
        QCOMPARE(keys.tracks.at(0).keys.size(), size_t(3));
        QVERIFY(keys.tracks.at(0).keys.front().isCurrentValue);
        QCOMPARE(keys.tracks.at(0).keys.back().v, 0.25); // it comes back
    }

    void animatesAndRemoves()
    {
        Fixture fixture;
        anim::Registry registry;
        pxs::AnimationBinder binder(registry, fixture.tree);
        QLabel label(QStringLiteral("Level")), field;
        binder.attach(&label, &field, QStringLiteral("/level"));
        QCOMPARE(label.text(), QStringLiteral("Level"));
        int told = 0;
        std::optional<anim::Animation> before, after;
        binder.setChanged([&](const QString &, const std::optional<anim::Animation> &b, const std::optional<anim::Animation> &a, const QString &) {
            ++told;
            before = b;
            after = a;
        });
        QVERIFY(binder.animate(QStringLiteral("/level"), 0));
        QVERIFY(registry.find("/level"));
        QCOMPARE(label.text(), QStringLiteral("∿ Level"));
        QCOMPARE(told, 1);
        QVERIFY(!before && after);
        QVERIFY(!binder.animate(QStringLiteral("/hidden"), 0)); // not declared animatable
        QVERIFY(binder.setOn(QStringLiteral("/level"), false));
        QVERIFY(registry.find("/level")->state == pxs::core::timeline::State::Paused);
        QVERIFY(binder.rewind(QStringLiteral("/level")));
        QVERIFY(binder.remove(QStringLiteral("/level")));
        QVERIFY(!registry.find("/level"));
        QCOMPARE(label.text(), QStringLiteral("Level"));
        QCOMPARE(told, 4);
        QVERIFY(before && !after);
        QVERIFY(!binder.remove(QStringLiteral("/level")));
    }

    void theMenuOffersWhatApplies()
    {
        Fixture fixture;
        anim::Registry registry;
        pxs::AnimationBinder binder(registry, fixture.tree);
        QMenu plain, animated, hidden;
        binder.fillMenu(&plain, QStringLiteral("/level"));
        QCOMPARE(plain.actions().size(), 1);
        QCOMPARE(plain.actions().first()->text(), QStringLiteral("Animate"));
        QCOMPARE(plain.actions().first()->menu()->actions().size(), 8); // six waves, a separator, keys
        binder.fillMenu(&hidden, QStringLiteral("/hidden"));
        QVERIFY(hidden.isEmpty());
        binder.animate(QStringLiteral("/level"), -1);
        binder.fillMenu(&animated, QStringLiteral("/level"));
        QStringList texts;
        for (auto *action : animated.actions()) texts << action->text();
        QCOMPARE(texts, (QStringList{QStringLiteral("Pause animation"), QStringLiteral("Rewind animation"), QStringLiteral("Remove animation")}));
    }

    void anEffectsViewHandsOverItsAddresses()
    {
        Recorder host;
        Spy spy;
        pxs::EffectsView view(host);
        view.setFieldBinder(&spy);
        view.refresh();
        view.refresh(0);
        QCOMPARE(spy.addresses, QStringList{QStringLiteral("/level")}); // the field with no address is not handed over
        pxs::EffectsView without(host);
        without.refresh(); // no binder: nothing asked
    }
};

}

QTEST_MAIN(AnimViewTest)
#include "animview_test.moc"
