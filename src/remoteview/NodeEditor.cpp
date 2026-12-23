#include "pxs/NodeEditor.h"

#include "pxs/ArgumentsEditor.h"

#include <ColorPicker.h>
#include <Fields.h>
#include <pxs/Convert.h>
#include <pxs/ValueFields.h>

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QSignalBlocker>
#include <algorithm>

namespace pxs::remoteview {

namespace controls = pxs::core::controls;
using Kind = controls::Control::Kind;

NodeEditor::NodeEditor(controls::ParameterSource &source, const core::oscquery::RemoteNode &node, std::function<QJsonArray()> read,
                       std::function<void(const QJsonArray &)> write, QWidget *parent, bool compact)
    : QWidget(parent), m_source(source)
{
    auto *h = new QHBoxLayout(this);
    h->setContentsMargins(0, 0, 0, 0);
    const auto made = ArgumentsEditor::wanted(node) ? std::nullopt : controls::forParameter(source, 0, node.path, 0);
    if (!made) {
        if (node.type.empty()) return;
        auto *arguments = new ArgumentsEditor(node, std::move(read), std::move(write), nullptr, compact);
        h->addWidget(arguments);
        m_arguments = arguments;
        m_show = [arguments] { arguments->refresh(); };
        return;
    }
    m_control = *made;
    controls::ParamInfo info;
    source.info(0, m_control.boundParam, &info);
    auto *name = new QLabel(convert::fromUtf8(m_control.name));
    m_name = name;
    h->addWidget(name);

    if (m_control.readOnly) {
        auto *readout = new QLabel;
        readout->setObjectName(QStringLiteral("readout"));
        h->addWidget(readout, 1);
        const bool whole = info.type == controls::ParamInfo::Type::Int;
        m_show = [this, readout, whole] {
            switch (m_control.kind) {
            case Kind::Toggle: readout->setText(m_control.value >= 0.5 ? tr("On") : tr("Off")); break;
            case Kind::Text: readout->setText(convert::fromUtf8(m_control.text)); break;
            case Kind::Choice:
                readout->setText(
                    m_control.choices.empty()
                        ? QString()
                        : convert::fromUtf8(
                              m_control.choices[std::size_t(std::clamp(int(m_control.value), 0, int(m_control.choices.size()) - 1))]));
                break;
            case Kind::Button: readout->setText(tr("%1 received").arg(qulonglong(m_control.value))); break;
            default: { // the value itself: the control's is held within a range, and there may be none
                const double value = m_source.value(0, m_control.boundParam).number().value_or(m_control.value);
                readout->setText((whole ? QString::number(value, 'f', 0) : QString::number(value, 'g', 7)) + convert::fromUtf8(m_control.unit));
                break;
            }
            }
        };
    } else if (m_control.kind == Kind::Slider && !info.unbounded) {
        auto *slider = new SliderField;
        const bool whole = info.type == controls::ParamInfo::Type::Int;
        slider->setRange(m_control.min, m_control.max);
        slider->setDecimals(whole ? 0 : 3);
        slider->setSingleStep(m_control.step);
        slider->setSuffix(convert::fromUtf8(m_control.unit));
        if (compact) {
            slider->setCompact(true);
            slider->setNumberOnly(true);
            slider->setMaximumWidth(90);
        }
        h->addWidget(slider, 1);
        if (compact) h->addStretch(1);
        connect(slider, &SliderField::valueEdited, this, [this](double v) {
            m_control.value = v;
            controls::setBound(m_control, m_source, v);
        });
        m_show = [this, slider] { if (!slider->isEditing()) slider->setValue(m_control.value); };
    } else if (m_control.kind == Kind::Slider) {
        // No range announced: a number typed or dragged, not held within one
        auto *box = new NumberBox;
        box->setRange(-1e12, 1e12);
        box->setDecimals(info.type == controls::ParamInfo::Type::Int ? 0 : 4);
        box->setKeyboardTracking(false);
        if (compact) box->setMaximumWidth(90);
        h->addWidget(box, 1);
        if (compact) h->addStretch(0);
        connect(box, &QDoubleSpinBox::valueChanged, this, [this](double v) {
            m_control.value = v;
            m_source.setNumber(0, m_control.boundParam, v);
        });
        m_show = [this, box] {
            if (box->hasFocus()) return;
            const QSignalBlocker block(box);
            box->setValue(m_source.value(0, m_control.boundParam).number().value_or(0.0));
        };
    } else if (m_control.kind == Kind::Toggle) {
        auto *check = new QCheckBox;
        h->addWidget(check);
        h->addStretch(1);
        connect(check, &QCheckBox::toggled, this, [this](bool on) { controls::setBound(m_control, m_source, on ? 1 : 0); });
        m_show = [this, check] {
            const QSignalBlocker block(check);
            check->setChecked(m_control.value >= 0.5);
        };
    } else if (m_control.kind == Kind::Choice) {
        auto *combo = new QComboBox;
        if (compact) {
            combo->setFrame(false);
            combo->setProperty("compact", true);
            combo->setMaximumWidth(140);
        }
        for (const std::string &choice : m_control.choices) combo->addItem(convert::fromUtf8(choice));
        h->addWidget(combo, 1);
        if (compact) h->addStretch(0);
        connect(combo, &QComboBox::activated, this, [this](int i) { controls::setBound(m_control, m_source, i); });
        m_show = [this, combo] {
            const QSignalBlocker block(combo);
            combo->setCurrentIndex(int(m_control.value));
        };
    } else if (m_control.kind == Kind::Button) {
        auto *button = new QPushButton(tr("Send"));
        h->addWidget(button);
        h->addStretch(1);
        connect(button, &QPushButton::clicked, this, [this] { controls::setBound(m_control, m_source, 1); });
    } else if (m_control.kind == Kind::Color) {
        name->setText(QString::fromStdString(node.path).section(QLatin1Char('/'), -2, -2)); // the colour's own name, not its channel's
        name->setText(name->text().left(1).toUpper() + name->text().mid(1));
        const auto writeColor = [this](const QColor &c) {
            m_control.rgb = {double(c.redF()), double(c.greenF()), double(c.blueF())};
            controls::setBoundColor(m_control, m_source, m_control.rgb[0], m_control.rgb[1], m_control.rgb[2]);
        };
        const auto readColor = [this] {
            return QColor::fromRgbF(float(m_control.rgb[0]), float(m_control.rgb[1]), float(m_control.rgb[2]));
        };
        if (compact) {
            auto *chip = new ColorChip(false);
            chip->setObjectName(QStringLiteral("color"));
            h->addWidget(chip);
            h->addStretch(1);
            connect(chip, &ColorChip::colorEdited, this, writeColor);
            m_show = [chip, readColor] { chip->setColor(readColor()); };
        } else {
            auto *picker = new ColorPicker(false);
            picker->setCompact(true);
            picker->setObjectName(QStringLiteral("color"));
            h->addWidget(picker, 1);
            connect(picker, &ColorPicker::colorEdited, this, writeColor);
            m_show = [picker, readColor] {
                if (picker->underMouse() && QApplication::mouseButtons() != Qt::NoButton) return; // not while it is dragged
                picker->setColor(readColor());
            };
        }
    } else if (m_control.kind == Kind::Text) {
        auto *field = new pxs::widgets::TextField;
        if (compact) {
            field->setFixedHeight(field->fontMetrics().lineSpacing() + 12);
            field->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        }
        h->addWidget(field, 1);
        connect(field, &pxs::widgets::TextField::committed, this,
                [this](const QString &s) { controls::setBoundText(m_control, m_source, convert::toUtf8(s)); });
        m_show = [this, field] { field->setValue(convert::fromUtf8(m_control.text)); };
    }

    // What the server says a reset puts back
    if (!compact && !m_control.readOnly && m_control.kind == Kind::Slider && !info.defaultValue.isNil()) {
        auto *reset = new QPushButton(tr("Reset"));
        h->addWidget(reset);
        const double def = info.unbounded ? info.defaultValue.number().value_or(0.0) : m_control.def;
        connect(reset, &QPushButton::clicked, this, [this, def] {
            m_control.value = def;
            controls::setBound(m_control, m_source, def);
            if (m_show) m_show();
        });
    }
    if (m_show) m_show();
}

void NodeEditor::setNameVisible(bool visible)
{
    if (m_name) m_name->setVisible(visible);
    if (m_arguments) m_arguments->setNameVisible(visible);
}

void NodeEditor::refresh()
{
    if (!m_show) return;
    if (!m_control.boundParam.empty()) controls::fillBound(m_control, m_source);
    m_show();
}

} // namespace pxs::remoteview
