// SPDX-License-Identifier: GPL-2.0-or-later

#include "EffectStackPanel.h"
#include "EffectLayerDelegate.h"
#include "OpenRGB3DSpatialTab.h"
#include "PluginTheme.h"
#include "PluginUiUtils.h"
#include "ui_EffectStackPanel.h"

#include <QAbstractItemModel>
#include <QHBoxLayout>
#include <QListWidget>
#include <QListWidgetItem>
#include <QMenu>
#include <QPushButton>
#include <QShortcut>
#include <QSizePolicy>
#include <QTabBar>
#include <QToolButton>

EffectStackPanel::EffectStackPanel(QWidget* parent)
    : QGroupBox(parent)
    , ui(new Ui::EffectStackPanel)
{
    ui->setupUi(this);
    setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Expanding);

    /* One view: the stack. Presets live in the menu on top, so the tabs and the old buttons go. */
    ui->stackTabs->tabBar()->hide();
    ui->stackTabs->setDocumentMode(true);
    ui->stackTabs->setCurrentWidget(ui->activeStackTab);
    ui->layersLabel->hide();
    ui->layersHintLabel->hide();
    ui->startAllButton->hide();
    ui->stopAllButton->hide();
    ui->removeLayerButton->hide();

    QHBoxLayout* bar = new QHBoxLayout();
    bar->setContentsMargins(0, 0, 0, 0);
    bar->setSpacing(2);
    play_ = PluginTheme::MakeToolButton(PluginTheme::Icon::Play, tr("Play all layers"), this);
    stop_ = PluginTheme::MakeToolButton(PluginTheme::Icon::Stop, tr("Stop all layers"), this);
    stop_->setEnabled(false);
    presets_ = new QToolButton(this);
    presets_->setText(tr("Presets"));
    presets_->setToolTip(tr("Save the stack as a preset, or load or delete one"));
    presets_->setPopupMode(QToolButton::InstantPopup);
    presets_->setAutoRaise(true);
    presets_menu_ = new QMenu(presets_);
    presets_->setMenu(presets_menu_);
    bar->addWidget(play_);
    bar->addWidget(stop_);
    bar->addStretch(1);
    bar->addWidget(presets_);
    ui->activeStackLayout->insertLayout(0, bar);

    QListWidget* list = ui->stackList;
    delegate_ = new EffectLayerDelegate(list);
    list->setItemDelegate(delegate_);
    list->setMouseTracking(true);
    list->setSelectionMode(QAbstractItemView::SingleSelection);
    list->setDragDropMode(QAbstractItemView::InternalMove);
    list->setDefaultDropAction(Qt::MoveAction);
    list->setSpacing(1);
    list->setUniformItemSizes(true);
    list->setFrameShape(QFrame::NoFrame);
    list->setContextMenuPolicy(Qt::CustomContextMenu);
    list->setFocusPolicy(Qt::StrongFocus);
    list->setToolTip(tr("Drag to reorder. Click the eye to turn a layer on or off, the badge to change "
                        "how it blends. Right-click for more."));
    PluginUiConfigureListInOuterScroll(list, 3 * (PluginTheme::kLayerRowHeight + 6), 0);
    list->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    list->setMaximumHeight(QWIDGETSIZE_MAX);
    ui->activeStackLayout->setStretch(ui->activeStackLayout->indexOf(list), 1);

    /* + Add layer and − (remove the selected layer), under the list. Double-click and drag in the
       library, Delete and the right-click menu do the same. */
    add_layer_ = new QPushButton(PluginTheme::MakeIcon(PluginTheme::Icon::Add, palette(), 16), tr("Add layer"), this);
    add_layer_->setToolTip(tr("Pick an effect from the library and add it as a new layer"));
    remove_layer_ = new QPushButton(PluginTheme::MakeIcon(PluginTheme::Icon::Remove, palette(), 16), QString(), this);
    remove_layer_->setToolTip(tr("Remove the selected layer (Delete)"));
    remove_layer_->setAccessibleName(tr("Remove layer"));
    remove_layer_->setEnabled(false);
    QHBoxLayout* add_remove = new QHBoxLayout();
    add_remove->setContentsMargins(0, 0, 0, 0);
    add_remove->setSpacing(4);
    add_remove->addWidget(add_layer_, 1);
    add_remove->addWidget(remove_layer_, 0);
    ui->activeStackLayout->insertLayout(ui->activeStackLayout->indexOf(list) + 1, add_remove);
    connect(list, &QListWidget::currentRowChanged, remove_layer_, [this](int row) { remove_layer_->setEnabled(row >= 0); });

    if(ui->activeBottomSpacer)
    {
        ui->activeBottomSpacer->changeSize(0, 0, QSizePolicy::Ignored, QSizePolicy::Minimum);
    }
    if(ui->presetsBottomSpacer)
    {
        ui->presetsBottomSpacer->changeSize(0, 0, QSizePolicy::Ignored, QSizePolicy::Minimum);
    }
}

EffectStackPanel::~EffectStackPanel()
{
    delete ui;
}

void EffectStackPanel::bindTab(OpenRGB3DSpatialTab* tab)
{
    if(!tab)
    {
        return;
    }
    tab_ = tab;
    QListWidget* list = ui->stackList;

    connect(list, &QListWidget::currentRowChanged, tab, &OpenRGB3DSpatialTab::effectStackSelectionChanged);
    connect(list, &QListWidget::itemClicked, tab,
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
    connect(list, &QListWidget::itemDoubleClicked, tab, &OpenRGB3DSpatialTab::effectStackItemDoubleClicked);
    connect(delegate_, &EffectLayerDelegate::eyeClicked, tab, &OpenRGB3DSpatialTab::effectStackEyeClicked);
    connect(delegate_, &EffectLayerDelegate::blendClicked, tab, &OpenRGB3DSpatialTab::effectStackBlendClicked);
    connect(list, &QWidget::customContextMenuRequested, tab, &OpenRGB3DSpatialTab::effectStackContextMenu);
    /* Drag to reorder: the list has moved its row; the tab moves the layer to match. */
    connect(list->model(), &QAbstractItemModel::rowsMoved, tab,
            [tab](const QModelIndex&, int start, int, const QModelIndex&, int row)
            {
                tab->effectStackRowsMoved(start, row > start ? row - 1 : row);
            });
    for(Qt::Key key : {Qt::Key_Delete, Qt::Key_Backspace})
    {
        QShortcut* shortcut = new QShortcut(QKeySequence(key), list);
        shortcut->setContext(Qt::WidgetWithChildrenShortcut);
        shortcut->setAutoRepeat(false);
        connect(shortcut, &QShortcut::activated, tab, &OpenRGB3DSpatialTab::removeEffectFromStackClicked);
    }

    connect(play_, &QToolButton::clicked, tab, &OpenRGB3DSpatialTab::startAllEffectsClicked);
    connect(stop_, &QToolButton::clicked, tab, &OpenRGB3DSpatialTab::stopAllEffectsClicked);
    connect(ui->startAllButton, &QPushButton::clicked, tab, &OpenRGB3DSpatialTab::startAllEffectsClicked);
    connect(ui->stopAllButton, &QPushButton::clicked, tab, &OpenRGB3DSpatialTab::stopAllEffectsClicked);
    connect(add_layer_, &QPushButton::clicked, tab, [tab, this]() { tab->showEffectLibraryPicker(add_layer_); });
    connect(remove_layer_, &QPushButton::clicked, tab, &OpenRGB3DSpatialTab::removeEffectFromStackClicked);
    connect(presets_menu_, &QMenu::aboutToShow, this, &EffectStackPanel::rebuildPresetsMenu);

    tab->UpdateStackEffectZoneCombo();
}

void EffectStackPanel::rebuildPresetsMenu()
{
    PluginUiClearMenu(presets_menu_);
    if(!tab_)
    {
        return;
    }
    OpenRGB3DSpatialTab* tab = tab_;
    QListWidget* presets = ui->presetsList;
    presets_menu_->addAction(tr("Save stack as…"), tab, &OpenRGB3DSpatialTab::saveStackPresetClicked);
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

void EffectStackPanel::setRunning(bool running)
{
    play_->setEnabled(!running);
    stop_->setEnabled(running);
    QListWidget* list = ui->stackList;
    for(int i = 0; i < list->count(); ++i)
    {
        list->item(i)->setData(EffectLayerDelegate::RoleRunning, running);
    }
}

QListWidget* EffectStackPanel::stackList() const { return ui->stackList; }
QListWidget* EffectStackPanel::presetsList() const { return ui->presetsList; }
QPushButton* EffectStackPanel::startAllButton() const { return ui->startAllButton; }
QPushButton* EffectStackPanel::stopAllButton() const { return ui->stopAllButton; }
