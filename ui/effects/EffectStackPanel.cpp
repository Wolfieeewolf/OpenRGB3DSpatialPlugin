// SPDX-License-Identifier: GPL-2.0-or-later

#include "EffectStackPanel.h"
#include "EffectLayerDelegate.h"
#include "OpenRGB3DSpatialTab.h"
#include "PluginUiUtils.h"

#include <QAbstractItemModel>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QListWidgetItem>
#include <QMenu>
#include <QPushButton>
#include <QShortcut>
#include <QSizePolicy>

EffectStackPanel::EffectStackPanel(QWidget* parent)
    : PluginCard(parent)
{
    setTitle(tr("Effect Layers"));
    setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Expanding);

    QPushButton* presets_button = new QPushButton(tr("Presets"), this);
    presets_button->setToolTip(tr("Save these layers as a preset, or load or delete one"));
    presets_menu_ = new QMenu(presets_button);
    presets_button->setMenu(presets_menu_);
    setHeaderWidget(presets_button);
    presets_ = new QListWidget(this);
    presets_->hide();

    hint_ = new QLabel(this);
    hint_->setWordWrap(true);
    PluginTheme::MuteLabel(hint_);

    list_ = new QListWidget(this);
    list_->setAccessibleName(tr("Effect layers"));
    list_->setMouseTracking(true);
    list_->setSelectionMode(QAbstractItemView::SingleSelection);
    list_->setDragDropMode(QAbstractItemView::InternalMove);
    list_->setDefaultDropAction(Qt::MoveAction);
    list_->setFrameShape(QFrame::NoFrame);
    list_->setContextMenuPolicy(Qt::CustomContextMenu);
    list_->setFocusPolicy(Qt::StrongFocus);
    PluginUiConfigureListInOuterScroll(list_, 3 * PluginTheme::kLayerRowHeight, 0);

    start_all_ = new QPushButton(tr("Start all"), this);
    start_all_->setToolTip(tr("Play every layer that is ON"));
    stop_all_ = new QPushButton(tr("Stop all"), this);
    stop_all_->setToolTip(tr("Stop playing the layers"));
    QHBoxLayout* buttons = new QHBoxLayout();
    buttons->setSpacing(6);
    for(QPushButton* button : {start_all_, stop_all_})
    {
        button->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        buttons->addWidget(button, 1);
    }

    body()->setSpacing(6);
    body()->addWidget(hint_);
    body()->addWidget(list_, 1);
    body()->addLayout(buttons);

    layersChanged();
}

void EffectStackPanel::bindTab(OpenRGB3DSpatialTab* tab)
{
    if(!tab || tab_)
    {
        return;
    }
    tab_ = tab;
    EffectLayerDelegate* rows = new EffectLayerDelegate(list_);
    list_->setItemDelegate(rows);

    connect(list_, &QListWidget::currentRowChanged, tab, &OpenRGB3DSpatialTab::effectStackSelectionChanged);
    connect(list_, &QListWidget::itemClicked, tab,
            [tab](QListWidgetItem*)
            {
                if(!tab->effectStackList())
                {
                    return;
                }
                const int row = tab->effectStackList()->currentRow();
                if(row >= 0 && row == tab->last_stack_selection_index)
                {
                    tab->effectStackSelectionChanged(row);
                }
            });
    connect(list_, &QListWidget::itemDoubleClicked, tab,
            [this, tab](QListWidgetItem* item) { tab->effectStackToggleClicked(list_->row(item)); });
    connect(rows, &EffectLayerDelegate::toggleClicked, tab, &OpenRGB3DSpatialTab::effectStackToggleClicked);
    connect(rows, &EffectLayerDelegate::blendClicked, tab, &OpenRGB3DSpatialTab::effectStackBlendClicked);
    /* Queued: the row goes away, so let the list finish with the click first. */
    connect(rows, &EffectLayerDelegate::removeClicked, tab,
            [this, tab](int row)
            {
                list_->setCurrentRow(row);
                tab->removeEffectFromStackClicked();
            },
            Qt::QueuedConnection);
    connect(list_, &QWidget::customContextMenuRequested, tab, &OpenRGB3DSpatialTab::effectStackContextMenu);
    /* Drag to reorder: the list has moved its row; the tab moves the layer to match. */
    connect(list_->model(), &QAbstractItemModel::rowsMoved, tab,
            [tab](const QModelIndex&, int start, int, const QModelIndex&, int row)
            {
                tab->effectStackRowsMoved(start, row > start ? row - 1 : row);
            });

    for(Qt::Key key : {Qt::Key_Delete, Qt::Key_Backspace})
    {
        QShortcut* shortcut = new QShortcut(QKeySequence(key), list_);
        shortcut->setContext(Qt::WidgetWithChildrenShortcut);
        shortcut->setAutoRepeat(false);
        connect(shortcut, &QShortcut::activated, tab, &OpenRGB3DSpatialTab::removeEffectFromStackClicked);
    }
    QShortcut* toggle = new QShortcut(QKeySequence(Qt::Key_Space), list_);
    toggle->setContext(Qt::WidgetWithChildrenShortcut);
    toggle->setAutoRepeat(false);
    connect(toggle, &QShortcut::activated, tab, [this, tab]() { tab->effectStackToggleClicked(list_->currentRow()); });
    for(int step : {-1, 1})
    {
        QShortcut* move = new QShortcut(QKeySequence(Qt::ALT | (step < 0 ? Qt::Key_Up : Qt::Key_Down)), list_);
        move->setContext(Qt::WidgetWithChildrenShortcut);
        connect(move, &QShortcut::activated, tab,
                [this, tab, step]() { tab->effectStackRowsMoved(list_->currentRow(), list_->currentRow() + step); });
    }

    connect(start_all_, &QPushButton::clicked, tab, &OpenRGB3DSpatialTab::startAllEffectsClicked);
    connect(stop_all_, &QPushButton::clicked, tab, &OpenRGB3DSpatialTab::stopAllEffectsClicked);
    connect(presets_menu_, &QMenu::aboutToShow, this, &EffectStackPanel::rebuildPresetsMenu);
}

void EffectStackPanel::layersChanged()
{
    const bool empty = list_->count() == 0;
    hint_->setText(empty ? tr("No layers yet. Press + on an effect above to add one.")
                         : tr("Each layer goes over the ones above it. Drag to reorder."));
}

void EffectStackPanel::rebuildPresetsMenu()
{
    PluginUiClearMenu(presets_menu_);
    if(!tab_)
    {
        return;
    }
    OpenRGB3DSpatialTab* tab = tab_;
    QListWidget* presets = presets_;
    presets_menu_->addAction(tr("Save layers as…"), tab, &OpenRGB3DSpatialTab::saveStackPresetClicked);
    if(presets->count() == 0)
    {
        return;
    }
    presets_menu_->addSeparator();
    QMenu* remove = new QMenu(tr("Delete preset"), presets_menu_);
    for(int i = 0; i < presets->count(); ++i)
    {
        const QString name = presets->item(i)->text();
        presets_menu_->addAction(name, tab, [tab, presets, i]() {
            presets->setCurrentRow(i);
            tab->loadStackPresetClicked();
        });
        remove->addAction(name, tab, [tab, presets, i]() {
            presets->setCurrentRow(i);
            tab->deleteStackPresetClicked();
        });
    }
    presets_menu_->addSeparator();
    presets_menu_->addMenu(remove);
}
