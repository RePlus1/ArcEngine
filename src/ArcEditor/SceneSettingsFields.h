#pragma once
#include "EditorIcons.h"
#include "MaterialParameterWidget.h"
#include <QScrollArea>
#include <QScrollBar>
#include <QStyleOptionButton>
#include <algorithm>
#include <cmath>

namespace Arc::Editor::LightingUi
{
// A wider layout can temporarily fit the entire form. Keep the requested
// offset when Qt clamps the scrollbar so shrinking it again restores the view.
class SettingsScroll final : public QScrollArea
{
    int offset_ = 0;

  public:
    SettingsScroll()
    {
        auto *bar = verticalScrollBar();
        connect(bar, &QScrollBar::valueChanged, this, [this, bar](int value) {
            if (value < bar->maximum() || value > offset_)
                offset_ = value;
        });
        connect(bar, &QScrollBar::rangeChanged, this, [this, bar](int, int maximum) {
            if (maximum > bar->value() && offset_ > bar->value())
                bar->setValue(std::min(maximum, offset_));
        });
    }
};

class SettingsCheck final : public QCheckBox
{
  public:
    using QCheckBox::QCheckBox;
    void paintEvent(QPaintEvent *event) override
    {
        QCheckBox::paintEvent(event);
        if (!isChecked())
            return;
        QStyleOptionButton option;
        initStyleOption(&option);
        auto box = style()->subElementRect(QStyle::SE_CheckBoxIndicator, &option, this);
        QPainter painter(this);
        Icons::icon(Icons::Id::Check, 14,
                    Theme::color(isEnabled() ? Theme::Colors::bgPanel : Theme::Colors::textPrimary))
            .paint(&painter, box, Qt::AlignCenter, QIcon::Normal);
    }
};

class InputColor final : public QWidget
{
    QColor color_;

  public:
    InputColor()
    {
        setFixedSize(22, 16);
    }
    void showColor(const glm::vec3 &rgb, bool linear)
    {
        auto channel = [linear](float v) {
            if (linear)
                v = v < .0031308F ? 12.92F * v : 1.055F * std::pow(v, 1.F / 2.4F) - .055F;
            return std::clamp(v, 0.F, 1.F);
        };
        auto next = QColor::fromRgbF(channel(rgb.r), channel(rgb.g), channel(rgb.b));
        if (next != color_)
        {
            color_ = next;
            update();
        }
    }
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.setPen(Theme::color(Theme::Colors::borderControl));
        painter.setBrush(color_);
        painter.drawRoundedRect(rect().adjusted(0, 0, -1, -1), 2, 2);
    }
};

// Label, optional sample and a fixed pitch set of vector cells. Reflow the
// layouts in place so tab order, focus and partial numeric input survive.
class SettingsRow final : public QWidget
{
    QBoxLayout *row_, *controls_;
    QWidget *caption_;
    QLabel *text_;
    int columns_ = 0;
    int labelWidth_, cellWidth_, axisWidth_;

    void resizeEvent(QResizeEvent *event) override
    {
        QWidget::resizeEvent(event);
        // Reserve a third cell for XY too, so both physics rows wrap together.
        // Measure the horizontal arrangement even when the controls are currently stacked.
        int values = 3 * (axisWidth_ + 4 + cellWidth_) + 14;
        if (!columns_)
        {
            values = 0;
            for (int i = 0; i < controls_->count(); ++i)
                values += controls_->itemAt(i)->minimumSize().width() + (i ? controls_->spacing() : 0);
        }
        const bool wrap = width() < labelWidth_ + values + 10;
        row_->setDirection(wrap ? QBoxLayout::TopToBottom : QBoxLayout::LeftToRight);
        row_->setSpacing(wrap ? 4 : 10);
        controls_->setDirection(width() < values ? QBoxLayout::TopToBottom : QBoxLayout::LeftToRight);
        controls_->setAlignment(Qt::AlignLeft | Qt::AlignTop);
    }

  public:
    SettingsRow(const char *text, QWidget *sample = nullptr)
    {
        setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        const auto fm = fontMetrics();
        labelWidth_ = 104;
        for (const char *key : {"Display RGB", "Saved RGB", "Linear RGB", "Tone mapping", "Exposure (EV)",
                                "Intensity", "Box2D", "Jolt"})
            labelWidth_ = std::max(labelWidth_, fm.horizontalAdvance(translate(key)) +
                                                    ((QString::fromLatin1(key).endsWith("RGB")) ? 30 : 0));
        labelWidth_ = std::min(labelWidth_, 132);
        axisWidth_ = std::max(12, fm.horizontalAdvance("W"));
        cellWidth_ = std::clamp(fm.horizontalAdvance("-1000.000000") + 18, 98, 112);
        row_ = new QHBoxLayout(this);
        row_->setContentsMargins(0, 0, 0, 0);
        row_->setAlignment(Qt::AlignLeft | Qt::AlignTop);
        caption_ = new QWidget;
        caption_->setFixedWidth(labelWidth_);
        auto *label = new QHBoxLayout(caption_);
        label->setContentsMargins(0, 0, 0, 0);
        label->setSpacing(4);
        text_ = new QLabel(translate(text));
        label->addWidget(text_, 1);
        if (sample)
            label->addWidget(sample);
        row_->addWidget(caption_, 0, Qt::AlignLeft | Qt::AlignVCenter);
        controls_ = new QHBoxLayout;
        controls_->setSpacing(7);
        controls_->setAlignment(Qt::AlignLeft | Qt::AlignTop);
        row_->addLayout(controls_);
    }
    void setCaption(const char *key)
    {
        text_->setText(translate(key));
    }
    void addPicker(QWidget *picker, QPushButton *clear)
    {
        picker->setFixedHeight(26);
        picker->setMinimumWidth(132);
        picker->setMaximumWidth(260);
        clear->setFixedHeight(26);
        clear->setFixedWidth(clear->sizeHint().width());
        controls_->addWidget(picker, 1);
        controls_->addWidget(clear);
    }
    void add(QWidget *field, const char *axis = nullptr)
    {
        field->setFixedHeight(26);
        if (!axis)
        {
            field->setFixedWidth(
                std::max(cellWidth_, qobject_cast<QComboBox *>(field) ? field->sizeHint().width() + 6 : 0));
            controls_->addWidget(field);
            return;
        }
        ++columns_;
        field->setFixedWidth(cellWidth_);
        auto *cell = new QHBoxLayout;
        cell->setSpacing(4);
        auto *label = new QLabel(translate(axis));
        label->setFixedWidth(axisWidth_);
        label->setBuddy(field);
        cell->addWidget(label);
        cell->addWidget(field);
        controls_->addLayout(cell);
    }
};
} // namespace Arc::Editor::LightingUi
