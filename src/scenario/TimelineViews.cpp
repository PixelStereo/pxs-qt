// The list of the timelines and the editor of the selected one.
#include "ViewKit.h"
#include <pxs/DocumentEdit.h>
#include <pxs/Popup.h>
#include <pxs/FlowLayout.h>
#include <pxs/TimelineEditor.h>

namespace pxs::scenario {
namespace tl = core::timeline;
namespace anim = core::animation;

namespace {

class SelectTrackTarget final : public timelineview::TrackRow
{
public:
    SelectTrackTarget(timelineview::AnimEditor *editor, int index, Scenario &show)
        : TrackRow(editor, index), m_show(show) {}

    void fill() override
    {
        TrackRow::fill();
        if (m_target) m_target->setText(label(m_show, {track().holder, QString::fromStdString(track().path)}));
    }

protected:
    void buildHeader(QGridLayout *layout) override
    {
        m_target = addressPicker(m_show, {track().holder, QString::fromStdString(track().path)}, false, this,
            [this](const Address &address) {
                track().holder = address.device;
                track().path = address.path.toStdString();
                changed(true);
            }, false, track().isEvents());
        layout->addWidget(m_target, layout->rowCount(), 0, 1, std::max(1, layout->columnCount()));
    }

private:
    Scenario &m_show;
    QPushButton *m_target = nullptr;
};

class TimelineEditor final : public timelineview::AnimEditor
{
public:
    void rename(const anim::Animation &timeline, const QString &name)
    {
        auto edited = timeline;
        edited.name = name.toStdString();
        store(timeline, edited, tr("Rename timeline"), {});
    }

    TimelineEditor(Scenario &show, QUndoStack *undo, QWidget *parent)
        : AnimEditor(&show, undo, Layout::Side, true, parent), m_show(show)
    {
        auto *add = new QPushButton(tr("+ Track"), this);
        timelineTransportLayout()->addWidget(add);
        connect(add, &QPushButton::clicked, this, [this] {
            if (!m_show.animation(m_show.currentTimeline())) return;
            anim::Track track;
            track.name = tr("Track %1").arg(m_edit.tracks.size() + 1).toStdString();
            track.keys = {{}, {m_edit.duration, 1}};
            m_edit.tracks.push_back(track);
            if (const QString why = Scenario::tooLong(m_edit); !why.isEmpty()) {
                m_edit.tracks.pop_back();
                tell(this, tr("Add track"), why, QMessageBox::Information);
                return;
            }
            commit(tr("Add track"));
            rebuildRows();
            selectTrack(int(m_edit.tracks.size()) - 1);
        });
        addOverlayControls();
        connect(&show, &Scenario::selectionChanged, this, [this] { forgetView(); reload(); });
        connect(&show, &Scenario::changed, this, [this] { if (!isCommitting()) reload(); });
        connect(&show, &Scenario::frame, this, &TimelineEditor::poll);
        connect(&show.context().devices, &devices::Devices::changed, this, [this] { forgetParams(); reload(); });
        reload();
    }

protected:
    bool fetch(anim::Animation *a) const override
    {
        const auto *selected = m_show.animation(m_show.currentTimeline());
        if (!selected) return false;
        *a = *selected;
        return true;
    }

    bool fetchPlayback(timeline::AnimationPlayback *playback) const override
    {
        const auto *a = m_show.animation(m_show.currentTimeline());
        if (!a) return false;
        *playback = {a->id, QString::fromStdString(a->name), a->state, a->loop, a->position(),
                     a->duration, a->clock, a->played(), a->speed, a->length(), a->backwardsAt(a->clock),
                     int(a->tracks.size()), a->pass(), {}, {}, {}};
        for (const auto &track : a->tracks) {
            playback->captured.push_back(track.captured);
            playback->capturedRgb.push_back(track.capturedRgb);
            playback->capturedXy.push_back(track.isPoint()
                ? std::array<double, 2>{track.axes[0].captured, track.axes[1].captured}
                : std::array<double, 2>{NAN, NAN});
        }
        return true;
    }

    void store(const anim::Animation &before, const anim::Animation &after, const QString &text,
               const QString &mergeKey) override
    {
        class Edit final : public sequenceview::DocumentEdit<anim::Animation> {
        public:
            Edit(Scenario &show, const anim::Animation &before, const anim::Animation &after, const QString &text, const QString &merge)
                : DocumentEdit(show.sequencer(), before, after, [&show](const anim::Animation &a) { show.setAnimation(a.id, a); }, text), key(merge) {}
            int id() const override { return key.isEmpty() ? -1 : 0x514c; }
            bool mergeWith(const QUndoCommand *command) override
            {
                const auto *edit = dynamic_cast<const Edit *>(command);
                if (!edit || !sameDocument(*edit) || edit->after().id != after().id || edit->key != key) return false;
                setAfter(edit->after());
                return true;
            }
        private:
            QString key;
        };
        if (!Scenario::tooLong(after).isEmpty()) {
            m_show.setAnimation(after.id, after); // refused, and said
            QMetaObject::invokeMethod(this, [this] { reload(); }, Qt::QueuedConnection); // what is drawn is what is kept
            return;
        }
        if (m_undo) m_undo->push(new Edit(m_show, before, after, text, mergeKey));
        else m_show.setAnimation(after.id, after);
    }

    void control(tl::Action action, double value) override { m_show.transport(m_show.currentTimeline(), action, value); }
    timelineview::TrackRow *makeRow(int index) override { return new SelectTrackTarget(this, index, m_show); }

private:
    Scenario &m_show;
};

} // namespace

void Scenario::confirmRemoveTimeline(QWidget *parent, quint64 id, QUndoStack *undo)
{
    const auto *selected = animation(id);
    if (!selected) return;
    if (ask(parent, tr("Delete timeline"),
            tr("Delete “%1” and clear its references in rules, presets, tracks and cues? This clears the undo history.")
                .arg(QString::fromStdString(selected->name)), QMessageBox::Yes | QMessageBox::Cancel,
            QMessageBox::Cancel) != QMessageBox::Yes) return;
    if (undo) undo->clear();
    removeTimeline(id);
}

QWidget *Scenario::timelineList(QUndoStack *undo, QWidget *parent)
{
    auto *panel = new QWidget(parent);
    auto *layout = column(panel);
    auto *filter = new QLineEdit(panel);
    filter->setPlaceholderText(tr("Find a timeline"));
    filter->setClearButtonEnabled(true);
    layout->addWidget(filter);
    auto *list = new QListWidget(panel);
    list->setObjectName("timelineBrowser");
    list->setTextElideMode(Qt::ElideRight);
    layout->addWidget(list, 1);
    auto *remove = new QPushButton(tr("Delete timeline"), panel);
    layout->addWidget(remove);
    const auto select = [=, this] {
        const QSignalBlocker blocker(list);
        int current = -1;
        for (int i = 0; i < list->count(); ++i) {
            auto *item = list->item(i);
            item->setHidden(!item->text().contains(filter->text().trimmed(), Qt::CaseInsensitive));
            if (!item->isHidden() && item->data(Qt::UserRole).toULongLong() == currentTimeline()) current = i;
        }
        list->setCurrentRow(current);
        remove->setEnabled(current >= 0);
    };
    const auto refresh = [=, this] {
        const QSignalBlocker blocker(list);
        int row = 0;
        for (const auto &[id, name] : timelines()) {
            auto *item = list->item(row++);
            if (!item) item = new QListWidgetItem(list);
            item->setText(name);
            item->setToolTip(name);
            item->setData(Qt::UserRole, QVariant::fromValue<qulonglong>(id));
        }
        while (list->count() > row) delete list->takeItem(row);
        select();
    };
    connect(this, &Scenario::changed, panel, refresh);
    connect(this, &Scenario::selectionChanged, panel, select);
    connect(filter, &QLineEdit::textChanged, panel, select);
    connect(list, &QListWidget::currentRowChanged, panel, [this, list] {
        if (const auto *item = list->currentItem()) setCurrentTimeline(item->data(Qt::UserRole).toULongLong());
    });
    connect(list, &QListWidget::itemActivated, panel, [this] { emit timelineEditorRequested(); });
    connect(remove, &QPushButton::clicked, panel, [=, this] { confirmRemoveTimeline(panel, currentTimeline(), undo); });
    refresh();
    return panel;
}

QWidget *Scenario::timelineEditor(QUndoStack *undo, QWidget *parent)
{
    auto *panel = new QWidget(parent);
    auto *layout = column(panel);
    auto *toolbar = new QHBoxLayout;
    auto *selector = new QComboBox(panel);
    selector->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    auto *add = new QPushButton(tr("+ Timeline"), panel);
    auto *rename = new QPushButton(tr("Rename"), panel);
    auto *remove = new QPushButton(tr("Delete"), panel);
    auto *inspector = new QCheckBox(tr("Track inspector"), panel);
    toolbar->addWidget(selector, 1);
    toolbar->addWidget(add);
    toolbar->addWidget(rename);
    toolbar->addWidget(remove);
    toolbar->addWidget(inspector);
    layout->addLayout(toolbar);
    auto *split = new QSplitter(Qt::Horizontal, panel);
    auto *editor = new TimelineEditor(*this, undo, split);
    auto *filters = editor->filterPanel();
    split->addWidget(editor);
    split->addWidget(filters);
    split->setStretchFactor(0, 1);
    filters->hide();
    connect(inspector, &QCheckBox::toggled, filters, &QWidget::setVisible);
    layout->addWidget(split, 1);

    const auto update = [this, selector, rename, remove] {
        const QSignalBlocker blocker(selector);
        selector->clear();
        for (const auto &[id, name] : timelines()) selector->addItem(name, QVariant::fromValue<qulonglong>(id));
        selector->setCurrentIndex(selector->findData(QVariant::fromValue<qulonglong>(currentTimeline())));
        rename->setEnabled(currentTimeline() != 0);
        remove->setEnabled(currentTimeline() != 0);
    };
    connect(this, &Scenario::changed, panel, update);
    connect(this, &Scenario::selectionChanged, panel, update);
    connect(selector, &QComboBox::currentIndexChanged, panel,
            [this, selector] { setCurrentTimeline(selector->currentData().toULongLong()); });
    connect(add, &QPushButton::clicked, panel, [this, panel] {
        const auto name = QInputDialog::getText(panel, tr("New timeline"), tr("Name")).trimmed();
        if (!name.isEmpty()) addTimeline(name);
    });
    connect(rename, &QPushButton::clicked, panel, [this, panel, editor] {
        const auto *current = animation(currentTimeline());
        if (!current) return;
        const auto id = current->id;
        const auto name = QInputDialog::getText(panel, tr("Rename timeline"), tr("Name"), QLineEdit::Normal,
                                               QString::fromStdString(current->name)).trimmed();
        current = animation(id); // it may have been edited, or removed, while the dialog was open
        if (name.isEmpty() || !current) return;
        editor->rename(*current, name);
    });
    connect(remove, &QPushButton::clicked, panel, [this, panel, undo] {
        confirmRemoveTimeline(panel, currentTimeline(), undo);
    });
    update();
    return panel;
}

} // namespace pxs::scenario
