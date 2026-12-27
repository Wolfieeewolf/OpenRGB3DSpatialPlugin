// SPDX-License-Identifier: GPL-2.0-or-later

#include "ActionEditorDialog.h"
#include "ActionCatalog.h"
#include "ActionCurveBar.h"
#include "ActionEditorControllerNames.h"
#include "ActionUserCurves.h"
#include "ActionGradientBar.h"
#include "ActionTimelineWidget.h"
#include "ActionToolBar.h"
#include "ActionUserGradients.h"
#include "PluginSettingsPaths.h"
#include "ActionScript.h"
#include "LEDPosition3D.h"
#include "OpenRGB3DSpatialTab.h"
#include "PluginUiUtils.h"
#include "PluginTheme.h"
#include "PluginCardSection.h"
#include "EffectDoubleSliderRow.h"
#include "EffectSliderRow.h"

#include <QAbstractItemView>
#include <QAction>
#include <QAbstractSpinBox>
#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QFrame>
#include <QHBoxLayout>
#include <QKeySequence>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QListWidgetItem>
#include <QMessageBox>
#include <QPushButton>
#include <QScrollArea>
#include <QSizePolicy>
#include <QSignalBlocker>
#include <QSlider>
#include <QSpinBox>
#include <QSplitter>
#include <QHeaderView>
#include <QTableWidget>
#include <QPropertyAnimation>
#include <QScrollBar>
#include <QEasingCurve>
#include <QTimer>
#include <QToolButton>
#include <QMenu>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

static EffectSliderRow* SliderRow(QSpinBox* spin, const QString& tip, int single_step = 1, int page_step = 10)
{
    EffectSliderRow* row = new EffectSliderRow();
    row->adoptExistingSpin(spin);
    row->slider()->setSingleStep(single_step);
    row->slider()->setPageStep(page_step);
    row->slider()->setToolTip(tip);
    spin->setToolTip(EffectSpinOverSliderTip(tip));
    return row;
}

static EffectDoubleSliderRow* SliderRow(QDoubleSpinBox* spin, const QString& tip)
{
    EffectDoubleSliderRow* row = new EffectDoubleSliderRow();
    row->adoptExistingSpin(spin);
    row->slider()->setToolTip(tip);
    spin->setToolTip(EffectSpinOverSliderTip(tip));
    return row;
}

static QFormLayout* MakeForm()
{
    QFormLayout* form = new QFormLayout();
    form->setContentsMargins(0, 0, 0, 0);
    form->setSpacing(6);
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    return form;
}

static PluginCardSection* MakeCard(const QString& title)
{
    PluginCardSection* card = new PluginCardSection(title);
    card->body()->setSpacing(6);
    card->body()->setContentsMargins(2, 4, 2, 2);
    return card;
}

/** Shows the entry with this data; the first one when there is none. */
void ActionEditorDialog::showData(QComboBox* combo, int data)
{
    combo->setCurrentIndex(std::max(0, combo->findData(data)));
}

ActionEditorDialog::ActionEditorDialog(OpenRGB3DSpatialTab* tab, QWidget* parent)
    : QDialog(parent)
    , tab_(tab)
    , toolbox_dir_(PluginSettingsPaths::ActionToolboxDir(tab->resource_manager))
    , gradients_file_(PluginSettingsPaths::ActionEditorGradientsFile(tab->resource_manager))
    , curves_file_(PluginSettingsPaths::ActionEditorCurvesFile(tab->resource_manager))
{
    setWindowTitle(QStringLiteral("Action Editor"));
    PluginCardSection::ApplyCardStyleOnShow(this);
    setWindowFlags(windowFlags() | Qt::Window | Qt::WindowMinMaxButtonsHint | Qt::WindowCloseButtonHint);
    setSizeGripEnabled(true);
    setAttribute(Qt::WA_DeleteOnClose, false);
    resize(1100, 640);
    history_timer_ = new QTimer(this);
    history_timer_->setSingleShot(true);
    history_timer_->setInterval(350);
    connect(history_timer_, &QTimer::timeout, this, &ActionEditorDialog::commitHistoryNow);

    /* Window shortcuts: a focused text or number field keeps its own Ctrl+Z. */
    undo_action_ = new QAction(QStringLiteral("Undo"), this);
    undo_action_->setShortcut(QKeySequence::Undo);
    undo_action_->setShortcutContext(Qt::WindowShortcut);
    undo_action_->setToolTip(QStringLiteral("Undo (Ctrl+Z)"));
    undo_action_->setIcon(PluginTheme::MakeIcon(PluginTheme::Icon::Undo, palette()));
    connect(undo_action_, &QAction::triggered, this, &ActionEditorDialog::undo);
    addAction(undo_action_);
    redo_action_ = new QAction(QStringLiteral("Redo"), this);
    redo_action_->setShortcuts({QKeySequence(Qt::CTRL | Qt::Key_Y), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_Z)});
    redo_action_->setShortcutContext(Qt::WindowShortcut);
    redo_action_->setToolTip(QStringLiteral("Redo (Ctrl+Y or Ctrl+Shift+Z)"));
    redo_action_->setIcon(PluginTheme::MakeIcon(PluginTheme::Icon::Redo, palette()));
    connect(redo_action_, &QAction::triggered, this, &ActionEditorDialog::redo);
    addAction(redo_action_);
    buildUi();

    timer_ = new QTimer(this);
    timer_->setTimerType(Qt::PreciseTimer);
    timer_->setInterval(Action::kPlaybackTickMs);
    connect(timer_, &QTimer::timeout, this, &ActionEditorDialog::onTick);

    timeline_refresh_timer_ = new QTimer(this);
    timeline_refresh_timer_->setSingleShot(true);
    timeline_refresh_timer_->setInterval(64);
    connect(timeline_refresh_timer_, &QTimer::timeout, timeline_, &ActionTimelineWidget::requestContentRepaint);

    updateHistoryUi();
}

ActionEditorDialog::~ActionEditorDialog()
{
    stopPreview();
}

void ActionEditorDialog::buildUi()
{
    QVBoxLayout* root = new QVBoxLayout(this);

    Action::script::SetDirectory(toolbox_dir_);
    Action::script::ReloadDirectory();
    effect_toolbar_ = new ActionToolBar(gradients_file_,
                                        PluginSettingsPaths::ActionEditorColorsFile(tab_->resource_manager),
                                        toolbox_dir_, curves_file_);
    root->addWidget(buildTopBar());

    /* Thin rule between the menu strip and the timeline. */
    QFrame* top_rule = new QFrame();
    top_rule->setFixedHeight(1);
    top_rule->setAutoFillBackground(true);
    top_rule->setBackgroundRole(QPalette::Mid);
    root->addWidget(top_rule);

    QSplitter* splitter = new QSplitter(Qt::Horizontal);

    timeline_scroll_ = new QScrollArea();
    timeline_scroll_->setWidgetResizable(true);
    timeline_scroll_->setFrameShape(QFrame::NoFrame);
    timeline_ = new ActionTimelineWidget(pack_, toolbox_dir_);
    timeline_scroll_->setWidget(timeline_);
    splitter->addWidget(timeline_scroll_);

    QWidget* props_wrap = new QWidget();
    QVBoxLayout* props_layout = new QVBoxLayout(props_wrap);
    props_layout->setContentsMargins(4, 4, 4, 4);

    QHBoxLayout* palette_row = new QHBoxLayout();
    remove_clip_button_ = new QPushButton(QStringLiteral("Remove effect"));
    remove_clip_button_->setToolTip(QStringLiteral("Delete selected clip (Delete / Backspace)"));
    props_hint_ = new QLabel(QStringLiteral("Select a clip to edit"));
    props_hint_->setWordWrap(true);
    PluginUiApplyMutedSecondaryLabel(props_hint_);
    palette_row->addWidget(props_hint_, 1);
    palette_row->addWidget(remove_clip_button_, 0, Qt::AlignTop);
    props_layout->addLayout(palette_row);

    QScrollArea* props_scroll = new QScrollArea();
    props_scroll->setWidgetResizable(true);
    props_scroll->setFrameShape(QFrame::NoFrame);
    QWidget* props_inner = new QWidget();
    QVBoxLayout* props_inner_layout = new QVBoxLayout(props_inner);
    props_inner_layout->setContentsMargins(0, 0, 0, 0);

    name_edit_ = new QLineEdit();
    duration_spin_ = new QSpinBox();
    duration_spin_->setRange(100, Action::kMaxDurationMs);
    duration_spin_->setSingleStep(100);
    duration_spin_->setSuffix(QStringLiteral(" ms"));
    duration_spin_->setKeyboardTracking(false);
    duration_spin_->setValue(5000);
    loop_combo_ = new QComboBox();
    loop_combo_->addItem(QStringLiteral("Once"), (int)Action::LoopMode::Once);
    loop_combo_->addItem(QStringLiteral("Forever"), (int)Action::LoopMode::Forever);
    loop_combo_->addItem(QStringLiteral("While active"), (int)Action::LoopMode::WhileActive);
    QPushButton* controllers_button = new QPushButton(QStringLiteral("Controllers..."));
    controllers_button->setToolTip(QStringLiteral("Choose which scene controllers appear on this pack's timeline"));
    QPushButton* map_button = new QPushButton(QStringLiteral("Map..."));
    map_button->setToolTip(QStringLiteral("Point this pack's controller names at controllers in your scene"));
    QWidget* timeline_buttons = new QWidget();
    QHBoxLayout* timeline_row = new QHBoxLayout(timeline_buttons);
    timeline_row->setContentsMargins(0, 0, 0, 0);
    timeline_row->setSpacing(6);
    timeline_row->addWidget(controllers_button, 1);
    timeline_row->addWidget(map_button);

    QWidget* duration_field = SliderRow(duration_spin_, QStringLiteral("Drag to set pack duration"), 100, 500);

    PluginCardSection* pack_sec = MakeCard(QStringLiteral("Pack"));
    QFormLayout* pack_form = MakeForm();
    save_dest_combo_ = new QComboBox();
    save_dest_combo_->addItem(QStringLiteral("Triggers"), QStringLiteral("triggers"));
    save_dest_combo_->addItem(QStringLiteral("Movie Sync"), QStringLiteral("movie-sync"));
    save_dest_combo_->setToolTip(QStringLiteral(
        "Triggers -> triggers/effects/\n"
        "Movie Sync -> movie-sync/effects/<category>/"));
    movie_category_combo_ = new QComboBox();
    movie_category_combo_->addItem(QStringLiteral("Action"), QStringLiteral("action"));
    movie_category_combo_->addItem(QStringLiteral("Space"), QStringLiteral("space"));
    movie_category_combo_->addItem(QStringLiteral("Nature"), QStringLiteral("nature"));
    movie_category_combo_->addItem(QStringLiteral("Mood"), QStringLiteral("mood"));
    movie_category_combo_->setToolTip(QStringLiteral("Category folder under movie-sync/effects/"));

    pack_form->addRow(QStringLiteral("Name"), name_edit_);
    pack_form->addRow(QStringLiteral("Duration"), duration_field);
    pack_form->addRow(QStringLiteral("Loop"), loop_combo_);
    pack_form->addRow(QStringLiteral("Save for"), save_dest_combo_);
    const int category_row = pack_form->rowCount();
    pack_form->addRow(QStringLiteral("Category"), movie_category_combo_);
    pack_form->setRowVisible(category_row, false);
    connect(save_dest_combo_, &QComboBox::currentIndexChanged, this,
            [this, pack_form, category_row](int) {
                const bool film = save_dest_combo_->currentData().toString() == QStringLiteral("movie-sync");
                pack_form->setRowVisible(category_row, film);
            });
    pack_form->addRow(QStringLiteral("Timeline"), timeline_buttons);
    pack_sec->body()->addLayout(pack_form);
    props_inner_layout->addWidget(pack_sec);

    /* Everything below is about the selected clip. */
    clip_props_ = new QWidget();
    QVBoxLayout* clip_layout = new QVBoxLayout(clip_props_);
    clip_layout->setContentsMargins(0, 0, 0, 0);
    clip_layout->setSpacing(8);
    props_inner_layout->addWidget(clip_props_);

    PluginCardSection* effect_sec = MakeCard(QStringLiteral("Effect"));
    QFormLayout* effect_form = MakeForm();
    type_combo_ = new QComboBox();
    for(const ActionCatalog::Entry& e : ActionCatalog::LoadEntries(toolbox_dir_))
    {
        type_combo_->addItem(ActionCatalog::MakeEffectIcon(e), e.name, e.id);
    }
    start_spin_ = new QSpinBox();
    start_spin_->setRange(0, Action::kMaxDurationMs);
    start_spin_->setSuffix(QStringLiteral(" ms"));
    start_spin_->setKeyboardTracking(false);
    end_spin_ = new QSpinBox();
    end_spin_->setRange(1, Action::kMaxDurationMs);
    end_spin_->setSuffix(QStringLiteral(" ms"));
    end_spin_->setKeyboardTracking(false);
    EffectSliderRow* start_field = SliderRow(start_spin_, QStringLiteral("Drag to set the start time"), 10, 100);
    EffectSliderRow* end_field = SliderRow(end_spin_, QStringLiteral("Drag to set the end time"), 10, 100);
    start_slider_ = start_field->slider();
    end_slider_ = end_field->slider();
    syncTimeSliderRanges();
    effect_form->addRow(QStringLiteral("Type"), type_combo_);
    effect_form->addRow(QStringLiteral("Start"), start_field);
    effect_form->addRow(QStringLiteral("End"), end_field);
    effect_sec->body()->addLayout(effect_form);
    clip_layout->addWidget(effect_sec);

    media_section_ = MakeCard(QStringLiteral("Media / Matrix"));
    media_path_edit_ = new QLineEdit();
    media_path_edit_->setPlaceholderText(QStringLiteral("Path to image or GIF..."));
    QPushButton* media_browse = new QPushButton(QStringLiteral("Browse..."));
    media_text_edit_ = new QLineEdit();
    media_text_edit_->setPlaceholderText(QStringLiteral("Marquee text"));
    media_scroll_check_ = new QCheckBox(QStringLiteral("Scroll / marquee"));
    media_scroll_check_->setToolTip(
        QStringLiteral("Slide image/text across LEDs using Direction, Speed, and Period."));
    QWidget* media_path_row = new QWidget();
    QHBoxLayout* media_path_layout = new QHBoxLayout(media_path_row);
    media_path_layout->setContentsMargins(0, 0, 0, 0);
    media_path_layout->setSpacing(6);
    media_path_layout->addWidget(media_path_edit_, 1);
    media_path_layout->addWidget(media_browse);
    media_form_ = MakeForm();
    media_form_->addRow(QStringLiteral("File"), media_path_row);
    media_form_->addRow(QStringLiteral("Text"), media_text_edit_);
    media_form_->addRow(QString(), media_scroll_check_);
    media_section_->body()->addLayout(media_form_);
    clip_layout->addWidget(media_section_);

    PluginCardSection* color_sec = MakeCard(QStringLiteral("Colour"));
    color_button_ = new QPushButton();
    color_button_->setMinimumHeight(28);
    color_button_->setMaximumHeight(28);
    color_button_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    color_to_button_ = new QPushButton();
    color_to_button_->setMinimumHeight(28);
    color_to_button_->setMaximumHeight(28);
    color_to_button_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    color_to_row_ = new QWidget();
    QHBoxLayout* color_to_layout = new QHBoxLayout(color_to_row_);
    color_to_layout->setContentsMargins(0, 0, 0, 0);
    color_to_layout->setSpacing(6);
    gradient_preset_ = new QComboBox();
    QPushButton* save_gradient = new QPushButton(QStringLiteral("Save"));
    save_gradient->setToolTip(QStringLiteral("Overwrite the selected preset (including defaults) or save as a new one"));
    delete_gradient_button_ = new QPushButton(QStringLiteral("Delete"));
    delete_gradient_button_->setToolTip(QStringLiteral("Remove the selected gradient preset"));
    delete_gradient_button_->setEnabled(false);
    gradient_bar_ = new ActionGradientBar();
    QFormLayout* color_form = MakeForm();
    color_form->addRow(QStringLiteral("Primary"), color_button_);
    color_sec->body()->addLayout(color_form);
    color_to_layout->addWidget(new QLabel(QStringLiteral("End")));
    color_to_layout->addWidget(color_to_button_, 1);
    color_sec->body()->addWidget(color_to_row_);
    QFormLayout* preset_form = MakeForm();
    QWidget* preset_row = new QWidget();
    QHBoxLayout* preset_layout = new QHBoxLayout(preset_row);
    preset_layout->setContentsMargins(0, 0, 0, 0);
    preset_layout->setSpacing(6);
    preset_layout->addWidget(gradient_preset_, 1);
    preset_layout->addWidget(save_gradient);
    preset_layout->addWidget(delete_gradient_button_);
    preset_form->addRow(QStringLiteral("Preset"), preset_row);
    color_sec->body()->addLayout(preset_form);
    color_sec->body()->addWidget(new QLabel(QStringLiteral("Colours / gradient")));
    color_sec->body()->addWidget(gradient_bar_);
    QWidget* swatch_row = new QWidget();
    QHBoxLayout* swatch_layout = new QHBoxLayout(swatch_row);
    swatch_layout->setContentsMargins(0, 0, 0, 0);
    swatch_layout->setSpacing(6);
    QPushButton* add_color = new QPushButton(QStringLiteral("Add colour"));
    add_color->setToolTip(QStringLiteral("Add another colour stop (blink/alternating use these as swatches)"));
    remove_color_button_ = new QPushButton(QStringLiteral("Remove colour"));
    remove_color_button_->setToolTip(QStringLiteral("Remove the last colour stop (one colour left = on/off for blink & alternating)"));
    swatch_layout->addWidget(add_color);
    swatch_layout->addWidget(remove_color_button_);
    swatch_layout->addStretch(1);
    color_sec->body()->addWidget(swatch_row);
    QLabel* grad_help = new QLabel(
        QStringLiteral("Gradient: drag stops, click the bar to add one, right-click to remove one.\n"
                       "Swatches: Add/Remove for blink (on/off) and alternating (colour<->off or colour<->colour)."));
    grad_help->setWordWrap(true);
    PluginUiApplyMutedSecondaryLabel(grad_help);
    color_sec->body()->addWidget(grad_help);
    clip_layout->addWidget(color_sec);

    effect_section_ = MakeCard(QStringLiteral("This effect"));
    clip_layout->addWidget(effect_section_);

    PluginCardSection* bright_sec = MakeCard(QStringLiteral("Brightness"));
    intensity_spin_ = new QSpinBox();
    intensity_spin_->setRange(1, 100);
    intensity_spin_->setValue(100);
    min_intensity_spin_ = new QSpinBox();
    min_intensity_spin_->setRange(0, 100);
    min_intensity_spin_->setValue(15);
    max_intensity_spin_ = new QSpinBox();
    max_intensity_spin_->setRange(1, 100);
    max_intensity_spin_->setValue(100);
    QWidget* intensity_field = SliderRow(intensity_spin_, QStringLiteral("Overall brightness scale (1–100%)"), 1, 5);
    QWidget* min_intensity_field = SliderRow(min_intensity_spin_,
                                             QStringLiteral("Floor for blink/pulse scripts and intensity range low end"), 1, 5);
    QWidget* max_intensity_field = SliderRow(max_intensity_spin_,
                                             QStringLiteral("Ceiling for scripts — soft max for twinkle/candle"), 1, 5);
    QFormLayout* bright_form = MakeForm();
    bright_form->addRow(QStringLiteral("Intensity %"), intensity_field);
    bright_form->addRow(QStringLiteral("Min %"), min_intensity_field);
    bright_form->addRow(QStringLiteral("Max %"), max_intensity_field);
    bright_sec->body()->addLayout(bright_form);
    clip_layout->addWidget(bright_sec);

    /* Layering: how this clip stacks on the tracks above it, and the light it leaves behind. */
    PluginCardSection* layer_sec = MakeCard(QStringLiteral("Layering"));
    blend_combo_ = new QComboBox();
    blend_combo_->addItem(QStringLiteral("Normal"), (int)Action::ClipBlend::Normal);
    blend_combo_->addItem(QStringLiteral("Add"), (int)Action::ClipBlend::Add);
    blend_combo_->addItem(QStringLiteral("Screen"), (int)Action::ClipBlend::Screen);
    blend_combo_->addItem(QStringLiteral("Lighten"), (int)Action::ClipBlend::Lighten);
    blend_combo_->addItem(QStringLiteral("Multiply"), (int)Action::ClipBlend::Multiply);
    blend_combo_->addItem(QStringLiteral("Darken"), (int)Action::ClipBlend::Darken);
    blend_combo_->setToolTip(
        QStringLiteral("How this clip combines with tracks above it in the list:\n"
                       "Normal \u2014 covers what is below\n"
                       "Add \u2014 light adds up, so flashes and hits punch through\n"
                       "Screen \u2014 a softer add that does not blow out\n"
                       "Lighten \u2014 the brighter colour wins\n"
                       "Multiply \u2014 tints or dims what is below\n"
                       "Darken \u2014 the darker colour wins (shadows, cut-outs)"));
    trail_spin_ = new QSpinBox();
    trail_spin_->setRange(0, Action::kMaxTrailMs);
    trail_spin_->setSingleStep(50);
    trail_spin_->setSuffix(QStringLiteral(" ms"));
    trail_spin_->setSpecialValueText(QStringLiteral("Off"));
    QWidget* trail_field = SliderRow(trail_spin_,
                                     QStringLiteral("Afterglow: lights fade out over this time after the effect leaves them"), 50, 250);
    QFormLayout* layer_form = MakeForm();
    layer_form->addRow(QStringLiteral("Blend"), blend_combo_);
    layer_form->addRow(QStringLiteral("Trail"), trail_field);
    layer_sec->body()->addLayout(layer_form);
    clip_layout->addWidget(layer_sec);

    direction_section_ = MakeCard(QStringLiteral("Wipe & travel"));
    direction_combo_ = new QComboBox();
    auto add_dir = [&](const QString& label, Action::Direction d, const QString& tip) {
        direction_combo_->addItem(label, (int)d);
        direction_combo_->setItemData(direction_combo_->count() - 1, tip, Qt::ToolTipRole);
    };
    add_dir(QStringLiteral("Left"), Action::Direction::Left,
            QStringLiteral("Room -X. Along the key row on a typical keyboard."));
    add_dir(QStringLiteral("Right"), Action::Direction::Right,
            QStringLiteral("Room +X."));
    add_dir(QStringLiteral("Up"), Action::Direction::Up,
            QStringLiteral("Room +Y (vertical). On a flat keyboard Y is thin - uses depth (Z) as fallback."));
    add_dir(QStringLiteral("Down"), Action::Direction::Down,
            QStringLiteral("Room -Y. Flat boards fall back to depth (Z), not Left/Right."));
    add_dir(QStringLiteral("Forward"), Action::Direction::Forward,
            QStringLiteral("Toward Front wall (Z=0 / room -Z). Wipe: Back -> Front."));
    add_dir(QStringLiteral("Back"), Action::Direction::Back,
            QStringLiteral("Toward Back wall (+Z). Wipe: Front -> Back."));
    direction_combo_->insertSeparator(direction_combo_->count());
    add_dir(QStringLiteral("+X"), Action::Direction::PosX, QStringLiteral("Explicit room +X (toward Right wall)"));
    add_dir(QStringLiteral("-X"), Action::Direction::NegX, QStringLiteral("Explicit room -X (toward Left wall)"));
    add_dir(QStringLiteral("+Y"), Action::Direction::PosY, QStringLiteral("Explicit room +Y (toward Ceiling)"));
    add_dir(QStringLiteral("-Y"), Action::Direction::NegY, QStringLiteral("Explicit room -Y (toward Floor)"));
    add_dir(QStringLiteral("+Z"), Action::Direction::PosZ, QStringLiteral("Explicit room +Z (toward Back wall)"));
    add_dir(QStringLiteral("-Z"), Action::Direction::NegZ, QStringLiteral("Explicit room -Z (toward Front wall)"));
    direction_combo_->setToolTip(
        QStringLiteral(
            "Which way the wipe / slide / spin marches.\n"
            "Left/Right/Up/Down/Forward/Back follow the Axes-in frame below.\n"
            "Example: Axes in = Room + Wipe toward = Right → fills from the Left wall toward the Right.\n"
            "Axes in = Device → the same labels follow that controller's layout in the viewport."));
    axis_space_combo_ = new QComboBox();
    axis_space_combo_->addItem(QStringLiteral("Device (this light)"), (int)Action::AxisSpace::Device);
    axis_space_combo_->addItem(QStringLiteral("Room (world XYZ)"), (int)Action::AxisSpace::Room);
    axis_space_combo_->addItem(QStringLiteral("Sequence (track order)"), (int)Action::AxisSpace::Sequence);
    axis_space_combo_->setToolTip(
        QStringLiteral(
            "Coordinate frame for Direction (wipes, slides, spins).\n"
            "Device: Left/Right follow this controller's orientation in the 3D viewport.\n"
            "Room: Left/Right = room walls (world −X / +X), independent of device rotation.\n"
            "Sequence: march along the Action track's controller order (not XYZ)."));
    play_bounds_combo_ = new QComboBox();
    play_bounds_combo_->addItem(QStringLiteral("This track's lights"), (int)Action::PlayBounds::TrackLights);
    play_bounds_combo_->addItem(QStringLiteral("Whole room"), (int)Action::PlayBounds::RoomBox);
    play_bounds_combo_->setToolTip(
        QStringLiteral("Where the pattern is stretched (UV / world normalize).\n"
                       "This track's lights: keyboard marquee stays on the keyboard.\n"
                       "Whole room: effects that fill the full box.\n"
                       "Origin still uses layout reference points (me, screen, rear, \u2026)."));
    axis_mode_combo_ = new QComboBox();
    axis_mode_combo_->addItem(QStringLiteral("Preset direction"), (int)Action::AxisMode::Preset);
    axis_mode_combo_->addItem(QStringLiteral("Custom yaw/pitch"), (int)Action::AxisMode::Custom);
    axis_yaw_spin_ = new QDoubleSpinBox();
    axis_yaw_spin_->setRange(-180.0, 180.0);
    axis_yaw_spin_->setDecimals(1);
    axis_yaw_spin_->setSingleStep(1.0);
    axis_yaw_spin_->setSuffix(QStringLiteral(" deg"));
    axis_pitch_spin_ = new QDoubleSpinBox();
    axis_pitch_spin_->setRange(-90.0, 90.0);
    axis_pitch_spin_->setDecimals(1);
    axis_pitch_spin_->setSingleStep(1.0);
    axis_pitch_spin_->setSuffix(QStringLiteral(" deg"));
    axis_yaw_row_ = SliderRow(axis_yaw_spin_, QStringLiteral("Drag to set yaw"));
    axis_pitch_row_ = SliderRow(axis_pitch_spin_, QStringLiteral("Drag to set pitch"));
    direction_form_ = MakeForm();
    direction_form_->setLabelAlignment(Qt::AlignRight | Qt::AlignVCenter);
    direction_form_->addRow(QStringLiteral("Play on:"), play_bounds_combo_);
    direction_form_->addRow(QStringLiteral("Axes in:"), axis_space_combo_);
    direction_form_->addRow(QStringLiteral("Axis:"), axis_mode_combo_);
    direction_form_->addRow(QStringLiteral("Direction:"), direction_combo_);
    flip_direction_button_ = new QPushButton(QStringLiteral("Flip direction"));
    flip_direction_button_->setToolTip(
        QStringLiteral("Swap to the opposite wipe direction (Left\u2194Right, Forward\u2194Back, \u2026)"));
    reverse_check_ = new QCheckBox(QStringLiteral("Reverse time"));
    reverse_check_->setToolTip(QStringLiteral("Play this clip's progress backwards (dissolve/fade/wipe reverse)"));
    flip_h_check_ = new QCheckBox(QStringLiteral("Flip H"));
    flip_h_check_->setToolTip(QStringLiteral("Mirror left\u2194right (media UV / wipe axis)"));
    flip_v_check_ = new QCheckBox(QStringLiteral("Flip V"));
    flip_v_check_->setToolTip(QStringLiteral("Mirror top\u2194bottom (media UV / height)"));
    rotate_combo_ = new QComboBox();
    rotate_combo_->addItem(QStringLiteral("0 deg"), 0);
    rotate_combo_->addItem(QStringLiteral("90 deg CW"), 1);
    rotate_combo_->addItem(QStringLiteral("180 deg"), 2);
    rotate_combo_->addItem(QStringLiteral("270 deg CW"), 3);
    rotate_combo_->setToolTip(QStringLiteral("Rotate media / UV mapping in 90 deg steps"));
    QWidget* flip_row = new QWidget();
    QHBoxLayout* flip_layout = new QHBoxLayout(flip_row);
    flip_layout->setContentsMargins(0, 0, 0, 0);
    flip_layout->setSpacing(8);
    flip_layout->addWidget(flip_h_check_);
    flip_layout->addWidget(flip_v_check_);
    flip_layout->addStretch(1);
    direction_form_->addRow(QString(), flip_direction_button_);
    direction_form_->addRow(QString(), reverse_check_);
    direction_form_->addRow(QStringLiteral("Mirror:"), flip_row);
    direction_form_->addRow(QStringLiteral("Rotate:"), rotate_combo_);
    direction_form_->addRow(QStringLiteral("Yaw:"), axis_yaw_row_);
    direction_form_->addRow(QStringLiteral("Pitch:"), axis_pitch_row_);
    direction_section_->body()->addLayout(direction_form_);
    clip_layout->addWidget(direction_section_);

    curve_combo_ = new QComboBox();
    QPushButton* save_curve = new QPushButton(QStringLiteral("Save"));
    save_curve->setToolTip(QStringLiteral("Save the current envelope curve as a named preset"));
    curve_bar_ = new ActionCurveBar();
    period_curve_combo_ = new QComboBox();
    period_curve_bar_ = new ActionCurveBar();
    PluginCardSection* curve_sec = MakeCard(QStringLiteral("Curves"));
    QFormLayout* curve_form = MakeForm();
    QWidget* curve_preset_row = new QWidget();
    QHBoxLayout* curve_preset_layout = new QHBoxLayout(curve_preset_row);
    curve_preset_layout->setContentsMargins(0, 0, 0, 0);
    curve_preset_layout->setSpacing(6);
    curve_preset_layout->addWidget(curve_combo_, 1);
    curve_preset_layout->addWidget(save_curve);
    curve_form->addRow(QStringLiteral("Envelope"), curve_preset_row);
    curve_sec->body()->addLayout(curve_form);
    curve_sec->body()->addWidget(curve_bar_);
    QFormLayout* period_form = MakeForm();
    period_form->addRow(QStringLiteral("Waveform"), period_curve_combo_);
    curve_sec->body()->addLayout(period_form);
    curve_sec->body()->addWidget(period_curve_bar_);
    refillCurvePresets();
    for(const ActionCatalog::PresetEntry& curve : ActionCatalog::PeriodCurveEntries())
    {
        period_curve_combo_->addItem(QString::fromUtf8(curve.label), QString::fromUtf8(curve.id));
    }
    period_curve_combo_->addItem(QStringLiteral("Custom"), QStringLiteral("custom"));
    clip_layout->addWidget(curve_sec);

    PluginCardSection* timing_sec = MakeCard(QStringLiteral("Timing"));
    speed_spin_ = new QDoubleSpinBox();
    speed_spin_->setRange(0.05, 8.0);
    speed_spin_->setDecimals(2);
    speed_spin_->setSingleStep(0.1);
    speed_spin_->setValue(1.0);
    period_spin_ = new QSpinBox();
    period_spin_->setRange(50, Action::kMaxDurationMs);
    period_spin_->setValue(800);
    QWidget* speed_field = SliderRow(speed_spin_, QStringLiteral("Scales clip progress and Period cycles"));
    QWidget* period_field = SliderRow(period_spin_, QStringLiteral("One blink/strobe/pulse cycle (ms)"), 10, 100);
    QFormLayout* timing_form = MakeForm();
    timing_form->addRow(QStringLiteral("Speed x"), speed_field);
    timing_form->addRow(QStringLiteral("Period ms"), period_field);
    timing_sec->body()->addLayout(timing_form);
    clip_layout->addWidget(timing_sec);

    pulse_section_ = MakeCard(QStringLiteral("Pulse / Chase"));
    pulse_length_spin_ = new QSpinBox();
    pulse_length_spin_->setRange(2, 100);
    pulse_length_spin_->setValue(25);
    QWidget* pulse_field = SliderRow(pulse_length_spin_, QStringLiteral("Drag to set pulse / chase length"), 1, 5);
    QFormLayout* pulse_form = MakeForm();
    pulse_form->addRow(QStringLiteral("Length / Duty %"), pulse_field);
    pulse_section_->body()->addLayout(pulse_form);
    clip_layout->addWidget(pulse_section_);

    placement_section_ = MakeCard(QStringLiteral("Placement"));
    origin_ref_combo_ = new QComboBox();
    origin_ref_combo_->setToolTip(
        QStringLiteral("Layout reference point for the cue centre (same names as viewport refs).\n"
                       "Prefer shared role names: me, screen, tv, front, rear, left, right, ceiling, floor\u2026\n"
                       "Missing names show as (missing) \u2014 add a matching ref on your layout.\n"
                       "Empty = room center. Independent of stack Spatial Anchor."));
    origin_offset_x_spin_ = new QSpinBox();
    origin_offset_x_spin_->setRange(-100, 100);
    origin_offset_x_spin_->setSuffix(QStringLiteral("%"));
    origin_offset_y_spin_ = new QSpinBox();
    origin_offset_y_spin_->setRange(-100, 100);
    origin_offset_y_spin_->setSuffix(QStringLiteral("%"));
    origin_offset_z_spin_ = new QSpinBox();
    origin_offset_z_spin_->setRange(-100, 100);
    origin_offset_z_spin_->setSuffix(QStringLiteral("%"));
    effect_size_spin_ = new QSpinBox();
    effect_size_spin_->setRange(5, 200);
    effect_size_spin_->setValue(100);
    effect_size_spin_->setSuffix(QStringLiteral("%"));
    QWidget* ox_field = SliderRow(origin_offset_x_spin_, QStringLiteral("Offset X (% of half room)"), 1, 5);
    QWidget* oy_field = SliderRow(origin_offset_y_spin_, QStringLiteral("Offset Y (% of half room)"), 1, 5);
    QWidget* oz_field = SliderRow(origin_offset_z_spin_, QStringLiteral("Offset Z (% of half room)"), 1, 5);
    QWidget* size_field = SliderRow(effect_size_spin_, QStringLiteral("Spatial footprint — 100% = default room scale"), 1, 5);
    placement_centre_label_ = new QLabel();
    placement_centre_label_->setWordWrap(true);
    placement_centre_label_->setForegroundRole(QPalette::PlaceholderText);
    QFormLayout* place_form = MakeForm();
    place_form->addRow(placement_centre_label_);
    place_form->addRow(QStringLiteral("Origin"), origin_ref_combo_);
    place_form->addRow(QStringLiteral("Offset X"), ox_field);
    place_form->addRow(QStringLiteral("Offset Y"), oy_field);
    place_form->addRow(QStringLiteral("Offset Z"), oz_field);
    place_form->addRow(QStringLiteral("Size"), size_field);
    placement_section_->body()->addLayout(place_form);
    clip_layout->addWidget(placement_section_);

    /* Motion: keyframes move the centre, grow / shrink the size and turn the axis over the
       clip, like animating a layer's position in a video editor. */
    PluginCardSection* motion_sec = MakeCard(QStringLiteral("Motion"));
    motion_hint_ = new QLabel();
    motion_hint_->setWordWrap(true);
    motion_hint_->setForegroundRole(QPalette::PlaceholderText);
    QPushButton* motion_key = new QPushButton(QStringLiteral("Key at playhead"));
    motion_key->setToolTip(QStringLiteral("Record the current offsets, size, yaw and pitch at the playhead"));
    motion_remove_button_ = new QPushButton(QStringLiteral("Remove"));
    motion_remove_button_->setToolTip(QStringLiteral("Remove the selected key (or the one nearest the playhead)"));
    motion_clear_button_ = new QPushButton(QStringLiteral("Clear"));
    motion_clear_button_->setToolTip(QStringLiteral("Remove every key; the clip stays where it is now"));
    QWidget* motion_buttons = new QWidget();
    QHBoxLayout* motion_buttons_layout = new QHBoxLayout(motion_buttons);
    motion_buttons_layout->setContentsMargins(0, 0, 0, 0);
    motion_buttons_layout->setSpacing(6);
    motion_buttons_layout->addWidget(motion_key, 1);
    motion_buttons_layout->addWidget(motion_remove_button_);
    motion_buttons_layout->addWidget(motion_clear_button_);
    motion_linear_check_ = new QCheckBox(QStringLiteral("Straight moves (no easing)"));
    motion_linear_check_->setToolTip(QStringLiteral("Off: glide in and out of each key. On: constant speed between keys."));
    motion_table_ = new QTableWidget(0, 7);
    motion_table_->setHorizontalHeaderLabels({QStringLiteral("Time %"), QStringLiteral("X %"), QStringLiteral("Y %"),
                                              QStringLiteral("Z %"), QStringLiteral("Size %"), QStringLiteral("Yaw"),
                                              QStringLiteral("Pitch")});
    motion_table_->verticalHeader()->setVisible(false);
    motion_table_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    motion_table_->setSelectionBehavior(QAbstractItemView::SelectRows);
    motion_table_->setSelectionMode(QAbstractItemView::SingleSelection);
    motion_table_->setMinimumHeight(110);
    motion_table_->setMaximumHeight(170);
    motion_table_->setToolTip(QStringLiteral("Double-click a value to edit it. Time is a percentage of the clip's length."));
    motion_sec->body()->addWidget(motion_hint_);
    motion_sec->body()->addWidget(motion_buttons);
    motion_sec->body()->addWidget(motion_table_);
    motion_sec->body()->addWidget(motion_linear_check_);
    clip_layout->addWidget(motion_sec);

    props_inner_layout->setSpacing(8);
    props_inner_layout->addStretch(1);
    props_scroll->setWidget(props_inner);
    props_scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    props_layout->addWidget(props_scroll, 1);
    /* No sideways scrolling: wide enough for the widest row and the scroll bar. */
    props_wrap->setMinimumWidth(std::max(300, props_scroll->widget()->minimumSizeHint().width()
                                                  + props_scroll->verticalScrollBar()->sizeHint().width()));
    props_wrap->setMaximumWidth(420);
    splitter->addWidget(props_wrap);

    splitter->setStretchFactor(0, 1);
    splitter->setStretchFactor(1, 0);
    splitter->setSizes({900, 340});
    root->addWidget(splitter, 1);

    root->addWidget(buildTransportBar());

    reloadGradients();
    setColorButton(color_button_, ToRGBColor(255, 0, 0));
    setColorButton(color_to_button_, ToRGBColor(0, 128, 255));

    connect(duration_spin_, &QSpinBox::valueChanged, this, &ActionEditorDialog::onDurationChanged);
    connect(name_edit_, &QLineEdit::editingFinished, this, [this]() {
        if(suppress_ui_)
        {
            return;
        }
        applyMetaToPack();
        packEdited();
    });
    connect(loop_combo_, &QComboBox::currentIndexChanged, this, [this](int) {
        if(suppress_ui_)
        {
            return;
        }
        applyMetaToPack();
        packEdited();
    });
    connect(controllers_button, &QPushButton::clicked, this, &ActionEditorDialog::onPickControllers);
    connect(map_button, &QPushButton::clicked, this, &ActionEditorDialog::onMapControllers);
    connect(timeline_, &ActionTimelineWidget::playheadChanged, this, &ActionEditorDialog::onPlayheadChanged);
    connect(timeline_, &ActionTimelineWidget::zoomChanged, this, &ActionEditorDialog::syncZoomSlider);
    connect(timeline_, &ActionTimelineWidget::markersChanged, this, &ActionEditorDialog::packEdited);
    connect(timeline_, &ActionTimelineWidget::layersChanged, this, &ActionEditorDialog::packEdited);
    connect(timeline_, &ActionTimelineWidget::motionKeysEdited, this, [this](int track_index, int clip_index) {
        if(track_index == selected_track_ && clip_index == selected_clip_)
        {
            motionChanged();
        }
        else
        {
            packEdited();
        }
    });
    connect(timeline_, &ActionTimelineWidget::placementFinished, this, [this]() {
        status_label_->setText(QStringLiteral("Ready"));
    });
    connect(timeline_, &ActionTimelineWidget::clipSelected, this, &ActionEditorDialog::onClipSelected);
    connect(timeline_, &ActionTimelineWidget::clipEdited, this, [this](int track, int clip) {
        onClipSelected(track, clip);
        packEdited();
    });
    connect(timeline_, &ActionTimelineWidget::effectAddRequested, this, &ActionEditorDialog::addClipAt);
    connect(timeline_, &ActionTimelineWidget::colorApplied, this, &ActionEditorDialog::onColorApplied);
    connect(timeline_, &ActionTimelineWidget::gradientPresetApplied, this, &ActionEditorDialog::onGradientPresetApplied);
    connect(timeline_, &ActionTimelineWidget::curvePresetApplied, this, &ActionEditorDialog::onCurvePresetApplied);
    connect(timeline_, &ActionTimelineWidget::colorDropped, this, &ActionEditorDialog::onColorDropped);
    connect(timeline_, &ActionTimelineWidget::gradientDropped, this, &ActionEditorDialog::onGradientDropped);
    connect(timeline_, &ActionTimelineWidget::sceneZoneControllersReordered,
            this, &ActionEditorDialog::onSceneZoneControllersReordered);
    connect(timeline_, &ActionTimelineWidget::previewPackRequested,
            this, &ActionEditorDialog::onPreviewPack);
    connect(timeline_, &ActionTimelineWidget::previewRowRequested,
            this, &ActionEditorDialog::onPreviewRow);
    connect(timeline_, &ActionTimelineWidget::previewTrackRequested,
            this, &ActionEditorDialog::onPreviewTrack);
    connect(timeline_, &ActionTimelineWidget::stopPreviewRequested,
            this, &ActionEditorDialog::stopPreview);
    connect(effect_toolbar_, &ActionToolBar::effectClicked, this, &ActionEditorDialog::onToolbarEffectClicked);
    connect(effect_toolbar_, &ActionToolBar::colorClicked, this, &ActionEditorDialog::onToolbarColorClicked);
    connect(effect_toolbar_, &ActionToolBar::gradientPresetClicked, this, &ActionEditorDialog::onToolbarGradientClicked);
    connect(effect_toolbar_, &ActionToolBar::gradientPresetOverwriteRequested, this, &ActionEditorDialog::onOverwriteGradientPreset);
    connect(effect_toolbar_, &ActionToolBar::gradientPresetDeleteRequested, this, &ActionEditorDialog::onDeleteGradientPreset);
    connect(effect_toolbar_, &ActionToolBar::gradientPresetResetRequested, this, &ActionEditorDialog::onResetGradientPreset);
    connect(effect_toolbar_, &ActionToolBar::curvePresetClicked, this, &ActionEditorDialog::onToolbarCurveClicked);
    connect(remove_clip_button_, &QPushButton::clicked, this, &ActionEditorDialog::onRemoveClip);
    connect(type_combo_, &QComboBox::currentIndexChanged, this, &ActionEditorDialog::onTypeChanged);
    connect(start_spin_, &QSpinBox::valueChanged, this, &ActionEditorDialog::onClipFieldChanged);
    connect(end_spin_, &QSpinBox::valueChanged, this, &ActionEditorDialog::onClipFieldChanged);
    connect(period_spin_, &QSpinBox::valueChanged, this, &ActionEditorDialog::onClipFieldChanged);
    connect(intensity_spin_, &QSpinBox::valueChanged, this, &ActionEditorDialog::onClipFieldChanged);
    connect(min_intensity_spin_, &QSpinBox::valueChanged, this, &ActionEditorDialog::onClipFieldChanged);
    connect(max_intensity_spin_, &QSpinBox::valueChanged, this, &ActionEditorDialog::onClipFieldChanged);
    connect(blend_combo_, &QComboBox::currentIndexChanged, this, &ActionEditorDialog::onClipFieldChanged);
    connect(trail_spin_, &QSpinBox::valueChanged, this, &ActionEditorDialog::onClipFieldChanged);
    connect(motion_key, &QPushButton::clicked, this, &ActionEditorDialog::onMotionKeyAtPlayhead);
    connect(motion_remove_button_, &QPushButton::clicked, this, &ActionEditorDialog::onMotionRemoveKey);
    connect(motion_clear_button_, &QPushButton::clicked, this, &ActionEditorDialog::onMotionClear);
    connect(motion_table_, &QTableWidget::cellChanged, this, &ActionEditorDialog::onMotionTableEdited);
    connect(motion_linear_check_, &QCheckBox::toggled, this, [this](bool on) {
        if(Action::Clip* clip = selectedClip())
        {
            clip->motion_linear = on;
            motionChanged();
        }
    });
    connect(speed_spin_, &QDoubleSpinBox::valueChanged, this, &ActionEditorDialog::onClipFieldChanged);
    connect(pulse_length_spin_, &QSpinBox::valueChanged, this, &ActionEditorDialog::onClipFieldChanged);
    connect(origin_ref_combo_, &QComboBox::currentIndexChanged, this, &ActionEditorDialog::onClipFieldChanged);
    connect(origin_offset_x_spin_, &QSpinBox::valueChanged, this, &ActionEditorDialog::onClipFieldChanged);
    connect(origin_offset_y_spin_, &QSpinBox::valueChanged, this, &ActionEditorDialog::onClipFieldChanged);
    connect(origin_offset_z_spin_, &QSpinBox::valueChanged, this, &ActionEditorDialog::onClipFieldChanged);
    connect(effect_size_spin_, &QSpinBox::valueChanged, this, &ActionEditorDialog::onClipFieldChanged);
    connect(direction_combo_, &QComboBox::currentIndexChanged, this, &ActionEditorDialog::onClipFieldChanged);
    connect(flip_direction_button_, &QPushButton::clicked, this, &ActionEditorDialog::onFlipDirection);
    connect(reverse_check_, &QCheckBox::toggled, this, &ActionEditorDialog::onClipFieldChanged);
    connect(flip_h_check_, &QCheckBox::toggled, this, &ActionEditorDialog::onClipFieldChanged);
    connect(flip_v_check_, &QCheckBox::toggled, this, &ActionEditorDialog::onClipFieldChanged);
    connect(rotate_combo_, &QComboBox::currentIndexChanged, this, &ActionEditorDialog::onClipFieldChanged);
    connect(axis_space_combo_, &QComboBox::currentIndexChanged, this, &ActionEditorDialog::onClipFieldChanged);
    connect(play_bounds_combo_, &QComboBox::currentIndexChanged, this, &ActionEditorDialog::onClipFieldChanged);
    connect(axis_mode_combo_, &QComboBox::currentIndexChanged, this, &ActionEditorDialog::onClipFieldChanged);
    connect(axis_yaw_spin_, &QDoubleSpinBox::valueChanged, this, &ActionEditorDialog::onClipFieldChanged);
    connect(axis_pitch_spin_, &QDoubleSpinBox::valueChanged, this, &ActionEditorDialog::onClipFieldChanged);
    connect(curve_combo_, &QComboBox::currentIndexChanged, this, &ActionEditorDialog::onCurvePresetChanged);
    connect(save_curve, &QPushButton::clicked, this, &ActionEditorDialog::onSaveUserCurve);
    connect(curve_bar_, &ActionCurveBar::pointsChanged, this, &ActionEditorDialog::onCurvePointsChanged);
    connect(period_curve_combo_, &QComboBox::currentIndexChanged, this, &ActionEditorDialog::onPeriodCurvePresetChanged);
    connect(period_curve_bar_, &ActionCurveBar::pointsChanged, this, &ActionEditorDialog::onPeriodCurvePointsChanged);
    connect(media_browse, &QPushButton::clicked, this, &ActionEditorDialog::onBrowseMediaPath);
    connect(media_path_edit_, &QLineEdit::editingFinished, this, &ActionEditorDialog::onClipFieldChanged);
    connect(media_text_edit_, &QLineEdit::editingFinished, this, &ActionEditorDialog::onClipFieldChanged);
    connect(media_scroll_check_, &QCheckBox::toggled, this, &ActionEditorDialog::onClipFieldChanged);
    connect(color_button_, &QPushButton::clicked, this, [this]() { pickColor(color_button_, QStringLiteral("Colour")); });
    connect(color_to_button_, &QPushButton::clicked, this, [this]() { pickColor(color_to_button_, QStringLiteral("End colour")); });
    connect(gradient_preset_, &QComboBox::currentIndexChanged, this, &ActionEditorDialog::onGradientPreset);
    connect(save_gradient, &QPushButton::clicked, this, &ActionEditorDialog::onSaveUserGradient);
    connect(delete_gradient_button_, &QPushButton::clicked, this,
            [this]() { onDeleteGradientPreset(gradient_preset_->currentData().toString()); });
    connect(gradient_bar_, &ActionGradientBar::stopsChanged, this, &ActionEditorDialog::onGradientStopsChanged);
    connect(add_color, &QPushButton::clicked, this, [this]() { changeColorCount(true); });
    connect(remove_color_button_, &QPushButton::clicked, this, [this]() { changeColorCount(false); });
    connect(save_button_, &QPushButton::clicked, this, &ActionEditorDialog::onSave);

    applyClipToForm();
}

/** The scene controllers this pack's timeline can show. */
std::vector<int> ActionEditorDialog::sceneDevices() const
{
    const std::vector<std::unique_ptr<ControllerTransform>>& transforms = tab_->GetControllerTransforms();
    std::vector<int> devices;
    for(size_t i = 0; i < transforms.size(); ++i)
    {
        if(!transforms[i]->hidden_by_virtual)
        {
            devices.push_back((int)i);
        }
    }
    return devices;
}

std::string ActionEditorDialog::deviceKey(int device) const
{
    return ControllerKeyName(*tab_->GetControllerTransforms()[(size_t)device]);
}

/** Lets the user keep what isn't saved, then says whether another pack may be opened. */
bool ActionEditorDialog::readyForAnotherPack()
{
    if(isVisible() && !confirmLeaveUnsaved())
    {
        raise();
        activateWindow();
        return false;
    }
    stopPreview();
    return true;
}

/** Shows where the pack is, or will be, saved. Only a new pack can still choose. */
void ActionEditorDialog::showSaveFolder()
{
    const bool film = FilePaths::StaysUnder(PluginSettingsPaths::MovieSyncEffectsDir(tab_->resource_manager), save_dir_);
    save_dest_combo_->setCurrentIndex(save_dest_combo_->findData(film ? QStringLiteral("movie-sync")
                                                                      : QStringLiteral("triggers")));
    if(film)
    {
        const QString category = FilePaths::ToQString(save_dir_.filename());
        if(movie_category_combo_->findData(category) < 0)
        {
            movie_category_combo_->addItem(category, category);
        }
        movie_category_combo_->setCurrentIndex(movie_category_combo_->findData(category));
    }
    save_dest_combo_->setEnabled(pack_path_.empty());
    movie_category_combo_->setEnabled(pack_path_.empty());
}

void ActionEditorDialog::showWindow()
{
    show();
    raise();
    activateWindow();
}

void ActionEditorDialog::NewPack(const filesystem::path& save_dir)
{
    std::vector<std::string> devices;
    if(!readyForAnotherPack() || !promptSelectControllers(&devices))
    {
        return;
    }
    save_dir_ = save_dir;
    pack_path_.clear();
    pack_ = Action::Pack();
    pack_.id = "new_pack";
    pack_.name = "New pack";
    pack_.duration_ms = 5000;
    pack_.loop = Action::LoopMode::Once;
    pack_.priority = 10;
    pack_.devices = std::move(devices);
    loadIntoUi();
    status_label_->setText(QStringLiteral("Drag tools onto a row \u00b7 right-click to add \u00b7 Delete removes"));
    showWindow();
}

void ActionEditorDialog::EditPack(const filesystem::path& path)
{
    if(!readyForAnotherPack())
    {
        return;
    }
    Action::Pack pack;
    std::string err;
    if(!Action::LoadFromFile(path, &pack, &err))
    {
        QMessageBox::warning(this, QStringLiteral("Action Editor"),
                             QStringLiteral("Failed to load:\n%1").arg(QString::fromStdString(err)));
        return;
    }
    save_dir_ = path.parent_path();
    pack_path_ = path;
    pack_ = std::move(pack);
    loadIntoUi();

    const std::vector<int> scene = sceneDevices();
    for(const std::string& name : packDeviceNames())
    {
        if(std::none_of(scene.begin(), scene.end(),
                        [&](int device) { return ControllerNamesMatch(deviceKey(device), name); }))
        {
            onMapControllers();
            break;
        }
    }

    QString status = QStringLiteral("Editing %1").arg(FilePaths::ToQString(path.filename()));
    QStringList points;
    QStringList missing;
    const std::vector<Action::NamedWorldPoint> room_points = tab_->ActionRoomContext().reference_points;
    for(const std::string& name : Action::CollectPackOriginRefs(pack_))
    {
        points << QString::fromStdString(name);
        if(std::none_of(room_points.begin(), room_points.end(),
                        [&](const Action::NamedWorldPoint& p) { return p.name == name; }))
        {
            missing << points.back();
        }
    }
    if(!points.isEmpty())
    {
        status += QStringLiteral(" \u00b7 reference points: %1").arg(points.join(QStringLiteral(", ")));
    }
    if(!missing.isEmpty())
    {
        status += QStringLiteral(" \u00b7 missing: %1 (add them to your layout)").arg(missing.join(QStringLiteral(", ")));
    }
    status_label_->setText(status);
    showWindow();
}

bool ActionEditorDialog::promptSelectControllers(std::vector<std::string>* devices)
{
    const std::vector<int> scene = sceneDevices();
    if(scene.empty())
    {
        QMessageBox::warning(this, QStringLiteral("Action Editor"),
                             QStringLiteral("Add at least one controller to the 3D scene first."));
        return false;
    }

    QDialog dlg(this);
    dlg.setWindowTitle(QStringLiteral("Select controllers for this effect"));
    QVBoxLayout* layout = new QVBoxLayout(&dlg);
    layout->addWidget(new QLabel(
        QStringLiteral("Controllers this action can use. Pack-wide clips go on All (this pack).")));
    QListWidget* list = new QListWidget();
    list->setSelectionMode(QAbstractItemView::NoSelection);
    for(int device : scene)
    {
        const std::string key = deviceKey(device);
        QListWidgetItem* item = new QListWidgetItem(QString::fromStdString(key), list);
        item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
        const bool checked = devices->empty()
            || std::any_of(devices->begin(), devices->end(),
                           [&](const std::string& d) { return ControllerNamesMatch(key, d); });
        item->setCheckState(checked ? Qt::Checked : Qt::Unchecked);
    }
    layout->addWidget(list, 1);

    QDialogButtonBox* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    auto check_all = [list](Qt::CheckState state) {
        for(int i = 0; i < list->count(); ++i)
        {
            list->item(i)->setCheckState(state);
        }
    };
    connect(buttons->addButton(QStringLiteral("Select all"), QDialogButtonBox::ActionRole), &QPushButton::clicked,
            list, [check_all]() { check_all(Qt::Checked); });
    connect(buttons->addButton(QStringLiteral("Clear"), QDialogButtonBox::ActionRole), &QPushButton::clicked,
            list, [check_all]() { check_all(Qt::Unchecked); });
    connect(buttons, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    layout->addWidget(buttons);
    if(dlg.exec() != QDialog::Accepted)
    {
        return false;
    }

    std::vector<std::string> picked;
    for(int i = 0; i < list->count(); ++i)
    {
        if(list->item(i)->checkState() == Qt::Checked)
        {
            picked.push_back(list->item(i)->text().toStdString());
        }
    }
    if(picked.empty())
    {
        QMessageBox::warning(this, QStringLiteral("Action Editor"), QStringLiteral("Select at least one controller."));
        return false;
    }
    *devices = std::move(picked);
    return true;
}

/** Adds a name once, and never an empty one. */
static void AddName(std::vector<std::string>* names, const std::string& name)
{
    if(!name.empty() && std::find(names->begin(), names->end(), name) == names->end())
    {
        names->push_back(name);
    }
}

std::vector<std::string> ActionEditorDialog::packDeviceNames() const
{
    std::vector<std::string> names;
    for(const std::string& device : pack_.devices)
    {
        AddName(&names, device);
    }
    for(const Action::Track& track : pack_.tracks)
    {
        AddName(&names, track.target.device_name);
    }
    return names;
}

/** Moves the rows of `from`, by the names they had before any mapping, to the scene device `to`.
    Zone and LED rows go over in order; the ones that don't fit are marked in `drop`. */
void ActionEditorDialog::mapController(const std::vector<Action::Track>& before, const std::string& from, int to,
                                       std::vector<bool>* drop)
{
    const std::string to_name = deviceKey(to);
    std::vector<Action::Target> dest_zones;
    std::vector<Action::Target> dest_leds;
    for(const ActionTimelineWidget::Node& zone : buildControllerNode(*tab_->GetControllerTransforms()[(size_t)to]).children)
    {
        dest_zones.push_back(zone.target);
        for(const ActionTimelineWidget::Node& led : zone.children)
        {
            dest_leds.push_back(led.target);
        }
    }

    std::vector<size_t> zone_tracks;
    std::vector<size_t> led_tracks;
    for(size_t i = 0; i < before.size(); ++i)
    {
        const Action::Target& target = before[i].target;
        if(target.device_name != from)
        {
            continue;
        }
        if(target.kind == Action::TargetKind::Zone)
        {
            zone_tracks.push_back(i);
        }
        else if(target.kind == Action::TargetKind::Leds)
        {
            led_tracks.push_back(i);
        }
        else
        {
            pack_.tracks[i].target.device_name = to_name;
        }
    }
    auto first_led = [&](size_t i) {
        const std::vector<int>& leds = before[i].target.led_indices;
        return leds.empty() ? 0 : leds.front();
    };
    std::stable_sort(led_tracks.begin(), led_tracks.end(), [&](size_t a, size_t b) { return first_led(a) < first_led(b); });

    auto move_rows = [&](const std::vector<size_t>& tracks, const std::vector<Action::Target>& dest) {
        for(size_t i = 0; i < tracks.size(); ++i)
        {
            if(i < dest.size())
            {
                pack_.tracks[tracks[i]].target = dest[i];
            }
            else
            {
                (*drop)[tracks[i]] = true;
            }
        }
    };
    move_rows(zone_tracks, dest_zones);
    move_rows(led_tracks, dest_leds);
}

void ActionEditorDialog::onMapControllers()
{
    const std::vector<std::string> names = packDeviceNames();
    if(names.empty())
    {
        QMessageBox::information(this, QStringLiteral("Action Editor"),
                                 QStringLiteral("This pack has no per-controller rows to map."));
        return;
    }

    QDialog dlg(this);
    dlg.setWindowTitle(QStringLiteral("Map controllers"));
    QVBoxLayout* layout = new QVBoxLayout(&dlg);
    layout->addWidget(new QLabel(
        QStringLiteral("Point each controller from this pack at one of yours.\n"
                       "LED and zone rows copy in order. A 10-row mouse mapped onto a 2-row mouse keeps the first two and drops the rest.")));
    QFormLayout* form = new QFormLayout();
    std::vector<QComboBox*> choices;
    const std::vector<int> scene = sceneDevices();
    for(const std::string& name : names)
    {
        QComboBox* combo = new QComboBox();
        combo->addItem(QStringLiteral("Not mapped"), -1);
        for(int device : scene)
        {
            const std::string key = deviceKey(device);
            combo->addItem(QString::fromStdString(key), device);
            if(key == name || (combo->currentIndex() <= 0 && ControllerNamesMatch(key, name)))
            {
                combo->setCurrentIndex(combo->count() - 1);
            }
        }
        form->addRow(QString::fromStdString(name), combo);
        choices.push_back(combo);
    }
    layout->addLayout(form);
    QDialogButtonBox* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    connect(buttons, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    layout->addWidget(buttons);
    if(dlg.exec() != QDialog::Accepted)
    {
        return;
    }

    const std::vector<Action::Track> before = pack_.tracks;
    std::vector<bool> drop(before.size(), false);
    std::vector<std::string> devices;
    for(size_t i = 0; i < names.size(); ++i)
    {
        const int to = choices[i]->currentData().toInt();
        const std::string to_name = to >= 0 ? deviceKey(to) : names[i];
        AddName(&devices, to_name);
        if(to_name != names[i])
        {
            mapController(before, names[i], to, &drop);
        }
    }
    if(!pack_.devices.empty()) /* empty means every controller */
    {
        pack_.devices = std::move(devices);
    }
    std::vector<Action::Track> kept;
    for(size_t i = 0; i < drop.size(); ++i)
    {
        if(!drop[i])
        {
            kept.push_back(std::move(pack_.tracks[i]));
        }
    }
    const int dropped = (int)(drop.size() - kept.size());
    pack_.tracks = std::move(kept);

    selected_track_ = -1;
    selected_clip_ = -1;
    onRebuildTimelineModel();
    timeline_->setSelectedClip(-1, -1);
    clipEdited();
    applyClipToForm();
    status_label_->setText(dropped > 0
                                ? QStringLiteral("Mapped. %1 extra row(s) did not fit and were dropped.").arg(dropped)
                                : QStringLiteral("Controller rows mapped to this scene"));
}

void ActionEditorDialog::onPickControllers()
{
    if(promptSelectControllers(&pack_.devices))
    {
        onRebuildTimelineModel();
        packEdited();
        status_label_->setText(QStringLiteral("%1 controller(s) on this pack").arg((int)pack_.devices.size()));
    }
}

bool ActionEditorDialog::deviceSelectedForPack(const std::string& key) const
{
    return pack_.devices.empty() /* the whole scene */
        || std::any_of(pack_.devices.begin(), pack_.devices.end(),
                       [&](const std::string& d) { return ControllerNamesMatch(key, d); });
}

void ActionEditorDialog::syncTimeSliderRanges()
{
    const int duration = duration_spin_->value();
    const QSignalBlocker block_start(start_slider_);
    const QSignalBlocker block_end(end_slider_);
    start_slider_->setRange(0, duration - 1);
    end_slider_->setRange(1, duration);
}

/** Shows the whole pack with this clip selected (none when it isn't in the pack). */
void ActionEditorDialog::showPack(int track_index, int clip_index)
{
    suppress_ui_ = true;
    name_edit_->setText(QString::fromStdString(pack_.name));
    duration_spin_->setValue(pack_.duration_ms);
    showData(loop_combo_, (int)pack_.loop);
    suppress_ui_ = false;
    syncTimeSliderRanges();

    selected_track_ = track_index;
    selected_clip_ = clip_index;
    if(!selectedClip())
    {
        selected_track_ = -1;
        selected_clip_ = -1;
    }
    timeline_->setDurationMs(pack_.duration_ms);
    onRebuildTimelineModel();
    timeline_->setSelectedClip(selected_track_, selected_clip_);
    applyClipToForm();
    updateTimeReadout();
}

void ActionEditorDialog::loadIntoUi()
{
    timeline_->clearThumbs();
    timeline_->setPlayheadMs(0);
    showSaveFolder();
    showPack(-1, -1);
    history_timer_->stop();
    history_.Reset(ActionEditorHistory::Make(pack_, -1, -1));
    updateHistoryUi();
    updateWindowTitle();
}

void ActionEditorDialog::onDurationChanged(int value)
{
    if(suppress_ui_)
    {
        return;
    }
    pack_.duration_ms = value;
    syncTimeSliderRanges();
    for(Action::Marker& marker : pack_.markers)
    {
        marker.ms = std::min(marker.ms, value);
    }
    for(Action::Track& track : pack_.tracks)
    {
        for(Action::Clip& clip : track.clips)
        {
            clip.start_ms = std::clamp(clip.start_ms, 0, value - 1);
            clip.end_ms = std::clamp(clip.end_ms, clip.start_ms + 1, value);
        }
    }
    timeline_->setDurationMs(value);
    updateTimeReadout();
    clipEdited();
    applyClipToForm();
}

void ActionEditorDialog::onPlayheadChanged(int ms)
{
    timeline_->setPlayheadMs(ms);
    updateTimeReadout();
    showMotionAtPlayhead();
    if(player_.IsPlaying())
    {
        player_.SeekToLocalMs(ms);
        wall_.restart();
        last_elapsed_ms_ = 0;
        tab_->ApplyActionPreviewFrame(player_);
    }
}

void ActionEditorDialog::keyPressEvent(QKeyEvent* event)
{
    const QWidget* focus = focusWidget();
    const bool typing = qobject_cast<const QLineEdit*>(focus) || qobject_cast<const QAbstractSpinBox*>(focus);
    const bool plain = event->modifiers() == Qt::NoModifier;
    const int key = event->key();
    if(key == Qt::Key_Escape && player_.IsPlaying())
    {
        stopPreview();
    }
    else if(typing)
    {
        QDialog::keyPressEvent(event);
        return;
    }
    else if(key == Qt::Key_Space && !player_.IsPlaying() && (event->modifiers() & Qt::ShiftModifier))
    {
        playSelectedTrack();
    }
    else if(key == Qt::Key_Space)
    {
        togglePlayFromPlayhead();
    }
    else if(key == Qt::Key_M && plain)
    {
        /* A marker at the playhead: tap it along to the action while playing. */
        timeline_->addMarkerAt(timeline_->playheadMs());
    }
    else if((key == Qt::Key_BracketLeft || key == Qt::Key_BracketRight) && plain)
    {
        const int now = timeline_->playheadMs();
        const int to = key == Qt::Key_BracketLeft ? timeline_->previousMarkerMs(now) : timeline_->nextMarkerMs(now);
        if(to >= 0)
        {
            onPlayheadChanged(to);
        }
    }
    else if(key == Qt::Key_Home)
    {
        goToStart();
    }
    else if((key == Qt::Key_Delete || key == Qt::Key_Backspace) && selectedClip())
    {
        if(focus == motion_table_)
        {
            onMotionRemoveKey();
        }
        else
        {
            onRemoveClip();
        }
    }
    else
    {
        QDialog::keyPressEvent(event);
        return;
    }
    event->accept();
}

void ActionEditorDialog::updateSelectionActions()
{
    const Action::Clip* clip = selectedClip();
    remove_clip_button_->setEnabled(clip != nullptr);
    props_hint_->setText(clip ? ActionCatalog::EffectNameForId(ActionCatalog::LoadEntries(toolbox_dir_),
                                                               QString::fromStdString(Action::script::FileId(*clip)))
                              : QStringLiteral("Select a clip to edit"));
    effect_toolbar_->setCurvesEnabled(hasClips());
}

bool ActionEditorDialog::hasClips() const
{
    return std::any_of(pack_.tracks.begin(), pack_.tracks.end(),
                       [](const Action::Track& track) { return !track.clips.empty(); });
}

void ActionEditorDialog::onClipSelected(int track_index, int clip_index)
{
    selected_track_ = track_index;
    selected_clip_ = clip_index;
    applyClipToForm();
    scheduleHistoryCommit(); /* undo comes back to this selection */
}

void ActionEditorDialog::onToolbarEffectClicked(const QString& effect_id)
{
    timeline_->beginPlacement(effect_id);
    status_label_->setText(QStringLiteral("Click a row to place it \u00b7 Shift+click places more \u00b7 Esc cancels"));
}

void ActionEditorDialog::onRemoveClip()
{
    if(!selectedClip())
    {
        return;
    }
    timeline_->cancelDrag();
    std::vector<Action::Clip>& clips = pack_.tracks[(size_t)selected_track_].clips;
    clips.erase(clips.begin() + selected_clip_);
    if(clips.empty())
    {
        pack_.tracks.erase(pack_.tracks.begin() + selected_track_);
        selected_track_ = -1;
        selected_clip_ = -1;
    }
    else
    {
        selected_clip_ = std::min(selected_clip_, (int)clips.size() - 1);
    }
    timeline_->setSelectedClip(selected_track_, selected_clip_);
    clipEdited();
    applyClipToForm();
}

Action::Clip* ActionEditorDialog::selectedClip()
{
    if(selected_track_ < 0 || selected_track_ >= (int)pack_.tracks.size())
    {
        return nullptr;
    }
    std::vector<Action::Clip>& clips = pack_.tracks[(size_t)selected_track_].clips;
    return selected_clip_ >= 0 && selected_clip_ < (int)clips.size() ? &clips[(size_t)selected_clip_] : nullptr;
}

QString ActionEditorDialog::sanitizeId(const QString& name)
{
    QString out;
    for(QChar ch : name.toLower())
    {
        if(ch.isLetterOrNumber())
        {
            out.append(ch);
        }
        else if((ch.isSpace() || ch == '-' || ch == '_') && !out.isEmpty() && out.back() != '_')
        {
            out.append('_');
        }
    }
    while(out.endsWith('_'))
    {
        out.chop(1);
    }
    return out.isEmpty() ? QStringLiteral("pack") : out;
}

void ActionEditorDialog::applyMetaToPack()
{
    pack_.name = name_edit_->text().trimmed().toStdString();
    if(pack_.name.empty())
    {
        pack_.name = "Untitled";
    }
    pack_.loop = (Action::LoopMode)loop_combo_->currentData().toInt();
    if(pack_path_.empty())
    {
        pack_.id = sanitizeId(QString::fromStdString(pack_.name)).toStdString();
    }
}

/** Where a new pack goes: the category folder it was started in, as long as that is still the kind chosen. */
filesystem::path ActionEditorDialog::newPackFolder() const
{
    if(save_dest_combo_->currentData().toString() == QStringLiteral("movie-sync"))
    {
        return PluginSettingsPaths::MovieSyncEffectsDir(tab_->resource_manager)
             / FilePaths::FromQString(movie_category_combo_->currentData().toString());
    }
    const filesystem::path triggers = PluginSettingsPaths::TriggerEffectsDir(tab_->resource_manager);
    return FilePaths::StaysUnder(triggers, save_dir_) ? save_dir_ : triggers;
}

void ActionEditorDialog::onSave()
{
    stopPreview();
    applyFormToSelectedClip();
    applyMetaToPack();
    if(!hasClips())
    {
        QMessageBox::warning(this, QStringLiteral("Action Editor"),
                             QStringLiteral("Add at least one clip on the timeline before saving."));
        return;
    }
    filesystem::path path = pack_path_;
    if(path.empty())
    {
        const filesystem::path folder = newPackFolder();
        const std::string id = pack_.id;
        std::error_code ec;
        path = folder / FilePaths::FromUtf8(id + Action::kFileSuffix);
        for(int n = 2; filesystem::exists(path, ec); ++n)
        {
            pack_.id = id + "_" + std::to_string(n);
            path = folder / FilePaths::FromUtf8(pack_.id + Action::kFileSuffix);
        }
    }
    std::string err;
    if(!Action::SaveToFile(path, pack_, &err))
    {
        QMessageBox::warning(this, QStringLiteral("Action Editor"),
                             QStringLiteral("Save failed:\n%1").arg(QString::fromStdString(err)));
        return;
    }
    pack_path_ = path;
    save_dir_ = path.parent_path();
    showSaveFolder();
    commitHistoryNow();
    history_.MarkSaved(Action::ToJson(pack_).dump());
    updateWindowTitle();
    status_label_->setText(QStringLiteral("Saved %1").arg(FilePaths::ToQString(path.filename())));
    emit packSaved(FilePaths::ToQString(path));
}

void ActionEditorDialog::setPlayingUi(bool playing)
{
    preview_button_->setIcon(PluginTheme::MakeIcon(playing ? PluginTheme::Icon::Stop : PluginTheme::Icon::Play,
                                                   preview_button_->palette()));
    preview_button_->setToolTip(playing ? QStringLiteral("Stop (Space or Esc)")
                                        : QStringLiteral("Play from the playhead (Space)"));
    preview_button_->setAccessibleName(playing ? QStringLiteral("Stop") : QStringLiteral("Play"));
    preview_menu_button_->setEnabled(!playing);
    save_button_->setEnabled(!playing);
}

void ActionEditorDialog::stopPreview()
{
    if(player_.IsPlaying())
    {
        endPreview(QStringLiteral("Preview stopped"));
    }
}

void ActionEditorDialog::endPreview(const QString& status)
{
    timer_->stop();
    player_.Stop();
    tab_->ClearActionPreview();
    setPlayingUi(false);
    status_label_->setText(status);
}

/** Plays these tracks of the pack; all of it when `targets` is empty. */
void ActionEditorDialog::startPreview(std::vector<Action::Target> targets, int start_ms, const QString& status)
{
    if(tab_->resource_manager->GetRGBControllers().empty())
    {
        QMessageBox::warning(this, QStringLiteral("Action Editor"), QStringLiteral("No OpenRGB controllers available."));
        return;
    }
    tab_->PrepareActionPreview();
    preview_targets_ = std::move(targets);
    preview_pack_dirty_ = false;
    emit previewStarted();
    player_.SetPack(previewPack());
    player_.SeekToLocalMs(start_ms);
    player_.Play();
    wall_.restart();
    last_elapsed_ms_ = 0;
    setPlayingUi(true);
    timer_->start();
    timeline_->setPlayheadMs(player_.LocalMs());
    updateTimeReadout();
    tab_->ApplyActionPreviewFrame(player_);
    status_label_->setText(status);
}

Action::Pack ActionEditorDialog::previewPack() const
{
    Action::Pack pack = pack_;
    if(!preview_targets_.empty())
    {
        pack.tracks.erase(std::remove_if(pack.tracks.begin(), pack.tracks.end(),
                                         [this](const Action::Track& track) {
                                             return std::none_of(preview_targets_.begin(), preview_targets_.end(),
                                                                 [&](const Action::Target& target) {
                                                                     return Action::TargetEquals(track.target, target);
                                                                 });
                                         }),
                          pack.tracks.end());
    }
    return pack;
}

/** Stops a running preview, or takes in what is still in the form; true when a new one may start. */
bool ActionEditorDialog::readyToPreview()
{
    if(player_.IsPlaying())
    {
        stopPreview();
        return false;
    }
    applyFormToSelectedClip();
    applyMetaToPack();
    return true;
}

void ActionEditorDialog::onPreviewPack(int start_ms)
{
    if(readyToPreview())
    {
        startPreview({}, start_ms, start_ms > 0 ? QStringLiteral("Previewing pack from %1 ms...").arg(start_ms)
                                                : QStringLiteral("Previewing pack..."));
    }
}

void ActionEditorDialog::onPreviewRow(int row_index, int start_ms)
{
    if(!readyToPreview() || row_index < 0 || row_index >= timeline_->rows().size())
    {
        return;
    }
    const QString label = timeline_->rows()[row_index].label;
    const QVector<Action::Target> scopes = timeline_->subtreeTargetsForRow(row_index);
    if(std::none_of(pack_.tracks.begin(), pack_.tracks.end(), [&](const Action::Track& track) {
           return std::any_of(scopes.begin(), scopes.end(),
                              [&](const Action::Target& scope) { return Action::TargetEquals(track.target, scope); });
       }))
    {
        QMessageBox::information(this, QStringLiteral("Action Editor"),
                                 QStringLiteral("No effects on \"%1\" (or its children).").arg(label));
        return;
    }
    startPreview({scopes.begin(), scopes.end()}, start_ms, QStringLiteral("Previewing \"%1\"...").arg(label));
}

void ActionEditorDialog::onPreviewTrack(int track_index, int start_ms)
{
    if(!readyToPreview() || track_index < 0 || track_index >= (int)pack_.tracks.size())
    {
        return;
    }
    const Action::Track& track = pack_.tracks[(size_t)track_index];
    const QString label = QString::fromStdString(track.name);
    startPreview({track.target}, start_ms,
                 start_ms > 0 ? QStringLiteral("Previewing \"%1\" from %2 ms...").arg(label).arg(start_ms)
                              : QStringLiteral("Previewing \"%1\"...").arg(label));
}

void ActionEditorDialog::playSelectedTrack()
{
    if(selected_track_ >= 0)
    {
        onPreviewTrack(selected_track_, 0);
    }
    else
    {
        onPreviewRow(std::max(0, timeline_->selectedRowIndex()), 0);
    }
}

void ActionEditorDialog::packEdited()
{
    scheduleHistoryCommit();
    preview_pack_dirty_ = true;
}

void ActionEditorDialog::clipEdited()
{
    packEdited();
    timeline_->requestContentRepaint();
}

void ActionEditorDialog::scheduleTimelineRefresh()
{
    timeline_refresh_timer_->start();
}

void ActionEditorDialog::onTick()
{
    const int elapsed = (int)wall_.elapsed();
    const int dt = std::max(0, elapsed - last_elapsed_ms_);
    last_elapsed_ms_ = elapsed;
    if(preview_pack_dirty_)
    {
        preview_pack_dirty_ = false;
        player_.UpdatePack(previewPack());
    }
    if(!player_.Tick(dt, true))
    {
        endPreview(QStringLiteral("Preview finished"));
        return;
    }
    tab_->ApplyActionPreviewFrame(player_);
    timeline_->setPlayheadMs(player_.LocalMs());
    updateTimeReadout();
    followPlayhead();
}

void ActionEditorDialog::scheduleHistoryCommit()
{
    if(!restoring_history_)
    {
        history_timer_->start();
        updateHistoryUi();
    }
}

void ActionEditorDialog::commitHistoryNow()
{
    /* A drag is one step: wait until the mouse is released. */
    if(timeline_->isDragging())
    {
        history_timer_->start();
        return;
    }
    history_timer_->stop();
    history_.Commit(ActionEditorHistory::Make(pack_, selected_track_, selected_clip_));
    updateHistoryUi();
    updateWindowTitle();
}

void ActionEditorDialog::undo()
{
    if(timeline_->isDragging())
    {
        return;
    }
    commitHistoryNow();
    if(history_.CanUndo())
    {
        restoreSnapshot(history_.Undo());
        status_label_->setText(QStringLiteral("Undo"));
    }
}

void ActionEditorDialog::redo()
{
    if(timeline_->isDragging())
    {
        return;
    }
    commitHistoryNow();
    if(history_.CanRedo())
    {
        restoreSnapshot(history_.Redo());
        status_label_->setText(QStringLiteral("Redo"));
    }
}

void ActionEditorDialog::restoreSnapshot(const ActionEditorHistory::Snapshot& snapshot)
{
    restoring_history_ = true;
    timeline_->cancelDrag();
    pack_ = snapshot.pack;
    showPack(snapshot.selected_track, snapshot.selected_clip);
    preview_pack_dirty_ = true;
    restoring_history_ = false;
    updateHistoryUi();
    updateWindowTitle();
}

void ActionEditorDialog::updateHistoryUi()
{
    undo_action_->setEnabled(history_.CanUndo() || history_timer_->isActive());
    redo_action_->setEnabled(history_.CanRedo());
}

bool ActionEditorDialog::hasUnsavedChanges() const
{
    return !history_.IsSaved(Action::ToJson(pack_).dump());
}

bool ActionEditorDialog::confirmLeaveUnsaved()
{
    if(!hasUnsavedChanges())
    {
        return true;
    }
    const QMessageBox::StandardButton choice = QMessageBox::question(
        this,
        QStringLiteral("Action Editor"),
        QStringLiteral("Save changes to \"%1\"?").arg(QString::fromStdString(pack_.name)),
        QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel,
        QMessageBox::Save);
    if(choice == QMessageBox::Save)
    {
        onSave();
        return !hasUnsavedChanges();
    }
    return choice == QMessageBox::Discard;
}

void ActionEditorDialog::updateWindowTitle()
{
    const QString name = pack_path_.empty() ? QStringLiteral("New") : QString::fromStdString(pack_.name);
    setWindowTitle(QStringLiteral("Action Editor  -  %1%2").arg(name, hasUnsavedChanges() ? QStringLiteral(" *") : QString()));
}

/** Escape, the Close button and the window's own close all end here. */
void ActionEditorDialog::reject()
{
    if(confirmLeaveUnsaved())
    {
        stopPreview();
        QDialog::reject();
    }
}

static constexpr double kMinPixelsPerSecond = 20.0;
static constexpr double kMaxPixelsPerSecond = 400.0;
static constexpr int kZoomSteps = 1000;

/* Logarithmic: every step zooms by the same ratio across the whole range. */
static int ZoomToSlider(double pps)
{
    const double t = std::log(std::clamp(pps, kMinPixelsPerSecond, kMaxPixelsPerSecond) / kMinPixelsPerSecond)
                   / std::log(kMaxPixelsPerSecond / kMinPixelsPerSecond);
    return (int)std::lround(t * kZoomSteps);
}

static double SliderToZoom(int value)
{
    const double t = std::clamp(value, 0, kZoomSteps) / (double)kZoomSteps;
    return kMinPixelsPerSecond * std::pow(kMaxPixelsPerSecond / kMinPixelsPerSecond, t);
}

static QString FormatClock(int ms)
{
    ms = std::max(0, ms);
    return QStringLiteral("%1:%2.%3")
        .arg(ms / 60000)
        .arg((ms / 1000) % 60, 2, 10, QLatin1Char('0'))
        .arg(ms % 1000, 3, 10, QLatin1Char('0'));
}

static QFrame* BarSeparator(QWidget* parent)
{
    QFrame* line = new QFrame(parent);
    line->setFrameShape(QFrame::VLine);
    line->setFrameShadow(QFrame::Sunken);
    line->setFixedHeight(18);
    return line;
}

QWidget* ActionEditorDialog::buildTopBar()
{
    QWidget* bar = new QWidget(this);
    bar->setObjectName(QStringLiteral("actionEditorTopBar"));
    QHBoxLayout* row = new QHBoxLayout(bar);
    row->setContentsMargins(0, 0, 0, 2);
    row->setSpacing(2);

    auto add_action_button = [&](QAction* action) {
        QToolButton* button = new QToolButton(bar);
        button->setDefaultAction(action);
        button->setIconSize(QSize(18, 18));
        button->setFixedSize(30, 28);
        button->setAutoRaise(true);
        row->addWidget(button);
    };
    add_action_button(undo_action_);
    add_action_button(redo_action_);
    row->addSpacing(4);
    row->addWidget(BarSeparator(bar));
    row->addSpacing(4);

    QToolButton* snap = PluginTheme::MakeToolButton(
        PluginTheme::Icon::Snap,
        QStringLiteral("Snap to clip edges and the playhead (hold Alt to place freely)"),
        bar, true);
    snap->setChecked(true);
    connect(snap, &QToolButton::toggled, this, [this](bool on) {
        timeline_->setSnapEnabled(on);
    });
    row->addWidget(snap);
    row->addSpacing(4);
    row->addWidget(BarSeparator(bar));
    row->addSpacing(4);
    row->addWidget(effect_toolbar_);
    row->addStretch(1);

    PluginTheme::ApplyFlatToolBar(bar);
    return bar;
}

QWidget* ActionEditorDialog::buildTransportBar()
{
    QWidget* bar = new QWidget(this);
    bar->setObjectName(QStringLiteral("actionEditorTransport"));
    QHBoxLayout* row = new QHBoxLayout(bar);
    row->setContentsMargins(0, 4, 0, 0);
    row->setSpacing(2);

    QToolButton* to_start = PluginTheme::MakeToolButton(PluginTheme::Icon::ToStart,
                                                   QStringLiteral("Go to start (Home)"), bar);
    connect(to_start, &QToolButton::clicked, this, &ActionEditorDialog::goToStart);
    row->addWidget(to_start);

    preview_button_ = PluginTheme::MakeToolButton(PluginTheme::Icon::Play,
                                                  QStringLiteral("Play from the playhead (Space)"), bar);
    connect(preview_button_, &QToolButton::clicked, this, &ActionEditorDialog::togglePlayFromPlayhead);
    row->addWidget(preview_button_);

    preview_menu_button_ = new QToolButton(bar);
    preview_menu_button_->setArrowType(Qt::DownArrow);
    preview_menu_button_->setToolTip(QStringLiteral("More ways to preview"));
    preview_menu_button_->setAccessibleName(QStringLiteral("Preview options"));
    preview_menu_button_->setPopupMode(QToolButton::InstantPopup);
    preview_menu_button_->setFixedSize(18, 28);
    QMenu* preview_menu = new QMenu(preview_menu_button_);
    preview_menu->addAction(QStringLiteral("Play from the playhead\tSpace"), this,
                            &ActionEditorDialog::togglePlayFromPlayhead);
    preview_menu->addAction(QStringLiteral("Play whole pack from the start"), this, [this]() { onPreviewPack(0); });
    preview_menu->addAction(QStringLiteral("Play selected track only\tShift+Space"), this,
                            &ActionEditorDialog::playSelectedTrack);
    preview_menu_button_->setMenu(preview_menu);
    row->addWidget(preview_menu_button_);

    follow_button_ = PluginTheme::MakeToolButton(
        PluginTheme::Icon::Follow, QStringLiteral("Follow the playhead while playing"), bar, true);
    follow_button_->setChecked(true);
    row->addWidget(follow_button_);

    row->addSpacing(8);
    time_label_ = new QLabel(bar);
    time_label_->setToolTip(QStringLiteral("Playhead / pack length"));
    QFont mono(QStringLiteral("Consolas"));
    mono.setStyleHint(QFont::Monospace);
    time_label_->setFont(mono);
    row->addWidget(time_label_);
    row->addSpacing(12);
    row->addWidget(BarSeparator(bar));
    row->addSpacing(6);

    QToolButton* zoom_out = PluginTheme::MakeToolButton(PluginTheme::Icon::ZoomOut, QStringLiteral("Zoom out (Ctrl+wheel)"), bar);
    QToolButton* zoom_in = PluginTheme::MakeToolButton(PluginTheme::Icon::ZoomIn, QStringLiteral("Zoom in (Ctrl+wheel)"), bar);
    QToolButton* zoom_fit = PluginTheme::MakeToolButton(PluginTheme::Icon::ZoomFit, QStringLiteral("Fit the whole pack"), bar);
    zoom_slider_ = new QSlider(Qt::Horizontal, bar);
    zoom_slider_->setRange(0, kZoomSteps);
    zoom_slider_->setPageStep(100);
    zoom_slider_->setMinimumWidth(120);
    zoom_slider_->setMaximumWidth(240);
    zoom_slider_->setToolTip(QStringLiteral("Timeline zoom"));
    zoom_slider_->setAccessibleName(QStringLiteral("Timeline zoom"));
    zoom_slider_->setValue(ZoomToSlider(timeline_->pixelsPerSecond()));
    connect(zoom_slider_, &QSlider::valueChanged, this, [this](int v) {
        timeline_->setPixelsPerSecond(SliderToZoom(v));

    });
    connect(zoom_out, &QToolButton::clicked, zoom_slider_, [this]() { zoom_slider_->setValue(zoom_slider_->value() - 80); });
    connect(zoom_in, &QToolButton::clicked, zoom_slider_, [this]() { zoom_slider_->setValue(zoom_slider_->value() + 80); });
    connect(zoom_fit, &QToolButton::clicked, this, &ActionEditorDialog::zoomToFit);
    row->addWidget(zoom_out);
    row->addWidget(zoom_slider_);
    row->addWidget(zoom_in);
    row->addWidget(zoom_fit);
    row->addSpacing(10);

    status_label_ = new QLabel(QStringLiteral("Idle"), bar);
    PluginUiApplyMutedSecondaryLabel(status_label_);
    status_label_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    status_label_->setMinimumWidth(40);
    row->addWidget(status_label_, 1);

    save_button_ = new QPushButton(QStringLiteral("Save"), bar);
    save_button_->setToolTip(QStringLiteral("Save the pack (Ctrl+S)"));
    PluginUiApplyPrimaryButton(save_button_);
    QAction* save_action = new QAction(this);
    save_action->setShortcut(QKeySequence::Save);
    save_action->setShortcutContext(Qt::WindowShortcut);
    connect(save_action, &QAction::triggered, this, &ActionEditorDialog::onSave);
    addAction(save_action);
    QPushButton* close_button = new QPushButton(QStringLiteral("Close"), bar);
    connect(close_button, &QPushButton::clicked, this, &QDialog::reject);
    row->addWidget(save_button_);
    row->addWidget(close_button);

    follow_anim_ = new QPropertyAnimation(this);
    follow_anim_->setPropertyName("value");
    follow_anim_->setDuration(320);
    follow_anim_->setEasingCurve(QEasingCurve::OutCubic);

    PluginTheme::ApplyFlatToolBar(bar);
    updateTimeReadout();
    return bar;
}

void ActionEditorDialog::togglePlayFromPlayhead()
{
    if(player_.IsPlaying())
    {
        stopPreview();
        return;
    }
    int from = timeline_->playheadMs();
    if(from >= pack_.duration_ms - 1)
    {
        from = 0; // at the end: play again from the top
    }
    onPreviewPack(from);
}

void ActionEditorDialog::goToStart()
{
    onPlayheadChanged(0);
    timeline_scroll_->horizontalScrollBar()->setValue(0);
}

void ActionEditorDialog::updateTimeReadout()
{
    const int now = timeline_->playheadMs();
    time_label_->setText(QStringLiteral("%1 / %2").arg(FormatClock(now), FormatClock(pack_.duration_ms)));
}

void ActionEditorDialog::followPlayhead()
{
    if(!follow_button_->isChecked())
    {
        return;
    }
    QScrollBar* bar = timeline_scroll_->horizontalScrollBar();
    if(bar->maximum() <= bar->minimum() || follow_anim_->state() == QAbstractAnimation::Running)
    {
        return;
    }
    const int view_w = timeline_scroll_->viewport()->width();
    const int x = timeline_->xForMs(timeline_->playheadMs());
    const int rel = x - bar->value();
    const int left_edge = timeline_->gutterWidth();
    if(rel >= left_edge && rel <= (int)(view_w * 0.85))
    {
        return;
    }
    /* Turn the page so the playhead lands near the left, just after the row labels. */
    const int target = std::clamp(x - left_edge - (int)(view_w * 0.10), bar->minimum(), bar->maximum());
    if(rel < left_edge)
    {
        bar->setValue(target); // looped back: jump, don't slide backwards
        return;
    }
    follow_anim_->setTargetObject(bar);
    follow_anim_->setStartValue(bar->value());
    follow_anim_->setEndValue(target);
    follow_anim_->start();
}

void ActionEditorDialog::syncZoomSlider(double pixels_per_second)
{
    const QSignalBlocker block(zoom_slider_);
    zoom_slider_->setValue(ZoomToSlider(pixels_per_second));
}

void ActionEditorDialog::zoomToFit()
{
    const int usable = timeline_scroll_->viewport()->width() - timeline_->gutterWidth() - 48;
    const double seconds = std::max(0.1, pack_.duration_ms / 1000.0);
    timeline_->setPixelsPerSecond(std::max(1, usable) / seconds);
    timeline_scroll_->horizontalScrollBar()->setValue(0);
}
