#pragma once

#include "SpriteSheetCanvasWidget.h"
#include <QDialog>
#include <QVBoxLayout>
#include <QListWidget>
#include <QPushButton>

namespace Arc::Editor
{
// The canvas owns the ordered selection. The list mirrors it without changing
// the current row through QListWidget's default ClearAndSelect behavior.
class SpriteSliceSelection final : public QObject
{
public:
    SpriteSliceSelection(SpriteSheetCanvasWidget* canvas, QListWidget* pool)
        : QObject(pool), canvas_(canvas), pool_(pool)
    {
        pool_->setSelectionMode(QAbstractItemView::ExtendedSelection);
        pool_->viewport()->installEventFilter(this);
        connect(pool_, &QListWidget::itemSelectionChanged, this, [this] {
            if (folder_) return;
            std::vector<int> indices;
            for (auto* item : pool_->selectedItems())
                indices.push_back(pool_->row(item));
            canvas_->setSelectedIndices(indices);
            if (canvas_->onSelectionChanged)
                canvas_->onSelectionChanged(canvas_->selectedIndices());
        });
    }

    void setFolder(bool folder)
    {
        if (folder == folder_) return;
        folder_ = folder;
        pool_->setSelectionMode(folder ? QAbstractItemView::SingleSelection : QAbstractItemView::ExtendedSelection);
    }

    bool plainClick() const { return folder_ || !modifiedClick_; }

    void sync()
    {
        if (folder_) return;
        const auto& indices = canvas_->selectedIndices();
        const QSignalBlocker block(pool_);
        QItemSelection selection;
        for (const int row : indices)
        {
            const auto index = pool_->model()->index(row, 0);
            if (index.isValid()) selection.select(index, index);
        }
        pool_->selectionModel()->select(selection, QItemSelectionModel::ClearAndSelect);
        pool_->setCurrentRow(indices.empty() ? -1 : indices.back(), QItemSelectionModel::NoUpdate);
    }

protected:
    bool eventFilter(QObject* target, QEvent* event) override
    {
        if (target == pool_->viewport())
        {
            if (event->type() == QEvent::MouseButtonPress || event->type() == QEvent::MouseButtonDblClick)
                modifiedClick_ = static_cast<QMouseEvent*>(event)->modifiers() != Qt::NoModifier;
            if (event->type() == QEvent::MouseButtonRelease)
                modifiedClick_ |= static_cast<QMouseEvent*>(event)->modifiers() != Qt::NoModifier;
        }
        return false;
    }

private:
    SpriteSheetCanvasWidget* canvas_;
    QListWidget* pool_;
    bool folder_ = false;
    bool modifiedClick_ = false;
};

inline bool confirmReslice(QWidget* parent)
{
    QDialog dialog(parent);
    dialog.setWindowTitle(I18n::translate("Reslice"));
    auto* layout = new QVBoxLayout(&dialog);
    layout->addWidget(new QLabel(I18n::translate("Reslicing replaces your unsaved slice edits. Continue?"), &dialog));
    auto* row = new QHBoxLayout;
    layout->addLayout(row);
    row->addStretch();
    auto* cancel = new QPushButton(I18n::translate("Cancel"), &dialog);
    cancel->setObjectName("CancelReslice");
    auto* replace = new QPushButton(I18n::translate("Reslice"), &dialog);
    for (auto* button : {cancel, replace})
    {
        button->setAutoDefault(false);
        button->setDefault(false);
        row->addWidget(button);
    }
    QObject::connect(cancel, &QPushButton::clicked, &dialog, &QDialog::reject);
    QObject::connect(replace, &QPushButton::clicked, &dialog, &QDialog::accept);
    cancel->setFocus();
    return dialog.exec() == QDialog::Accepted;
}
}
