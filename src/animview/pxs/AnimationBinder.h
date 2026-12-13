#pragma once

#include <pxs/FieldBinder.h>
#include <pxs/core/animation/animation.h>
#include <pxs/core/animation/registry.h>
#include <pxs/core/tree/model.h>

#include <QObject>
#include <QPointer>
#include <QString>

#include <functional>
#include <optional>
#include <vector>

class QLabel;
class QMenu;

namespace pxs {

// Any number an application shows can be animated, and none has to be: a right-click on a field handed to this binder offers Animate (a wave:
// sine, triangle, saw, square, random, smooth random; or keys), and, once animated, On / Off, Rewind and Remove. The animations are
// pxs-core's (animation::Registry), one per address, stepped by the application with its clock; its presets carry them. A label of an
// animated number shows a ∿.
//
// An application that has an undo is told each change, with the animation before and after, and puts it on its stack; without one, the
// changes are made at once.
class AnimationBinder : public QObject, public FieldBinder {
public:
    struct Range {
        double minimum = 0, maximum = 1, value = 0; // what the number may be, and is now
    };
    using RangeOf = std::function<std::optional<Range>(const QString &address)>; // none: it cannot be animated
    using Changed = std::function<void(const QString &address, const std::optional<core::animation::Animation> &before,
                                       const std::optional<core::animation::Animation> &after, const QString &text)>;

    AnimationBinder(core::animation::Registry &registry, RangeOf rangeOf, QObject *parent = nullptr);
    // The numbers of a tree: those its parameters declare animatable, within their range
    AnimationBinder(core::animation::Registry &registry, core::tree::Tree &tree, QObject *parent = nullptr);

    void attach(QWidget *label, QWidget *field, const QString &address) override;
    // The marks again (the animations changed from elsewhere: a preset recalled, a project opened)
    void refresh();
    void setChanged(Changed changed) { m_changed = std::move(changed); }

    // What the menu does; also for an application's own buttons. `wave`: a core::timeline::Wave, or -1 for keys
    bool animate(const QString &address, int wave);
    bool setOn(const QString &address, bool on);
    bool rewind(const QString &address);
    bool remove(const QString &address);
    void fillMenu(QMenu *menu, const QString &address);

    // A new animation of a number: a wave around its value (as far as its range allows each way), or keys that leave from it and come back
    static core::animation::Animation make(const Range &range, int wave);

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    struct Entry {
        QPointer<QWidget> label, field;
        QString address, text;
    };
    void commit(const QString &address, const std::optional<core::animation::Animation> &before,
                const std::optional<core::animation::Animation> &after, const QString &text);
    core::animation::Registry &m_registry;
    RangeOf m_rangeOf;
    Changed m_changed;
    std::vector<Entry> m_entries;
};

}
