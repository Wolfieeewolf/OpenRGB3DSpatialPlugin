// SPDX-License-Identifier: GPL-2.0-or-later

#include "ActionTimelineWidget.h"
#include "ActionCatalog.h"
#include "ActionApplier.h"
#include "ActionScript.h"

#include <QApplication>
#include <QColorDialog>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QInputDialog>
#include <QLineEdit>
#include <QKeyEvent>
#include <QMenu>
#include <QMimeData>
#include <QMouseEvent>
#include <QWheelEvent>

#include <algorithm>
#include <limits>

static QColor RgbToQColor(RGBColor c)
{
    return QColor(RGBGetRValue(c), RGBGetGValue(c), RGBGetBValue(c));
}

void ActionTimelineWidget::applyDrag(const QPoint& pt)
{
    if(drag_.op == DragOp::Move && !drag_.moved
       && (pt - drag_.press).manhattanLength() < QApplication::startDragDistance())
    {
        return; /* still a click */
    }
    if(drag_.op == DragOp::Move && drag_.copy && !drag_.copied)
    {
        copyDragGroup();
    }
    drag_.moved = true;
    const int raw_t = xToTime(pt.x());
    switch(drag_.op)
    {
        case DragOp::Marquee:
            drag_.box_to = pt;
            update();
            return;
        case DragOp::ScrubHeader:
            /* The playhead sticks to clip edges too, so previews can start exactly on a cue. */
            update();
            emit playheadChanged(snapEdgeMs(raw_t, false, &drag_.guide_ms));
            return;
        case DragOp::Move:
        {
            /* One shared offset for the whole group: any member edge can catch a snap target. */
            const int raw_delta = (raw_t - drag_.grab_ms) - drag_.origin_start;
            moveDragGroup(snapGroupDelta(raw_delta, &drag_.guide_ms));
            drag_.float_y = pt.y();
            const int dest_row = rowAtY(pt.y());
            if(isRow(dest_row) && drag_.group.size() == 1)
            {
                drag_.dest_row = dest_row;
                drag_.dest_lane = laneCountForTrack(trackIndexForRow(dest_row)) > 1 ? laneAtY(dest_row, pt.y()) : -1;
            }
            break;
        }
        case DragOp::ResizeStart:
        {
            const int delta = snapEdgeMs(raw_t, true, &drag_.guide_ms) - drag_.origin_start;
            for(const DragMember& m : drag_.group)
            {
                clipAt(m.track, m.clip)->start_ms =
                    std::clamp(m.origin_start + delta, 0, std::max(0, m.origin_end - kMinClipMs));
            }
            break;
        }
        case DragOp::ResizeEnd:
        {
            const int delta = snapEdgeMs(raw_t, true, &drag_.guide_ms) - drag_.origin_end;
            for(const DragMember& m : drag_.group)
            {
                clipAt(m.track, m.clip)->end_ms =
                    std::clamp(m.origin_end + delta, std::min(duration_ms_, m.origin_start + kMinClipMs), duration_ms_);
            }
            break;
        }
        case DragOp::ResizeVertical:
            if(pt.y() >= kHeaderHeight)
            {
                drag_.span_to = std::clamp(rowAtY(pt.y()), 0, (int)visible_rows_.size() - 1);
            }
            break;
        case DragOp::None:
            return;
    }
    requestContentRepaint();
}

bool ActionTimelineWidget::TrackCoversRow(const Action::Track& track, const Row& row)
{
    if(Action::TargetEquals(track.target, row.target))
    {
        return true;
    }
    /* Room FX clips live on their own row only (and never pick up the All row's). */
    if(track.target.room_fx || row.target.room_fx || !row.single_led_row)
    {
        return false;
    }
    /* An LED row also shows what plays on the LED group, zone or device it is part of. */
    if(track.target.kind == Action::TargetKind::All)
    {
        return true;
    }
    if(track.target.device_name != row.target.device_name)
    {
        return false;
    }
    switch(track.target.kind)
    {
        case Action::TargetKind::Device:
            return true;
        case Action::TargetKind::Zone:
            return track.target.zone_name == row.target.zone_name
                || track.target.zone_name.empty() || row.target.zone_name.empty();
        case Action::TargetKind::Leds:
        {
            const std::vector<int>& leds = track.target.led_indices;
            return track.target.zone_name == row.target.zone_name && !row.target.led_indices.empty()
                && std::find(leds.begin(), leds.end(), row.target.led_indices.front()) != leds.end();
        }
        default:
            return false;
    }
}

/** What a clip pulled over these rows plays on: the LEDs it crosses, or else the first whole row.
    False when they can't share one target (two zones' LEDs, or Room FX). */
static bool TargetOfRows(const QVector<ActionTimelineWidget::Row>& rows, int from, int to, Action::Target* out)
{
    const Action::Target* whole = nullptr;
    Action::Target leds;
    for(int row = from; row <= to; ++row)
    {
        const Action::Target& target = rows[row].target;
        if(target.room_fx)
        {
            return false;
        }
        if(target.kind != Action::TargetKind::Leds)
        {
            whole = whole ? whole : &target;
        }
        else if(leds.led_indices.empty())
        {
            leds = target;
        }
        else if(leds.device_name != target.device_name || leds.zone_name != target.zone_name)
        {
            return false;
        }
        else
        {
            leds.led_indices.insert(leds.led_indices.end(), target.led_indices.begin(), target.led_indices.end());
        }
    }
    std::sort(leds.led_indices.begin(), leds.led_indices.end());
    leds.led_indices.erase(std::unique(leds.led_indices.begin(), leds.led_indices.end()), leds.led_indices.end());
    /* The LEDs win over their own zone or device row, or a pulled clip would jump onto that row. */
    *out = whole && leds.led_indices.size() < 2 ? *whole : leds;
    return whole || !leds.led_indices.empty();
}

/** A clip coming from another row: room directions on rows with many devices, the device's own otherwise. */
static void FitClipToTarget(Action::Clip* clip, const Action::Target& target)
{
    if(Action::TargetIsMultiDeviceGroup(target))
    {
        if(clip->axis_space != Action::AxisSpace::Room)
        {
            clip->axis_space = Action::AxisSpace::Room;
            if(!Action::IsMediaClip(*clip))
            {
                clip->play_bounds = Action::DefaultPlayBoundsFor(target);
            }
        }
    }
    else if(clip->axis_space == Action::AxisSpace::Sequence)
    {
        clip->axis_space = Action::AxisSpace::Device;
    }
}

ActionTimelineWidget::ClipId ActionTimelineWidget::spanClipOverRows(const ClipId& id, int row_a, int row_b)
{
    Action::Target target;
    if(row_a == row_b || !TargetOfRows(visible_rows_, std::min(row_a, row_b), std::max(row_a, row_b), &target))
    {
        return id;
    }
    int dest = -1;
    for(int i = 0; i < (int)pack_.tracks.size() && dest < 0; ++i)
    {
        dest = Action::TargetEquals(pack_.tracks[(size_t)i].target, target) ? i : -1;
    }
    if(dest == id.track)
    {
        return id;
    }
    const std::string name = target.kind == Action::TargetKind::Leds
        ? "LEDs (" + std::to_string(target.led_indices.size()) + ")"
        : pack_.tracks[(size_t)id.track].name;
    if(dest < 0 && pack_.tracks[(size_t)id.track].clips.size() == 1)
    {
        /* The only clip of its track: the track itself gets the new lights. */
        Action::Track& track = pack_.tracks[(size_t)id.track];
        track.target = target;
        track.name = name;
        FitClipToTarget(&track.clips.front(), target);
        return id;
    }
    if(dest < 0)
    {
        Action::Track track;
        track.target = target;
        track.name = name;
        pack_.tracks.push_back(std::move(track));
        dest = (int)pack_.tracks.size() - 1;
    }
    return moveClipToTrack(id, dest, 0);
}

void ActionTimelineWidget::clearClipSelection()
{
    selection_.clear();
    selected_track_ = -1;
    selected_clip_ = -1;
}

void ActionTimelineWidget::setSelectedClip(int track, int clip)
{
    clearClipSelection();
    if(clipAt(track, clip))
    {
        selected_track_ = track;
        selected_clip_ = clip;
        selection_.push_back({track, clip});
    }
    requestContentRepaint();
}

void ActionTimelineWidget::toggleClipSelection(int track, int clip)
{
    if(selection_.removeAll(ClipId{track, clip}) == 0)
    {
        selection_.push_back({track, clip});
    }
    selected_track_ = selection_.isEmpty() ? -1 : selection_.last().track;
    selected_clip_ = selection_.isEmpty() ? -1 : selection_.last().clip;
    requestContentRepaint();
}

bool ActionTimelineWidget::isClipSelected(int track, int clip) const
{
    return selection_.contains(ClipId{track, clip});
}

QRect ActionTimelineWidget::clipAbsRect(int track, int clip) const
{
    const Action::Track& owner = pack_.tracks[(size_t)track];
    for(int row = 0; row < visible_rows_.size(); ++row)
    {
        if(TrackCoversRow(owner, visible_rows_[row]))
        {
            return clipRectOnTrack(row, track, owner.clips[(size_t)clip]);
        }
    }
    return {};
}

void ActionTimelineWidget::selectClipsInRect(const QRect& rect)
{
    const QRect area = rect & QRect(QPoint(kGutterWidth, kHeaderHeight), QPoint(width(), height()));
    for(int ti = 0; ti < (int)pack_.tracks.size(); ++ti)
    {
        for(int ci = 0; ci < (int)pack_.tracks[(size_t)ti].clips.size(); ++ci)
        {
            if(!clipAbsRect(ti, ci).intersects(area))
            {
                continue;
            }
            if(!isClipSelected(ti, ci))
            {
                selection_.push_back({ti, ci});
            }
            selected_track_ = ti;
            selected_clip_ = ci;
        }
    }
}

void ActionTimelineWidget::beginClipDrag(DragOp op, const ClipId& id, const QPoint& pt)
{
    const Action::Clip& clip = *clipAt(id.track, id.clip);
    drag_ = Drag{};
    drag_.op = op;
    drag_.track = id.track;
    drag_.clip = id.clip;
    drag_.press = pt;
    drag_.origin_start = clip.start_ms;
    drag_.origin_end = clip.end_ms;
    drag_.grab_ms = xToTime(pt.x()) - clip.start_ms;
    for(const ClipId& member : selection_)
    {
        const Action::Clip& c = *clipAt(member.track, member.clip);
        drag_.group.push_back({member.track, member.clip, c.start_ms, c.end_ms});
    }
}

void ActionTimelineWidget::copyDragGroup()
{
    drag_.copied = true;
    selection_.clear();
    for(DragMember& m : drag_.group)
    {
        std::vector<Action::Clip>& clips = pack_.tracks[(size_t)m.track].clips;
        const Action::Clip copy = clips[(size_t)m.clip];
        clips.push_back(copy);
        const int copied = (int)clips.size() - 1;
        if(m.track == drag_.track && m.clip == drag_.clip)
        {
            drag_.clip = copied;
            selected_track_ = m.track;
            selected_clip_ = copied;
        }
        m.clip = copied;
        selection_.push_back({m.track, m.clip});
    }
}

void ActionTimelineWidget::undoDrag()
{
    if(drag_.copied)
    {
        /* The copies are the last clips of their tracks. */
        for(const DragMember& m : drag_.group)
        {
            pack_.tracks[(size_t)m.track].clips.pop_back();
        }
        clearClipSelection();
        emit clipSelected(-1, -1);
    }
    else
    {
        for(const DragMember& m : drag_.group)
        {
            Action::Clip* clip = clipAt(m.track, m.clip);
            clip->start_ms = m.origin_start;
            clip->end_ms = m.origin_end;
        }
    }
    cancelDrag();
}

void ActionTimelineWidget::moveDragGroup(int delta)
{
    /* Clamp the shared offset, not each clip, so the group keeps its spacing at the pack ends. */
    int lo = std::numeric_limits<int>::min();
    int hi = std::numeric_limits<int>::max();
    for(const DragMember& m : drag_.group)
    {
        lo = std::max(lo, -m.origin_start);
        hi = std::min(hi, duration_ms_ - m.origin_end);
    }
    delta = std::clamp(delta, lo, std::max(lo, hi));
    for(const DragMember& m : drag_.group)
    {
        Action::Clip* clip = clipAt(m.track, m.clip);
        clip->start_ms = m.origin_start + delta;
        clip->end_ms = m.origin_end + delta;
    }
}

void ActionTimelineWidget::deleteSelectedClips()
{
    if(selection_.isEmpty())
    {
        return;
    }
    /* Last first, so the numbers of the ones still to go stay right. */
    std::sort(selection_.begin(), selection_.end(), [](const ClipId& a, const ClipId& b) {
        return a.track != b.track ? a.track > b.track : a.clip > b.clip;
    });
    for(const ClipId& id : selection_)
    {
        std::vector<Action::Clip>& clips = pack_.tracks[(size_t)id.track].clips;
        clips.erase(clips.begin() + id.clip);
        if(clips.empty())
        {
            pack_.tracks.erase(pack_.tracks.begin() + id.track);
        }
    }
    clearClipSelection();
    requestContentRepaint();
    emit clipEdited(-1, -1);
}

void ActionTimelineWidget::changeSelectedClips(void (*change)(Action::Clip&))
{
    for(const ClipId& id : selection_)
    {
        change(*clipAt(id.track, id.clip));
    }
    requestContentRepaint();
    emit clipEdited(selected_track_, selected_clip_);
}

void ActionTimelineWidget::copySelectedClips()
{
    if(selection_.isEmpty())
    {
        return;
    }
    clipboard_.clear();
    clipboard_is_row_ = false;
    int first_ms = std::numeric_limits<int>::max();
    for(const ClipId& id : selection_)
    {
        clipboard_.push_back(*clipAt(id.track, id.clip));
        first_ms = std::min(first_ms, clipboard_.back().start_ms);
    }
    for(Action::Clip& clip : clipboard_)
    {
        clip.start_ms -= first_ms;
        clip.end_ms -= first_ms;
    }
}

ActionTimelineWidget::ClipId ActionTimelineWidget::addClipToTrack(int track_index, Action::Clip clip, int lane)
{
    Action::Track& track = pack_.tracks[(size_t)track_index];
    const int length = std::clamp(clip.end_ms - clip.start_ms, std::min(kMinClipMs, duration_ms_), duration_ms_);
    clip.start_ms = std::clamp(clip.start_ms, 0, duration_ms_ - length);
    clip.end_ms = clip.start_ms + length;
    const int lanes_before = Action::TrackLayerCount(track);
    clip.layer = Action::ChooseClipLayer(track, clip.start_ms, clip.end_ms, lane);
    if(clip.layer >= lanes_before)
    {
        track.layers_open = true; /* so each effect shows in its own lane */
    }
    track.clips.push_back(std::move(clip));
    return {track_index, (int)track.clips.size() - 1};
}

void ActionTimelineWidget::showAddedClips(const QVector<ClipId>& added)
{
    selection_ = added;
    selected_track_ = added.last().track;
    selected_clip_ = added.last().clip;
    requestContentRepaint();
    emit clipEdited(selected_track_, selected_clip_);
}

void ActionTimelineWidget::pasteAt(int row, int ms)
{
    if(clipboard_.isEmpty() || !isRow(row))
    {
        return;
    }
    const int track = findOrCreateTrackForRow(row);
    /* Clips go in with their spacing kept; a copied row at the times it had. */
    int length = 0;
    for(const Action::Clip& clip : clipboard_)
    {
        length = std::max(length, clip.end_ms);
    }
    const int start = clipboard_is_row_ ? 0 : snapMs(std::clamp(ms, 0, std::max(0, duration_ms_ - length)));
    QVector<ClipId> added;
    for(Action::Clip clip : clipboard_)
    {
        clip.start_ms += start;
        clip.end_ms += start;
        FitClipToTarget(&clip, pack_.tracks[(size_t)track].target);
        const int lane = clipboard_is_row_ ? clip.layer : lane_hint_;
        added.push_back(addClipToTrack(track, std::move(clip), lane));
    }
    selected_row_ = row;
    showAddedClips(added);
}

void ActionTimelineWidget::duplicateSelectedClips()
{
    QVector<ClipId> added;
    for(const ClipId& id : selection_)
    {
        Action::Clip copy = *clipAt(id.track, id.clip);
        const int length = copy.end_ms - copy.start_ms;
        copy.start_ms = copy.end_ms;
        copy.end_ms = copy.start_ms + length;
        const int lane = copy.layer;
        added.push_back(addClipToTrack(id.track, std::move(copy), lane));
    }
    if(!added.isEmpty())
    {
        showAddedClips(added);
    }
}

void ActionTimelineWidget::copyRowEffects(int row)
{
    const std::vector<Action::Clip>& clips = pack_.tracks[(size_t)trackIndexForRow(row)].clips;
    clipboard_ = QVector<Action::Clip>(clips.begin(), clips.end());
    clipboard_is_row_ = true;
}

int ActionTimelineWidget::findOrCreateTrackForRow(int row)
{
    const int existing = trackIndexForRow(row);
    if(existing >= 0)
    {
        return existing;
    }
    Action::Track track;
    track.name = visible_rows_[row].label.toStdString();
    track.target = visible_rows_[row].target;
    pack_.tracks.push_back(std::move(track));
    return (int)pack_.tracks.size() - 1;
}

ActionTimelineWidget::ClipId ActionTimelineWidget::moveClipToTrack(const ClipId& id, int dest_track, int lane)
{
    std::vector<Action::Clip>& from = pack_.tracks[(size_t)id.track].clips;
    Action::Clip clip = std::move(from[(size_t)id.clip]);
    from.erase(from.begin() + id.clip);
    FitClipToTarget(&clip, pack_.tracks[(size_t)dest_track].target);
    ClipId moved = addClipToTrack(dest_track, std::move(clip), lane);
    if(from.empty())
    {
        pack_.tracks.erase(pack_.tracks.begin() + id.track);
        moved.track -= id.track < moved.track ? 1 : 0;
    }
    return moved;
}

void ActionTimelineWidget::finishDrag()
{
    const Drag done = drag_;
    drag_ = Drag{};
    unsetCursor();
    update();
    ClipId id{done.track, done.clip};
    switch(done.op)
    {
        case DragOp::None:
        case DragOp::ScrubHeader:
            return;
        case DragOp::Marquee:
            selectClipsInRect(QRect(done.press, done.box_to).normalized());
            requestContentRepaint();
            emit clipSelected(selected_track_, selected_clip_);
            return;
        case DragOp::Move:
            if(!done.moved)
            {
                if(done.toggle_off)
                {
                    toggleClipSelection(done.track, done.clip);
                    emit clipSelected(selected_track_, selected_clip_);
                }
                return;
            }
            /* Only a single clip changes rows; a group shifts in time on its own rows. */
            if(done.group.size() == 1)
            {
                const bool own_row = trackIndexForRow(done.dest_row) == id.track;
                if(own_row && done.dest_lane >= 0)
                {
                    clipAt(id.track, id.clip)->layer = done.dest_lane;
                }
                else if(!own_row && done.dest_row != done.home_row)
                {
                    id = moveClipToTrack(id, findOrCreateTrackForRow(done.dest_row), std::max(0, done.dest_lane));
                    setSelectedClip(id.track, id.clip);
                }
                selected_row_ = done.dest_row;
            }
            break;
        case DragOp::ResizeVertical:
            if(done.moved)
            {
                id = spanClipOverRows(id, done.span_from, done.span_to);
                setSelectedClip(id.track, id.clip);
            }
            break;
        case DragOp::ResizeStart:
        case DragOp::ResizeEnd:
            break;
    }
    if(!done.moved)
    {
        return;
    }
    /* Moved or stretched over another effect on its lane: each clip gets a lane of its own, one
       after another, rather than hiding one behind the other. */
    bool new_lane = false;
    for(const ClipId& moved : selection_)
    {
        Action::Track& track = pack_.tracks[(size_t)moved.track];
        Action::Clip& clip = track.clips[(size_t)moved.clip];
        const int lanes_before = Action::TrackLayerCount(track);
        clip.layer = Action::ChooseClipLayer(track, clip.start_ms, clip.end_ms, clip.layer, &clip);
        if(clip.layer >= lanes_before)
        {
            track.layers_open = true;
            new_lane = true;
        }
    }
    requestContentRepaint();
    if(new_lane)
    {
        emit layersChanged();
    }
    emit clipEdited(id.track, id.clip);
}

void ActionTimelineWidget::updateHoverCursor(const QPoint& pt)
{
    if(laneEdgeRowAt(pt) >= 0)
    {
        setCursor(Qt::SizeVerCursor);
        return;
    }
    if(motionKeyAt(pt).key >= 0)
    {
        setCursor(Qt::SizeHorCursor);
        return;
    }
    switch(clipUnder(pt).part)
    {
        case ClipPart::LeftEdge:
        case ClipPart::RightEdge:
            setCursor(Qt::SizeHorCursor);
            break;
        case ClipPart::TopEdge:
        case ClipPart::BottomEdge:
            setCursor(Qt::SizeVerCursor);
            break;
        case ClipPart::Body:
            setCursor(Qt::OpenHandCursor);
            break;
        case ClipPart::None:
            unsetCursor();
            break;
    }
}

void ActionTimelineWidget::populateAddEffectMenu(QMenu* menu, int row, int ms)
{
    const QList<ActionCatalog::Entry> entries = ActionCatalog::LoadEntries(effect_files_dir_);
    for(const QString& section : ActionCatalog::SectionOrder(entries))
    {
        QMenu* effects = menu->addMenu(ActionCatalog::SectionLabel(section));
        for(const ActionCatalog::Entry& e : ActionCatalog::EntriesFor(entries, section))
        {
            connect(effects->addAction(ActionCatalog::MakeEffectIcon(e), e.name), &QAction::triggered, this,
                    [this, row, ms, id = e.id]() { emit effectAddRequested(row, ms, id); });
        }
    }
}

void ActionTimelineWidget::showRowContextMenu(int row, int ms, const QPoint& global_pos)
{
    const int own_track = trackIndexForRow(row);
    const int own_lanes = laneCountForTrack(own_track);
    const int lane = std::clamp(lane_hint_, 0, own_lanes - 1);
    const bool expandable = visible_rows_[row].expandable;

    QMenu menu(this);
    QAction* preview_track = menu.addAction(QStringLiteral("Preview this track\tShift+Space"));
    QAction* preview_pack = menu.addAction(QStringLiteral("Preview pack\tSpace"));
    QAction* preview_from = menu.addAction(QStringLiteral("Preview from playhead"));
    menu.addSeparator();
    QAction* paste = menu.addAction(clipboard_is_row_ ? QStringLiteral("Paste row effects\tCtrl+V")
                                                      : QStringLiteral("Paste effect\tCtrl+V"));
    paste->setEnabled(!clipboard_.isEmpty());
    QAction* copy_row = menu.addAction(QStringLiteral("Copy row effects"));
    copy_row->setEnabled(own_track >= 0 && !pack_.tracks[(size_t)own_track].clips.empty());
    menu.addSeparator();
    populateAddEffectMenu(menu.addMenu(QStringLiteral("Add effect")), row, ms);
    QAction* expand = menu.addAction(visible_rows_[row].expanded ? QStringLiteral("Collapse") : QStringLiteral("Expand"));
    expand->setVisible(expandable);
    /* Layer lanes: several effects playing on this row at once, each in its own lane. */
    menu.addSeparator();
    QAction* add_layer = menu.addAction(QStringLiteral("Add layer"));
    add_layer->setEnabled(own_lanes < Action::kMaxTrackLayers);
    QAction* fold_layers = menu.addAction(lanesOpen(own_track) ? QStringLiteral("Fold layers") : QStringLiteral("Show layers"));
    QAction* rename_layer = menu.addAction(QStringLiteral("Rename layer %1...").arg(lane + 1));
    QAction* tidy_layers = menu.addAction(QStringLiteral("Remove empty layers"));
    for(QAction* layers_only : {fold_layers, rename_layer, tidy_layers})
    {
        layers_only->setVisible(own_lanes > 1);
    }

    QAction* chosen = menu.exec(global_pos);
    if(!chosen)
    {
        return;
    }
    if(chosen == preview_track)
    {
        emit previewRowRequested(row, 0);
    }
    else if(chosen == preview_pack)
    {
        emit previewPackRequested(0);
    }
    else if(chosen == preview_from)
    {
        emit previewPackRequested(playhead_ms_);
    }
    else if(chosen == paste)
    {
        pasteAt(row, ms);
    }
    else if(chosen == copy_row)
    {
        copyRowEffects(row);
    }
    else if(chosen == expand)
    {
        toggleExpand(visible_rows_[row].path);
    }
    else if(chosen == tidy_layers)
    {
        compactTrackLayers(own_track);
    }
    else if(chosen == add_layer || chosen == fold_layers || chosen == rename_layer)
    {
        Action::Track& track = pack_.tracks[(size_t)findOrCreateTrackForRow(row)];
        if(chosen == add_layer)
        {
            track.layers.resize((size_t)own_lanes + 1);
            track.layers_open = true;
        }
        else if(chosen == fold_layers)
        {
            track.layers_open = !track.layers_open;
        }
        else
        {
            track.layers.resize((size_t)own_lanes);
            std::string& name = track.layers[(size_t)lane].name;
            if(!askName(QStringLiteral("Rename layer"), QStringLiteral("Layer name:"), &name))
            {
                return;
            }
        }
        requestContentRepaint();
        emit layersChanged();
    }
}

bool ActionTimelineWidget::askName(const QString& title, const QString& label, std::string* name)
{
    bool ok = false;
    const QString text = QInputDialog::getText(this, title, label, QLineEdit::Normal, QString::fromStdString(*name), &ok);
    if(ok)
    {
        *name = text.trimmed().left(64).toStdString();
    }
    return ok;
}

void ActionTimelineWidget::showClipContextMenu(int row, int track, int clip, const QPoint& global_pos)
{
    QMenu menu(this);
    QAction* preview_track = menu.addAction(QStringLiteral("Preview this track\tShift+Space"));
    QAction* play_clip = menu.addAction(QStringLiteral("Play this clip"));
    QAction* preview_pack = menu.addAction(QStringLiteral("Preview pack\tSpace"));
    menu.addSeparator();
    QAction* cut_act = menu.addAction(QStringLiteral("Cut\tCtrl+X"));
    QAction* copy_act = menu.addAction(QStringLiteral("Copy\tCtrl+C"));
    QAction* paste_act = menu.addAction(QStringLiteral("Paste\tCtrl+V"));
    paste_act->setEnabled(!clipboard_.isEmpty());
    QAction* dup_act = menu.addAction(QStringLiteral("Duplicate\tCtrl+D"));
    menu.addSeparator();
    QMenu* transform = menu.addMenu(QStringLiteral("Transform"));
    QAction* reverse_act = transform->addAction(QStringLiteral("Reverse time"));
    QAction* flip_h_act = transform->addAction(QStringLiteral("Flip horizontal"));
    QAction* flip_v_act = transform->addAction(QStringLiteral("Flip vertical"));
    QAction* rotate_act = transform->addAction(QStringLiteral("Rotate 90\u00b0 CW"));
    QAction* flip_dir_act = transform->addAction(QStringLiteral("Flip direction"));
    menu.addSeparator();
    QAction* color_act = menu.addAction(QStringLiteral("Change colour\u2026"));
    QAction* fit_act = menu.addAction(QStringLiteral("Fit between markers"));
    menu.addSeparator();
    QAction* del_act = menu.addAction(QStringLiteral("Delete\tDel"));
    QAction* chosen = menu.exec(global_pos);
    const Action::Clip* under = clipAt(track, clip);
    if(!chosen || !under)
    {
        return;
    }
    if(chosen == preview_track)
    {
        emit previewTrackRequested(track, 0);
    }
    else if(chosen == play_clip)
    {
        emit previewTrackRequested(track, under->start_ms);
    }
    else if(chosen == preview_pack)
    {
        emit previewPackRequested(0);
    }
    else if(chosen == cut_act)
    {
        copySelectedClips();
        deleteSelectedClips();
    }
    else if(chosen == copy_act)
    {
        copySelectedClips();
    }
    else if(chosen == paste_act)
    {
        pasteAt(row, under->end_ms);
    }
    else if(chosen == dup_act)
    {
        duplicateSelectedClips();
    }
    else if(chosen == reverse_act)
    {
        changeSelectedClips([](Action::Clip& c) { c.reverse = !c.reverse; });
    }
    else if(chosen == flip_h_act)
    {
        changeSelectedClips([](Action::Clip& c) { c.flip_h = !c.flip_h; });
    }
    else if(chosen == flip_v_act)
    {
        changeSelectedClips([](Action::Clip& c) { c.flip_v = !c.flip_v; });
    }
    else if(chosen == rotate_act)
    {
        changeSelectedClips([](Action::Clip& c) { c.rotate_quarters = (c.rotate_quarters + 1) % 4; });
    }
    else if(chosen == flip_dir_act)
    {
        changeSelectedClips([](Action::Clip& c) { c.direction = Action::OppositeDirection(c.direction); });
    }
    else if(chosen == color_act)
    {
        editClipColor(track, clip);
    }
    else if(chosen == fit_act)
    {
        fitClipBetweenMarkers(track, clip);
    }
    else if(chosen == del_act)
    {
        deleteSelectedClips();
    }
}

void ActionTimelineWidget::showHeaderContextMenu(int x, const QPoint& global_pos)
{
    std::vector<Action::Marker>& markers = pack_.markers;
    const int marker = markerNear(x);

    QMenu menu(this);
    QAction* add_marker = menu.addAction(QStringLiteral("Add marker here\tM at the playhead"));
    QAction* rename_marker = menu.addAction(QStringLiteral("Rename marker\u2026"));
    QAction* delete_marker = menu.addAction(QStringLiteral("Delete marker"));
    rename_marker->setVisible(marker >= 0);
    delete_marker->setVisible(marker >= 0);
    QAction* clear_markers = menu.addAction(QStringLiteral("Clear all markers"));
    clear_markers->setEnabled(!markers.empty());
    menu.addSeparator();
    QAction* preview_pack = menu.addAction(QStringLiteral("Preview pack from the start"));
    QAction* preview_from = menu.addAction(QStringLiteral("Preview from playhead\tSpace"));
    menu.addSeparator();
    QAction* paste = menu.addAction(QStringLiteral("Paste at playhead\tCtrl+V"));
    paste->setEnabled(!clipboard_.isEmpty() && selected_row_ >= 0);

    QAction* chosen = menu.exec(global_pos);
    if(!chosen)
    {
        return;
    }
    if(chosen == add_marker)
    {
        addMarkerAt(snapEdgeMs(xToTime(x), true, nullptr));
    }
    else if(chosen == preview_pack)
    {
        emit previewPackRequested(0);
    }
    else if(chosen == preview_from)
    {
        emit previewPackRequested(playhead_ms_);
    }
    else if(chosen == paste)
    {
        pasteAt(selected_row_, playhead_ms_);
    }
    else
    {
        if(chosen == clear_markers)
        {
            markers.clear();
        }
        else if(chosen == delete_marker)
        {
            markers.erase(markers.begin() + marker);
        }
        else if(!askName(QStringLiteral("Rename marker"), QStringLiteral("Name:"), &markers[(size_t)marker].label))
        {
            return;
        }
        requestContentRepaint();
        emit markersChanged();
    }
}

bool ActionTimelineWidget::dropAt(const QPoint& pos, const QMimeData* mime)
{
    const int row = rowAtY(pos.y());
    if(!isRow(row) || pos.x() < kGutterWidth)
    {
        return false;
    }
    const int ms = xToTime(pos.x());
    const Under under = clipUnder(pos);
    const QString effect_id = ActionCatalog::EffectIdFromMime(mime);
    RGBColor color = 0;
    QString preset;
    lane_hint_ = laneAtY(row, pos.y());
    selected_row_ = row;
    if(!effect_id.isEmpty())
    {
        emit effectAddRequested(row, ms, effect_id);
    }
    else if(ActionCatalog::ColorFromMime(mime, &color))
    {
        if(under.clip >= 0)
        {
            emit colorApplied(under.track, under.clip, color);
        }
        else
        {
            emit colorDropped(row, ms, color);
        }
    }
    else if(ActionCatalog::GradientPresetFromMime(mime, &preset))
    {
        if(under.clip >= 0)
        {
            emit gradientPresetApplied(under.track, under.clip, preset);
        }
        else
        {
            emit gradientDropped(row, ms, preset);
        }
    }
    else if(under.clip >= 0 && ActionCatalog::CurvePresetFromMime(mime, &preset))
    {
        emit curvePresetApplied(under.track, under.clip, preset);
    }
    else
    {
        return false;
    }
    return true;
}

void ActionTimelineWidget::dragEnterEvent(QDragEnterEvent* event)
{
    /* Moves are then accepted too; dropEvent decides what fits where. */
    const QMimeData* mime = event->mimeData();
    for(const char* type : {ActionCatalog::kEffectMimeType, ActionCatalog::kColorMimeType,
                            ActionCatalog::kGradientPresetMimeType, ActionCatalog::kCurvePresetMimeType})
    {
        if(mime->hasFormat(QString::fromUtf8(type)))
        {
            event->acceptProposedAction();
            return;
        }
    }
    event->setAccepted(mime->hasColor());
}

void ActionTimelineWidget::dropEvent(QDropEvent* event)
{
    if(dropAt(event->position().toPoint(), event->mimeData()))
    {
        event->acceptProposedAction();
        return;
    }
    event->ignore();
}

void ActionTimelineWidget::editClipColor(int track, int clip)
{
    const Action::Clip& before = *clipAt(track, clip);
    const RGBColor current = Action::script::ColorEnds(Action::script::FileId(before)) ? before.color_from : before.color;
    const QColor picked = QColorDialog::getColor(RgbToQColor(current), this, QStringLiteral("Clip colour"));
    Action::Clip* changed = clipAt(track, clip);
    if(!picked.isValid() || !changed)
    {
        return;
    }
    /* The first colour only: the rest of a gradient stays. */
    changed->color = ToRGBColor(picked.red(), picked.green(), picked.blue());
    changed->color_from = changed->color;
    Action::EnsureClipGradient(changed);
    changed->gradient.front().color = changed->color;
    requestContentRepaint();
    emit clipEdited(track, clip);
}

void ActionTimelineWidget::keyPressEvent(QKeyEvent* event)
{
    const int key = event->key();
    event->accept();
    if(isDragging())
    {
        /* Nothing may add or remove clips under a drag; Escape puts them back. */
        if(key == Qt::Key_Escape)
        {
            undoDrag();
        }
        return;
    }
    if(event->modifiers() == Qt::ControlModifier && key == Qt::Key_C)
    {
        copySelectedClips();
    }
    else if(event->modifiers() == Qt::ControlModifier && key == Qt::Key_X)
    {
        copySelectedClips();
        deleteSelectedClips();
    }
    else if(event->modifiers() == Qt::ControlModifier && key == Qt::Key_V)
    {
        pasteAt(std::max(0, selected_row_), playhead_ms_);
    }
    else if(event->modifiers() == Qt::ControlModifier && key == Qt::Key_D)
    {
        duplicateSelectedClips();
    }
    else if(event->modifiers() == Qt::ControlModifier && key == Qt::Key_A)
    {
        clearClipSelection();
        for(int ti = 0; ti < (int)pack_.tracks.size(); ++ti)
        {
            for(int ci = 0; ci < (int)pack_.tracks[(size_t)ti].clips.size(); ++ci)
            {
                selection_.push_back({ti, ci});
                selected_track_ = ti;
                selected_clip_ = ci;
            }
        }
        requestContentRepaint();
        emit clipSelected(selected_track_, selected_clip_);
    }
    else if((key == Qt::Key_Delete || key == Qt::Key_Backspace) && !selection_.isEmpty())
    {
        deleteSelectedClips();
    }
    else if(key == Qt::Key_Escape && !placing_effect_id_.isEmpty())
    {
        cancelPlacement();
    }
    else if(key == Qt::Key_Escape && !selection_.isEmpty())
    {
        clearClipSelection();
        requestContentRepaint();
        emit clipSelected(-1, -1);
    }
    else if(key == Qt::Key_Escape)
    {
        emit stopPreviewRequested();
    }
    else
    {
        QWidget::keyPressEvent(event); /* the editor's keys: play, markers */
    }
}

void ActionTimelineWidget::mousePressEvent(QMouseEvent* event)
{
    const QPoint pt = event->position().toPoint();
    const int row = rowAtY(pt.y());
    const bool on_time = pt.x() >= kGutterWidth;
    const bool ctrl = event->modifiers() & Qt::ControlModifier;
    setFocus(Qt::MouseFocusReason);
    if(isDragging())
    {
        return; /* another button during a drag */
    }
    if(isRow(row))
    {
        lane_hint_ = laneAtY(row, pt.y());
    }

    if(!placing_effect_id_.isEmpty())
    {
        if(event->button() == Qt::LeftButton && isRow(row) && on_time)
        {
            const QString id = placing_effect_id_;
            const int ms = snapEdgeMs(xToTime(pt.x()), true, nullptr);
            /* Shift keeps placing, so several copies go down quickly. */
            if(!(event->modifiers() & Qt::ShiftModifier))
            {
                cancelPlacement();
            }
            emit effectAddRequested(row, ms, id);
        }
        else if(event->button() == Qt::RightButton)
        {
            cancelPlacement();
        }
        return;
    }

    if(event->button() == Qt::RightButton)
    {
        const QPoint global = event->globalPosition().toPoint();
        const Under under = clipUnder(pt);
        if(pt.y() < kHeaderHeight)
        {
            showHeaderContextMenu(pt.x(), global);
        }
        else if(under.clip >= 0)
        {
            selected_row_ = row;
            if(isClipSelected(under.track, under.clip))
            {
                selected_track_ = under.track;
                selected_clip_ = under.clip;
                requestContentRepaint();
            }
            else
            {
                setSelectedClip(under.track, under.clip);
            }
            emit clipSelected(selected_track_, selected_clip_);
            showClipContextMenu(row, under.track, under.clip, global);
        }
        else if(isRow(row))
        {
            selected_row_ = row;
            requestContentRepaint();
            const int ms = on_time ? xToTime(pt.x()) : playhead_ms_;
            if(on_time)
            {
                emit playheadChanged(ms);
            }
            showRowContextMenu(row, ms, global);
        }
        return;
    }
    if(event->button() != Qt::LeftButton)
    {
        return;
    }

    /* Bottom edge of an open layered row in the gutter: drag to make its lanes taller. */
    const int edge_row = laneEdgeRowAt(pt);
    if(edge_row >= 0)
    {
        lane_resize_track_ = trackIndexForRow(edge_row);
        lane_resize_y0_ = pt.y();
        lane_resize_h0_ = laneHeightForTrack(lane_resize_track_);
        return;
    }
    if(pt.y() < kHeaderHeight)
    {
        if(on_time)
        {
            drag_ = Drag{};
            drag_.op = DragOp::ScrubHeader;
            emit playheadChanged(xToTime(pt.x()));
        }
        return;
    }
    if(!isRow(row))
    {
        return;
    }
    selected_row_ = row;
    if(!on_time)
    {
        pressGutter(row, pt);
        return;
    }

    /* Motion key diamonds slide along their clip. */
    const Under key = motionKeyAt(pt);
    if(key.key >= 0)
    {
        motion_drag_ = key;
        if(selected_track_ != key.track || selected_clip_ != key.clip)
        {
            setSelectedClip(key.track, key.clip);
            emit clipSelected(key.track, key.clip);
        }
        return;
    }

    const Under under = clipUnder(pt);
    if(under.clip < 0)
    {
        /* Empty timeline: a selection box, and the playhead goes there. */
        if(!ctrl)
        {
            clearClipSelection();
            emit clipSelected(-1, -1);
        }
        drag_ = Drag{};
        drag_.op = DragOp::Marquee;
        drag_.press = pt;
        drag_.box_to = pt;
        requestContentRepaint();
        emit playheadChanged(xToTime(pt.x()));
        return;
    }

    /* A click on one of several selected clips keeps them all, to drag them together.
       Ctrl adds a clip, or takes it out again unless the copy is dragged away. */
    const bool was_selected = isClipSelected(under.track, under.clip);
    if(!was_selected && ctrl)
    {
        toggleClipSelection(under.track, under.clip);
    }
    else if(!was_selected)
    {
        setSelectedClip(under.track, under.clip);
    }
    selected_track_ = under.track;
    selected_clip_ = under.clip;
    emit clipSelected(selected_track_, selected_clip_);

    DragOp op = DragOp::Move;
    if(!ctrl && under.part == ClipPart::LeftEdge)
    {
        op = DragOp::ResizeStart;
    }
    else if(!ctrl && under.part == ClipPart::RightEdge)
    {
        op = DragOp::ResizeEnd;
    }
    else if(!ctrl && under.part != ClipPart::Body && selection_.size() == 1)
    {
        op = DragOp::ResizeVertical;
    }
    beginClipDrag(op, {under.track, under.clip}, pt);
    if(op == DragOp::ResizeVertical)
    {
        drag_.span_from = row;
        drag_.span_to = row;
    }
    else if(op == DragOp::Move)
    {
        drag_.copy = ctrl;
        drag_.toggle_off = ctrl && was_selected;
        drag_.dest_row = row;
        drag_.home_row = row;
        drag_.grab_y = pt.y() - clipRectOnTrack(row, under.track, *clipAt(under.track, under.clip)).top();
        drag_.float_y = pt.y();
        setCursor(Qt::ClosedHandCursor);
    }
    requestContentRepaint();
}

void ActionTimelineWidget::pressGutter(int row, const QPoint& pt)
{
    const Row& r = visible_rows_[row];
    if(eyeRect(row).contains(pt))
    {
        openDeviceView(row);
    }
    else if(handleLaneGutterClick(row, pt))
    {
        return;
    }
    else if(r.expandable && expandRect(row).contains(pt))
    {
        toggleExpand(r.path);
        return;
    }
    else if(r.reorderable)
    {
        row_reorder_from_ = row;
        row_reorder_hover_ = row;
        setCursor(Qt::ClosedHandCursor);
    }
    requestContentRepaint();
}

void ActionTimelineWidget::beginPlacement(const QString& effect_id)
{
    cancelDrag();
    placing_effect_id_ = effect_id;
    place_row_ = -1;
    setCursor(Qt::CrossCursor);
    setFocus(Qt::OtherFocusReason);
    update();
}

void ActionTimelineWidget::cancelPlacement()
{
    if(placing_effect_id_.isEmpty())
    {
        return;
    }
    placing_effect_id_.clear();
    place_row_ = -1;
    unsetCursor();
    update();
    emit placementFinished();
}

void ActionTimelineWidget::mouseMoveEvent(QMouseEvent* event)
{
    const QPoint pt = event->position().toPoint();
    if(!placing_effect_id_.isEmpty())
    {
        const int row = rowAtY(pt.y());
        place_row_ = isRow(row) && pt.x() >= kGutterWidth ? row : -1;
        place_ms_ = snapEdgeMs(xToTime(pt.x()), true, nullptr);
        update();
    }
    else if(!(event->buttons() & Qt::LeftButton))
    {
        updateHoverCursor(pt);
    }
    else if(row_reorder_from_ >= 0)
    {
        const int row = rowAtY(pt.y());
        if(isRow(row) && visible_rows_[row].reorderable
           && visible_rows_[row].scene_zone_name == visible_rows_[row_reorder_from_].scene_zone_name)
        {
            row_reorder_hover_ = row;
            requestContentRepaint();
        }
    }
    else if(lane_resize_track_ >= 0)
    {
        const int lanes = laneCountForTrack(lane_resize_track_);
        pack_.tracks[(size_t)lane_resize_track_].lane_height =
            std::clamp(lane_resize_h0_ + (pt.y() - lane_resize_y0_) / lanes, kMinLaneHeight, kMaxLaneHeight);
        requestContentRepaint();
    }
    else if(motion_drag_.key >= 0)
    {
        Action::Clip& clip = *clipAt(motion_drag_.track, motion_drag_.clip);
        const QRect r = clipRectOnTrack(motion_drag_.row, motion_drag_.track, clip);
        /* Stay between the neighbouring keys so the key order never changes mid-drag. */
        const size_t k = (size_t)motion_drag_.key;
        const float lo = k > 0 ? clip.motion[k - 1].at + 0.005f : 0.0f;
        const float hi = k + 1 < clip.motion.size() ? clip.motion[k + 1].at - 0.005f : 1.0f;
        const float at = std::clamp((float)(pt.x() - r.left()) / (float)std::max(1, r.width() - 1), lo, std::max(lo, hi));
        if(at != clip.motion[k].at)
        {
            clip.motion[k].at = at;
            requestContentRepaint();
            emit motionKeysEdited(motion_drag_.track, motion_drag_.clip);
        }
    }
    else if(drag_.op != DragOp::None)
    {
        applyDrag(pt);
    }
}

void ActionTimelineWidget::mouseReleaseEvent(QMouseEvent* event)
{
    if(event->button() != Qt::LeftButton)
    {
        return;
    }
    if(lane_resize_track_ >= 0)
    {
        lane_resize_track_ = -1;
        emit layersChanged();
    }
    else if(motion_drag_.key >= 0)
    {
        motion_drag_ = Under{};
    }
    else if(row_reorder_from_ >= 0)
    {
        const Row& from = visible_rows_[row_reorder_from_];
        const Row& to = visible_rows_[row_reorder_hover_];
        const QString zone = from.scene_zone_name;
        QVector<int> order;
        for(const Row& r : visible_rows_)
        {
            if(r.reorderable && r.scene_zone_name == zone)
            {
                order.push_back(r.transform_index);
            }
        }
        const bool moved = row_reorder_from_ != row_reorder_hover_;
        order.move(order.indexOf(from.transform_index), order.indexOf(to.transform_index));
        row_reorder_from_ = -1;
        row_reorder_hover_ = -1;
        requestContentRepaint();
        unsetCursor();
        if(moved)
        {
            emit sceneZoneControllersReordered(zone, order);
        }
    }
    else
    {
        finishDrag();
    }
}

void ActionTimelineWidget::leaveEvent(QEvent* event)
{
    if(!placing_effect_id_.isEmpty())
    {
        place_row_ = -1;
        update();
    }
    QWidget::leaveEvent(event);
}

void ActionTimelineWidget::wheelEvent(QWheelEvent* event)
{
    const int turned = event->angleDelta().y();
    if(!(event->modifiers() & Qt::ControlModifier) || turned == 0)
    {
        QWidget::wheelEvent(event);
        return;
    }
    setPixelsPerSecond(pixels_per_second_ * (turned > 0 ? 1.15 : 1.0 / 1.15));
    event->accept();
}
