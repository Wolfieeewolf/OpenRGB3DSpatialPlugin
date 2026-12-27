// SPDX-License-Identifier: GPL-2.0-or-later

#include "ActionEditorDialog.h"
#include "ActionCatalog.h"
#include "ActionCurveBar.h"
#include "ActionGradientBar.h"
#include "ActionMedia.h"
#include "ActionScript.h"
#include "ActionTimelineWidget.h"
#include "ActionToolBar.h"
#include "ActionUserCurves.h"
#include "ActionUserGradients.h"
#include "EffectSliderRow.h"
#include "OpenRGB3DSpatialTab.h"
#include "PluginCardSection.h"

#include <QCheckBox>
#include <QColorDialog>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QIcon>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPixmap>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QTableWidget>

#include <algorithm>
#include <cmath>
#include <vector>

static QColor RgbToQColor(RGBColor c)
{
    return QColor(RGBGetRValue(c), RGBGetGValue(c), RGBGetBValue(c));
}

static RGBColor QColorToRgb(const QColor& c)
{
    return ToRGBColor(c.red(), c.green(), c.blue());
}

static int Percent(float fraction)
{
    return (int)std::lround(fraction * 100.0f);
}

/** Shows the built-in curve this is, or "Custom". */
static void ShowCurvePreset(QComboBox* combo, const char* builtin_id)
{
    const int index = builtin_id ? combo->findData(QString::fromUtf8(builtin_id)) : -1;
    combo->setCurrentIndex(index >= 0 ? index : combo->findData(QStringLiteral("custom")));
}

static void SetClipColor(Action::Clip* clip, RGBColor color)
{
    clip->color = color;
    clip->color_from = color;
    clip->color_to = color;
    clip->gradient = {{0.0f, color}};
}

static void TakeColorsFromGradient(Action::Clip* clip)
{
    clip->color = clip->gradient.front().color;
    clip->color_from = clip->gradient.front().color;
    clip->color_to = clip->gradient.back().color;
}

static void SpreadStops(std::vector<Action::GradientStop>* stops)
{
    const float last = (float)std::max<size_t>(1, stops->size() - 1);
    for(size_t i = 0; i < stops->size(); ++i)
    {
        (*stops)[i].pos = (float)i / last;
    }
}

/** What the clip's effect file says it can be set to. */
static ActionCatalog::Entry KnobsOf(const Action::Clip* clip, const filesystem::path& toolbox_dir)
{
    if(clip)
    {
        const QString id = QString::fromStdString(Action::script::FileId(*clip));
        for(const ActionCatalog::Entry& entry : ActionCatalog::LoadEntries(toolbox_dir))
        {
            if(entry.id == id)
            {
                return entry;
            }
        }
    }
    return {};
}

/* ------------------------------------------------------- colours and gradients -- */

/** Selects a clip of the pack; null when there is no such clip. */
Action::Clip* ActionEditorDialog::pickClip(int track_index, int clip_index)
{
    selected_track_ = track_index;
    selected_clip_ = clip_index;
    timeline_->setSelectedClip(track_index, clip_index);
    Action::Clip* clip = selectedClip();
    if(!clip)
    {
        status_label_->setText(QStringLiteral("Select a clip on the timeline first"));
    }
    return clip;
}

void ActionEditorDialog::onToolbarColorClicked(unsigned int rgb)
{
    onColorApplied(selected_track_, selected_clip_, rgb);
}

void ActionEditorDialog::onColorApplied(int track_index, int clip_index, unsigned int rgb)
{
    if(Action::Clip* clip = pickClip(track_index, clip_index))
    {
        SetClipColor(clip, (RGBColor)rgb);
        clipEdited();
        applyClipToForm();
    }
}

void ActionEditorDialog::onColorDropped(int row_index, int ms, unsigned int rgb)
{
    addClipAt(row_index, ms);
    onToolbarColorClicked(rgb);
}

void ActionEditorDialog::onToolbarGradientClicked(const QString& preset_id)
{
    onGradientPresetApplied(selected_track_, selected_clip_, preset_id);
}

void ActionEditorDialog::onGradientDropped(int row_index, int ms, const QString& preset_id)
{
    addClipAt(row_index, ms);
    onToolbarGradientClicked(preset_id);
}

void ActionEditorDialog::onGradientPresetApplied(int track_index, int clip_index, const QString& preset_id)
{
    if(Action::Clip* clip = pickClip(track_index, clip_index))
    {
        applyGradientPreset(clip, preset_id);
        clipEdited();
        applyClipToForm();
    }
}

/** The preset's colours, on a clip that may not be in the pack yet. */
void ActionEditorDialog::applyGradientPreset(Action::Clip* clip, const QString& preset_id) const
{
    if(!ActionUserGradients::Apply(clip, preset_id, gradients_file_))
    {
        Action::ApplyGradientPresetId(clip, preset_id.toUtf8().constData(), colorFromButton(color_button_));
    }
}

void ActionEditorDialog::onGradientPreset()
{
    const QString preset = gradient_preset_->currentData().toString();
    delete_gradient_button_->setEnabled(!preset.isEmpty());
    if(!suppress_ui_ && !preset.isEmpty())
    {
        onToolbarGradientClicked(preset);
    }
}

/** Lists the gradients again, with this one shown (the one that is shown now when empty). */
void ActionEditorDialog::reloadGradients(const QString& show_id)
{
    const QString shown = show_id.isEmpty() ? gradient_preset_->currentData().toString() : show_id;
    {
        const QSignalBlocker block(gradient_preset_);
        gradient_preset_->clear();
        gradient_preset_->addItem(QStringLiteral("Preset…"), QString());
        bool separated = false;
        for(const ActionUserGradients::Entry& entry : ActionUserGradients::Visible(gradients_file_))
        {
            if(!separated && !ActionUserGradients::IsBuiltin(entry.id))
            {
                gradient_preset_->insertSeparator(gradient_preset_->count());
                separated = true;
            }
            gradient_preset_->addItem(entry.label, entry.id);
        }
        gradient_preset_->setCurrentIndex(std::max(0, gradient_preset_->findData(shown)));
    }
    delete_gradient_button_->setEnabled(!gradient_preset_->currentData().toString().isEmpty());
    effect_toolbar_->reloadUserGradients();
}

QString ActionEditorDialog::gradientLabel(const QString& id) const
{
    const int index = gradient_preset_->findData(id);
    return index >= 0 ? gradient_preset_->itemText(index) : id;
}

/** Saves the selected clip's gradient as this preset, new or not. */
void ActionEditorDialog::saveGradientPreset(const QString& id, const QString& label)
{
    const Action::Clip* clip = selectedClip();
    if(!clip || !ActionUserGradients::Replace(gradients_file_, id, label, clip->gradient))
    {
        status_label_->setText(QStringLiteral("Could not save the gradient"));
        return;
    }
    reloadGradients(id);
    status_label_->setText(QStringLiteral("Saved gradient %1").arg(label));
}

void ActionEditorDialog::onSaveUserGradient()
{
    const QString selected_id = gradient_preset_->currentData().toString();
    QString id;
    QString label;
    if(!selected_id.isEmpty())
    {
        QMessageBox box(this);
        box.setIcon(QMessageBox::Question);
        box.setWindowTitle(QStringLiteral("Save gradient"));
        box.setText(QStringLiteral("Preset “%1” is selected.").arg(gradientLabel(selected_id)));
        box.setInformativeText(QStringLiteral("Overwrite it (including renaming), or save as a new preset?"));
        const QPushButton* overwrite = box.addButton(QStringLiteral("Overwrite…"), QMessageBox::AcceptRole);
        const QPushButton* save_new = box.addButton(QStringLiteral("Save as new…"), QMessageBox::ActionRole);
        box.addButton(QMessageBox::Cancel);
        box.exec();
        if(box.clickedButton() == overwrite)
        {
            id = selected_id;
            label = gradientLabel(selected_id);
        }
        else if(box.clickedButton() != save_new)
        {
            return;
        }
    }

    label = QInputDialog::getText(this, QStringLiteral("Save gradient"), QStringLiteral("Preset name"),
                                  QLineEdit::Normal, label)
                .trimmed();
    if(label.isEmpty())
    {
        return;
    }
    if(id.isEmpty())
    {
        id = ActionUserGradients::MakeId(label);
        if(gradient_preset_->findData(id) >= 0
           && QMessageBox::question(this, QStringLiteral("Save gradient"),
                                    QStringLiteral("There is a preset “%1” already. Overwrite it?").arg(gradientLabel(id)),
                                    QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Yes)
                  != QMessageBox::Yes)
        {
            return;
        }
    }
    saveGradientPreset(id, label);
}

void ActionEditorDialog::onOverwriteGradientPreset(const QString& preset_id)
{
    if(pickClip(selected_track_, selected_clip_))
    {
        saveGradientPreset(preset_id, gradientLabel(preset_id));
    }
}

void ActionEditorDialog::onDeleteGradientPreset(const QString& preset_id)
{
    const QString label = gradientLabel(preset_id);
    if(QMessageBox::question(this, QStringLiteral("Delete gradient"), QStringLiteral("Remove gradient “%1”?").arg(label))
       != QMessageBox::Yes)
    {
        return;
    }
    if(!ActionUserGradients::Remove(gradients_file_, preset_id))
    {
        status_label_->setText(QStringLiteral("Could not remove the gradient"));
        return;
    }
    reloadGradients();
    status_label_->setText(ActionUserGradients::IsBuiltin(preset_id)
        ? QStringLiteral("Removed gradient %1. Gradients > Removed presets brings it back.").arg(label)
        : QStringLiteral("Removed gradient %1").arg(label));
}

void ActionEditorDialog::onResetGradientPreset(const QString& preset_id)
{
    if(!ActionUserGradients::Reset(gradients_file_, preset_id))
    {
        status_label_->setText(QStringLiteral("Could not reset the gradient"));
        return;
    }
    reloadGradients();
    status_label_->setText(QStringLiteral("Restored the default gradient"));
}

void ActionEditorDialog::showClipColors(const Action::Clip& clip)
{
    setColorButton(color_button_, KnobsOf(&clip, toolbox_dir_).knob_color_to ? clip.color_from : clip.color);
    setColorButton(color_to_button_, clip.color_to);
    remove_color_button_->setEnabled(clip.gradient.size() > 1);
}

void ActionEditorDialog::onGradientStopsChanged()
{
    Action::Clip* clip = selectedClip();
    if(!clip)
    {
        return;
    }
    clip->gradient = gradient_bar_->stops();
    if(!gradient_bar_->isDragging())
    {
        TakeColorsFromGradient(clip);
        showClipColors(*clip);
    }
    packEdited();
    scheduleTimelineRefresh();
}

/** Another colour at the end, or one fewer, with the colours spread evenly. */
void ActionEditorDialog::changeColorCount(bool add)
{
    Action::Clip* clip = selectedClip();
    if(!clip || (!add && clip->gradient.size() <= 1))
    {
        return;
    }
    if(add)
    {
        clip->gradient.push_back(clip->gradient.back());
    }
    else
    {
        clip->gradient.pop_back();
    }
    SpreadStops(&clip->gradient);
    TakeColorsFromGradient(clip);
    gradient_bar_->setStops(clip->gradient);
    showClipColors(*clip);
    clipEdited();
}

void ActionEditorDialog::setColorButton(QPushButton* button, RGBColor color)
{
    button->setProperty("rgbColor", (uint)color);
    const QColor shown = RgbToQColor(color);
    QPixmap swatch(22, 16);
    swatch.fill(shown);
    button->setIcon(QIcon(swatch));
    button->setIconSize(swatch.size());
    button->setText(shown.name().toUpper());
}

RGBColor ActionEditorDialog::colorFromButton(const QPushButton* button)
{
    return (RGBColor)button->property("rgbColor").toUInt();
}

void ActionEditorDialog::pickColor(QPushButton* button, const QString& title)
{
    const QColor picked = QColorDialog::getColor(RgbToQColor(colorFromButton(button)), this, title);
    if(picked.isValid())
    {
        setColorButton(button, QColorToRgb(picked));
        onClipFieldChanged();
    }
}

/* --------------------------------------------------------------------- curves -- */

void ActionEditorDialog::onToolbarCurveClicked(const QString& preset_id)
{
    onCurvePresetApplied(selected_track_, selected_clip_, preset_id);
}

void ActionEditorDialog::onCurvePresetApplied(int track_index, int clip_index, const QString& preset_id)
{
    if(Action::Clip* clip = pickClip(track_index, clip_index))
    {
        ActionUserCurves::Apply(clip, preset_id, curves_file_);
        clipEdited();
        applyClipToForm();
    }
}

/** No curve is a flat one at full brightness. */
static void ShowCurve(ActionCurveBar* bar, const std::vector<Action::CurvePoint>& curve)
{
    bar->setPoints(curve.empty() ? std::vector<Action::CurvePoint>{{0.0f, 1.0f}, {1.0f, 1.0f}} : curve);
}

static bool IsFullBrightness(const std::vector<Action::CurvePoint>& curve)
{
    return std::all_of(curve.begin(), curve.end(), [](const Action::CurvePoint& p) { return p.value > 0.999f; });
}

void ActionEditorDialog::refillCurvePresets()
{
    const QSignalBlocker block(curve_combo_);
    curve_combo_->clear();
    for(const ActionUserCurves::Entry& curve : ActionUserCurves::Load(curves_file_))
    {
        curve_combo_->addItem(curve.label.isEmpty() ? curve.id : curve.label, curve.id);
    }
    curve_combo_->addItem(QStringLiteral("Custom"), QStringLiteral("custom"));
}

void ActionEditorDialog::onCurvePointsChanged()
{
    if(Action::Clip* clip = selectedClip())
    {
        clip->intensity_curve = curve_bar_->points();
        const QSignalBlocker block(curve_combo_);
        ShowCurvePreset(curve_combo_, Action::MatchBuiltinIntensityCurve(clip->intensity_curve));
        packEdited();
        scheduleTimelineRefresh();
    }
}

void ActionEditorDialog::onPeriodCurvePointsChanged()
{
    if(Action::Clip* clip = selectedClip())
    {
        clip->period_curve = period_curve_bar_->points();
        if(IsFullBrightness(clip->period_curve))
        {
            clip->period_curve.clear();
        }
        const QSignalBlocker block(period_curve_combo_);
        ShowCurvePreset(period_curve_combo_, Action::MatchBuiltinPeriodCurve(clip->period_curve));
        packEdited();
        scheduleTimelineRefresh();
    }
}

void ActionEditorDialog::onCurvePresetChanged()
{
    const QString id = curve_combo_->currentData().toString();
    Action::Clip* clip = selectedClip();
    if(!suppress_ui_ && clip && id != QStringLiteral("custom"))
    {
        ActionUserCurves::Apply(clip, id, curves_file_);
        ShowCurve(curve_bar_, clip->intensity_curve);
        clipEdited();
    }
}

void ActionEditorDialog::onPeriodCurvePresetChanged()
{
    const QString id = period_curve_combo_->currentData().toString();
    Action::Clip* clip = selectedClip();
    if(!suppress_ui_ && clip && id != QStringLiteral("custom"))
    {
        Action::ApplyBuiltinPeriodCurve(clip, id.toUtf8().constData());
        ShowCurve(period_curve_bar_, clip->period_curve);
        clipEdited();
    }
}

void ActionEditorDialog::onSaveUserCurve()
{
    const QString label = QInputDialog::getText(this, QStringLiteral("Save intensity curve"), QStringLiteral("Preset name:"),
                                                QLineEdit::Normal, QStringLiteral("My curve"))
                              .trimmed();
    if(label.isEmpty())
    {
        return;
    }
    const QString id = sanitizeId(label);
    if(curve_combo_->findData(id) >= 0
       && QMessageBox::question(this, QStringLiteral("Save intensity curve"),
                                QStringLiteral("There is a curve “%1” already. Overwrite it?").arg(label),
                                QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Yes)
              != QMessageBox::Yes)
    {
        return;
    }
    if(!ActionUserCurves::Upsert(curves_file_, {id, label, curve_bar_->points()}))
    {
        QMessageBox::warning(this, QStringLiteral("Intensity Curve"), QStringLiteral("Could not save curve preset."));
        return;
    }
    refillCurvePresets();
    effect_toolbar_->reloadUserCurves();
    {
        const QSignalBlocker block(curve_combo_);
        curve_combo_->setCurrentIndex(curve_combo_->findData(id));
    }
    status_label_->setText(QStringLiteral("Saved curve preset %1").arg(label));
}

/* ------------------------------------------------------------ the clip's form -- */

/** Shows only the settings this clip's effect uses. */
void ActionEditorDialog::updatePropVisibility()
{
    const Action::Clip* clip = selectedClip();
    const ActionCatalog::Entry knobs = KnobsOf(clip, toolbox_dir_);
    const std::string effect_id = clip ? clip->effect_id : std::string();
    const bool placed = clip && (Action::script::UsesWorld(effect_id)
                                 || Action::IsMediaClip(*clip)
                                 || clip->axis_space == Action::AxisSpace::Room
                                 || clip->play_bounds == Action::PlayBounds::RoomBox);
    const bool custom_axis = axis_mode_combo_->currentData().toInt() == (int)Action::AxisMode::Custom;
    const bool directed = knobs.knob_direction;

    color_to_row_->setVisible(knobs.knob_color_to);
    direction_form_->setRowVisible(axis_space_combo_, directed);
    direction_form_->setRowVisible(axis_mode_combo_, directed);
    direction_form_->setRowVisible(direction_combo_, directed && !custom_axis);
    direction_form_->setRowVisible(flip_direction_button_, directed && !custom_axis);
    direction_form_->setRowVisible(axis_yaw_row_, directed && custom_axis);
    direction_form_->setRowVisible(axis_pitch_row_, directed && custom_axis);
    pulse_section_->setVisible(knobs.knob_pulse);
    effect_section_->setVisible(!effect_spins_.empty());
    placement_section_->setVisible(placed);
    media_section_->setVisible(knobs.knob_media_path || knobs.knob_media_text);
    media_form_->setRowVisible(media_path_edit_->parentWidget(), knobs.knob_media_path);
    media_form_->setRowVisible(media_text_edit_, knobs.knob_media_text);
}

/** A slider for each setting of the clip's effect. */
void ActionEditorDialog::showEffectSliders(const Action::Clip& clip)
{
    const std::string effect_id = Action::script::FileId(clip);
    const std::vector<Action::script::Slider> sliders = Action::script::Sliders(effect_id);
    if(effect_id != effect_spins_of_)
    {
        effect_spins_of_ = effect_id;
        effect_spins_.clear();
        delete effect_sliders_;
        effect_sliders_ = new QWidget();
        QFormLayout* const form = new QFormLayout(effect_sliders_);
        form->setContentsMargins(0, 0, 0, 0);
        form->setSpacing(6);
        form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
        for(const Action::script::Slider& slider : sliders)
        {
            EffectSliderRow* const row = new EffectSliderRow();
            row->configure(0, 100, (int)std::lround(slider.start), QString::fromStdString(slider.tip));
            row->setSuffix(QStringLiteral("%"));
            form->addRow(QString::fromStdString(slider.label), row);
            effect_spins_.push_back({slider.key, row->spinBox()});
            connect(row->spinBox(), &QSpinBox::valueChanged, this, &ActionEditorDialog::onClipFieldChanged);
        }
        effect_section_->body()->addWidget(effect_sliders_);
    }
    for(std::size_t i = 0; i < effect_spins_.size() && i < sliders.size(); ++i)
    {
        effect_spins_[i].second->setValue((int)std::lround(Action::SettingOf(clip, sliders[i].key, sliders[i].start)));
    }
}

void ActionEditorDialog::applyClipToForm()
{
    Action::Clip* clip = selectedClip();
    clip_props_->setEnabled(clip != nullptr);
    if(clip)
    {
        Action::EnsureClipGradient(clip);
        suppress_ui_ = true;
        /* Nothing is shown for an effect whose file isn't there, so an edit leaves it as it is. */
        type_combo_->setCurrentIndex(type_combo_->findData(QString::fromStdString(Action::script::FileId(*clip))));
        start_spin_->setValue(clip->start_ms);
        end_spin_->setValue(clip->end_ms);
        period_spin_->setValue(clip->period_ms);
        intensity_spin_->setValue(Percent(clip->intensity));
        min_intensity_spin_->setValue(Percent(clip->min_intensity));
        max_intensity_spin_->setValue(Percent(clip->max_intensity));
        showData(blend_combo_, (int)clip->blend);
        trail_spin_->setValue(clip->trail_ms);
        speed_spin_->setValue(clip->speed);
        pulse_length_spin_->setValue(Percent(clip->pulse_length));
        showEffectSliders(*clip);

        origin_ref_combo_->clear();
        origin_ref_combo_->addItem(QString(), QString()); /* updateCentreReadout() names it */
        for(const Action::NamedWorldPoint& point : tab_->ActionRoomContext().reference_points)
        {
            const QString name = QString::fromStdString(point.name);
            origin_ref_combo_->addItem(name, name);
        }
        const QString origin = QString::fromStdString(clip->origin_ref);
        if(origin_ref_combo_->findData(origin) < 0)
        {
            origin_ref_combo_->addItem(origin + QStringLiteral(" (missing)"), origin);
        }
        origin_ref_combo_->setCurrentIndex(origin_ref_combo_->findData(origin));

        showPlacement(Action::SampleClipMotion(*clip, Action::ClipFractionAt(*clip, timeline_->playheadMs())));
        showData(direction_combo_, (int)clip->direction);
        showData(play_bounds_combo_, (int)clip->play_bounds);
        showData(axis_space_combo_, (int)clip->axis_space);
        showData(axis_mode_combo_, (int)clip->axis_mode);
        ShowCurvePreset(curve_combo_, Action::MatchBuiltinIntensityCurve(clip->intensity_curve));
        ShowCurvePreset(period_curve_combo_, Action::MatchBuiltinPeriodCurve(clip->period_curve));
        ShowCurve(curve_bar_, clip->intensity_curve);
        ShowCurve(period_curve_bar_, clip->period_curve);
        media_path_edit_->setText(QString::fromStdString(clip->media_path));
        media_text_edit_->setText(QString::fromStdString(clip->media_text));
        media_scroll_check_->setChecked(clip->media_scroll);
        reverse_check_->setChecked(clip->reverse);
        flip_h_check_->setChecked(clip->flip_h);
        flip_v_check_->setChecked(clip->flip_v);
        showData(rotate_combo_, ((clip->rotate_quarters % 4) + 4) % 4);
        gradient_bar_->setStops(clip->gradient);
        showClipColors(*clip);
        suppress_ui_ = false;
    }
    refreshMotionTable();
    updatePropVisibility();
    updateCentreReadout();
    updateSelectionActions();
}

void ActionEditorDialog::applyFormToSelectedClip()
{
    Action::Clip* clip = selectedClip();
    if(suppress_ui_ || !clip)
    {
        return;
    }
    /* With motion keys the placement fields show the values at the playhead, so a change there
       sets the key at the playhead. Told apart with the timing the clip had when they were shown. */
    const float at = Action::ClipFractionAt(*clip, timeline_->playheadMs());
    const Action::MotionKey now = Action::SampleClipMotion(*clip, at);
    const Action::MotionKey form = motionKeyFromForm(at);
    auto same = [](float x, float y, float scale) { return std::lround(x * scale) == std::lround(y * scale); };
    if(!same(now.offset_x, form.offset_x, 1.0f) || !same(now.offset_y, form.offset_y, 1.0f)
       || !same(now.offset_z, form.offset_z, 1.0f) || !same(now.size, form.size, 100.0f)
       || !same(now.yaw_deg, form.yaw_deg, 10.0f) || !same(now.pitch_deg, form.pitch_deg, 10.0f))
    {
        if(clip->motion.empty())
        {
            placeClip(clip, form);
        }
        else
        {
            Action::UpsertMotionKey(clip, form);
            refreshMotionTable();
        }
    }

    const QString effect_id = type_combo_->currentData().toString();
    if(!effect_id.isEmpty())
    {
        clip->effect_id = effect_id.toStdString();
    }
    clip->start_ms = start_spin_->value();
    clip->end_ms = std::max(clip->start_ms + 1, end_spin_->value());
    {
        const QSignalBlocker block(end_spin_);
        end_spin_->setValue(clip->end_ms);
    }
    clip->period_ms = period_spin_->value();
    clip->intensity = intensity_spin_->value() / 100.0f;
    clip->min_intensity = min_intensity_spin_->value() / 100.0f;
    clip->max_intensity = max_intensity_spin_->value() / 100.0f;
    clip->blend = (Action::ClipBlend)blend_combo_->currentData().toInt();
    clip->trail_ms = trail_spin_->value();
    clip->speed = (float)speed_spin_->value();
    clip->pulse_length = pulse_length_spin_->value() / 100.0f;
    if(effect_spins_of_ == Action::script::FileId(*clip))
    {
        for(const std::pair<std::string, QSpinBox*>& spin : effect_spins_)
        {
            clip->settings[spin.first] = (float)spin.second->value();
        }
    }
    clip->origin_ref = origin_ref_combo_->currentData().toString().toStdString();
    clip->direction = (Action::Direction)direction_combo_->currentData().toInt();
    clip->reverse = reverse_check_->isChecked();
    clip->flip_h = flip_h_check_->isChecked();
    clip->flip_v = flip_v_check_->isChecked();
    clip->rotate_quarters = rotate_combo_->currentData().toInt();
    clip->play_bounds = (Action::PlayBounds)play_bounds_combo_->currentData().toInt();
    clip->axis_space = (Action::AxisSpace)axis_space_combo_->currentData().toInt();
    clip->axis_mode = (Action::AxisMode)axis_mode_combo_->currentData().toInt();
    const std::string media_path = media_path_edit_->text().trimmed().toStdString();
    if(media_path != clip->media_path)
    {
        Action::InvalidateMediaCache();
        clip->media_path = media_path;
    }
    clip->media_text = media_text_edit_->text().toStdString();
    clip->media_scroll = media_scroll_check_->isChecked();

    const RGBColor color = colorFromButton(color_button_);
    const RGBColor color_to = colorFromButton(color_to_button_);
    const bool fades = KnobsOf(clip, toolbox_dir_).knob_color_to;
    clip->color = color;
    clip->color_from = color;
    clip->color_to = color_to;
    if(clip->gradient.size() < 2)
    {
        clip->gradient = {{0.0f, color}};
        if(fades)
        {
            clip->gradient.push_back({1.0f, color_to});
        }
    }
    else
    {
        clip->gradient.front().color = color;
        if(fades)
        {
            clip->gradient.back().color = color_to;
        }
    }
    packEdited();
    scheduleTimelineRefresh();
}

void ActionEditorDialog::onTypeChanged()
{
    if(suppress_ui_)
    {
        return;
    }
    Action::Clip* clip = selectedClip();
    if(!clip)
    {
        return;
    }
    /* Colours nobody chose change along with the effect. */
    Action::Clip untouched = *clip;
    ActionCatalog::SetStartColors(&untouched, KnobsOf(clip, toolbox_dir_));
    const auto same = [](const Action::GradientStop& a, const Action::GradientStop& b) { return a.color == b.color; };
    const bool own_colors = !std::equal(clip->gradient.begin(), clip->gradient.end(),
                                        untouched.gradient.begin(), untouched.gradient.end(), same);
    applyFormToSelectedClip();
    clip->settings.clear();
    if(!own_colors)
    {
        ActionCatalog::SetStartColors(clip, KnobsOf(clip, toolbox_dir_));
    }
    applyClipToForm();
}

void ActionEditorDialog::onClipFieldChanged()
{
    const Action::Clip* clip = selectedClip();
    if(suppress_ui_ || !clip)
    {
        return;
    }
    applyFormToSelectedClip();
    gradient_bar_->setStops(clip->gradient);
    showClipColors(*clip);
    updatePropVisibility();
    updateCentreReadout();
    showMotionAtPlayhead();
}

void ActionEditorDialog::onFlipDirection()
{
    showData(direction_combo_, (int)Action::OppositeDirection((Action::Direction)direction_combo_->currentData().toInt()));
}

void ActionEditorDialog::onBrowseMediaPath()
{
    const QString path = QFileDialog::getOpenFileName(
        this, QStringLiteral("Choose image or GIF"), media_path_edit_->text(),
        QStringLiteral("Images (*.png *.jpg *.jpeg *.bmp *.webp *.gif);;GIF (*.gif);;All files (*.*)"));
    Action::Clip* clip = selectedClip();
    if(path.isEmpty() || !clip)
    {
        return;
    }
    Action::InvalidateMediaCache(); /* the file may have changed since it was last read */
    clip->media_path = path.toStdString();
    if(clip->effect_id == "media_image" || clip->effect_id == "media_gif")
    {
        clip->effect_id = path.endsWith(QStringLiteral(".gif"), Qt::CaseInsensitive) ? "media_gif" : "media_image";
    }
    clipEdited();
    applyClipToForm();
}

/* -------------------------------------------------------- placement and motion -- */

Action::MotionKey ActionEditorDialog::motionKeyFromForm(float at) const
{
    Action::MotionKey key;
    key.at = at;
    key.offset_x = (float)origin_offset_x_spin_->value();
    key.offset_y = (float)origin_offset_y_spin_->value();
    key.offset_z = (float)origin_offset_z_spin_->value();
    key.size = effect_size_spin_->value() / 100.0f;
    key.yaw_deg = (float)axis_yaw_spin_->value();
    key.pitch_deg = (float)axis_pitch_spin_->value();
    return key;
}

/** Where a clip without motion keys sits. */
void ActionEditorDialog::placeClip(Action::Clip* clip, const Action::MotionKey& at)
{
    clip->origin_offset_x = at.offset_x;
    clip->origin_offset_y = at.offset_y;
    clip->origin_offset_z = at.offset_z;
    clip->effect_size = at.size;
    clip->axis_yaw_deg = at.yaw_deg;
    clip->axis_pitch_deg = at.pitch_deg;
}

void ActionEditorDialog::showPlacement(const Action::MotionKey& at)
{
    const bool was = suppress_ui_;
    suppress_ui_ = true;
    origin_offset_x_spin_->setValue((int)std::lround(at.offset_x));
    origin_offset_y_spin_->setValue((int)std::lround(at.offset_y));
    origin_offset_z_spin_->setValue((int)std::lround(at.offset_z));
    effect_size_spin_->setValue(Percent(at.size));
    axis_yaw_spin_->setValue(at.yaw_deg);
    axis_pitch_spin_->setValue(at.pitch_deg);
    suppress_ui_ = was;
}

void ActionEditorDialog::showMotionAtPlayhead()
{
    const Action::Clip* clip = selectedClip();
    if(clip && !clip->motion.empty())
    {
        showPlacement(Action::SampleClipMotion(*clip, Action::ClipFractionAt(*clip, timeline_->playheadMs())));
    }
}

void ActionEditorDialog::refreshMotionTable()
{
    const Action::Clip* clip = selectedClip();
    const QSignalBlocker block(motion_table_);
    const int keys = clip ? (int)clip->motion.size() : 0;
    motion_table_->setRowCount(keys);
    for(int i = 0; i < keys; ++i)
    {
        const Action::MotionKey& k = clip->motion[(size_t)i];
        const double values[7] = {k.at * 100.0, k.offset_x, k.offset_y, k.offset_z, k.size * 100.0, k.yaw_deg, k.pitch_deg};
        for(int c = 0; c < 7; ++c)
        {
            QTableWidgetItem* item = new QTableWidgetItem(QString::number(values[c], 'f', (c == 0 || c >= 5) ? 1 : 0));
            item->setTextAlignment(Qt::AlignCenter);
            motion_table_->setItem(i, c, item);
        }
    }
    motion_remove_button_->setEnabled(keys > 0);
    motion_clear_button_->setEnabled(keys > 0);
    motion_linear_check_->setEnabled(keys > 1);
    {
        const QSignalBlocker block_check(motion_linear_check_);
        motion_linear_check_->setChecked(clip && clip->motion_linear);
    }
    motion_hint_->setText(keys == 0
        ? QStringLiteral("No keys: the clip stays where Placement puts it. Put the playhead in the clip, set "
                         "Offset / Size (and Yaw / Pitch for a custom axis), press Key at playhead, then move the "
                         "playhead and change them again to add the next key.")
        : QStringLiteral("%1 key%2. Offset, Size, Yaw and Pitch show the moving values at the playhead; changing "
                         "one sets a key there.").arg(keys).arg(keys == 1 ? QString() : QStringLiteral("s")));
}

void ActionEditorDialog::motionChanged()
{
    refreshMotionTable();
    showMotionAtPlayhead();
    clipEdited();
}

void ActionEditorDialog::onMotionKeyAtPlayhead()
{
    Action::Clip* clip = selectedClip();
    if(!clip)
    {
        return;
    }
    if(Action::UpsertMotionKey(clip, motionKeyFromForm(Action::ClipFractionAt(*clip, timeline_->playheadMs()))) < 0)
    {
        status_label_->setText(QStringLiteral("This clip already has the most keys it can hold"));
        return;
    }
    motionChanged();
}

/** The key picked in the table, or the one nearest the playhead. */
void ActionEditorDialog::onMotionRemoveKey()
{
    Action::Clip* clip = selectedClip();
    if(!clip || clip->motion.empty())
    {
        return;
    }
    int index = motion_table_->currentRow();
    if(index < 0)
    {
        const float at = Action::ClipFractionAt(*clip, timeline_->playheadMs());
        index = (int)(std::min_element(clip->motion.begin(), clip->motion.end(),
                                       [at](const Action::MotionKey& a, const Action::MotionKey& b) {
                                           return std::fabs(a.at - at) < std::fabs(b.at - at);
                                       })
                      - clip->motion.begin());
    }
    const Action::MotionKey removed = clip->motion[(size_t)index];
    clip->motion.erase(clip->motion.begin() + index);
    if(clip->motion.empty())
    {
        placeClip(clip, removed); /* the last one: the clip stays where that key had it */
    }
    motionChanged();
}

void ActionEditorDialog::onMotionClear()
{
    Action::Clip* clip = selectedClip();
    if(clip && !clip->motion.empty())
    {
        /* Keep the clip where it is at the playhead, so clearing never makes it jump. */
        placeClip(clip, Action::SampleClipMotion(*clip, Action::ClipFractionAt(*clip, timeline_->playheadMs())));
        clip->motion.clear();
        motionChanged();
    }
}

void ActionEditorDialog::onMotionTableEdited(int row, int column)
{
    Action::Clip* clip = selectedClip();
    if(!clip || row >= (int)clip->motion.size())
    {
        return;
    }
    bool ok = false;
    const double v = motion_table_->item(row, column)->text().trimmed().remove(QLatin1Char('%')).toDouble(&ok);
    if(ok)
    {
        Action::MotionKey& k = clip->motion[(size_t)row];
        switch(column)
        {
            case 0: k.at = (float)std::clamp(v / 100.0, 0.0, 1.0); break;
            case 1: k.offset_x = (float)std::clamp(v, -100.0, 100.0); break;
            case 2: k.offset_y = (float)std::clamp(v, -100.0, 100.0); break;
            case 3: k.offset_z = (float)std::clamp(v, -100.0, 100.0); break;
            case 4: k.size = (float)std::clamp(v / 100.0, 0.05, 2.0); break;
            case 5: k.yaw_deg = (float)std::clamp(v, -180.0, 180.0); break;
            case 6: k.pitch_deg = (float)std::clamp(v, -90.0, 90.0); break;
        }
        std::stable_sort(clip->motion.begin(), clip->motion.end(),
                         [](const Action::MotionKey& a, const Action::MotionKey& b) { return a.at < b.at; });
    }
    motionChanged();
}

/** Where the selected clip is centred and what its offsets are a part of. */
void ActionEditorDialog::updateCentreReadout()
{
    const Action::Clip* clip = selectedClip();
    if(!clip)
    {
        placement_centre_label_->clear();
        return;
    }
    const Action::Target& target = pack_.tracks[(size_t)selected_track_].target;

    /* One centre per clip, decided by its row: a picked reference point wins, then the
       room anchor (whole room), the zone's middle, or the row's own lights. */
    QString centre;
    QString scale;
    if(clip->play_bounds == Action::PlayBounds::RoomBox)
    {
        centre = QStringLiteral("Room anchor");
        scale = QStringLiteral("the room");
    }
    else if(target.kind == Action::TargetKind::SceneZone)
    {
        centre = QStringLiteral("Middle of zone “%1”").arg(QString::fromStdString(target.scene_zone_name));
        scale = QStringLiteral("the zone");
    }
    else if(clip->axis_space == Action::AxisSpace::Device)
    {
        centre = QStringLiteral("This device, in its own frame");
        scale = QStringLiteral("this device");
    }
    else
    {
        centre = QStringLiteral("Middle of this row’s lights");
        scale = QStringLiteral("this row’s lights");
    }
    origin_ref_combo_->setItemText(0, centre);
    if(!clip->origin_ref.empty())
    {
        centre = QStringLiteral("Reference point “%1”").arg(QString::fromStdString(clip->origin_ref));
    }
    placement_centre_label_->setText(QStringLiteral("Centre: %1. Offsets and size are a percentage of %2.")
                                         .arg(centre, scale));
}
