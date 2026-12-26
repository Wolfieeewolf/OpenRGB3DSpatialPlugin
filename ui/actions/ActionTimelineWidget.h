// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "Action.h"
#include "ActionApplier.h"
#include "LEDPosition3D.h"
#include "filesystem.h"
#include <QHash>
#include <QImage>
#include <QPixmap>
#include <QPoint>
#include <QPointer>
#include <QSet>
#include <QString>
#include <QVector>
#include <QWidget>
#include <memory>
#include <string>
#include <vector>

namespace Action
{
class ActionField;
}

class QMenu;
class QMimeData;
class ZoneManager3D;
struct ControllerTransform;

/**
 * The Action Editor's timeline: the whole pack and its controllers as rows that open into zones
 * and LEDs, with the effects on them as clips to move, stretch, layer and colour.
 *
 * It edits the pack it was made for; every edit is told by a signal. After changing the pack
 * from outside, call requestContentRepaint().
 */
class ActionTimelineWidget : public QWidget
{
    Q_OBJECT

public:
    struct Node
    {
        QString label;
        Action::Target target;
        QVector<Node> children;
        bool expanded = false;
        /** All LEDs under this node, for the pictures in its clips. */
        int led_count = 1;
        /** The scene's number of this device (-1 for other rows). */
        int transform_index = -1;
        /** The scene zone it is listed under; devices in one zone can be reordered. */
        QString scene_zone_name;
        bool reorderable = false;
    };

    struct Row
    {
        QString label;
        Action::Target target;
        int depth = 0;
        QVector<int> path;
        bool expandable = false;
        bool expanded = false;
        /** An LED row's place among its neighbours. */
        int led_index = 0;
        int led_count = 1;
        bool single_led_row = false;
        int transform_index = -1;
        QString scene_zone_name;
        bool reorderable = false;
    };

    ActionTimelineWidget(Action::Pack& pack, const filesystem::path& effect_files_dir);

    /** The room the clip pictures are drawn for. */
    void setScene(std::vector<std::unique_ptr<ControllerTransform>>* transforms, ZoneManager3D* zone_manager,
                  const Action::ApplySpatialContext& room);
    void setModel(QVector<Node> roots);
    void setDurationMs(int duration_ms);
    /** Forget the clip pictures (another pack was loaded). */
    void clearThumbs();
    /** Rows or clips changed: lay out and draw again (the playhead alone doesn't need this). */
    void requestContentRepaint();

    void setPlayheadMs(int ms);
    int playheadMs() const { return playhead_ms_; }
    void setPixelsPerSecond(double pps);
    double pixelsPerSecond() const { return pixels_per_second_; }
    /** Widget x of a time (playhead follow, fit-to-view). */
    int xForMs(int ms) const { return timeToX(ms); }
    int gutterWidth() const { return kGutterWidth; }

    /** Edges stick to clip edges, markers, the playhead and the pack ends (Alt: not now). */
    void setSnapEnabled(bool enabled) { snap_enabled_ = enabled; }
    /** Place mode: a ghost card follows the mouse; click a row to add the effect there. */
    void beginPlacement(const QString& effect_id);
    void cancelPlacement();
    void addMarkerAt(int ms);
    /** Nearest marker before / after the time, or -1 when there is none. */
    int previousMarkerMs(int ms) const;
    int nextMarkerMs(int ms) const;

    const QVector<Row>& rows() const { return visible_rows_; }
    int selectedRowIndex() const { return selected_row_; }
    int trackIndexForRow(int row) const;
    /** What the row and everything under it (also when closed) play on. */
    QVector<Action::Target> subtreeTargetsForRow(int row);
    /** Layer lane under the last press or drop, for clips added there. */
    int laneHint() const { return lane_hint_; }

    void setSelectedClip(int track, int clip);
    /** The mouse is changing the pack right now. */
    bool isDragging() const;
    /** Call before removing clips or tracks: a drag must not go on with their old numbers. */
    void cancelDrag();

    static QString TargetKey(const Action::Target& target);

signals:
    void playheadChanged(int ms);
    void placementFinished();
    void markersChanged();
    /** Layer lanes were added, folded, renamed, muted, soloed, resized or tidied. */
    void layersChanged();
    /** A motion key was dragged along a clip. */
    void motionKeysEdited(int track_index, int clip_index);
    void zoomChanged(double pixels_per_second);
    void clipSelected(int track_index, int clip_index);
    /** Clips were changed, added or removed; this one is selected now (-1 for none). */
    void clipEdited(int track_index, int clip_index);
    void effectAddRequested(int row_index, int ms, const QString& effect_id);
    /** Colours and curves dropped on a clip, or on an empty spot of a row. */
    void colorApplied(int track_index, int clip_index, unsigned int rgb);
    void gradientPresetApplied(int track_index, int clip_index, const QString& preset_id);
    void curvePresetApplied(int track_index, int clip_index, const QString& preset_id);
    void colorDropped(int row_index, int ms, unsigned int rgb);
    void gradientDropped(int row_index, int ms, const QString& preset_id);
    /** Devices of a scene zone were put in another order (their scene numbers). */
    void sceneZoneControllersReordered(const QString& scene_zone_name, const QVector<int>& controller_indices);
    void previewPackRequested(int start_ms);
    /** Only this row and what is under it. */
    void previewRowRequested(int row_index, int start_ms);
    void previewTrackRequested(int track_index, int start_ms);
    void stopPreviewRequested();

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void leaveEvent(QEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
    void dragEnterEvent(QDragEnterEvent* event) override;
    void dropEvent(QDropEvent* event) override;

private:
    static constexpr int kRowHeight = 28;
    static constexpr int kHeaderHeight = 24;
    static constexpr int kGutterWidth = 200;
    static constexpr int kExpandHit = 18;
    static constexpr int kEdgeHitPx = 8;
    static constexpr int kMinClipMs = 50;
    static constexpr int kSnapMs = 10;
    static constexpr int kSnapReachPx = 8;
    static constexpr int kOpenLaneHeight = 24;
    static constexpr int kMinLaneHeight = 14;
    static constexpr int kMaxLaneHeight = 120;
    /** A folded row shows up to this many lanes as stripes. */
    static constexpr int kFoldStripeLanes = 3;
    /** Smaller clips don't show their motion keys. */
    static constexpr int kMinMotionSize = 6;
    static constexpr int kMaxThumbs = 1024;

    enum class DragOp
    {
        None,
        Move,
        ResizeStart,
        ResizeEnd,
        ResizeVertical,
        ScrubHeader,
        Marquee
    };

    enum class ClipPart
    {
        None,
        Body,
        LeftEdge,
        RightEdge,
        TopEdge,
        BottomEdge
    };

    struct ClipId
    {
        int track = -1;
        int clip = -1;
        bool operator==(const ClipId& o) const { return track == o.track && clip == o.clip; }
    };

    /** The clip (and motion key) at a point; -1 where there is none. */
    struct Under
    {
        int row = -1;
        int track = -1;
        int clip = -1;
        int key = -1;
        ClipPart part = ClipPart::None;
    };

    struct DragMember
    {
        int track = -1;
        int clip = -1;
        int origin_start = 0;
        int origin_end = 0;
    };

    struct Drag
    {
        DragOp op = DragOp::None;
        QPoint press;
        bool moved = false;
        /** The clip under the mouse; the group is all selected ones, this one included. */
        int track = -1;
        int clip = -1;
        QVector<DragMember> group;
        int origin_start = 0;
        int origin_end = 0;
        int grab_ms = 0;
        int grab_y = 0;
        /** Ctrl: drag copies away, or (without a move) take the clip out of the selection. */
        bool copy = false;
        bool copied = false;
        bool toggle_off = false;
        int home_row = -1;
        int dest_row = -1;
        int dest_lane = -1;
        int float_y = 0;
        int span_from = -1;
        int span_to = -1;
        QPoint box_to;
        /** Time it sticks to, for the guide line. */
        int guide_ms = -1;
    };

    struct PaintClip
    {
        const Action::Clip* clip = nullptr;
        int track = -1;
        int clip_index = -1;
        int led_index = 0;
        int led_count = 1;
        bool single_led_row = false;
    };

    /** A clip picture the GPU still has to draw. */
    struct ThumbRequest
    {
        QString key;
        Action::Clip clip;
        std::vector<float> xyz;
        int width = 0;
        Action::ActionField* field = nullptr;
    };

    struct ClipLights;

    /* Rows and lanes. A row is kRowHeight tall, or one full-height lane per layer when its track
       has its layers open. */
    bool isRow(int row) const { return row >= 0 && row < visible_rows_.size(); }
    void addVisibleRows(const QVector<Node>& nodes, const QVector<int>& parent_path, int led_count);
    void rebuildVisibleRows();
    Node& nodeAt(const QVector<int>& path);
    void toggleExpand(const QVector<int>& path);
    void layoutRows();
    int rowTop(int row) const;
    int rowHeightAt(int row) const;
    /** -1 above the rows, the number of rows below them. */
    int rowAtY(int y) const;
    int laneCountForTrack(int track) const;
    int laneHeightForTrack(int track) const;
    bool lanesOpen(int track) const;
    /** Folded with more lanes than read as stripes: clips draw full height, top lane in front,
        with a "+N" badge where others play underneath. */
    bool laneStackedFold(int track) const;
    int laneAtY(int row, int y) const;
    /** Drop lanes no clip uses and renumber the rest (keeps names and mutes). */
    void compactTrackLayers(int track);
    static bool TrackCoversRow(const Action::Track& track, const Row& row);
    int findOrCreateTrackForRow(int row);

    /* Where things are. */
    int timeToX(int ms) const;
    int xToTime(int x) const;
    int contentWidth() const;
    int contentHeight() const;
    void updateGeometrySize();
    QRect clipRect(int row, const Action::Clip& clip) const;
    /** One lane's band inside a row's clip area (lanes stack downwards, 1 px apart). */
    static QRect LaneBand(const QRect& full, int lanes, int lane);
    QRect clipRectOnTrack(int row, int track, const Action::Clip& clip) const;
    /** On the first row it shows on; empty when that row is closed. */
    QRect clipAbsRect(int track, int clip) const;
    static int labelLeft(const Row& row);
    int labelRight(int row) const;
    QRect expandRect(int row) const;
    QRect laneFoldRect(int row) const;
    QRect laneMuteRect(int row, int lane) const;
    QRect laneSoloRect(int row, int lane) const;
    QRect laneNameRect(int row, int lane) const;
    bool rowHasDeviceView(int row) const;
    QRect eyeRect(int row) const;
    static double MotionKeySize(const QRect& clip_rect);
    static QPointF MotionKeyCentre(const QRect& clip_rect, const Action::MotionKey& key);
    Under clipUnder(const QPoint& pt) const;
    Under motionKeyAt(const QPoint& pt) const;
    /** Open layered row whose bottom edge (lane resize handle) is under the gutter point, or -1. */
    int laneEdgeRowAt(const QPoint& pt) const;
    int markerNear(int x) const;
    int rulerStepMs() const;
    /** Ticks between the ruler's; 0 when they would be too close. */
    int minorStepMs(int step) const;

    /* Snapping. */
    int snapMs(int ms) const;
    /** 0 when snapping is off. */
    int snapReachMs() const;
    QVector<int> snapCandidates(bool include_playhead) const;
    int snapEdgeMs(int ms, bool include_playhead, int* out_guide_ms) const;
    /** One shared offset for the whole drag group, every member's edges considered. */
    int snapGroupDelta(int raw_delta, int* out_guide_ms) const;

    /* Selecting and changing clips. */
    Action::Clip* clipAt(int track, int clip);
    void clearClipSelection();
    void toggleClipSelection(int track, int clip);
    bool isClipSelected(int track, int clip) const;
    void selectClipsInRect(const QRect& rect);
    void deleteSelectedClips();
    void changeSelectedClips(void (*change)(Action::Clip&));
    void copySelectedClips();
    void copyRowEffects(int row);
    void pasteAt(int row, int ms);
    void duplicateSelectedClips();
    /** Adds it on this lane, or on a new one when another effect plays there then. */
    ClipId addClipToTrack(int track, Action::Clip clip, int lane);
    ClipId moveClipToTrack(const ClipId& id, int dest_track, int lane);
    void showAddedClips(const QVector<ClipId>& added);
    /** One clip over several rows: it plays on their LEDs together. */
    ClipId spanClipOverRows(const ClipId& id, int row_a, int row_b);
    void fitClipBetweenMarkers(int track, int clip);
    void editClipColor(int track, int clip);
    bool dropAt(const QPoint& pos, const QMimeData* mime);

    /* Dragging. */
    void beginClipDrag(DragOp op, const ClipId& id, const QPoint& pt);
    void copyDragGroup();
    void moveDragGroup(int delta);
    void applyDrag(const QPoint& pt);
    void finishDrag();
    void undoDrag();
    void pressGutter(int row, const QPoint& pt);
    /** Fold / mute / solo buttons; true when one was hit. */
    bool handleLaneGutterClick(int row, const QPoint& pt);
    void updateHoverCursor(const QPoint& pt);

    /* Menus. */
    void showRowContextMenu(int row, int ms, const QPoint& global_pos);
    void showClipContextMenu(int row, int track, int clip, const QPoint& global_pos);
    void showHeaderContextMenu(int x, const QPoint& global_pos);
    void populateAddEffectMenu(QMenu* menu, int row, int ms);
    bool askName(const QString& title, const QString& label, std::string* name);
    void openDeviceView(int row);

    /* Drawing. */
    QString effectDisplayName(const Action::Clip& clip) const;
    QVector<PaintClip> paintClipsForRow(int row) const;
    void refreshContent(const QRect& view);
    void paintTimelineContent(QPainter& p, const QRect& area);
    void paintRuler(QPainter& p, int end_x) const;
    void paintRowGrid(QPainter& p, int row, int end_x) const;
    void paintRowGutter(QPainter& p, int row) const;
    void paintRowClips(QPainter& p, int row, const QRect& area);
    void paintDraggedClip(QPainter& p);
    void paintClipVisual(QPainter& p, const QRect& br, const PaintClip& pc, bool selected);
    void paintClipLights(QPainter& p, const QRect& br, const PaintClip& pc, const Action::Clip& clip);
    static void PaintMotionKeys(QPainter& p, const QRect& r, const Action::Clip& clip);
    const Action::ApplySpatialContext* room() const;
    ClipLights lightsOf(const PaintClip& pc, const Action::Clip& clip) const;
    std::vector<float> fieldPoints(const PaintClip& pc, const Action::Clip& clip, int max_rows) const;
    QImage drawScriptThumb(const PaintClip& pc, const Action::Clip& clip, int width, int max_rows) const;
    /** Null while its shader is still compiling. */
    QImage drawFieldThumb(const ThumbRequest& req) const;
    void pumpThumbQueue();
    void scheduleThumbPump(int delay_ms);

    Action::Pack& pack_;
    filesystem::path effect_files_dir_;
    std::vector<std::unique_ptr<ControllerTransform>>* transforms_ = nullptr;
    ZoneManager3D* zone_manager_ = nullptr;
    Action::ApplySpatialContext room_bounds_;

    QVector<Node> roots_;
    QVector<Row> visible_rows_;
    /** Top of each row, and the end of the last one. */
    QVector<int> row_tops_;
    int duration_ms_ = 5000;
    int playhead_ms_ = 0;
    double pixels_per_second_ = 80.0;
    bool snap_enabled_ = true;

    /** The timeline without the playhead, so that can move without drawing every clip again. */
    QPixmap content_;
    QRect content_rect_;
    bool content_dirty_ = true;
    /** Clip pictures by all that shapes them; the GPU ones come in after the paint that asked. */
    QHash<QString, QImage> thumbs_;
    QSet<QString> thumbs_in_use_;
    QVector<ThumbRequest> thumb_queue_;
    bool thumb_pump_scheduled_ = false;

    /** The selected clips, and the one the form shows. */
    QVector<ClipId> selection_;
    int selected_track_ = -1;
    int selected_clip_ = -1;
    int selected_row_ = -1;
    int lane_hint_ = 0;

    Drag drag_;
    Under motion_drag_;
    int lane_resize_track_ = -1;
    int lane_resize_y0_ = 0;
    int lane_resize_h0_ = 0;
    int row_reorder_from_ = -1;
    int row_reorder_hover_ = -1;
    QString placing_effect_id_;
    int place_row_ = -1;
    int place_ms_ = 0;

    /** Copied clips, from time 0; a copied row keeps its times. */
    QVector<Action::Clip> clipboard_;
    bool clipboard_is_row_ = false;
    /** Open light views by row target, so a second click raises the existing window. */
    QHash<QString, QPointer<QWidget>> device_views_;
};
