// SPDX-License-Identifier: GPL-2.0-or-later

#include "CustomControllerDialog.h"
#include "CustomControllerDialog_Internal.h"
#include "CustomControllerMappingUtils.h"
#include "CustomControllerPreviewDialog.h"
#include "PluginUiUtils.h"
#include "custom-controller-grid/CustomControllerLayoutGrid.h"
#include "custom-controller-grid/CustomControllerGridLayoutMath.h"

#include <QCoreApplication>
#include <QMessageBox>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QWidget>

#include <algorithm>
#include <cstdint>
#include <set>
#include <utility>
#include <vector>

void CustomControllerDialog::UpdateGridColors()
{
    if(!LayoutCellsCacheMatchesGrid())
    {
        RefreshLayoutGridVisuals();
    }
    else
    {
        const LayerCellIndex layer_index = BuildLayerCellIndex(led_mappings, current_layer);
        const std::set<std::pair<int, int>> selected_cells = SelectedGridCells();
        bool changed = false;

        auto update_cell = [&](int col, int row)
        {
            const int cache_index = row * layout_cells_cache_w_ + col;
            if(cache_index < 0 || cache_index >= layout_cells_cache_.size())
            {
                return;
            }

            std::vector<GridLEDMapping> cell_mappings;
            const LayerCellIndex::const_iterator cell_it = layer_index.find(GridCellKey(col, row));
            if(cell_it != layer_index.end())
            {
                cell_mappings.reserve(cell_it->second.size());
                for(size_t mapping_index : cell_it->second)
                {
                    cell_mappings.push_back(led_mappings[mapping_index]);
                }
            }

            CustomControllerGridCellVisual& visual = layout_cells_cache_[cache_index];
            const bool is_selected = selected_cells.count(std::make_pair(col, row)) > 0;
            const bool is_hole     = cell_mappings.empty() && IsMatrixHoleCell(col, row);
            const QColor base_color = ComputeCellBaseColor(cell_mappings, is_hole);

            const QColor previous_fill = visual.fill;
            const QColor previous_text = visual.text;
            ApplyCellFillAndText(visual, base_color, cell_mappings, is_selected);

            if(visual.fill != previous_fill || visual.text != previous_text)
            {
                changed = true;
            }
        };

        for(const std::pair<const uint64_t, std::vector<size_t>>& entry : layer_index)
        {
            const int col = static_cast<int>(entry.first >> 32);
            const int row = static_cast<int>(static_cast<uint32_t>(entry.first));
            update_cell(col, row);
        }

        for(const std::pair<int, int>& cell : selected_cells)
        {
            update_cell(cell.first, cell.second);
        }

        if(changed)
        {
            layout_grid->SetCells(layout_cells_cache_);
        }
    }

    if(preview_dialog && preview_dialog->isVisible())
    {
        preview_dialog->RefreshPreviewColors();
    }
}

void CustomControllerDialog::syncPreviewLayoutIfVisible()
{
    if(preview_dialog && preview_dialog->isVisible())
    {
        preview_dialog->RefreshPreviewFromEditor();
    }
}

void CustomControllerDialog::refresh_colors()
{
    if(shutting_down_ || !isVisible())
    {
        return;
    }

    if(layout_grid->InteractionInProgress())
    {
        return;
    }

    const int unresolved_before = CustomControllerMapping::UnresolvedCount(led_mappings);
    std::vector<RGBControllerInterface*> controllers = resource_manager->GetRGBControllers();
    CustomControllerMapping::RebindAll(led_mappings, controllers);
    const int unresolved_after = CustomControllerMapping::UnresolvedCount(led_mappings);
    if(unresolved_before != unresolved_after)
    {
        refreshDeviceList();
    }

    UpdateGridColors();
}

void CustomControllerDialog::showPreview3dClicked()
{
    if(led_mappings.empty())
    {
        QMessageBox::information(this, tr("Nothing to preview"), tr("Assign at least one LED to the grid first."));
        return;
    }

    if(!preview_dialog)
    {
        /* Not a child widget of the editor: Qt switches a window to GPU drawing by destroying
           and recreating it, and with the 3D view in the editor's widget family that rebuilt the
           (modal) editor off screen, locking OpenRGB. Owned at window level instead, so it still
           stays above the editor and isn't blocked by it. Deleted in the editor's destructor. */
        preview_dialog = new CustomControllerPreviewDialog(nullptr);
        PluginUiCenterOverParent(preview_dialog, this);
    }

    preview_dialog->UpdatePreview(
        this,
        GetControllerName().trimmed().toStdString(),
        GetGridWidth(),
        GetGridHeight(),
        GetGridDepth(),
        GetSpacingX(),
        GetSpacingY(),
        GetSpacingZ(),
        layout_grid_scale_mm,
        GetLEDMappings());

    preview_dialog->show();
    preview_dialog->raise();
    preview_dialog->activateWindow();
}

static bool InformGridEmpty(QWidget* parent, const std::vector<GridLEDMapping>& mappings, const QString& text)
{
    if(!mappings.empty())
    {
        return false;
    }
    QMessageBox::information(parent, QCoreApplication::translate("CustomControllerDialog", "Grid empty"), text);
    return true;
}

/* The cells and the column / row sizes have been turned or flipped: show it as one undo step. */
void CustomControllerDialog::FinishGridTransform()
{
    {
        const QSignalBlocker width_block(width_spin);
        const QSignalBlocker height_block(height_spin);
        width_spin->setValue(static_cast<int>(column_widths_mm_.size()));
        height_spin->setValue(static_cast<int>(row_heights_mm_.size()));
    }
    UpdateGridDisplay();
    CommitHistoryBaseline();
}

void CustomControllerDialog::rotateGrid90()
{
    if(InformGridEmpty(this, led_mappings, tr("No LEDs to rotate.")))
    {
        return;
    }

    RecordUndoPoint();
    EnsureDialogGridSizeArrays();
    const int width = width_spin->value();
    MoveAllCells([width](int& x, int& y) {
        const int old_x = x;
        x = y;
        y = width - 1 - old_x;
    });
    column_widths_mm_.swap(row_heights_mm_);
    std::reverse(row_heights_mm_.begin(), row_heights_mm_.end());
    FinishGridTransform();
}

void CustomControllerDialog::rotateGrid180()
{
    if(InformGridEmpty(this, led_mappings, tr("No LEDs to rotate.")))
    {
        return;
    }

    RecordUndoPoint();
    EnsureDialogGridSizeArrays();
    const int width  = width_spin->value();
    const int height = height_spin->value();
    MoveAllCells([width, height](int& x, int& y) {
        x = width - 1 - x;
        y = height - 1 - y;
    });
    std::reverse(column_widths_mm_.begin(), column_widths_mm_.end());
    std::reverse(row_heights_mm_.begin(), row_heights_mm_.end());
    FinishGridTransform();
}

void CustomControllerDialog::rotateGrid270()
{
    if(InformGridEmpty(this, led_mappings, tr("No LEDs to rotate.")))
    {
        return;
    }

    RecordUndoPoint();
    EnsureDialogGridSizeArrays();
    const int height = height_spin->value();
    MoveAllCells([height](int& x, int& y) {
        const int old_x = x;
        x = height - 1 - y;
        y = old_x;
    });
    column_widths_mm_.swap(row_heights_mm_);
    std::reverse(column_widths_mm_.begin(), column_widths_mm_.end());
    FinishGridTransform();
}

void CustomControllerDialog::flipGridHorizontal()
{
    if(InformGridEmpty(this, led_mappings, tr("No LEDs to flip.")))
    {
        return;
    }

    RecordUndoPoint();
    EnsureDialogGridSizeArrays();
    const int width = width_spin->value();
    MoveAllCells([width](int& x, int&) { x = width - 1 - x; });
    std::reverse(column_widths_mm_.begin(), column_widths_mm_.end());
    FinishGridTransform();
}

void CustomControllerDialog::flipGridVertical()
{
    if(InformGridEmpty(this, led_mappings, tr("No LEDs to flip.")))
    {
        return;
    }

    RecordUndoPoint();
    EnsureDialogGridSizeArrays();
    const int height = height_spin->value();
    MoveAllCells([height](int&, int& y) { y = height - 1 - y; });
    std::reverse(row_heights_mm_.begin(), row_heights_mm_.end());
    FinishGridTransform();
}
