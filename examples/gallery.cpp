// Every shared widget, on the pages of pxs-core's gallery, hosted by Qt: mouse, touch, keyboard, menus, text entry and color picker.
// The last page has the fields that are Qt's own.
//   pxs_example_gallery [--page n] [--light] [--png file]     with a file: one page as an image, no window
#include "gallery.h"

#include <pxs/SurfaceWidget.h>
#include <pxs/Theme.h>
#include <pxs/UiPainter.h>
#include <pxs/ValueFields.h>

#include <ColorPicker.h>
#include <Fields.h>

#include <QApplication>
#include <QCheckBox>
#include <QCommandLineParser>
#include <QElapsedTimer>
#include <QFormLayout>
#include <QLabel>
#include <QPainter>
#include <QTabWidget>
#include <QTimer>
#include <QVBoxLayout>

using namespace pxs;

// A page of the gallery: its panels, and its controls above them
class PageWidget : public coreui::SurfaceWidget
{
public:
    explicit PageWidget(Page page) : m_panels(std::move(page.panels)), m_source(std::move(page.source))
    {
        setFixedSize(kWidth, kHeight);
        for (auto &control : page.controls) {
            m_controls.push_back(control.get());
            add(std::move(control));
        }
        page.controls.clear();
    }
    void setReadOnly(bool on)
    {
        for (ui::Control *c : m_controls) c->readOnly = on;
        update();
    }
    void setLight(bool on)
    {
        m_light = on;
        setTheme(on ? std::optional(ui::porcelain()) : std::nullopt); // else the application's
    }
    void advance(double seconds, bool live)
    {
        if (!m_source) return;
        m_source(seconds, live);
        update();
    }

protected:
    void paintEvent(QPaintEvent *e) override
    {
        const ui::Theme theme = m_light ? ui::porcelain() : coreui::themeFrom(pxs::current());
        ui::DrawList list;
        list.fillRect({0, 0, double(width()), double(height())}, 0, theme.window);
        for (const auto &[r, title] : m_panels) {
            list.fillRect(r, theme.radius + 4, theme.base);
            list.strokeRect(r.inset(0.5), theme.radius + 4, 1, theme.light.mix(theme.midlight, 0.5).alpha(0.7));
            list.text({r.x + 16, r.y + 8, r.w - 32, 16}, title, theme.caption, theme.muted, ui::Align::Left, ui::Weight::Bold);
        }
        {
            QPainter painter(this);
            coreui::paint(painter, list);
        }
        SurfaceWidget::paintEvent(e);
    }

private:
    std::vector<std::pair<ui::Rect, std::string>> m_panels;
    std::function<void(double, bool)> m_source;
    std::vector<ui::Control *> m_controls; // the surface's
    bool m_light = false;
};

static QWidget *fields()
{
    auto *page = new QWidget;
    page->setFixedSize(kWidth, kHeight);
    auto *form = new QFormLayout(page);
    auto *number = new SliderField;
    number->setRange(0, 100);
    number->setSuffix(QStringLiteral(" %"));
    number->setValue(60);
    form->addRow(QStringLiteral("SliderField"), number);
    auto *range = new RangeField;
    range->setRange(0, 255);
    range->setDecimals(0);
    range->setValues(40, 200);
    form->addRow(QStringLiteral("RangeField"), range);
    auto *color = new ColorChip(true);
    color->setColor(pxs::current().link);
    form->addRow(QStringLiteral("ColorChip"), color);
    auto *text = new widgets::TextField;
    text->setValue(QStringLiteral("A text, on as many lines as it has"));
    form->addRow(QStringLiteral("TextField"), text);
    form->addRow(QStringLiteral("TimeTagField"), new widgets::TimeTagField);
    form->addRow(QStringLiteral("ColorPicker"), new ColorPicker(true));
    return page;
}

int main(int argc, char **argv)
{
    QApplication qt(argc, argv);
    QCommandLineParser options;
    options.addHelpOption();
    options.addOptions({{QStringLiteral("page"), QStringLiteral("The page shown first, from 1."), QStringLiteral("n"), QStringLiteral("1")},
                        {QStringLiteral("light"), QStringLiteral("The pages in the light theme.")},
                        {QStringLiteral("png"), QStringLiteral("Writes the page to an image, without a window."), QStringLiteral("file")}});
    options.process(qt);
    pxs::apply(qt, pxs::graphite());

    QWidget window;
    window.setWindowTitle(QStringLiteral("pxs widgets"));
    auto *column = new QVBoxLayout(&window);
    auto *tabs = new QTabWidget;
    column->addWidget(tabs);
    std::vector<PageWidget *> pages;
    for (Page &page : makePages()) {
        const QString title = QString::fromStdString(page.title);
        pages.push_back(new PageWidget(std::move(page)));
        tabs->addTab(pages.back(), title);
    }
    tabs->addTab(fields(), QStringLiteral("Qt fields"));
    tabs->setCurrentIndex(options.value(QStringLiteral("page")).toInt() - 1);

    auto *row = new QHBoxLayout;
    column->addLayout(row);
    auto *light = new QCheckBox(QStringLiteral("Light"));
    auto *disabled = new QCheckBox(QStringLiteral("Disabled"));
    auto *readOnly = new QCheckBox(QStringLiteral("Read-only"));
    auto *live = new QCheckBox(QStringLiteral("Live source"));
    for (QCheckBox *box : {light, disabled, readOnly, live}) row->addWidget(box);
    row->addStretch();
    auto *help = new QLabel(QStringLiteral("Shift: fast · Alt+Shift: fine · double-click: reset · click a value: type it"));
    help->setObjectName(QStringLiteral("caption"));
    row->addWidget(help);
    QObject::connect(light, &QCheckBox::toggled, tabs, [&pages](bool on) {
        for (PageWidget *page : pages) page->setLight(on);
    });
    light->setChecked(options.isSet(QStringLiteral("light")));
    QObject::connect(disabled, &QCheckBox::toggled, tabs, [tabs](bool on) {
        for (int i = 0; i < tabs->count(); ++i) tabs->widget(i)->setEnabled(!on);
    });
    QObject::connect(readOnly, &QCheckBox::toggled, tabs, [&pages](bool on) {
        for (PageWidget *page : pages) page->setReadOnly(on);
    });

    if (const QString file = options.value(QStringLiteral("png")); !file.isEmpty()) {
        for (PageWidget *page : pages)
            for (int i = 0; i <= 130; ++i) page->advance(i * 0.1, false); // the graph and the meters have a past
        return tabs->currentWidget() && window.grab().save(file) ? 0 : 1;
    }

    QElapsedTimer clock;
    clock.start();
    QTimer frame;
    QObject::connect(&frame, &QTimer::timeout, &window, [&] {
        if (auto *page = dynamic_cast<PageWidget *>(tabs->currentWidget())) page->advance(double(clock.elapsed()) / 1000, live->isChecked());
    });
    frame.start(16);
    window.show();
    return QApplication::exec();
}
