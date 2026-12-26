// SPDX-License-Identifier: GPL-2.0-or-later

#include "TriggersPanel.h"

#include "TriggerBinding.h"
#include "ActionLibrary.h"
#include "OpenRGB3DSpatialTab.h"
#include "PluginSettingsPaths.h"
#include "PluginUiUtils.h"
#include "ui_TriggersPanel.h"

#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QSignalBlocker>
#include <QTimer>

#include <algorithm>
#include <unordered_map>

/** Rows of a shipped trigger file: they can be ticked, not edited. */
static constexpr int kCatalogRole = Qt::UserRole + 1;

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
    releaseTab();
    delete ui;
}

static Trigger::Binding* FindBinding(std::vector<Trigger::Binding>& bindings, const std::string& id)
{
    for(Trigger::Binding& b : bindings)
    {
        if(b.id == id)
        {
            return &b;
        }
    }
    return nullptr;
}

static bool IsCatalogItem(const QListWidgetItem* item)
{
    return item->data(kCatalogRole).toBool();
}

static std::string BindingId(const QListWidgetItem* item)
{
    return item->data(Qt::UserRole).toString().toStdString();
}

void TriggersPanel::bindTab(OpenRGB3DSpatialTab* tab)
{
    tab_ = tab;
    PluginUiApplyMutedSecondaryLabel(ui->helpLabel->label());
    PluginUiApplyMutedSecondaryLabel(ui->statusLabel);

    registry_.BuildForPlatform();
    registry_.SetListener([this](const std::string& source, const std::string& event, bool active, Trigger::EventEdge edge) {
        runtime_.OnEvent(source, event, active, edge);
        playsChanged();
        if(runtime_.IsPlaying() && !runtime_.plays().Tick(0))
        {
            playsChanged();
        }
        if(!runtime_.lastError().empty())
        {
            setStatus(QString::fromStdString(runtime_.lastError()));
        }
    });
    runtime_.SetEffectsDir(triggerEffectsDir());
    runtime_.plays().SetCallbacks([this]() { tab_->PrepareActionPreview(); },
                                  [this](const Action::Pack& pack, int local_ms) {
                                      tab_->ApplyActionPreviewFrame(pack, local_ms);
                                  });

    reloadDocument();
    /* Defer native registration — winId() during tab construction hangs the host UI. */
    QTimer::singleShot(0, this, [this]() {
        if(tab_)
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
    connect(ui->bindingsList, &QListWidget::itemDoubleClicked, this, &TriggersPanel::onEdit);

    PluginUiWireListDestructiveDelete(
        ui->bindingsList,
        ui->deleteButton,
        tr("Delete trigger"),
        tr("Delete selected trigger"),
        tr("Delete the selected trigger."));
}

filesystem::path TriggersPanel::triggerEffectsDir() const
{
    return PluginSettingsPaths::TriggerEffectsDir(tab_->resource_manager);
}

bool TriggersPanel::catalogEnabled(const std::string& id) const
{
    return std::find(user_.catalog_enabled.begin(), user_.catalog_enabled.end(), id) != user_.catalog_enabled.end();
}

void TriggersPanel::syncRuntime()
{
    Trigger::Document play = user_;
    for(const Trigger::Binding& b : catalog_)
    {
        if(catalogEnabled(b.id))
        {
            play.bindings.push_back(b);
            play.bindings.back().enabled = true;
        }
    }
    runtime_.SetDocument(std::move(play));
}

void TriggersPanel::reloadDocument()
{
    Trigger::Document doc;
    std::string err;
    if(!Trigger::LoadOrEmpty(PluginSettingsPaths::TriggersFile(tab_->resource_manager), &doc, &err))
    {
        setStatus(tr("Load failed: %1").arg(QString::fromStdString(err)));
        return;
    }
    user_ = std::move(doc);
    std::vector<std::string> warnings;
    Trigger::LoadCatalog(PluginSettingsPaths::TriggersDir(tab_->resource_manager), &catalog_, &warnings);
    /* The user's own binding with the same id wins. */
    catalog_.erase(std::remove_if(catalog_.begin(), catalog_.end(),
                                  [this](const Trigger::Binding& b) { return FindBinding(user_.bindings, b.id); }),
                   catalog_.end());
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
    if(!Trigger::SaveToFile(PluginSettingsPaths::TriggersFile(tab_->resource_manager), user_, &err))
    {
        setStatus(tr("Save failed: %1").arg(QString::fromStdString(err)));
        return;
    }
    if(!runtime_.IsPlaying())
    {
        setStatus(tr("Triggers saved"));
    }
}

void TriggersPanel::addBindingRow(const Trigger::Binding& b, const QString& pack_name, bool catalog)
{
    const Trigger::EventSource* source = registry_.Find(b.source);
    if(!source)
    {
        return; /* not on this system */
    }
    QString event_label = QString::fromStdString(b.event);
    for(const Trigger::EventInfo& ev : source->ListEvents())
    {
        if(ev.id == b.event)
        {
            event_label = QString::fromStdString(ev.display_name);
        }
    }
    QString label = QStringLiteral("%1  \u2192  %2 / %3")
                        .arg(pack_name.isEmpty() ? tr("Missing: %1").arg(QString::fromStdString(b.pack_id)) : pack_name,
                             QString::fromUtf8(source->displayName()), event_label);
    if(catalog)
    {
        label += tr("  (catalog)");
    }
    QListWidgetItem* item = new QListWidgetItem(label, ui->bindingsList);
    item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
    item->setCheckState((catalog ? catalogEnabled(b.id) : b.enabled) ? Qt::Checked : Qt::Unchecked);
    item->setData(Qt::UserRole, QString::fromStdString(b.id));
    item->setData(kCatalogRole, catalog);
}

void TriggersPanel::populateList()
{
    const QListWidgetItem* current = ui->bindingsList->currentItem();
    const std::string selected = current ? BindingId(current) : std::string();
    std::unordered_map<std::string, QString> pack_names;
    for(const Action::ActionListEntry& p : Action::ListActions(triggerEffectsDir()))
    {
        pack_names[p.id] = QString::fromStdString(p.name);
    }

    {
        const QSignalBlocker block(ui->bindingsList);
        ui->bindingsList->clear();
        for(const Trigger::Binding& b : user_.bindings)
        {
            addBindingRow(b, pack_names[b.pack_id], false);
        }
        for(const Trigger::Binding& b : catalog_)
        {
            addBindingRow(b, pack_names[b.pack_id], true);
        }
        for(int row = 0; row < ui->bindingsList->count(); ++row)
        {
            if(BindingId(ui->bindingsList->item(row)) == selected)
            {
                ui->bindingsList->setCurrentRow(row);
            }
        }
    }
    onSelectionChanged();
}

void TriggersPanel::setStatus(const QString& text)
{
    ui->statusLabel->setText(text);
}

void TriggersPanel::onSelectionChanged()
{
    const QListWidgetItem* item = ui->bindingsList->currentItem();
    const bool own = item && !IsCatalogItem(item);
    ui->editButton->setEnabled(own);
    ui->deleteButton->setEnabled(own);
}

void TriggersPanel::onItemChanged(QListWidgetItem* item)
{
    const std::string id = BindingId(item);
    const bool on = item->checkState() == Qt::Checked;
    if(IsCatalogItem(item))
    {
        std::vector<std::string>& ids = user_.catalog_enabled;
        ids.erase(std::remove(ids.begin(), ids.end(), id), ids.end());
        if(on)
        {
            ids.push_back(id);
        }
    }
    else if(Trigger::Binding* binding = FindBinding(user_.bindings, id))
    {
        binding->enabled = on;
    }
    if(!on)
    {
        runtime_.StopBinding(id);
        playsChanged();
    }
    syncRuntime();
    saveDocument();
}

void TriggersPanel::openBindingEditor(const std::string& binding_id)
{
    const Trigger::Binding* existing = FindBinding(user_.bindings, binding_id); /* none: a new one */
    const std::vector<Action::ActionListEntry> packs = Action::ListActions(triggerEffectsDir());
    if(packs.empty() && !existing)
    {
        QMessageBox::information(this, tr("No actions"),
                                 tr("Create a trigger action first (Object Creator \u2192 Actions)."));
        return;
    }

    QDialog* dlg = new QDialog(this);
    dlg->setWindowTitle(existing ? tr("Edit trigger") : tr("New trigger"));
    QComboBox* source_combo = new QComboBox(dlg);
    QComboBox* event_combo = new QComboBox(dlg);
    QComboBox* pack_combo = new QComboBox(dlg);
    for(const std::unique_ptr<Trigger::EventSource>& source : registry_.sources())
    {
        source_combo->addItem(QString::fromUtf8(source->displayName()), QString::fromUtf8(source->id()));
    }
    for(const Action::ActionListEntry& p : packs)
    {
        pack_combo->addItem(QString::fromStdString(p.name), QString::fromStdString(p.id));
    }

    auto fill_events = [this, source_combo, event_combo]() {
        event_combo->clear();
        for(const Trigger::EventInfo& ev : registry_.Find(source_combo->currentData().toString().toStdString())->ListEvents())
        {
            const QString name = QString::fromStdString(ev.display_name);
            event_combo->addItem(ev.edge == Trigger::EventEdge::Pulse ? tr("%1 (pulse)").arg(name) : name,
                                 QString::fromStdString(ev.id));
        }
    };
    if(existing)
    {
        source_combo->setCurrentIndex(source_combo->findData(QString::fromStdString(existing->source)));
    }
    fill_events();
    connect(source_combo, &QComboBox::currentIndexChanged, dlg, fill_events);
    if(existing)
    {
        const QString pack = QString::fromStdString(existing->pack_id);
        if(pack_combo->findData(pack) < 0)
        {
            pack_combo->addItem(tr("Missing: %1").arg(pack), pack);
        }
        event_combo->setCurrentIndex(event_combo->findData(QString::fromStdString(existing->event)));
        pack_combo->setCurrentIndex(pack_combo->findData(pack));
    }

    QFormLayout* form = new QFormLayout(dlg);
    form->addRow(tr("Source"), source_combo);
    form->addRow(tr("Event"), event_combo);
    form->addRow(tr("Trigger action"), pack_combo);
    QDialogButtonBox* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, dlg);
    form->addRow(buttons);
    connect(buttons, &QDialogButtonBox::accepted, dlg, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, dlg, &QDialog::reject);

    tab_->OpenObjectEditor(dlg, {}, [this, binding_id, source_combo, event_combo, pack_combo](QDialog*) {
        Trigger::Binding* binding = FindBinding(user_.bindings, binding_id);
        if(event_combo->currentIndex() < 0 || (!binding && !binding_id.empty()))
        {
            return; /* no event picked, or deleted while the form was open */
        }
        if(!binding)
        {
            user_.bindings.push_back(Trigger::Binding());
            binding = &user_.bindings.back();
            binding->id = Trigger::MakeBindingId();
            binding->enabled = true;
        }
        binding->source = source_combo->currentData().toString().toStdString();
        binding->event = event_combo->currentData().toString().toStdString();
        binding->pack_id = pack_combo->currentData().toString().toStdString();
        runtime_.StopBinding(binding->id);
        playsChanged();
        syncRuntime();
        saveDocument();
        populateList();
    });
}

void TriggersPanel::onAdd()
{
    openBindingEditor(std::string());
}

void TriggersPanel::onEdit()
{
    const QListWidgetItem* item = ui->bindingsList->currentItem();
    if(item && !IsCatalogItem(item))
    {
        openBindingEditor(BindingId(item));
    }
}

void TriggersPanel::onDelete()
{
    const QListWidgetItem* item = ui->bindingsList->currentItem();
    if(!item || IsCatalogItem(item))
    {
        return;
    }
    const std::string id = BindingId(item);
    if(QMessageBox::question(this, tr("Delete trigger"), tr("Delete this trigger?")) != QMessageBox::Yes)
    {
        return;
    }
    runtime_.StopBinding(id);
    playsChanged();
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
    registry_.manual()->Fire();
}

void TriggersPanel::onStop()
{
    registry_.manual()->StopFire();
    ui->holdButton->setChecked(false);
}

void TriggersPanel::onHoldToggled(bool checked)
{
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
    if(!runtime_.plays().Tick(Action::MeasureTickMs(&last_tick_ms_)))
    {
        playsChanged();
    }
}

void TriggersPanel::playsChanged()
{
    const bool playing = runtime_.IsPlaying();
    if(playing && !timer_->isActive())
    {
        last_tick_ms_ = 0;
        timer_->start();
    }
    else if(!playing && timer_->isActive())
    {
        timer_->stop();
        tab_->ClearActionPreview();
    }
    setStatus(playing ? tr("Playing bound actions\u2026") : tr("Idle"));
}

void TriggersPanel::releaseTab()
{
    if(tab_)
    {
        registry_.StopAll();
        stopAll();
        tab_ = nullptr;
    }
}

void TriggersPanel::stopAll()
{
    onStop();
    runtime_.plays().StopAll();
    playsChanged();
}
