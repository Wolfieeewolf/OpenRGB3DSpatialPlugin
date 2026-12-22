// SPDX-License-Identifier: GPL-2.0-or-later

#include "TriggersPanel.h"

#include "TriggerBinding.h"
#include "ActionLibrary.h"
#include "OpenRGB3DSpatialTab.h"
#include "PluginSettingsPaths.h"
#include "PluginUiUtils.h"
#include "ui_TriggersPanel.h"

#include <algorithm>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QTimer>

TriggersPanel::TriggersPanel(QWidget* parent)
    : QGroupBox(parent)
    , ui(new Ui::TriggersPanel)
{
    ui->setupUi(this);
    timer_ = new QTimer(this);
    timer_->setTimerType(Qt::PreciseTimer);
    timer_->setInterval(Action::kPlaybackTickMs);
    connect(timer_, &QTimer::timeout, this, &TriggersPanel::onTick);
}

TriggersPanel::~TriggersPanel()
{
    stopAll();
    registry_.StopAll();
    delete ui;
}

void TriggersPanel::bindTab(OpenRGB3DSpatialTab* tab)
{
    if(!tab || bound_)
    {
        return;
    }
    tab_ = tab;
    bound_ = true;

    PluginUiApplyMutedSecondaryLabel(ui->helpLabel->label());
    PluginUiApplyMutedSecondaryLabel(ui->statusLabel);

    registry_.BuildForPlatform();
    registry_.SetListener([this](const std::string& source,
                                 const std::string& event,
                                 bool active,
                                 Trigger::EventEdge edge) {
        const bool was_playing = runtime_.IsPlaying();
        runtime_.OnEvent(source, event, active, edge);
        const QString error = QString::fromStdString(runtime_.lastError());
        if(runtime_.IsPlaying())
        {
            runtime_.Tick(0);
        }
        if(runtime_.IsPlaying())
        {
            if(!timer_->isActive())
            {
                last_tick_ms_ = 0;
                timer_->start();
            }
        }
        else
        {
            timer_->stop();
            if(was_playing)
            {
                clearPreviewIfIdle();
            }
        }
        if(!error.isEmpty())
        {
            setStatus(error);
        }
        else
        {
            setStatus(runtime_.IsPlaying()
                          ? tr("Playing bound actions\u2026")
                          : tr("Idle"));
        }
    });
    runtime_.SetEffectsDir(triggerEffectsDir());
    runtime_.SetApplyCallbacks(
        [this]() {
            if(tab_)
            {
                tab_->PrepareActionPreview();
            }
        },
        [this](const Action::Pack& pack, int local_ms, bool force_hw) {
            if(tab_)
            {
                tab_->ApplyActionPreviewFrame(pack, local_ms, force_hw);
            }
        });

    reloadDocument();
    /* Defer native registration — winId() during tab construction hangs the host UI. */
    QTimer::singleShot(0, this, [this]() {
        if(bound_)
        {
            registry_.StartAll();
        }
    });

    connect(ui->addButton, &QPushButton::clicked, this, &TriggersPanel::onAdd);
    connect(ui->editButton, &QPushButton::clicked, this, &TriggersPanel::onEdit);
    connect(ui->deleteButton, &QPushButton::clicked, this, &TriggersPanel::onDelete);
    connect(ui->fireButton, &QPushButton::clicked, this, &TriggersPanel::onFire);
    connect(ui->stopButton, &QPushButton::clicked, this, &TriggersPanel::onStop);
    connect(ui->holdButton, &QPushButton::toggled, this, &TriggersPanel::onHoldToggled);
    connect(ui->bindingsList, &QListWidget::currentRowChanged, this, &TriggersPanel::onSelectionChanged);
    connect(ui->bindingsList, &QListWidget::itemChanged, this, &TriggersPanel::onItemChanged);
    connect(ui->bindingsList, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem*) {
        onEdit();
    });

    PluginUiWireListDestructiveDelete(
        ui->bindingsList,
        ui->deleteButton,
        tr("Delete trigger"),
        tr("Delete selected trigger binding"),
        tr("Delete the selected trigger binding."));
}

filesystem::path TriggersPanel::bindingsPath() const
{
    if(!tab_ || !tab_->resource_manager)
    {
        return {};
    }
    return PluginSettingsPaths::TriggersFile(tab_->resource_manager);
}

filesystem::path TriggersPanel::triggerEffectsDir() const
{
    if(!tab_ || !tab_->resource_manager)
    {
        return {};
    }
    return PluginSettingsPaths::TriggerEffectsDir(tab_->resource_manager);
}

filesystem::path TriggersPanel::triggersDir() const
{
    if(!tab_ || !tab_->resource_manager)
    {
        return {};
    }
    return PluginSettingsPaths::TriggersDir(tab_->resource_manager);
}

bool TriggersPanel::catalogEnabled(const std::string& id) const
{
    for(const std::string& have : user_.catalog_enabled)
    {
        if(have == id)
        {
            return true;
        }
    }
    return false;
}

bool TriggersPanel::isCatalogItem(const QListWidgetItem* item) const
{
    return item && item->data(Qt::UserRole + 1).toString() == QStringLiteral("catalog");
}

void TriggersPanel::syncRuntime()
{
    Trigger::Document play = user_;
    for(Trigger::Binding b : catalog_)
    {
        bool owned = false;
        for(const Trigger::Binding& user_binding : user_.bindings)
        {
            if(user_binding.id == b.id)
            {
                owned = true;
                break;
            }
        }
        if(owned || !catalogEnabled(b.id))
        {
            continue;
        }
        b.enabled = true;
        play.bindings.push_back(std::move(b));
    }
    runtime_.SetDocument(std::move(play));
}

void TriggersPanel::reloadDocument()
{
    Trigger::Document doc;
    std::string err;
    if(!Trigger::LoadOrEmpty(bindingsPath(), &doc, &err))
    {
        setStatus(tr("Load failed: %1").arg(QString::fromStdString(err)));
        return;
    }
    user_ = std::move(doc);
    std::vector<std::string> warnings;
    Trigger::LoadCatalog(triggersDir(), &catalog_, &warnings);
    syncRuntime();
    populateList();
    if(!warnings.empty())
    {
        setStatus(QString::fromStdString(warnings.front()));
        return;
    }
    setStatus(tr("Idle"));
}

void TriggersPanel::saveDocument()
{
    std::string err;
    if(!Trigger::SaveToFile(bindingsPath(), user_, &err))
    {
        setStatus(tr("Save failed: %1").arg(QString::fromStdString(err)));
        return;
    }
    if(!runtime_.IsPlaying())
    {
        setStatus(tr("Bindings saved"));
    }
}

void TriggersPanel::populateList()
{
    const QString selected = ui->bindingsList->currentItem()
                                 ? ui->bindingsList->currentItem()->data(Qt::UserRole).toString()
                                 : QString();

    std::vector<Action::ActionListEntry> packs = Action::ListActions(triggerEffectsDir());

    ui->bindingsList->blockSignals(true);
    ui->bindingsList->clear();
    int restore_row = -1;
    auto add_row = [&](const Trigger::Binding& b, bool catalog) {
        Trigger::EventSource* src = registry_.Find(b.source);
        if(!src)
        {
            return;
        }
        if(catalog)
        {
            for(const Trigger::Binding& user_binding : user_.bindings)
            {
                if(user_binding.id == b.id)
                {
                    return;
                }
            }
        }
        QString pack_label;
        for(const Action::ActionListEntry& p : packs)
        {
            if(p.id == b.pack_id)
            {
                pack_label = QString::fromStdString(p.name);
                break;
            }
        }
        if(pack_label.isEmpty())
        {
            pack_label = tr("Missing: %1").arg(QString::fromStdString(b.pack_id));
        }
        QString event_label = QString::fromStdString(b.event);
        for(const Trigger::EventInfo& ev : src->ListEvents())
        {
            if(ev.id == b.event)
            {
                event_label = QString::fromStdString(ev.display_name);
                break;
            }
        }
        QString label = QStringLiteral("%1  \u2192  %2 / %3")
                            .arg(pack_label, QString::fromUtf8(src->displayName()), event_label);
        if(catalog)
        {
            label += QStringLiteral("  (catalog)");
        }
        QListWidgetItem* item = new QListWidgetItem(label, ui->bindingsList);
        item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
        const bool on = catalog ? catalogEnabled(b.id) : b.enabled;
        item->setCheckState(on ? Qt::Checked : Qt::Unchecked);
        item->setData(Qt::UserRole, QString::fromStdString(b.id));
        item->setData(Qt::UserRole + 1, catalog ? QStringLiteral("catalog") : QStringLiteral("user"));
        if(item->data(Qt::UserRole).toString() == selected)
        {
            restore_row = ui->bindingsList->row(item);
        }
    };
    for(const Trigger::Binding& b : user_.bindings)
    {
        add_row(b, false);
    }
    for(const Trigger::Binding& b : catalog_)
    {
        add_row(b, true);
    }
    ui->bindingsList->blockSignals(false);
    if(restore_row >= 0)
    {
        ui->bindingsList->setCurrentRow(restore_row);
    }
    onSelectionChanged();
}

void TriggersPanel::setStatus(const QString& text)
{
    ui->statusLabel->setText(text);
}

void TriggersPanel::onSelectionChanged()
{
    const bool ok = ui->bindingsList->currentRow() >= 0 && !isCatalogItem(ui->bindingsList->currentItem());
    ui->editButton->setEnabled(ok);
    ui->deleteButton->setEnabled(ok);
}

void TriggersPanel::onItemChanged(QListWidgetItem* item)
{
    if(!item)
    {
        return;
    }
    const std::string id = item->data(Qt::UserRole).toString().toStdString();
    const bool on = item->checkState() == Qt::Checked;
    if(isCatalogItem(item))
    {
        std::vector<std::string>& ids = user_.catalog_enabled;
        ids.erase(std::remove(ids.begin(), ids.end(), id), ids.end());
        if(on)
        {
            ids.push_back(id);
        }
    }
    else
    {
        for(Trigger::Binding& b : user_.bindings)
        {
            if(b.id == id)
            {
                b.enabled = on;
                break;
            }
        }
    }
    if(!on)
    {
        const bool was_playing = runtime_.IsPlaying();
        runtime_.StopBinding(id);
        if(!runtime_.IsPlaying())
        {
            timer_->stop();
            if(was_playing)
            {
                clearPreviewIfIdle();
            }
            setStatus(tr("Idle"));
        }
    }
    syncRuntime();
    saveDocument();
}

void TriggersPanel::openBindingEditor(const std::string& binding_id)
{
    if(!tab_)
    {
        return;
    }

    const Trigger::Binding* existing = nullptr;
    for(const Trigger::Binding& b : user_.bindings)
    {
        if(!binding_id.empty() && b.id == binding_id)
        {
            existing = &b;
        }
    }
    if(!binding_id.empty() && !existing)
    {
        return;
    }

    QDialog* dlg = new QDialog(this);
    dlg->setWindowTitle(existing ? tr("Edit binding") : tr("Add binding"));
    QFormLayout* form = new QFormLayout(dlg);

    QComboBox* source_combo = new QComboBox(dlg);
    QComboBox* event_combo = new QComboBox(dlg);
    QComboBox* pack_combo = new QComboBox(dlg);

    for(const std::unique_ptr<Trigger::EventSource>& src : registry_.sources())
    {
        if(src)
        {
            source_combo->addItem(QString::fromUtf8(src->displayName()), QString::fromUtf8(src->id()));
        }
    }

    auto refill_events = [this, source_combo, event_combo]() {
        event_combo->clear();
        Trigger::EventSource* src = registry_.Find(source_combo->currentData().toString().toStdString());
        if(!src)
        {
            return;
        }
        for(const Trigger::EventInfo& ev : src->ListEvents())
        {
            QString label = QString::fromStdString(ev.display_name);
            if(ev.edge == Trigger::EventEdge::Pulse)
            {
                label += QStringLiteral(" (pulse)");
            }
            event_combo->addItem(label, QString::fromStdString(ev.id));
        }
    };
    connect(source_combo, QOverload<int>::of(&QComboBox::currentIndexChanged), dlg, [refill_events](int) {
        refill_events();
    });
    refill_events();

    for(const Action::ActionListEntry& p : Action::ListActions(triggerEffectsDir()))
    {
        pack_combo->addItem(QString::fromStdString(p.name), QString::fromStdString(p.id));
    }

    if(pack_combo->count() == 0)
    {
        delete dlg;
        QMessageBox::information(this, tr("No packs"),
                                 tr("Create a trigger action first (Object Creator → Actions)."));
        return;
    }

    if(existing)
    {
        const int si = source_combo->findData(QString::fromStdString(existing->source));
        if(si >= 0)
        {
            source_combo->setCurrentIndex(si);
        }
        refill_events();
        const int ei = event_combo->findData(QString::fromStdString(existing->event));
        if(ei >= 0)
        {
            event_combo->setCurrentIndex(ei);
        }
        const QString pack = QString::fromStdString(existing->pack_id);
        if(!pack.isEmpty() && pack_combo->findData(pack) < 0)
        {
            pack_combo->addItem(tr("Missing: %1").arg(pack), pack);
        }
        const int pi = pack_combo->findData(pack);
        if(pi >= 0)
        {
            pack_combo->setCurrentIndex(pi);
        }
    }

    form->addRow(tr("Source"), source_combo);
    form->addRow(tr("Event"), event_combo);
    form->addRow(tr("Trigger action"), pack_combo);

    QDialogButtonBox* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, dlg);
    form->addRow(buttons);
    connect(buttons, &QDialogButtonBox::accepted, dlg, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, dlg, &QDialog::reject);

    tab_->OpenObjectEditor(dlg, {}, [this, binding_id, source_combo, event_combo, pack_combo](QDialog*) {
        const std::string source = source_combo->currentData().toString().toStdString();
        const std::string event = event_combo->currentData().toString().toStdString();
        const std::string pack_id = pack_combo->currentData().toString().toStdString();
        if(source.empty() || event.empty() || pack_id.empty())
        {
            return;
        }
        if(binding_id.empty())
        {
            Trigger::Binding b;
            b.source = source;
            b.event = event;
            b.pack_id = pack_id;
            b.id = Trigger::MakeBindingId();
            b.enabled = true;
            user_.bindings.push_back(std::move(b));
        }
        else
        {
            /* The binding may have been deleted while the form was open. */
            Trigger::Binding* binding = nullptr;
            for(Trigger::Binding& b : user_.bindings)
            {
                if(b.id == binding_id)
                {
                    binding = &b;
                }
            }
            if(!binding)
            {
                return;
            }
            binding->source = source;
            binding->event = event;
            binding->pack_id = pack_id;
            const bool was_playing = runtime_.IsPlaying();
            runtime_.StopBinding(binding_id);
            if(!runtime_.IsPlaying())
            {
                timer_->stop();
                if(was_playing)
                {
                    clearPreviewIfIdle();
                }
            }
        }
        syncRuntime();
        saveDocument();
        populateList();
    });
}

void TriggersPanel::onAdd()
{
    if(!tab_ || !tab_->resource_manager)
    {
        QMessageBox::warning(this, tr("Triggers"),
                             tr("Plugin data path is not available."));
        return;
    }
    openBindingEditor(std::string());
}

void TriggersPanel::onEdit()
{
    QListWidgetItem* item = ui->bindingsList->currentItem();
    if(!item || isCatalogItem(item))
    {
        return;
    }
    openBindingEditor(item->data(Qt::UserRole).toString().toStdString());
}

void TriggersPanel::onDelete()
{
    QListWidgetItem* item = ui->bindingsList->currentItem();
    if(!item)
    {
        return;
    }
    if(isCatalogItem(item))
    {
        return;
    }
    const std::string id = item->data(Qt::UserRole).toString().toStdString();
    if(QMessageBox::question(this, tr("Delete binding"), tr("Delete this Trigger?"))
       != QMessageBox::Yes)
    {
        return;
    }
    const bool was_playing = runtime_.IsPlaying();
    runtime_.StopBinding(id);
    if(!runtime_.IsPlaying())
    {
        timer_->stop();
        if(was_playing)
        {
            clearPreviewIfIdle();
        }
    }
    std::vector<Trigger::Binding>& bindings = user_.bindings;
    bindings.erase(std::remove_if(bindings.begin(), bindings.end(),
                                  [&](const Trigger::Binding& b) { return b.id == id; }),
                   bindings.end());
    syncRuntime();
    saveDocument();
    populateList();
}

void TriggersPanel::onFire()
{
    if(registry_.manual())
    {
        registry_.manual()->Fire();
    }
}

void TriggersPanel::onStop()
{
    const bool was_playing = runtime_.IsPlaying();
    if(registry_.manual())
    {
        registry_.manual()->StopFire();
        registry_.manual()->EndHold();
    }
    ui->holdButton->blockSignals(true);
    ui->holdButton->setChecked(false);
    ui->holdButton->blockSignals(false);
    if(!runtime_.IsPlaying())
    {
        timer_->stop();
        if(was_playing)
        {
            clearPreviewIfIdle();
        }
        setStatus(tr("Idle"));
    }
}

void TriggersPanel::onHoldToggled(bool checked)
{
    if(!registry_.manual())
    {
        return;
    }
    if(checked)
    {
        registry_.manual()->BeginHold();
    }
    else
    {
        registry_.manual()->EndHold();
    }
}

void TriggersPanel::onTick()
{
    if(!runtime_.Tick(Action::MeasureTickMs(&last_tick_ms_)))
    {
        timer_->stop();
        clearPreviewIfIdle();
        setStatus(tr("Idle"));
    }
}

void TriggersPanel::clearPreviewIfIdle()
{
    if(tab_ && !runtime_.IsPlaying())
    {
        tab_->ClearActionPreview(true);
    }
}

void TriggersPanel::releaseTab()
{
    stopAll();
    registry_.StopAll();
    tab_ = nullptr;
}

void TriggersPanel::stopAll()
{
    onStop();
    runtime_.StopAll();
    clearPreviewIfIdle();
    if(timer_)
    {
        timer_->stop();
    }
    if(ui)
    {
        setStatus(tr("Idle"));
    }
}
