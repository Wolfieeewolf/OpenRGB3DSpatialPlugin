// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "PluginCardSection.h"

#include <QBoxLayout>
#include <QDialog>
#include <QPointer>
#include <QTimer>

#include <functional>

/** One tile under a list that shows an edit form in place of a pop-up (Documentation/UI-Cards.md).
    It takes an existing QDialog form as is, so every object type reuses its own form: the form's
    OK / Cancel stay as the tile's buttons, Esc cancels. Opening another form cancels the open one. */
class PluginInlineEditor : public PluginCardSection
{
public:
    explicit PluginInlineEditor(QWidget* parent = nullptr) : PluginCardSection(QString(), parent)
    {
        hide();
    }

    /** Shows the dialog in the tile and takes ownership of it. on_accept runs when it is accepted;
        on_close runs after it closes either way. */
    void open(QDialog* dialog, std::function<void(QDialog*)> on_accept, std::function<void()> on_close = {})
    {
        cancel();
        dialog_ = dialog;
        setTitle(dialog->windowTitle());
        dialog->setParent(this);   /* drops the window flags: the form becomes a plain child */
        dialog->setMinimumSize(0, 0);
        dialog->setMaximumSize(QWIDGETSIZE_MAX, QWIDGETSIZE_MAX);
        dialog->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Maximum);
        dialog->setContentsMargins(0, 0, 0, 0);
        if(dialog->layout())
        {
            dialog->layout()->setContentsMargins(0, 0, 0, 0);
        }
        StackColumns(dialog->layout());
        body()->addWidget(dialog);
        TileGroupBoxes(dialog);
        TidyPanel(dialog);
        QObject::connect(dialog, &QDialog::finished, this, [this, dialog, on_accept, on_close](int result) {
            if(result == QDialog::Accepted && on_accept)
            {
                on_accept(dialog);
            }
            if(dialog_ == dialog)
            {
                dialog_ = nullptr;
                hide();
            }
            dialog->deleteLater();
            if(on_close)
            {
                on_close();
            }
        });
        dialog->show();
        show();
        QPointer<QDialog> guard(dialog);
        QTimer::singleShot(0, this, [guard]() {
            if(guard && guard->focusWidget() == nullptr)
            {
                /* Put the cursor in the form's first field. */
                for(QWidget* w : guard->findChildren<QWidget*>())
                {
                    if(w->isVisibleTo(guard) && w->isEnabled() && (w->focusPolicy() & Qt::TabFocus))
                    {
                        w->setFocus(Qt::TabFocusReason);
                        break;
                    }
                }
            }
        });
    }

    /** Closes the open form without applying it. */
    void cancel()
    {
        if(dialog_)
        {
            dialog_->reject();
        }
    }

    bool isEditing() const { return dialog_ != nullptr; }

private:
    /** A form built for a wide window (e.g. a preview beside the settings) goes one under the
        other, so it fits the panel. Only rows of columns flip: a row holding two or more
        sub-layouts or container widgets. Button rows and label + field rows stay as they are. */
    static void StackColumns(QLayout* layout)
    {
        if(!layout)
        {
            return;
        }
        for(int i = 0; i < layout->count(); ++i)
        {
            QLayoutItem* item = layout->itemAt(i);
            QBoxLayout* row = item ? qobject_cast<QBoxLayout*>(item->layout()) : nullptr;
            if(!row || (row->direction() != QBoxLayout::LeftToRight && row->direction() != QBoxLayout::RightToLeft))
            {
                continue;
            }
            int columns = 0;
            for(int j = 0; j < row->count(); ++j)
            {
                QLayoutItem* part = row->itemAt(j);
                if(part->layout() || (part->widget() && part->widget()->layout()))
                {
                    ++columns;
                }
            }
            if(columns >= 2)
            {
                row->setDirection(QBoxLayout::TopToBottom);
                for(int j = 0; j < row->count(); ++j)
                {
                    if(QWidget* w = row->itemAt(j)->widget())
                    {
                        w->setMinimumWidth(0);
                    }
                }
            }
        }
    }

    QPointer<QDialog> dialog_;
};
