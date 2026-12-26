// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "TriggerRuntime.h"
#include "TriggerSourceRegistry.h"
#include <QGroupBox>
#include <cstdint>
#include <vector>

class QListWidgetItem;
class QTimer;

namespace Ui {
class TriggersPanel;
}

class OpenRGB3DSpatialTab;

class TriggersPanel : public QGroupBox
{
    Q_OBJECT

public:
    explicit TriggersPanel(QWidget* parent = nullptr);
    ~TriggersPanel() override;

    void bindTab(OpenRGB3DSpatialTab* tab);
    void stopAll();
    /** Stop, and never call the tab again: it is about to be destroyed, before its panels. */
    void releaseTab();

private slots:
    void onAdd();
    void onEdit();
    void onDelete();
    void onSelectionChanged();
    void onFire();
    void onStop();
    void onHoldToggled(bool checked);
    void onTick();
    void onItemChanged(QListWidgetItem* item);

private:
    void reloadDocument();
    void saveDocument();
    void populateList();
    void setStatus(const QString& text);
    void addBindingRow(const Trigger::Binding& b, const QString& pack_name, bool catalog);
    /** Starts or stops the clock and the preview to match what plays now. */
    void playsChanged();
    /** Add (empty id) or edit form for a binding, shown in the Object Creator edit tile. */
    void openBindingEditor(const std::string& binding_id);
    filesystem::path triggerEffectsDir() const;
    void syncRuntime();
    bool catalogEnabled(const std::string& id) const;

    Ui::TriggersPanel* ui = nullptr;
    OpenRGB3DSpatialTab* tab_ = nullptr;
    QTimer* timer_ = nullptr;
    std::int64_t last_tick_ms_ = 0;
    Trigger::TriggerSourceRegistry registry_;
    Trigger::TriggerRuntime runtime_;
    Trigger::Document user_;
    /** Shipped triggers (triggers/), off until ticked. */
    std::vector<Trigger::Binding> catalog_;
};
