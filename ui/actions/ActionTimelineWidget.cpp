// SPDX-License-Identifier: GPL-2.0-or-later

#include "ActionTimelineWidget.h"
#include "ActionDeviceView.h"
#include "ActionCatalog.h"
#include "ActionApplier.h"
#include "ActionScript.h"
#include "ZoneManager3D.h"

#include <QGuiApplication>
#include <QSet>

#include <algorithm>
#include <cmath>

ActionTimelineWidget::ActionTimelineWidget(Action::Pack& pack, const filesystem::path& effect_files_dir)
    : pack_(pack), effect_files_dir_(effect_files_dir)
{
    setMouseTracking(true);
    setFocusPolicy(Qt::StrongFocus);
    setAcceptDrops(true);
    setAttribute(Qt::WA_OpaquePaintEvent);
    layoutRows();
}

void ActionTimelineWidget::clearThumbs()
{
    thumbs_.clear();
    thumb_queue_.clear();
}

void ActionTimelineWidget::setScene(std::vector<std::unique_ptr<ControllerTransform>>* transforms,
                                    ZoneManager3D* zone_manager, const Action::ApplySpatialContext& room)
{
    transforms_ = transforms;
    zone_manager_ = zone_manager;
    room_bounds_ = room;
    clearThumbs();
    requestContentRepaint();
}

QString ActionTimelineWidget::TargetKey(const Action::Target& t)
{
    QString key = QString::number((int)t.kind) + QLatin1Char('|')
        + QString::fromStdString(t.device_name) + QLatin1Char('|')
        + QString::fromStdString(t.zone_name) + QLatin1Char('|')
        + QString::fromStdString(t.scene_zone_name) + QLatin1Char('|')
        + (t.flatten_leds ? QLatin1Char('1') : QLatin1Char('0'))
        + (t.room_fx ? QStringLiteral("|fx") : QString());
    for(int led : t.led_indices)
    {
        key += QLatin1Char(',') + QString::number(led);
    }
    return key;
}

/** The open rows, by what they play on. */
static void CollectOpen(const QVector<ActionTimelineWidget::Node>& nodes, QSet<QString>* open)
{
    for(const ActionTimelineWidget::Node& node : nodes)
    {
        if(node.expanded)
        {
            open->insert(ActionTimelineWidget::TargetKey(node.target));
        }
        CollectOpen(node.children, open);
    }
}

static void Reopen(QVector<ActionTimelineWidget::Node>* nodes, const QSet<QString>& open)
{
    for(ActionTimelineWidget::Node& node : *nodes)
    {
        node.expanded = !node.children.isEmpty()
            && (node.expanded || open.contains(ActionTimelineWidget::TargetKey(node.target)));
        Reopen(&node.children, open);
    }
}

void ActionTimelineWidget::setModel(QVector<Node> roots)
{
    QSet<QString> open;
    CollectOpen(roots_, &open);
    roots_ = std::move(roots);
    Reopen(&roots_, open);
    rebuildVisibleRows();
}

void ActionTimelineWidget::addVisibleRows(const QVector<Node>& nodes, const QVector<int>& parent_path, int led_count)
{
    for(int i = 0; i < nodes.size(); ++i)
    {
        const Node& node = nodes[i];
        Row row;
        row.label = node.label;
        row.target = node.target;
        row.depth = parent_path.size();
        row.path = parent_path;
        row.path.push_back(i);
        row.expandable = !node.children.isEmpty();
        row.expanded = node.expanded;
        row.single_led_row = node.target.kind == Action::TargetKind::Leds;
        row.led_index = row.single_led_row ? i : 0;
        row.led_count = row.single_led_row ? led_count : node.led_count;
        row.transform_index = node.transform_index;
        row.scene_zone_name = node.scene_zone_name;
        row.reorderable = node.reorderable;
        visible_rows_.push_back(row);
        if(node.expanded)
        {
            addVisibleRows(node.children, row.path, std::max(node.led_count, (int)node.children.size()));
        }
    }
}

void ActionTimelineWidget::rebuildVisibleRows()
{
    visible_rows_.clear();
    addVisibleRows(roots_, QVector<int>(), 1);
    selected_row_ = std::min(selected_row_, (int)visible_rows_.size() - 1);
    requestContentRepaint();
}

ActionTimelineWidget::Node& ActionTimelineWidget::nodeAt(const QVector<int>& path)
{
    Node* node = &roots_[path.front()];
    for(int i = 1; i < path.size(); ++i)
    {
        node = &node->children[path[i]];
    }
    return *node;
}

void ActionTimelineWidget::toggleExpand(const QVector<int>& path)
{
    Node& node = nodeAt(path);
    node.expanded = !node.expanded;
    rebuildVisibleRows();
}

void ActionTimelineWidget::setDurationMs(int duration_ms)
{
    duration_ms_ = std::clamp(duration_ms, 100, Action::kMaxDurationMs);
    requestContentRepaint();
}

void ActionTimelineWidget::requestContentRepaint()
{
    layoutRows();
    content_dirty_ = true;
    update();
}

void ActionTimelineWidget::setPlayheadMs(int ms)
{
    const int old_ms = playhead_ms_;
    playhead_ms_ = std::clamp(ms, 0, duration_ms_);
    if(playhead_ms_ == old_ms)
    {
        return;
    }
    // Playhead motion must not rebuild clip rasters — invalidate only the two strips.
    // Pad covers the ruler handle (10 px wide plus anti-aliasing), not just the 2 px line.
    constexpr int kPad = 8;
    const int old_x = timeToX(old_ms);
    const int new_x = timeToX(playhead_ms_);
    update(QRect(old_x - kPad, 0, kPad * 2 + 1, height()));
    update(QRect(new_x - kPad, 0, kPad * 2 + 1, height()));
}

void ActionTimelineWidget::setPixelsPerSecond(double pps)
{
    const double clamped = std::clamp(pps, 20.0, 400.0);
    if(clamped != pixels_per_second_)
    {
        pixels_per_second_ = clamped;
        requestContentRepaint();
        emit zoomChanged(pixels_per_second_);
    }
}

bool ActionTimelineWidget::isDragging() const
{
    return (drag_.op != DragOp::None && drag_.op != DragOp::ScrubHeader) || motion_drag_.key >= 0
        || lane_resize_track_ >= 0 || row_reorder_from_ >= 0;
}

void ActionTimelineWidget::cancelDrag()
{
    drag_ = Drag{};
    motion_drag_ = Under{};
    lane_resize_track_ = -1;
    row_reorder_from_ = -1;
    row_reorder_hover_ = -1;
    unsetCursor();
    requestContentRepaint();
}

int ActionTimelineWidget::trackIndexForRow(int row) const
{
    if(!isRow(row))
    {
        return -1;
    }
    for(int i = 0; i < (int)pack_.tracks.size(); ++i)
    {
        if(Action::TargetEquals(pack_.tracks[(size_t)i].target, visible_rows_[row].target))
        {
            return i;
        }
    }
    return -1;
}

static void CollectTargets(const ActionTimelineWidget::Node& node, QVector<Action::Target>* out)
{
    out->push_back(node.target);
    for(const ActionTimelineWidget::Node& child : node.children)
    {
        CollectTargets(child, out);
    }
}

QVector<Action::Target> ActionTimelineWidget::subtreeTargetsForRow(int row)
{
    QVector<Action::Target> out;
    CollectTargets(nodeAt(visible_rows_[row].path), &out);
    return out;
}

QVector<ActionTimelineWidget::PaintClip> ActionTimelineWidget::paintClipsForRow(int row) const
{
    QVector<PaintClip> out;
    const Row& r = visible_rows_[row];
    for(int ti = 0; ti < (int)pack_.tracks.size(); ++ti)
    {
        const Action::Track& track = pack_.tracks[(size_t)ti];
        if(!TrackCoversRow(track, r))
        {
            continue;
        }
        for(int ci = 0; ci < (int)track.clips.size(); ++ci)
        {
            out.push_back({&track.clips[(size_t)ci], ti, ci, r.led_index, std::max(1, r.led_count), r.single_led_row});
        }
    }
    /* Lower lanes first so higher lanes paint (and hit-test) in front, matching playback. */
    std::stable_sort(out.begin(), out.end(), [](const PaintClip& a, const PaintClip& b) {
        return a.track != b.track ? a.track < b.track : a.clip->layer < b.clip->layer;
    });
    return out;
}

int ActionTimelineWidget::timeToX(int ms) const
{
    return kGutterWidth + (int)std::lround((ms / 1000.0) * pixels_per_second_);
}

int ActionTimelineWidget::xToTime(int x) const
{
    const int local = std::max(0, x - kGutterWidth);
    const int ms = (int)std::lround((local / pixels_per_second_) * 1000.0);
    return std::clamp(ms, 0, duration_ms_);
}

int ActionTimelineWidget::snapMs(int ms) const
{
    return std::clamp(((ms + kSnapMs / 2) / kSnapMs) * kSnapMs, 0, duration_ms_);
}

int ActionTimelineWidget::snapReachMs() const
{
    if(!snap_enabled_ || (QGuiApplication::keyboardModifiers() & Qt::AltModifier))
    {
        return 0;
    }
    return std::max(1, (int)std::lround(kSnapReachPx * 1000.0 / pixels_per_second_));
}

QVector<int> ActionTimelineWidget::snapCandidates(bool include_playhead) const
{
    QVector<int> out{0, duration_ms_};
    if(include_playhead)
    {
        out.push_back(playhead_ms_);
    }
    for(const Action::Marker& m : pack_.markers)
    {
        out.push_back(m.ms);
    }
    for(int ti = 0; ti < (int)pack_.tracks.size(); ++ti)
    {
        const std::vector<Action::Clip>& clips = pack_.tracks[(size_t)ti].clips;
        for(int ci = 0; ci < (int)clips.size(); ++ci)
        {
            const bool dragged = std::any_of(drag_.group.begin(), drag_.group.end(), [&](const DragMember& m) {
                return m.track == ti && m.clip == ci;
            });
            if(!dragged)
            {
                out.push_back(clips[(size_t)ci].start_ms);
                out.push_back(clips[(size_t)ci].end_ms);
            }
        }
    }
    return out;
}

int ActionTimelineWidget::snapEdgeMs(int ms, bool include_playhead, int* out_guide_ms) const
{
    const int reach = snapReachMs();
    int best = -1;
    int best_dist = reach + 1;
    if(reach > 0)
    {
        for(int c : snapCandidates(include_playhead))
        {
            const int d = std::abs(c - ms);
            if(d < best_dist)
            {
                best_dist = d;
                best = c;
            }
        }
    }
    if(out_guide_ms)
    {
        *out_guide_ms = best;
    }
    return best >= 0 ? std::clamp(best, 0, duration_ms_) : snapMs(ms);
}

int ActionTimelineWidget::snapGroupDelta(int raw_delta, int* out_guide_ms) const
{
    const int reach = snapReachMs();
    int best = -1;
    int best_adjust = 0;
    int best_dist = reach + 1;
    if(reach > 0)
    {
        const QVector<int> candidates = snapCandidates(true);
        for(const DragMember& m : drag_.group)
        {
            for(int edge : {m.origin_start + raw_delta, m.origin_end + raw_delta})
            {
                for(int c : candidates)
                {
                    if(std::abs(c - edge) < best_dist)
                    {
                        best_dist = std::abs(c - edge);
                        best_adjust = c - edge;
                        best = c;
                    }
                }
            }
        }
    }
    *out_guide_ms = best;
    return best >= 0 ? raw_delta + best_adjust
                     : snapMs(std::max(0, drag_.origin_start + raw_delta)) - drag_.origin_start;
}

void ActionTimelineWidget::addMarkerAt(int ms)
{
    std::vector<Action::Marker>& markers = pack_.markers;
    Action::Marker marker;
    marker.ms = std::clamp(ms, 0, duration_ms_);
    const bool there = std::any_of(markers.begin(), markers.end(),
                                   [&](const Action::Marker& m) { return std::abs(m.ms - marker.ms) < 5; });
    if(there || markers.size() >= Action::kMaxMarkers)
    {
        return;
    }
    markers.insert(std::upper_bound(markers.begin(), markers.end(), marker,
                                    [](const Action::Marker& a, const Action::Marker& b) { return a.ms < b.ms; }),
                   marker);
    requestContentRepaint();
    emit markersChanged();
}

int ActionTimelineWidget::previousMarkerMs(int ms) const
{
    int best = -1;
    for(const Action::Marker& m : pack_.markers)
    {
        if(m.ms < ms - 1)
        {
            best = m.ms;
        }
    }
    return best;
}

int ActionTimelineWidget::nextMarkerMs(int ms) const
{
    for(const Action::Marker& m : pack_.markers)
    {
        if(m.ms > ms + 1)
        {
            return m.ms;
        }
    }
    return -1;
}

int ActionTimelineWidget::markerNear(int x) const
{
    int best = -1;
    int best_dist = 7;
    for(int i = 0; i < (int)pack_.markers.size(); ++i)
    {
        const int d = std::abs(timeToX(pack_.markers[(size_t)i].ms) - x);
        if(d < best_dist)
        {
            best_dist = d;
            best = i;
        }
    }
    return best;
}

void ActionTimelineWidget::fitClipBetweenMarkers(int track, int clip)
{
    Action::Clip& c = *clipAt(track, clip);
    const int middle = (c.start_ms + c.end_ms) / 2;
    int from = 0;
    int to = duration_ms_;
    for(const Action::Marker& m : pack_.markers)
    {
        if(m.ms > middle)
        {
            to = m.ms;
            break;
        }
        from = m.ms;
    }
    if(to - from < kMinClipMs)
    {
        return;
    }
    c.start_ms = from;
    c.end_ms = to;
    c.layer = Action::ChooseClipLayer(pack_.tracks[(size_t)track], from, to, c.layer, &c);
    requestContentRepaint();
    emit clipEdited(track, clip);
}

QString ActionTimelineWidget::effectDisplayName(const Action::Clip& clip) const
{
    return ActionCatalog::EffectNameForId(ActionCatalog::LoadEntries(effect_files_dir_),
                                          QString::fromStdString(Action::script::FileId(clip)));
}

int ActionTimelineWidget::rulerStepMs() const
{
    const double raw = 80.0 * 1000.0 / pixels_per_second_;
    const double magnitude = std::pow(10.0, std::floor(std::log10(raw)));
    const double norm = raw / magnitude;
    const double mult = norm >= 5.0 ? 10.0 : (norm >= 2.0 ? 5.0 : (norm >= 1.0 ? 2.0 : 1.0));
    return (int)std::lround(mult * magnitude);
}

int ActionTimelineWidget::contentWidth() const
{
    return kGutterWidth + std::max(200, (int)std::lround((duration_ms_ / 1000.0) * pixels_per_second_) + 40);
}

int ActionTimelineWidget::contentHeight() const
{
    return rowTop(visible_rows_.size()) + 8;
}

void ActionTimelineWidget::updateGeometrySize()
{
    setMinimumSize(contentWidth(), contentHeight());
}

QRect ActionTimelineWidget::clipRect(int row, const Action::Clip& clip) const
{
    const int y = rowTop(row);
    const int x0 = timeToX(clip.start_ms);
    const int x1 = std::max(x0 + 4, timeToX(clip.end_ms));
    return QRect(x0, y + 3, x1 - x0, rowHeightAt(row) - 6);
}

QRect ActionTimelineWidget::LaneBand(const QRect& full, int lanes, int lane)
{
    if(lanes <= 1)
    {
        return full;
    }
    lane = std::clamp(lane, 0, lanes - 1);
    const int y0 = full.top() + (full.height() * lane) / lanes;
    const int y1 = full.top() + (full.height() * (lane + 1)) / lanes - (lane < lanes - 1 ? 1 : 0);
    return QRect(full.left(), y0, full.width(), std::max(2, y1 - y0));
}

QRect ActionTimelineWidget::clipRectOnTrack(int row, int track, const Action::Clip& clip) const
{
    if(laneStackedFold(track))
    {
        return clipRect(row, clip);
    }
    return LaneBand(clipRect(row, clip), laneCountForTrack(track), clip.layer);
}

bool ActionTimelineWidget::laneStackedFold(int track) const
{
    return track >= 0 && !pack_.tracks[(size_t)track].layers_open && laneCountForTrack(track) > kFoldStripeLanes;
}

bool ActionTimelineWidget::lanesOpen(int track) const
{
    return track >= 0 && pack_.tracks[(size_t)track].layers_open && laneCountForTrack(track) > 1;
}

void ActionTimelineWidget::layoutRows()
{
    row_tops_.resize(visible_rows_.size() + 1);
    int y = kHeaderHeight;
    for(int row = 0; row < visible_rows_.size(); ++row)
    {
        row_tops_[row] = y;
        const int track = trackIndexForRow(row);
        y += lanesOpen(track) ? 6 + laneCountForTrack(track) * laneHeightForTrack(track) : kRowHeight;
    }
    row_tops_.back() = y;
    updateGeometrySize();
}

int ActionTimelineWidget::rowTop(int row) const
{
    return row_tops_[row];
}

int ActionTimelineWidget::rowHeightAt(int row) const
{
    return row_tops_[row + 1] - row_tops_[row];
}

int ActionTimelineWidget::rowAtY(int y) const
{
    const QVector<int>::const_iterator below = std::upper_bound(row_tops_.begin(), row_tops_.end(), y);
    return (int)(below - row_tops_.begin()) - 1;
}

int ActionTimelineWidget::laneCountForTrack(int track) const
{
    return track >= 0 ? Action::TrackLayerCount(pack_.tracks[(size_t)track]) : 1;
}

int ActionTimelineWidget::laneHeightForTrack(int track) const
{
    const int h = pack_.tracks[(size_t)track].lane_height;
    return h > 0 ? std::clamp(h, kMinLaneHeight, kMaxLaneHeight) : kOpenLaneHeight;
}

int ActionTimelineWidget::laneEdgeRowAt(const QPoint& pt) const
{
    const int under = rowAtY(pt.y());
    for(int row : {under, under - 1})
    {
        if(pt.x() < kGutterWidth && isRow(row) && lanesOpen(trackIndexForRow(row))
           && std::abs(pt.y() - rowTop(row + 1)) <= 3)
        {
            return row;
        }
    }
    return -1;
}

double ActionTimelineWidget::MotionKeySize(const QRect& clip_rect)
{
    return std::clamp(clip_rect.height() / 6.0, 2.5, 4.0);
}

QPointF ActionTimelineWidget::MotionKeyCentre(const QRect& clip_rect, const Action::MotionKey& key)
{
    return QPointF(clip_rect.left() + std::clamp((double)key.at, 0.0, 1.0) * (clip_rect.width() - 1),
                   clip_rect.bottom() - MotionKeySize(clip_rect) - 1.0);
}

ActionTimelineWidget::Under ActionTimelineWidget::motionKeyAt(const QPoint& pt) const
{
    const int row = rowAtY(pt.y());
    if(pt.x() < kGutterWidth || !isRow(row))
    {
        return {};
    }
    const QVector<PaintClip> clips = paintClipsForRow(row);
    for(int i = clips.size() - 1; i >= 0; --i)
    {
        const PaintClip& pc = clips[i];
        const QRect r = clipRectOnTrack(row, pc.track, *pc.clip);
        if(r.width() < kMinMotionSize || r.height() < kMinMotionSize)
        {
            continue;
        }
        const double reach = MotionKeySize(r) + 3.0; /* a few pixels of slack to grab */
        for(int k = (int)pc.clip->motion.size() - 1; k >= 0; --k)
        {
            const QPointF off = QPointF(pt) - MotionKeyCentre(r, pc.clip->motion[(size_t)k]);
            if(std::fabs(off.x()) <= reach && std::fabs(off.y()) <= reach)
            {
                return {row, pc.track, pc.clip_index, k, ClipPart::Body};
            }
        }
    }
    return {};
}

int ActionTimelineWidget::laneAtY(int row, int y) const
{
    const int track = trackIndexForRow(row);
    const int lanes = laneCountForTrack(track);
    if(laneStackedFold(track))
    {
        return lanes - 1; /* stacked: aim at the front (top) lane */
    }
    return std::clamp((y - rowTop(row) - 3) * lanes / (rowHeightAt(row) - 6), 0, lanes - 1);
}

QRect ActionTimelineWidget::laneFoldRect(int row) const
{
    const int track = trackIndexForRow(row);
    if(laneCountForTrack(track) <= 1)
    {
        return {};
    }
    const int y = rowTop(row);
    if(lanesOpen(track))
    {
        return QRect(labelLeft(visible_rows_[row]), y + kRowHeight - 4, 40, 16);
    }
    return QRect(kGutterWidth - 58, y + (kRowHeight - 16) / 2, 54, 16);
}

QRect ActionTimelineWidget::expandRect(int row) const
{
    return QRect(6 + visible_rows_[row].depth * 14, rowTop(row) + (kRowHeight - kExpandHit) / 2, kExpandHit, kExpandHit);
}

int ActionTimelineWidget::labelLeft(const Row& row)
{
    return 6 + row.depth * 14 + (row.expandable ? kExpandHit + 4 : 4);
}

int ActionTimelineWidget::labelRight(int row) const
{
    const int track = trackIndexForRow(row);
    if(laneCountForTrack(track) <= 1)
    {
        return kGutterWidth - 4;
    }
    return kGutterWidth - (lanesOpen(track) ? 104 : 62);
}

QRect ActionTimelineWidget::laneNameRect(int row, int lane) const
{
    const int lanes = laneCountForTrack(trackIndexForRow(row));
    const QRect band = LaneBand(QRect(0, rowTop(row) + 3, kGutterWidth, rowHeightAt(row) - 6), lanes, lane);
    return QRect(kGutterWidth - 100, band.top(), 56, band.height());
}

QRect ActionTimelineWidget::laneMuteRect(int row, int lane) const
{
    const QRect name = laneNameRect(row, lane);
    return QRect(kGutterWidth - 41, name.center().y() - 7, 17, 14);
}

QRect ActionTimelineWidget::laneSoloRect(int row, int lane) const
{
    const QRect name = laneNameRect(row, lane);
    return QRect(kGutterWidth - 21, name.center().y() - 7, 17, 14);
}

bool ActionTimelineWidget::rowHasDeviceView(int row) const
{
    const Action::TargetKind kind = visible_rows_[row].target.kind;
    return kind == Action::TargetKind::Device || kind == Action::TargetKind::Zone || kind == Action::TargetKind::SceneZone;
}

QRect ActionTimelineWidget::eyeRect(int row) const
{
    return rowHasDeviceView(row) ? QRect(labelRight(row) - 20, rowTop(row) + (kRowHeight - 14) / 2, 20, 14) : QRect();
}

void ActionTimelineWidget::openDeviceView(int row)
{
    const Row& r = visible_rows_[row];
    QPointer<QWidget>& view = device_views_[TargetKey(r.target)];
    if(!view)
    {
        view = new ActionDeviceViewWindow(r.target, r.label, transforms_, zone_manager_, window());
    }
    view->showNormal();
    view->raise();
    view->activateWindow();
}

bool ActionTimelineWidget::handleLaneGutterClick(int row, const QPoint& pt)
{
    const int index = trackIndexForRow(row);
    const int lanes = laneCountForTrack(index);
    if(lanes <= 1)
    {
        return false;
    }
    Action::Track& track = pack_.tracks[(size_t)index];
    bool hit = false;
    if(laneFoldRect(row).contains(pt))
    {
        track.layers_open = !track.layers_open;
        hit = true;
    }
    for(int lane = 0; lane < lanes && track.layers_open && !hit; ++lane)
    {
        const bool mute = laneMuteRect(row, lane).contains(pt);
        const bool solo = laneSoloRect(row, lane).contains(pt);
        if(mute || solo)
        {
            track.layers.resize(std::max(track.layers.size(), (size_t)lanes));
            bool& on = mute ? track.layers[(size_t)lane].muted : track.layers[(size_t)lane].solo;
            on = !on;
            hit = true;
        }
    }
    if(hit)
    {
        requestContentRepaint();
        emit layersChanged();
    }
    return hit;
}

void ActionTimelineWidget::compactTrackLayers(int track_index)
{
    Action::Track& track = pack_.tracks[(size_t)track_index];
    const int lanes = Action::TrackLayerCount(track);
    std::vector<int> new_lane((size_t)lanes, -1);
    for(const Action::Clip& c : track.clips)
    {
        new_lane[(size_t)std::clamp(c.layer, 0, lanes - 1)] = 0;
    }
    track.layers.resize((size_t)lanes);
    std::vector<Action::TrackLayer> kept;
    for(int lane = 0; lane < lanes; ++lane)
    {
        if(new_lane[(size_t)lane] >= 0)
        {
            new_lane[(size_t)lane] = (int)kept.size();
            kept.push_back(track.layers[(size_t)lane]);
        }
    }
    for(Action::Clip& c : track.clips)
    {
        c.layer = new_lane[(size_t)std::clamp(c.layer, 0, lanes - 1)];
    }
    track.layers = std::move(kept);
    track.layers_open = track.layers_open && Action::TrackLayerCount(track) > 1;
    requestContentRepaint();
    emit layersChanged();
}

Action::Clip* ActionTimelineWidget::clipAt(int track, int clip)
{
    if(track < 0 || track >= (int)pack_.tracks.size() || clip < 0 || clip >= (int)pack_.tracks[(size_t)track].clips.size())
    {
        return nullptr;
    }
    return &pack_.tracks[(size_t)track].clips[(size_t)clip];
}

ActionTimelineWidget::Under ActionTimelineWidget::clipUnder(const QPoint& pt) const
{
    const int row = rowAtY(pt.y());
    if(pt.x() < kGutterWidth || !isRow(row))
    {
        return {};
    }
    const QVector<PaintClip> clips = paintClipsForRow(row);
    for(int i = clips.size() - 1; i >= 0; --i)
    {
        const PaintClip& pc = clips[i];
        const QRect r = clipRectOnTrack(row, pc.track, *pc.clip);
        const int lanes = laneCountForTrack(pc.track);
        const int pad = lanes > 1 ? 0 : 2;
        if(!r.adjusted(0, -pad, 0, pad).contains(pt))
        {
            continue;
        }
        const int edge_x = std::min(kEdgeHitPx, std::max(3, r.width() / 3));
        const int edge_y = std::min(6, std::max(3, r.height() / 3));
        /* The sides stretch it in time; between them, the top and bottom stretch it over rows,
           on a layered row only from its outer edges so thin lanes stay easy to grab. */
        ClipPart part = ClipPart::Body;
        if(pt.x() <= r.left() + edge_x)
        {
            part = ClipPart::LeftEdge;
        }
        else if(pt.x() >= r.right() - edge_x)
        {
            part = ClipPart::RightEdge;
        }
        else if(pt.y() <= r.top() + edge_y && (lanes <= 1 || pc.clip->layer == 0))
        {
            part = ClipPart::TopEdge;
        }
        else if(pt.y() >= r.bottom() - edge_y && (lanes <= 1 || pc.clip->layer >= lanes - 1))
        {
            part = ClipPart::BottomEdge;
        }
        return {row, pc.track, pc.clip_index, -1, part};
    }
    return {};
}
