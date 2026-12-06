// SPDX-License-Identifier: GPL-2.0-or-later

#include "PluginCardSection.h"
#include "CustomControllerDialog.h"
#include "CustomControllerDialog_Internal.h"
#include "CustomControllerClipboard.h"
#include "CustomControllerMappingUtils.h"
#include "CustomControllerGridKeys.h"
#include "ui_CustomControllerDialog.h"
#include "CustomControllerDeviceList.h"
#include "CustomControllerPreviewDialog.h"
#include "custom-controller-grid/CustomControllerLayoutGrid.h"
#include "custom-controller-grid/CustomControllerGridCell.h"
#include "custom-controller-grid/CustomControllerGridLayoutMath.h"
#include "MatrixWiringOrder.h"
#include "PluginUiUtils.h"
#include "VirtualController3D.h"

#include <functional>
#include <QScrollArea>
#include <QCloseEvent>
#include <QHideEvent>
#include <QShowEvent>
#include <QAbstractSpinBox>
#include <QApplication>
#include <QCheckBox>
#include <QStackedWidget>
#include <QWheelEvent>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QSignalBlocker>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QGroupBox>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QPainter>
#include <QPushButton>
#include <QSpinBox>
#include <QStyledItemDelegate>
#include <QVector>
#include <QTabWidget>
#include <QTimer>
#include <QIcon>
#include <QPixmap>
#include <QShortcut>
#include <QFrame>
#include <QInputDialog>
#include <QTabBar>
#include "PluginTabBar.h"
#include <QKeySequence>

#include <algorithm>
#include <functional>
#include <map>
#include <set>
#include <unordered_map>
#include <tuple>


static QVBoxLayout* NewCustomControllerLayerTabLayout(QWidget* tab)
{
    QVBoxLayout* layout = new QVBoxLayout(tab);
    layout->setContentsMargins(4, 4, 4, 4);
    layout->setSpacing(0);
    return layout;
}


CustomControllerDialog::CustomControllerDialog(OpenRGBPluginAPIInterface* rm, QWidget *parent)
    : QDialog(parent),
      resource_manager(rm),
      layout_grid(nullptr),
      preview_dialog(nullptr),
      layout_grid_scale_mm(10.0f),
      current_layer(0),
      selected_row(-1),
      selected_col(-1)
{
    setWindowTitle(tr("Custom 3D Controller"));
    setWindowFlags(windowFlags() | Qt::WindowMinMaxButtonsHint);
    resize(1120, 720);
    SetupUI();
}

CustomControllerDialog::~CustomControllerDialog()
{
    shutting_down_ = true;

    if(color_refresh_timer)
    {
        color_refresh_timer->stop();
    }

    if(preview_dialog)
    {
        preview_dialog->blockSignals(true);
        delete preview_dialog;
        preview_dialog = nullptr;
    }

    RestoreAllIdentifiedLeds();

    if(layout_grid)
    {
        layout_grid->setParent(nullptr);
        layout_grid = nullptr;
    }

    delete ui;
    ui = nullptr;
}

void CustomControllerDialog::showEvent(QShowEvent* event)
{
    QDialog::showEvent(event);

    if(resource_manager)
    {
        std::vector<RGBControllerInterface*> controllers = resource_manager->GetRGBControllers();
        CustomControllerMapping::RebindAll(led_mappings, controllers);
        UpdateGridDisplay();
        UpdateCellInfo();
    }

    EnsureGridAnchorSelected();
    refreshDeviceList();

    if(!editor_mode_checked_ && advanced_check_)
    {
        /* A layout that already uses layers or blockers opens in Advanced (not saved as the
           user's choice), so nothing it holds is hidden. */
        editor_mode_checked_ = true;
        if(depth_spin && (depth_spin->value() > 1 || !light_blocker_cells_.empty()))
        {
            const QSignalBlocker block(advanced_check_);
            advanced_check_->setChecked(true);
        }
        ApplyEditorMode(advanced_check_->isChecked());
        if(edit_button_)
        {
            const QSignalBlocker block(edit_button_);
            edit_button_->setChecked(!start_locked_);
        }
        SetEditable(!start_locked_);
    }
    /* Wheel over an unfocused spin box or list must not change it (that removed whole layers). */
    qApp->installEventFilter(this);

    if(color_refresh_timer && !color_refresh_timer->isActive())
    {
        refresh_colors();
        color_refresh_timer->start();
    }
}

void CustomControllerDialog::ApplyEditorMode(bool advanced)
{
    if(!ui)
    {
        return;
    }
    QWidget* const advanced_only[] = {
        ui->depthCaption, ui->depthSpin, ui->layerDepthCaption, ui->layerDepthSpin,
        ui->addLayerButton, ui->removeLayerButton,
        ui->copyButton, ui->cutButton, ui->pasteButton, ui->addLightBlockerButton,
        ui->ledsPerClusterCaption, ui->ledsPerSectionCombo,
    };
    for(QWidget* widget : advanced_only)
    {
        if(widget)
        {
            widget->setVisible(advanced);
        }
    }
    if(layer_tabs && layer_tabs->tabBar())
    {
        layer_tabs->tabBar()->setVisible(advanced);
    }
}

bool CustomControllerDialog::eventFilter(QObject* watched, QEvent* event)
{
    if(event->type() == QEvent::Wheel)
    {
        QWidget* widget = qobject_cast<QWidget*>(watched);
        while(widget && !qobject_cast<QAbstractSpinBox*>(widget) && !qobject_cast<QComboBox*>(widget)
              && widget != this)
        {
            widget = widget->parentWidget();
        }
        if(widget && widget != this && isAncestorOf(widget) && !widget->hasFocus())
        {
            return true;
        }
    }
    return QDialog::eventFilter(watched, event);
}

void CustomControllerDialog::SetEditable(bool editable)
{
    editable_ = editable;
    if(!ui)
    {
        return;
    }
    if(edit_button_)
    {
        edit_button_->setText(editable ? tr("Editing") : tr("Allow editing"));
    }
    QWidget* const edit_widgets[] = {ui->controllerBox, ui->gridBox, ui->editBox, ui->transformGroup,
                                     ui->fitLayoutButton, ui->ledsPerSectionCombo, ui->saveButton,
                                     device_list, fill_order_combo};
    for(QWidget* widget : edit_widgets)
    {
        if(widget)
        {
            widget->setEnabled(editable);
        }
    }
    for(QShortcut* shortcut : edit_shortcuts_)
    {
        shortcut->setEnabled(editable);
    }
    if(layout_grid)
    {
        layout_grid->SetReadOnly(!editable);
    }
}

void CustomControllerDialog::hideEvent(QHideEvent* event)
{
    qApp->removeEventFilter(this);
    if(color_refresh_timer)
    {
        color_refresh_timer->stop();
    }

    QDialog::hideEvent(event);
}

void CustomControllerDialog::closeEvent(QCloseEvent* event)
{
    shutting_down_ = true;

    if(color_refresh_timer)
    {
        color_refresh_timer->stop();
    }

    if(preview_dialog)
    {
        preview_dialog->hide();
    }

    QDialog::closeEvent(event);
}

void CustomControllerDialog::SetupUI()
{
    if(!resource_manager)
    {
        return;
    }

    ui = new Ui::CustomControllerDialog;
    ui->setupUi(this);
    PluginCardSection::ApplyCardStyleOnShow(this);

    PluginUiApplyBoldLabel(ui->titleLabel);
    {
        /* Title row: title on the left, Basic / Advanced switch on the right. */
        const int title_index = ui->mainLayout->indexOf(ui->titleLabel);
        ui->mainLayout->removeWidget(ui->titleLabel);
        QHBoxLayout* title_row = new QHBoxLayout();
        title_row->addWidget(ui->titleLabel);
        title_row->addStretch(1);
        advanced_check_ = new QCheckBox(tr("Advanced tools"), this);
        advanced_check_->setToolTip(tr("Show layers, light blockers, copy and paste, and viewport options. "
                                       "Basic keeps only what a simple layout needs; nothing is removed when "
                                       "tools are hidden."));
        title_row->addWidget(advanced_check_);
        edit_button_ = new QPushButton(tr("Allow editing"), this);
        edit_button_->setCheckable(true);
        edit_button_->setChecked(true);
        edit_button_->setToolTip(tr("Saved layouts open view only, so a stray click or scroll can't change them. "
                                    "Press to edit; press again to lock."));
        connect(edit_button_, &QPushButton::toggled, this, [this](bool on) { SetEditable(on); });
        title_row->addWidget(edit_button_);
        ui->mainLayout->insertLayout(title_index, title_row);
        nlohmann::json settings = resource_manager->GetSettings("3DSpatialPlugin");
        const bool advanced = settings.is_object() && settings.contains("custom_controller_advanced")
                              && settings["custom_controller_advanced"].is_boolean()
                              && settings["custom_controller_advanced"].get<bool>();
        advanced_check_->setChecked(advanced);
        connect(advanced_check_, &QCheckBox::toggled, this, [this](bool on) {
            ApplyEditorMode(on);
            nlohmann::json saved = resource_manager->GetSettings("3DSpatialPlugin");
            if(!saved.is_object())
            {
                saved = nlohmann::json::object();
            }
            saved["custom_controller_advanced"] = on;
            resource_manager->SetSettings("3DSpatialPlugin", saved);
            resource_manager->SaveSettings();
        });
    }
    summary_label = ui->summaryLabel;
    PluginUiApplyBoldLabel(summary_label);
    PluginUiApplyMutedSecondaryLabel(ui->helpLabel->label());

    name_edit         = ui->nameEdit;
    category_combo_   = ui->categoryCombo;
    brand_edit_       = ui->brandEdit;
    model_edit_       = ui->modelEdit;
    PopulatePresetCategoryCombo();

    /* Light output, under the model: how bright the whole device is at full white. */
    {
        light_output_spin_ = new QDoubleSpinBox(this);
        light_output_spin_->setRange(0.0, 100000.0);
        light_output_spin_->setDecimals(0);
        light_output_spin_->setSingleStep(10.0);
        light_output_spin_->setSuffix(QStringLiteral(" lm"));
        light_output_spin_->setSpecialValueText(tr("Auto"));
        light_output_spin_->setValue(0.0);
        light_output_spin_->setToolTip(
            tr("Light output of the whole device at full white, in lumens (from the spec sheet). "
               "Real light and Emitter + relay use it so bright devices light the room more. "
               "Auto = a typical figure for this kind of device (keyboard key ~0.8 lm, strip LED ~5 lm)."));
        QLabel* light_label = new QLabel(tr("Light"), this);
        light_label->setToolTip(light_output_spin_->toolTip());
        ui->controllerForm->addRow(light_label, light_output_spin_);
    }
    leds_per_section_combo = ui->ledsPerSectionCombo;
    layer_depth_spin  = ui->layerDepthSpin;
    fit_layout_button  = ui->fitLayoutButton;
    reset_view_button_ = ui->resetViewButton;

    /* Compact top-bar dims stay plain spins — spin-over-slider is too heavy here. */
    width_spin  = ui->widthSpin;
    height_spin = ui->heightSpin;
    depth_spin  = ui->depthSpin;

    connect(width_spin, QOverload<int>::of(&QSpinBox::valueChanged), this, &CustomControllerDialog::dimensionChanged);
    connect(height_spin, QOverload<int>::of(&QSpinBox::valueChanged), this, &CustomControllerDialog::dimensionChanged);
    connect(depth_spin, QOverload<int>::of(&QSpinBox::valueChanged), this, &CustomControllerDialog::dimensionChanged);
    connect(leds_per_section_combo, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            [this](int) { syncPreviewLayoutIfVisible(); });
    connect(layer_depth_spin, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this,
            &CustomControllerDialog::layerDepthChanged);
    connect(fit_layout_button, &QPushButton::clicked, this, &CustomControllerDialog::fitDeviceLayoutClicked);
    connect(reset_view_button_, &QPushButton::clicked, this, &CustomControllerDialog::resetGridViewClicked);

    EnsureDialogGridSizeArrays();

    PluginUiApplyBoldLabel(ui->devicesHeading);

    QLabel* fill_order_caption = new QLabel(tr("Strip fill (default for linear zones):"), ui->leftPanel);
    fill_order_caption->setObjectName(QStringLiteral("fillOrderCaption"));
    PluginUiApplyMutedSecondaryLabel(fill_order_caption);

    fill_order_combo = new QComboBox(ui->leftPanel);
    fill_order_combo->setObjectName(QStringLiteral("fillOrderCombo"));
    for(int o = 0; o < (int)MatrixWiringOrder::Count; o++)
    {
        fill_order_combo->addItem(QString::fromUtf8(MatrixWiringOrderName(static_cast<MatrixWiringOrder>(o))));
    }
    fill_order_combo->setCurrentIndex((int)MatrixWiringOrder::HorizontalTopLeftZigzag);
    fill_order_combo->setToolTip(tr(
        "Default serpentine order when adding a linear / strip zone.\n"
        "You are also asked when you assign a device or zone.\n"
        "Same presets as OpenRGB's Matrix Map Editor.\n"
        "Zones with an OpenRGB matrix map import that layout instead (key labels, unused holes)."));
    const int device_list_index = ui->leftLayout->indexOf(ui->deviceListHost);
    ui->leftLayout->insertWidget(device_list_index, fill_order_caption);
    ui->leftLayout->insertWidget(device_list_index + 1, fill_order_combo);

    device_list = new CustomControllerDeviceList(ui->leftPanel);
    ui->deviceListLayout->addWidget(device_list, 1);
    connect(device_list, &CustomControllerDeviceList::selectionChanged, this,
            &CustomControllerDialog::sourceSelectionChanged);
    connect(device_list, &CustomControllerDeviceList::enableToggled, this,
            &CustomControllerDialog::sourceEnableToggled);

    identify_button = ui->identifyButton;
    connect(identify_button, &QPushButton::clicked, this, &CustomControllerDialog::identifySelectionClicked);

    clear_button            = ui->clearButton;
    copy_button             = ui->copyButton;
    cut_button              = ui->cutButton;
    paste_button            = ui->pasteButton;
    undo_button_            = ui->undoButton;
    redo_button_            = ui->redoButton;
    remove_from_grid_button = ui->removeFromGridButton;
    connect(clear_button, &QPushButton::clicked, this, &CustomControllerDialog::clearCellClicked);
    connect(copy_button, &QPushButton::clicked, this, &CustomControllerDialog::copySelectionClicked);
    connect(cut_button, &QPushButton::clicked, this, &CustomControllerDialog::cutSelectionClicked);
    connect(paste_button, &QPushButton::clicked, this, &CustomControllerDialog::pasteSelectionClicked);
    if(undo_button_)
    {
        connect(undo_button_, &QPushButton::clicked, this, &CustomControllerDialog::undoClicked);
    }
    if(redo_button_)
    {
        connect(redo_button_, &QPushButton::clicked, this, &CustomControllerDialog::redoClicked);
    }
    connect(remove_from_grid_button, &QPushButton::clicked, this, &CustomControllerDialog::removeAllLedsClicked);
    connect(ui->addLightBlockerButton, &QPushButton::clicked, this, &CustomControllerDialog::addLightBlockerClicked);

    QFrame* left_wrapped = PluginUiWrapInSettingsPanel(ui->leftPanel, 8);
    ui->mainSplitter->insertWidget(0, left_wrapped);

    PluginUiApplyBoldLabel(ui->canvasHeading);
    layer_tabs = ui->layerTabs;
    /* Flat tab bar now, so the double-click below is connected to the bar that stays. */
    PluginTabWidgetAccess::Adopt(layer_tabs);
    connect(layer_tabs, QOverload<int>::of(&QTabWidget::currentChanged), this, &CustomControllerDialog::layerTabChanged);
    connect(layer_tabs->tabBar(), &QTabBar::tabBarDoubleClicked, this, &CustomControllerDialog::layerTabDoubleClicked);
    {
        /* The 3D view lives inside the editor, swapped with the grid. As a separate window it left
           the editor undrawn but still taking every click. Created before the editor is shown. */
        const int tabs_index = ui->centerLayout->indexOf(layer_tabs);
        ui->centerLayout->removeWidget(layer_tabs);
        view_stack_ = new QStackedWidget(ui->centerPanel);
        view_stack_->addWidget(layer_tabs);
        preview_dialog = new CustomControllerPreviewDialog(view_stack_);
        preview_dialog->SetEmbedded();
        view_stack_->addWidget(preview_dialog);
        view_stack_->setCurrentIndex(0);
        ui->centerLayout->insertWidget(tabs_index, view_stack_, 1);
        ui->previewButton->setCheckable(true);
        ui->previewButton->setText(tr("3D view"));
        ui->previewButton->setToolTip(tr("Swap the grid for a 3D view of the layout (drag to orbit, wheel to zoom). "
                                         "Press again to go back to the grid."));
    }
    layer_tabs->setToolTip(tr("Double-click a layer tab to rename it."));

    layout_grid = new CustomControllerLayoutGrid();
    layout_grid->setMinimumHeight(280);
    layout_grid->SetSelectionColor(PluginUiGridSelectionColor(layout_grid));
    connect(layout_grid, &CustomControllerLayoutGrid::cellClicked,
            this, &CustomControllerDialog::gridCellClicked);
    connect(layout_grid, &CustomControllerLayoutGrid::cellDoubleClicked,
            this, &CustomControllerDialog::gridCellDoubleClicked);
    connect(layout_grid, &CustomControllerLayoutGrid::selectionChanged,
            this, &CustomControllerDialog::gridSelectionChanged);
    connect(layout_grid, &CustomControllerLayoutGrid::contextMenuRequested,
            this, &CustomControllerDialog::gridContextMenuRequested);
    connect(layout_grid, &CustomControllerLayoutGrid::columnWidthChanged,
            this, &CustomControllerDialog::gridColumnWidthChanged);
    connect(layout_grid, &CustomControllerLayoutGrid::rowHeightChanged,
            this, &CustomControllerDialog::gridRowHeightChanged);
    connect(layout_grid, &CustomControllerLayoutGrid::gridLineResizeEnded,
            this, &CustomControllerDialog::gridLineResizeEnded);
    connect(layout_grid, &CustomControllerLayoutGrid::cellContentsDropped,
            this, &CustomControllerDialog::cellContentsDropped);
    connect(layout_grid, &CustomControllerLayoutGrid::cellContentsNudged,
            this, &CustomControllerDialog::cellContentsNudged);
    connect(layout_grid, &CustomControllerLayoutGrid::columnHeaderClicked,
            this, &CustomControllerDialog::gridColumnHeaderClicked);
    connect(layout_grid, &CustomControllerLayoutGrid::rowHeaderClicked,
            this, &CustomControllerDialog::gridRowHeaderClicked);


    connect(ui->addLayerButton, &QPushButton::clicked, this, &CustomControllerDialog::addLayerClicked);
    connect(ui->removeLayerButton, &QPushButton::clicked, this, &CustomControllerDialog::removeLayerClicked);
    RebuildLayerTabs();
    SyncLayerDepthSpinFromCurrentLayer();

    cell_info_label = ui->cellInfoLabel;
    /* Long "Selected ... Assigned ..." text wraps instead of widening the right panel past the window. */
    cell_info_label->setWordWrap(true);
    cell_info_label->setMinimumWidth(0);
    ui->transformHelp->setWordWrap(true);
    PluginUiApplyMutedSecondaryLabel(cell_info_label);

    transform_group         = ui->transformGroup;
    rotate_90_button        = ui->rotate90Button;
    rotate_180_button       = ui->rotate180Button;
    rotate_270_button       = ui->rotate270Button;
    flip_horizontal_button  = ui->flipHorizontalButton;
    flip_vertical_button    = ui->flipVerticalButton;
    PluginUiApplyMutedSecondaryLabel(ui->transformHelp);
    connect(rotate_90_button, &QPushButton::clicked, this, &CustomControllerDialog::rotateGrid90);
    connect(rotate_180_button, &QPushButton::clicked, this, &CustomControllerDialog::rotateGrid180);
    connect(rotate_270_button, &QPushButton::clicked, this, &CustomControllerDialog::rotateGrid270);
    connect(flip_horizontal_button, &QPushButton::clicked, this, &CustomControllerDialog::flipGridHorizontal);
    connect(flip_vertical_button, &QPushButton::clicked, this, &CustomControllerDialog::flipGridVertical);

    QFrame* center_wrapped = PluginUiWrapInSettingsPanel(ui->centerPanel, 8);
    ui->mainSplitter->insertWidget(1, center_wrapped);
    /* Right: the controller, grid, selection, rotate and view tiles in one scrolling card. */
    QScrollArea* right_scroll = new QScrollArea(this);
    right_scroll->setFrameShape(QFrame::NoFrame);
    right_scroll->setWidgetResizable(true);
    right_scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    right_scroll->setWidget(ui->rightPanel);
    QFrame* right_wrapped = PluginUiWrapInSettingsPanel(right_scroll, 8);
    right_wrapped->setMinimumWidth(280);
    ui->mainSplitter->insertWidget(2, right_wrapped);
    ui->mainSplitter->setStretchFactor(0, 0);
    ui->mainSplitter->setStretchFactor(1, 1);
    ui->mainSplitter->setStretchFactor(2, 0);
    ui->mainSplitter->setSizes({240, 640, 300});

    /* Spare height goes to the devices / canvas area. Without a stretch here the title,
       summary and help lines shared it and opened large gaps above the canvas. */
    ui->mainLayout->setStretchFactor(ui->mainSplitter, 1);
    for(QWidget* header : {static_cast<QWidget*>(ui->titleLabel), static_cast<QWidget*>(ui->summaryLabel),
                           static_cast<QWidget*>(ui->helpLabel)})
    {
        header->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Maximum);
    }

    save_button = ui->saveButton;
    PluginUiApplyPrimaryButton(save_button);
    connect(ui->previewButton, &QPushButton::clicked, this, &CustomControllerDialog::showPreview3dClicked);
    connect(save_button, &QPushButton::clicked, this, &CustomControllerDialog::saveClicked);
    connect(ui->cancelButton, &QPushButton::clicked, this, &QDialog::reject);

    device_list->rebuild(resource_manager, this);

    color_refresh_timer = new QTimer(this);
    color_refresh_timer->setTimerType(Qt::CoarseTimer);
    color_refresh_timer->setInterval(250);
    connect(color_refresh_timer, &QTimer::timeout, this, &CustomControllerDialog::refresh_colors);

    QShortcut* save_shortcut = new QShortcut(QKeySequence::Save, this);
    connect(save_shortcut, &QShortcut::activated, this, &CustomControllerDialog::saveClicked);
    QShortcut* escape_shortcut = new QShortcut(QKeySequence(Qt::Key_Escape), this);
    connect(escape_shortcut, &QShortcut::activated, this, &QDialog::reject);
    QShortcut* delete_shortcut = new QShortcut(QKeySequence::Delete, this);
    connect(delete_shortcut, &QShortcut::activated, this, &CustomControllerDialog::clearCellClicked);
    /* The Mac "delete" key is Backspace; QKeySequence::Delete there is only fn+delete. */
    QShortcut* backspace_shortcut = new QShortcut(QKeySequence(Qt::Key_Backspace), this);
    connect(backspace_shortcut, &QShortcut::activated, this, &CustomControllerDialog::clearCellClicked);
    QShortcut* copy_shortcut = new QShortcut(QKeySequence::Copy, this);
    connect(copy_shortcut, &QShortcut::activated, this, &CustomControllerDialog::copySelectionClicked);
    QShortcut* cut_shortcut = new QShortcut(QKeySequence::Cut, this);
    connect(cut_shortcut, &QShortcut::activated, this, &CustomControllerDialog::cutSelectionClicked);
    QShortcut* paste_shortcut = new QShortcut(QKeySequence::Paste, this);
    connect(paste_shortcut, &QShortcut::activated, this, &CustomControllerDialog::pasteSelectionClicked);
    QShortcut* undo_shortcut = new QShortcut(QKeySequence::Undo, this);
    connect(undo_shortcut, &QShortcut::activated, this, &CustomControllerDialog::undoClicked);
    QShortcut* redo_shortcut = new QShortcut(QKeySequence::Redo, this);
    connect(redo_shortcut, &QShortcut::activated, this, &CustomControllerDialog::redoClicked);
    QShortcut* redo_shortcut_y = new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_Y), this);
    connect(redo_shortcut_y, &QShortcut::activated, this, &CustomControllerDialog::redoClicked);
    edit_shortcuts_ = {save_shortcut, delete_shortcut, backspace_shortcut, cut_shortcut, paste_shortcut,
                       undo_shortcut, redo_shortcut, redo_shortcut_y};

    if(paste_button)
    {
        paste_button->setEnabled(false);
    }

    EnsureGridAnchorSelected();
    UpdateGridDisplay();
    UpdateIdentifyButtonUi();
    refreshDeviceList();
    ResetHistoryFromCurrent();
}

void CustomControllerDialog::addLayerClicked()
{
    if(!depth_spin)
    {
        return;
    }

    if(depth_spin->value() < depth_spin->maximum())
    {
        depth_spin->setValue(depth_spin->value() + 1);
    }
}

void CustomControllerDialog::removeLayerClicked()
{
    if(!depth_spin || depth_spin->value() <= 1)
    {
        return;
    }

    depth_spin->setValue(depth_spin->value() - 1);
}

void CustomControllerDialog::layerTabChanged(int index)
{
    if(index < 0)
    {
        return;
    }

    current_layer = index;
    AttachLayoutGridToLayerTab(index);
    SyncLayerDepthSpinFromCurrentLayer();
    UpdateGridDisplay();
    UpdateIdentifyButtonUi();
    if(device_list)
    {
        device_list->refreshEnableButtonsOnly();
    }
}

void CustomControllerDialog::layerTabDoubleClicked(int index)
{
    if(index < 0 || !layer_tabs || !editable_)
    {
        return;
    }

    EnsureLayerNamesArray();
    if(index >= static_cast<int>(layer_names_.size()))
    {
        return;
    }

    const QString current = QString::fromStdString(layer_names_[static_cast<size_t>(index)]);
    bool ok             = false;
    const QString name  = QInputDialog::getText(this,
                                               tr("Rename layer"),
                                               tr("Layer name:"),
                                               QLineEdit::Normal,
                                               current,
                                               &ok);
    if(!ok)
    {
        return;
    }

    const QString trimmed = name.trimmed();
    if(trimmed.isEmpty())
    {
        return;
    }

    RecordUndoPoint();
    layer_names_[static_cast<size_t>(index)] = trimmed.toStdString();
    layer_tabs->setTabText(index, trimmed);
    UpdateSummaryLabel();
    CommitHistoryBaseline();
}

void CustomControllerDialog::dimensionChanged()
{
    const int new_width = width_spin->value();
    const int new_height = height_spin->value();
    const int new_depth = depth_spin->value();

    if(!applying_history_)
    {
        /* Shrinking that would drop LEDs or blockers asks first; No puts the size back. */
        size_t lost_leds = 0;
        for(const GridLEDMapping& m : led_mappings)
        {
            if(m.x >= new_width || m.y >= new_height || m.z >= new_depth)
            {
                lost_leds++;
            }
        }
        const std::unordered_set<uint64_t> saved_blockers = light_blocker_cells_;
        TrimLightBlockerCells(new_width, new_height, new_depth);
        const size_t lost_blockers = saved_blockers.size() - light_blocker_cells_.size();
        light_blocker_cells_ = saved_blockers;
        if(lost_leds > 0 || lost_blockers > 0)
        {
            const QMessageBox::StandardButton answer = QMessageBox::question(
                this, tr("Remove from the grid?"),
                tr("This size removes %1 LED(s) and %2 light blocker cell(s) that sit outside it. Continue?")
                    .arg(static_cast<qlonglong>(lost_leds)).arg(static_cast<qlonglong>(lost_blockers)),
                QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
            if(answer != QMessageBox::Yes)
            {
                const CustomControllerHistorySnapshot restore = history_.Baseline();
                ApplyHistorySnapshot(restore);
                return;
            }
        }
        RecordUndoPoint();
    }

    auto trim_out_of_bounds = [&](std::vector<GridLEDMapping>& mappings) -> size_t
    {
        size_t count = 0;
        for(std::vector<GridLEDMapping>::iterator it = mappings.begin(); it != mappings.end();)
        {
            if(it->x >= new_width || it->y >= new_height || it->z >= new_depth)
            {
                it = mappings.erase(it);
                count++;
            }
            else
            {
                    ++it;
            }
        }
        return count;
    };

    trim_out_of_bounds(led_mappings);
    TrimLightBlockerCells(new_width, new_height, new_depth);
    TrimMatrixHoleCells(new_width, new_height, new_depth);

    if(current_layer >= new_depth)
    {
        current_layer = new_depth - 1;
        if(layer_tabs)
        {
            layer_tabs->setCurrentIndex(current_layer);
        }
    }
    const int prev_tab_count = layer_tabs->count();
    RebuildLayerTabs();
    if(new_depth > prev_tab_count)
    {
        current_layer = new_depth - 1;
        layer_tabs->setCurrentIndex(current_layer);
        AttachLayoutGridToLayerTab(current_layer);
    }
    EnsureDialogGridSizeArrays();
    SyncLayerDepthSpinFromCurrentLayer();
    EnsureLayerNamesArray();
    UpdateGridDisplay();
    UpdateCellInfo();
    refreshDeviceList();

    if(!applying_history_)
    {
        CommitHistoryBaseline();
    }
}

void CustomControllerDialog::AttachLayoutGridToLayerTab(int layer_index)
{
    if(!layout_grid || !layer_tabs || layer_index < 0 || layer_index >= layer_tabs->count())
    {
        return;
    }

    layout_grid->setParent(nullptr);

    QWidget* tab = layer_tabs->widget(layer_index);
    if(!tab)
    {
        return;
    }

    QVBoxLayout* layout = qobject_cast<QVBoxLayout*>(tab->layout());
    if(!layout)
    {
        layout = NewCustomControllerLayerTabLayout(tab);
    }

    layout->addWidget(layout_grid, 1);
}

void CustomControllerDialog::UpdateLayerTabControls()
{
    if(ui->removeLayerButton)
    {
        ui->removeLayerButton->setEnabled(depth_spin && depth_spin->value() > 1);
    }
    if(ui->addLayerButton && depth_spin)
    {
        ui->addLayerButton->setEnabled(depth_spin->value() < depth_spin->maximum());
    }
}

void CustomControllerDialog::RebuildLayerTabs()
{
    if(!layer_tabs || !depth_spin)
    {
        return;
    }

    const int old_layer     = current_layer;
    const int current_count = layer_tabs->count();
    const int new_depth     = depth_spin->value();

    if(layout_grid)
    {
        layout_grid->setParent(nullptr);
    }

    if(new_depth > current_count)
    {
        for(int i = current_count; i < new_depth; i++)
        {
            QWidget* tab = new QWidget();
            NewCustomControllerLayerTabLayout(tab);
            layer_tabs->addTab(tab, LayerTabLabel(i));
        }
    }
    else if(new_depth < current_count)
    {
        while(layer_tabs->count() > new_depth)
        {
            const int last_idx = layer_tabs->count() - 1;
            QWidget* tab = layer_tabs->widget(last_idx);
            layer_tabs->removeTab(last_idx);
            delete tab;
        }
    }

    EnsureLayerNamesArray();
    for(int i = 0; i < layer_tabs->count(); ++i)
    {
        layer_tabs->setTabText(i, LayerTabLabel(i));
    }

    const int target_layer = (old_layer < new_depth) ? old_layer : std::max(0, new_depth - 1);
    current_layer = target_layer;

    if(layer_tabs->currentIndex() != target_layer)
    {
        layer_tabs->blockSignals(true);
        layer_tabs->setCurrentIndex(target_layer);
        layer_tabs->blockSignals(false);
    }

    AttachLayoutGridToLayerTab(target_layer);
    UpdateLayerTabControls();
}

std::vector<CustomControllerLightBlocker> CustomControllerDialog::GetLightBlockers() const
{
    std::vector<CustomControllerLightBlocker> blockers;
    blockers.reserve(light_blocker_cells_.size());
    for(const uint64_t key : light_blocker_cells_)
    {
        CustomControllerLightBlocker blocker{};
        DecodeGridCellKey3D(key, &blocker.x, &blocker.y, &blocker.z);
        blockers.push_back(blocker);
    }
    return blockers;
}

QString CustomControllerDialog::GetControllerName() const
{
    return name_edit->text();
}

QString CustomControllerDialog::GetPresetCategory() const
{
    if(!category_combo_)
    {
        return {};
    }
    const QString data = category_combo_->currentData().toString();
    return data.isEmpty() ? category_combo_->currentText().trimmed() : data;
}

QString CustomControllerDialog::GetPresetBrand() const
{
    return brand_edit_ ? brand_edit_->text().trimmed() : QString();
}

QString CustomControllerDialog::GetPresetModel() const
{
    return model_edit_ ? model_edit_->text().trimmed() : QString();
}

float CustomControllerDialog::GetLightOutputLm() const
{
    return light_output_spin_ ? (float)light_output_spin_->value() : 0.0f;
}

void CustomControllerDialog::SetLightOutputLm(float lm)
{
    if(light_output_spin_)
    {
        light_output_spin_->setValue(std::max(0.0f, lm));
    }
}

void CustomControllerDialog::PopulatePresetCategoryCombo()
{
    if(!category_combo_)
    {
        return;
    }
    const QSignalBlocker block(category_combo_);
    category_combo_->clear();
    struct Entry
    {
        const char* label;
        const char* category;
    };
    /* Labels match presets folders; data is JSON taxonomy slug. */
    static const Entry kEntries[] = {
        {"Keyboards", "keyboards"},
        {"Mice", "mouses"},
        {"Fans", "fans"},
        {"Graphics cards", "graphics_cards"},
        {"CPU coolers", "cpu_cooler"},
        {"Motherboards", "motherboard"},
        {"Speakers", "speakers"},
        {"Headsets", "headsets"},
        {"Cases", "cases"},
        {"Monitors", "monitors"},
        {"LED strips", "ledstrips"},
        {"Other", "other"},
    };
    for(const Entry& entry : kEntries)
    {
        category_combo_->addItem(QString::fromUtf8(entry.label), QString::fromUtf8(entry.category));
    }
}

void CustomControllerDialog::SetPresetMetaFields(const std::string& category,
                                                 const std::string& brand,
                                                 const std::string& model)
{
    if(category_combo_)
    {
        const QSignalBlocker block(category_combo_);
        int idx = category_combo_->findData(QString::fromStdString(category));
        if(idx < 0 && !category.empty())
        {
            category_combo_->addItem(QString::fromStdString(category), QString::fromStdString(category));
            idx = category_combo_->count() - 1;
        }
        if(idx >= 0)
        {
            category_combo_->setCurrentIndex(idx);
        }
    }
    if(brand_edit_)
    {
        brand_edit_->setText(QString::fromStdString(brand));
    }
    if(model_edit_)
    {
        model_edit_->setText(QString::fromStdString(model));
    }
}

void CustomControllerDialog::AutofillPresetMetaFromMappings()
{
    RGBControllerInterface* primary = nullptr;
    for(const GridLEDMapping& mapping : led_mappings)
    {
        if(!mapping.controller)
        {
            continue;
        }
        if(!primary)
        {
            primary = mapping.controller;
        }
        else if(primary != mapping.controller)
        {
            return;
        }
    }
    if(!primary)
    {
        return;
    }

    const bool fresh_meta = GetPresetBrand().isEmpty() && GetPresetModel().isEmpty();
    if(fresh_meta || GetPresetCategory().isEmpty() || GetPresetCategory() == QStringLiteral("other"))
    {
        SetPresetMetaFields(VirtualController3D::InferCategoryFromDevice(primary),
                            GetPresetBrand().toStdString(),
                            GetPresetModel().toStdString());
    }
    if(GetPresetBrand().isEmpty() && brand_edit_)
    {
        brand_edit_->setText(QString::fromStdString(VirtualController3D::InferBrandFromDevice(primary)));
    }
    if(GetPresetModel().isEmpty() && model_edit_)
    {
        model_edit_->setText(QString::fromStdString(VirtualController3D::InferModelFromDevice(primary)));
    }
}

int CustomControllerDialog::GetGridWidth() const
{
    return width_spin->value();
}

int CustomControllerDialog::GetGridHeight() const
{
    return height_spin->value();
}

int CustomControllerDialog::GetGridDepth() const
{
    return depth_spin->value();
}

float CustomControllerDialog::GetSpacingX() const
{
    EnsureDialogGridSizeArrays();
    if(!column_widths_mm_.empty())
    {
        return column_widths_mm_.front();
    }
    return CustomControllerGridLayoutMath::kDefaultCellSizeMm;
}

float CustomControllerDialog::GetSpacingY() const
{
    EnsureDialogGridSizeArrays();
    if(!row_heights_mm_.empty())
    {
        return row_heights_mm_.front();
    }
    return CustomControllerGridLayoutMath::kDefaultCellSizeMm;
}

float CustomControllerDialog::GetSpacingZ() const
{
    EnsureDialogGridSizeArrays();
    if(current_layer >= 0 && current_layer < static_cast<int>(layer_depths_mm_.size()))
    {
        return layer_depths_mm_[static_cast<size_t>(current_layer)];
    }
    if(!layer_depths_mm_.empty())
    {
        return layer_depths_mm_.front();
    }
    return CustomControllerGridLayoutMath::kDefaultCellSizeMm;
}

std::vector<float> CustomControllerDialog::GetColumnWidthsMm() const
{
    EnsureDialogGridSizeArrays();
    return column_widths_mm_;
}

std::vector<float> CustomControllerDialog::GetRowHeightsMm() const
{
    EnsureDialogGridSizeArrays();
    return row_heights_mm_;
}

std::vector<float> CustomControllerDialog::GetLayerDepthsMm() const
{
    EnsureDialogGridSizeArrays();
    return layer_depths_mm_;
}

std::vector<std::string> CustomControllerDialog::GetLayerNames() const
{
    EnsureLayerNamesArray();
    return layer_names_;
}

int CustomControllerDialog::GetLedsPerCluster() const
{
    if(!leds_per_section_combo)
    {
        return 1;
    }
    return (leds_per_section_combo->currentIndex() > 0) ? 3 : 1;
}

void CustomControllerDialog::EnsureDialogGridSizeArrays() const
{
    if(!width_spin || !height_spin || !depth_spin)
    {
        return;
    }

    const int grid_w = width_spin->value();
    const int grid_h = height_spin->value();
    const int grid_d = depth_spin->value();
    const float default_size = CustomControllerGridLayoutMath::kDefaultCellSizeMm;
    float new_layer_depth    = default_size;
    if(!layer_depths_mm_.empty())
    {
        new_layer_depth = layer_depths_mm_.back();
    }

    while(static_cast<int>(column_widths_mm_.size()) < grid_w)
    {
        column_widths_mm_.push_back(default_size);
    }
    while(static_cast<int>(column_widths_mm_.size()) > grid_w)
    {
        column_widths_mm_.pop_back();
    }

    while(static_cast<int>(row_heights_mm_.size()) < grid_h)
    {
        row_heights_mm_.push_back(default_size);
    }
    while(static_cast<int>(row_heights_mm_.size()) > grid_h)
    {
        row_heights_mm_.pop_back();
    }

    while(static_cast<int>(layer_depths_mm_.size()) < grid_d)
    {
        layer_depths_mm_.push_back(new_layer_depth);
    }
    while(static_cast<int>(layer_depths_mm_.size()) > grid_d)
    {
        layer_depths_mm_.pop_back();
    }
}

void CustomControllerDialog::EnsureLayerNamesArray() const
{
    if(!depth_spin)
    {
        return;
    }

    const int grid_d = depth_spin->value();
    while(static_cast<int>(layer_names_.size()) < grid_d)
    {
        layer_names_.push_back(tr("Layer %1").arg(layer_names_.size() + 1).toStdString());
    }
    while(static_cast<int>(layer_names_.size()) > grid_d)
    {
        layer_names_.pop_back();
    }
}

QString CustomControllerDialog::LayerTabLabel(int layer_index) const
{
    EnsureLayerNamesArray();
    if(layer_index >= 0 && layer_index < static_cast<int>(layer_names_.size()))
    {
        const QString name = QString::fromStdString(layer_names_[static_cast<size_t>(layer_index)]).trimmed();
        if(!name.isEmpty())
        {
            return name;
        }
    }
    return tr("Layer %1").arg(layer_index + 1);
}

QVector<float> CustomControllerDialog::ColumnWidthsQVector() const
{
    EnsureDialogGridSizeArrays();
    QVector<float> widths;
    widths.reserve(static_cast<int>(column_widths_mm_.size()));
    for(float width : column_widths_mm_)
    {
        widths.append(width);
    }
    return widths;
}

QVector<float> CustomControllerDialog::RowHeightsQVector() const
{
    EnsureDialogGridSizeArrays();
    QVector<float> heights;
    heights.reserve(static_cast<int>(row_heights_mm_.size()));
    for(float height : row_heights_mm_)
    {
        heights.append(height);
    }
    return heights;
}

void CustomControllerDialog::SyncLayerDepthSpinFromCurrentLayer() const
{
    if(!layer_depth_spin)
    {
        return;
    }

    EnsureDialogGridSizeArrays();
    float depth = CustomControllerGridLayoutMath::kDefaultCellSizeMm;
    if(current_layer >= 0 && current_layer < static_cast<int>(layer_depths_mm_.size()))
    {
        depth = layer_depths_mm_[static_cast<size_t>(current_layer)];
    }

    const QSignalBlocker blocker(layer_depth_spin);
    layer_depth_spin->setValue(depth);
}

void CustomControllerDialog::layerDepthChanged(double value_mm)
{
    EnsureDialogGridSizeArrays();
    if(current_layer < 0 || current_layer >= static_cast<int>(layer_depths_mm_.size()))
    {
        return;
    }

    if(!applying_history_)
    {
        RecordUndoPoint();
    }
    layer_depths_mm_[static_cast<size_t>(current_layer)] = static_cast<float>(value_mm);
    syncPreviewLayoutIfVisible();
    if(!applying_history_)
    {
        CommitHistoryBaseline();
    }
}

void CustomControllerDialog::gridColumnWidthChanged(int column, float width_mm)
{
    EnsureDialogGridSizeArrays();
    if(column < 0 || column >= static_cast<int>(column_widths_mm_.size()))
    {
        return;
    }

    if(!applying_history_ && !resize_history_pushed_)
    {
        RecordUndoPoint();
        resize_history_pushed_ = true;
    }
    column_widths_mm_[static_cast<size_t>(column)] = width_mm;
}

void CustomControllerDialog::gridRowHeightChanged(int row, float height_mm)
{
    EnsureDialogGridSizeArrays();
    if(row < 0 || row >= static_cast<int>(row_heights_mm_.size()))
    {
        return;
    }

    if(!applying_history_ && !resize_history_pushed_)
    {
        RecordUndoPoint();
        resize_history_pushed_ = true;
    }
    row_heights_mm_[static_cast<size_t>(row)] = height_mm;
}

void CustomControllerDialog::gridLineResizeEnded()
{
    if(resize_history_pushed_)
    {
        CommitHistoryBaseline();
        resize_history_pushed_ = false;
    }
    syncPreviewLayoutIfVisible();
}

void CustomControllerDialog::cellContentsDropped(int from_column, int from_row, int to_column, int to_row)
{
    if(MoveCellContents(from_column, from_row, to_column, to_row))
    {
        if(layout_grid)
        {
            layout_grid->SelectCellAt(to_column, to_row);
        }
        selected_col = to_column;
        selected_row = to_row;
    }
    else if(layout_grid)
    {
        layout_grid->SelectCellAt(from_column, from_row);
        selected_col = from_column;
        selected_row = from_row;
        RefreshSelectionFillTints();
        UpdateCellInfo();
        if(device_list)
        {
            device_list->refreshEnableButtonsOnly();
        }
    }
}

void CustomControllerDialog::cellContentsNudged(int delta_column, int delta_row)
{
    const std::set<std::pair<int, int>> selected = SelectedGridCells();
    if(selected.size() != 1)
    {
        return;
    }
    const std::pair<int, int> from = *selected.begin();
    const int to_col = from.first + delta_column;
    const int to_row = from.second + delta_row;
    if(to_col < 0 || to_row < 0
       || to_col >= width_spin->value()
       || to_row >= height_spin->value())
    {
        return;
    }
    if(MoveCellContents(from.first, from.second, to_col, to_row) && layout_grid)
    {
        layout_grid->SelectCellAt(to_col, to_row);
        selected_col = to_col;
        selected_row = to_row;
    }
}

bool CustomControllerDialog::MoveCellContents(int from_col, int from_row, int to_col, int to_row)
{
    if(from_col == to_col && from_row == to_row)
    {
        return false;
    }
    if(from_col < 0 || from_row < 0 || to_col < 0 || to_row < 0
       || !width_spin || !height_spin
       || from_col >= width_spin->value() || from_row >= height_spin->value()
       || to_col >= width_spin->value() || to_row >= height_spin->value())
    {
        return false;
    }
    if(IsMatrixHoleCell(to_col, to_row))
    {
        return false;
    }

    std::vector<GridLEDMapping> from_mappings;
    std::vector<GridLEDMapping> to_mappings;
    CollectMappingsAtCell(led_mappings, from_col, from_row, current_layer, from_mappings);
    CollectMappingsAtCell(led_mappings, to_col, to_row, current_layer, to_mappings);

    const bool from_blocker = IsLightBlockerCell(from_col, from_row, current_layer);
    const bool to_blocker = IsLightBlockerCell(to_col, to_row, current_layer);

    if(from_mappings.empty() && !from_blocker)
    {
        return false;
    }

    RecordUndoPoint();

    RemoveMappingsAtCell(led_mappings, from_col, from_row, current_layer);
    RemoveMappingsAtCell(led_mappings, to_col, to_row, current_layer);
    light_blocker_cells_.erase(GridCellKey3D(from_col, from_row, current_layer));
    light_blocker_cells_.erase(GridCellKey3D(to_col, to_row, current_layer));

    for(GridLEDMapping mapping : from_mappings)
    {
        mapping.x = to_col;
        mapping.y = to_row;
        mapping.z = current_layer;
        led_mappings.push_back(mapping);
    }
    for(GridLEDMapping mapping : to_mappings)
    {
        mapping.x = from_col;
        mapping.y = from_row;
        mapping.z = current_layer;
        led_mappings.push_back(mapping);
    }
    if(from_blocker)
    {
        light_blocker_cells_.insert(GridCellKey3D(to_col, to_row, current_layer));
    }
    if(to_blocker)
    {
        light_blocker_cells_.insert(GridCellKey3D(from_col, from_row, current_layer));
    }

    CommitHistoryBaseline();
    RefreshCellsVisuals({std::make_pair(from_col, from_row), std::make_pair(to_col, to_row)});
    UpdateSummaryLabel();
    UpdateCellInfo();
    UpdateIdentifyButtonUi();
    syncPreviewLayoutIfVisible();
    return true;
}

CustomControllerHistorySnapshot CustomControllerDialog::CaptureHistorySnapshot() const
{
    CustomControllerHistorySnapshot snap;
    snap.mappings = led_mappings;
    snap.matrix_holes = matrix_hole_cells;
    snap.light_blockers = light_blocker_cells_;
    snap.column_widths_mm = column_widths_mm_;
    snap.row_heights_mm = row_heights_mm_;
    snap.layer_depths_mm = layer_depths_mm_;
    snap.layer_names = layer_names_;
    snap.width = width_spin ? width_spin->value() : 1;
    snap.height = height_spin ? height_spin->value() : 1;
    snap.depth = depth_spin ? depth_spin->value() : 1;
    snap.leds_per_cluster = GetLedsPerCluster();
    snap.current_layer = current_layer;
    snap.name = name_edit ? name_edit->text().toStdString() : std::string();
    return snap;
}

void CustomControllerDialog::ApplyHistorySnapshot(const CustomControllerHistorySnapshot& snapshot)
{
    applying_history_ = true;

    if(name_edit)
    {
        name_edit->setText(QString::fromStdString(snapshot.name));
    }

    {
        const QSignalBlocker width_block(width_spin);
        const QSignalBlocker height_block(height_spin);
        const QSignalBlocker depth_block(depth_spin);
        const QSignalBlocker leds_block(leds_per_section_combo);
        if(width_spin)
        {
            width_spin->setValue(std::max(1, snapshot.width));
        }
        if(height_spin)
        {
            height_spin->setValue(std::max(1, snapshot.height));
        }
        if(depth_spin)
        {
            depth_spin->setValue(std::max(1, snapshot.depth));
        }
        if(leds_per_section_combo)
        {
            leds_per_section_combo->setCurrentIndex(snapshot.leds_per_cluster > 1 ? 1 : 0);
        }
    }

    led_mappings = snapshot.mappings;
    if(resource_manager)
    {
        std::vector<RGBControllerInterface*> controllers = resource_manager->GetRGBControllers();
        CustomControllerMapping::RebindAll(led_mappings, controllers);
    }
    matrix_hole_cells = snapshot.matrix_holes;
    light_blocker_cells_ = snapshot.light_blockers;
    column_widths_mm_ = snapshot.column_widths_mm;
    row_heights_mm_ = snapshot.row_heights_mm;
    layer_depths_mm_ = snapshot.layer_depths_mm;
    layer_names_ = snapshot.layer_names;
    current_layer = std::clamp(snapshot.current_layer, 0, std::max(0, snapshot.depth - 1));

    EnsureDialogGridSizeArrays();
    EnsureLayerNamesArray();
    RebuildLayerTabs();
    if(layer_tabs)
    {
        layer_tabs->setCurrentIndex(current_layer);
    }
    AttachLayoutGridToLayerTab(current_layer);
    SyncLayerDepthSpinFromCurrentLayer();
    EnsureGridAnchorSelected();
    UpdateGridDisplay();
    UpdateCellInfo();
    UpdateIdentifyButtonUi();
    refreshDeviceList();

    applying_history_ = false;
}

void CustomControllerDialog::RecordUndoPoint()
{
    if(applying_history_)
    {
        return;
    }
    history_.PushUndoFromBaseline();
    UpdateUndoRedoUi();
}

void CustomControllerDialog::CommitHistoryBaseline()
{
    if(applying_history_)
    {
        return;
    }
    history_.CommitBaseline(CaptureHistorySnapshot());
    UpdateUndoRedoUi();
}

void CustomControllerDialog::ResetHistoryFromCurrent()
{
    history_.Clear();
    history_.PushBaseline(CaptureHistorySnapshot());
    resize_history_pushed_ = false;
    UpdateUndoRedoUi();
}

void CustomControllerDialog::UpdateUndoRedoUi()
{
    if(undo_button_)
    {
        undo_button_->setEnabled(history_.CanUndo());
    }
    if(redo_button_)
    {
        redo_button_->setEnabled(history_.CanRedo());
    }
}

void CustomControllerDialog::undoClicked()
{
    if(resize_history_pushed_)
    {
        CommitHistoryBaseline();
        resize_history_pushed_ = false;
    }
    if(!history_.CanUndo())
    {
        return;
    }
    CustomControllerHistorySnapshot restore;
    if(!history_.Undo(CaptureHistorySnapshot(), &restore))
    {
        return;
    }
    ApplyHistorySnapshot(restore);
    UpdateUndoRedoUi();
}

void CustomControllerDialog::redoClicked()
{
    if(resize_history_pushed_)
    {
        CommitHistoryBaseline();
        resize_history_pushed_ = false;
    }
    if(!history_.CanRedo())
    {
        return;
    }
    CustomControllerHistorySnapshot restore;
    if(!history_.Redo(CaptureHistorySnapshot(), &restore))
    {
        return;
    }
    ApplyHistorySnapshot(restore);
    UpdateUndoRedoUi();
}

ColorComboDelegate::ColorComboDelegate(QObject *parent)
    : QStyledItemDelegate(parent)
{
}

void ColorComboDelegate::paint(QPainter *painter, const QStyleOptionViewItem &option,
                              const QModelIndex &index) const
{
    QStyledItemDelegate::paint(painter, option, index);

    if(index.data(Qt::DecorationRole).canConvert<QIcon>())
    {
        QIcon icon = qvariant_cast<QIcon>(index.data(Qt::DecorationRole));
        QRect icon_rect = option.rect;
        icon_rect.setWidth(20);
        icon_rect.adjust(4, 2, 0, -2);

        painter->save();
        painter->setRenderHint(QPainter::Antialiasing);

        QPixmap pixmap = icon.pixmap(icon_rect.size());
        painter->drawPixmap(icon_rect, pixmap);

        painter->restore();
    }
}

QSize ColorComboDelegate::sizeHint(const QStyleOptionViewItem &option,
                                  const QModelIndex &index) const
{
    QSize size = QStyledItemDelegate::sizeHint(option, index);
    size.setHeight(qMax(size.height(), 24));
    return size;
}

