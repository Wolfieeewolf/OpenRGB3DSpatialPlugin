// SPDX-License-Identifier: GPL-2.0-or-later

#include "ActionsPanel.h"
#include "ActionEditorDialog.h"
#include "ActionLibrary.h"
#include "OpenRGB3DSpatialTab.h"
#include "PluginSettingsPaths.h"
#include "PluginUiUtils.h"
#include "ui_ActionsPanel.h"

#include <QComboBox>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QSignalBlocker>
#include <QTimer>

#include <algorithm>
#include <set>
#include <system_error>

static bool IsActionFilename(const QString& name)
{
    return name.endsWith(QString::fromUtf8(Action::kFileSuffix), Qt::CaseInsensitive);
}

/** Sentinel for "show every category". */
static constexpr const char* kCategoryAll = "__all__";

static QString LoopModeLabel(const QString& loop)
{
    if(loop == QLatin1String("while_active"))
    {
        return QObject::tr("while active");
    }
    if(loop == QLatin1String("forever"))
    {
        return QObject::tr("forever");
    }
    if(loop == QLatin1String("once"))
    {
        return QObject::tr("once");
    }
    return loop;
}

ActionsPanel::ActionsPanel(QWidget* parent)
    : QGroupBox(parent)
    , ui(new Ui::ActionsPanel)
{
    ui->setupUi(this);
    timer_ = new QTimer(this);
    timer_->setTimerType(Qt::PreciseTimer);
    timer_->setInterval(Action::kPlaybackTickMs);
    connect(timer_, &QTimer::timeout, this, &ActionsPanel::onTick);
}

ActionsPanel::~ActionsPanel()
{
    stopPreview();
    if(editor_)
    {
        editor_->stopPreview();
        editor_->close();
    }
    delete ui;
}

void ActionsPanel::bindTab(OpenRGB3DSpatialTab* tab)
{
    tab_ = tab;

    PluginUiApplyMutedSecondaryLabel(ui->hintLabel);
    PluginUiApplyMutedSecondaryLabel(ui->statusLabel);

    connect(ui->refreshButton, &QPushButton::clicked, this, &ActionsPanel::onRefresh);
    connect(ui->categoryCombo, &QComboBox::currentIndexChanged,
            this, &ActionsPanel::onCategoryFilterChanged);
    connect(ui->previewButton, &QPushButton::clicked, this, &ActionsPanel::onPreview);
    connect(ui->stopButton, &QPushButton::clicked, this, &ActionsPanel::onStop);
    connect(ui->newButton, &QPushButton::clicked, this, &ActionsPanel::onNew);
    connect(ui->editButton, &QPushButton::clicked, this, &ActionsPanel::onEdit);
    connect(ui->deleteButton, &QPushButton::clicked, this, &ActionsPanel::onDelete);
    connect(ui->importButton, &QPushButton::clicked, this, &ActionsPanel::onImport);
    connect(ui->exportButton, &QPushButton::clicked, this, &ActionsPanel::onExport);
    connect(ui->packList, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem*) {
        onEdit();
    });
    connect(ui->packList, &QListWidget::currentRowChanged, this, [this](int) {
        onSelectionChanged();
    });

    PluginUiWireListDestructiveDelete(
        ui->packList,
        ui->deleteButton,
        tr("Delete action pack"),
        tr("Delete action pack"),
        tr("Remove the selected action pack from disk."));

    rebuildCategoryCombo();
    populateList();
    onSelectionChanged();
}

filesystem::path ActionsPanel::triggerEffectsDir() const
{
    return PluginSettingsPaths::TriggerEffectsDir(tab_->resource_manager);
}

QString ActionsPanel::pathFromItem(const QListWidgetItem* item) const
{
    return item ? item->data(Qt::UserRole).toString() : QString();
}

void ActionsPanel::selectPathInList(const QString& path)
{
    for(int i = 0; i < ui->packList->count(); ++i)
    {
        if(pathFromItem(ui->packList->item(i)) == path)
        {
            ui->packList->setCurrentRow(i);
            return;
        }
    }
}

QString ActionsPanel::selectedCategoryFilter() const
{
    return ui->categoryCombo->currentData().toString();
}

filesystem::path ActionsPanel::selectedEffectsSaveDir() const
{
    const QString filter = selectedCategoryFilter();
    return filter == QLatin1String(kCategoryAll) ? triggerEffectsDir() : triggerEffectsDir() / FilePaths::FromQString(filter);
}

void ActionsPanel::rebuildCategoryCombo()
{
    const QString previous = selectedCategoryFilter();
    QSignalBlocker blocker(ui->categoryCombo);
    ui->categoryCombo->clear();
    ui->categoryCombo->addItem(tr("All"), QString::fromUtf8(kCategoryAll));
    ui->categoryCombo->addItem(tr("(root)"), QString());

    std::set<std::string> cats;
    for(const Action::ActionListEntry& e : Action::ListActions(triggerEffectsDir()))
    {
        if(!e.category.empty())
        {
            cats.insert(e.category);
        }
    }
    for(const std::string& cat : cats)
    {
        ui->categoryCombo->addItem(QString::fromStdString(cat), QString::fromStdString(cat));
    }

    ui->categoryCombo->setCurrentIndex(std::max(0, ui->categoryCombo->findData(previous)));
}

void ActionsPanel::populateList()
{
    ui->packList->clear();
    const QString filter = selectedCategoryFilter();
    int shown = 0;
    for(const Action::ActionListEntry& entry : Action::ListActions(triggerEffectsDir()))
    {
        const QString cat = QString::fromStdString(entry.category);
        if(filter != QLatin1String(kCategoryAll) && cat != filter)
        {
            continue;
        }

        QString label = tr("%1 (%2 ms, %3)")
                            .arg(QString::fromStdString(entry.name))
                            .arg(entry.duration_ms)
                            .arg(LoopModeLabel(QString::fromStdString(entry.loop)));
        if(filter == QLatin1String(kCategoryAll) && !entry.category.empty())
        {
            label = tr("[%1] %2").arg(cat, label);
        }
        QListWidgetItem* item = new QListWidgetItem(label);
        item->setData(Qt::UserRole, FilePaths::ToQString(entry.path));
        ui->packList->addItem(item);
        ++shown;
    }

    if(shown == 0)
    {
        ui->statusLabel->setText(tr("No actions"));
    }
    else if(!player_.IsPlaying())
    {
        ui->statusLabel->setText(tr("%1 action(s) in triggers/effects/").arg(shown));
    }
}

void ActionsPanel::setPlayingUi(bool playing)
{
    ui->stopButton->setEnabled(playing);
    ui->refreshButton->setEnabled(!playing);
    ui->categoryCombo->setEnabled(!playing);
    ui->newButton->setEnabled(!playing);
    ui->importButton->setEnabled(!playing);
    onSelectionChanged();
}

void ActionsPanel::stopPreview(const QString& status)
{
    const bool was_playing = player_.IsPlaying();
    timer_->stop();
    player_.Stop();
    if(was_playing && tab_)
    {
        tab_->ClearActionPreview();
    }
    setPlayingUi(false);
    ui->statusLabel->setText(status.isEmpty() ? tr("Stopped") : status);
}

void ActionsPanel::releaseTab()
{
    stopPreview();
    if(editor_)
    {
        editor_->stopPreview();
    }
    tab_ = nullptr;
}

ActionEditorDialog* ActionsPanel::ensureEditor()
{
    if(!editor_)
    {
        editor_ = new ActionEditorDialog(tab_, tab_);
        connect(editor_, &ActionEditorDialog::packSaved, this, &ActionsPanel::onEditorSaved);
        connect(editor_, &ActionEditorDialog::previewStarted, this, &ActionsPanel::onEditorPreviewStarted);
    }
    return editor_;
}

void ActionsPanel::onRefresh()
{
    stopPreview();
    rebuildCategoryCombo();
    populateList();
}

void ActionsPanel::onCategoryFilterChanged()
{
    populateList();
}

void ActionsPanel::onExport()
{
    QListWidgetItem* item = ui->packList->currentItem();
    if(!item)
    {
        return;
    }

    const filesystem::path src = FilePaths::FromQString(pathFromItem(item));
    const QString default_name = FilePaths::ToQString(src.filename());
    const QString dest_q = QFileDialog::getSaveFileName(
        this,
        QStringLiteral("Export Actions"),
        FilePaths::ToQString(triggerEffectsDir() / src.filename()),
        QStringLiteral("Actions (*%1);;All Files (*)").arg(QString::fromUtf8(Action::kFileSuffix)));
    if(dest_q.isEmpty())
    {
        return;
    }

    QString dest_path = dest_q;
    if(!IsActionFilename(QFileInfo(dest_path).fileName()))
    {
        dest_path += QString::fromUtf8(Action::kFileSuffix);
    }

    const QString src_q = FilePaths::ToQString(src);
    if(QFileInfo(src_q).canonicalFilePath().compare(QFileInfo(dest_path).canonicalFilePath(), Qt::CaseInsensitive) == 0)
    {
        ui->statusLabel->setText(QStringLiteral("Already at %1").arg(default_name));
        return;
    }

    if(QFile::exists(dest_path))
    {
        QFile::remove(dest_path);
    }
    if(!QFile::copy(src_q, dest_path))
    {
        QMessageBox::warning(this, QStringLiteral("Actions"),
                             QStringLiteral("Failed to export:\n%1").arg(dest_path));
        return;
    }
    ui->statusLabel->setText(QStringLiteral("Exported %1").arg(QFileInfo(dest_path).fileName()));
}

void ActionsPanel::onImport()
{
    const filesystem::path dir = selectedEffectsSaveDir();
    std::error_code ec;
    filesystem::create_directories(dir, ec);

    const QStringList sources = QFileDialog::getOpenFileNames(
        this,
        QStringLiteral("Import Actions"),
        FilePaths::ToQString(dir),
        QStringLiteral("Actions (*%1);;All Files (*)").arg(QString::fromUtf8(Action::kFileSuffix)));
    if(sources.isEmpty())
    {
        return;
    }

    int copied = 0;
    int failed = 0;
    QString last_path;
    for(const QString& src_q : sources)
    {
        const QFileInfo src_info(src_q);
        if(!src_info.exists() || !src_info.isFile() || !IsActionFilename(src_info.fileName()))
        {
            ++failed;
            continue;
        }

        Action::Pack pack;
        std::string err;
        if(!Action::LoadFromFile(FilePaths::FromQString(src_q), &pack, &err))
        {
            ++failed;
            continue;
        }

        const filesystem::path dest = dir / FilePaths::FromQString(src_info.fileName());
        const QString dest_q = FilePaths::ToQString(dest);
        if(src_info.canonicalFilePath().compare(QFileInfo(dest_q).canonicalFilePath(), Qt::CaseInsensitive) == 0)
        {
            last_path = dest_q;
            ++copied;
            continue;
        }

        if(QFile::exists(dest_q))
        {
            const QMessageBox::StandardButton reply = QMessageBox::question(
                this,
                QStringLiteral("Replace pack?"),
                QStringLiteral("%1 is already in that folder.\n\nReplace it?").arg(src_info.fileName()),
                QMessageBox::Yes | QMessageBox::No,
                QMessageBox::No);
            if(reply != QMessageBox::Yes)
            {
                continue;
            }
            QFile::remove(dest_q);
        }

        if(!QFile::copy(src_q, dest_q))
        {
            ++failed;
            continue;
        }
        last_path = dest_q;
        ++copied;
    }

    rebuildCategoryCombo();
    populateList();
    if(!last_path.isEmpty())
    {
        selectPathInList(last_path);
    }
    ui->statusLabel->setText(QStringLiteral("Imported %1 pack(s).").arg(copied)
                              + (failed > 0 ? QStringLiteral(" %1 failed.").arg(failed) : QString()));

    if(copied == 1 && !last_path.isEmpty())
    {
        stopPreview();
        ensureEditor()->EditPack(FilePaths::FromQString(last_path));
    }
}

void ActionsPanel::onNew()
{
    stopPreview();
    const filesystem::path save_dir = selectedEffectsSaveDir();
    std::error_code ec;
    filesystem::create_directories(save_dir, ec);
    ensureEditor()->NewPack(save_dir);
}

void ActionsPanel::onEdit()
{
    const QListWidgetItem* item = ui->packList->currentItem();
    if(item)
    {
        stopPreview();
        ensureEditor()->EditPack(FilePaths::FromQString(pathFromItem(item)));
    }
}

void ActionsPanel::onEditorSaved(const QString& path)
{
    rebuildCategoryCombo();
    populateList();
    selectPathInList(path);
}

void ActionsPanel::onEditorPreviewStarted()
{
    stopPreview();
    tab_->PrepareActionPreview();
}

void ActionsPanel::onPreview()
{
    const QListWidgetItem* item = ui->packList->currentItem();
    if(!item)
    {
        return;
    }

    if(editor_)
    {
        editor_->stopPreview();
    }

    const filesystem::path path = FilePaths::FromQString(pathFromItem(item));
    Action::Pack pack;
    std::string err;
    if(!Action::LoadFromFile(path, &pack, &err))
    {
        QMessageBox::warning(this, tr("Actions"),
                             tr("Failed to load pack:\n%1").arg(QString::fromStdString(err)));
        return;
    }

    const std::vector<RGBControllerInterface*> controllers = tab_->resource_manager->GetRGBControllers();
    if(controllers.empty())
    {
        QMessageBox::warning(this, tr("Actions"),
                             tr("No OpenRGB controllers available."));
        return;
    }

    tab_->PrepareActionPreview();

    player_.SetPack(pack);
    player_.Play();
    wall_.restart();
    last_elapsed_ms_ = 0;
    setPlayingUi(true);
    timer_->start();
    ui->statusLabel->setText(
        tr("Playing \u201c%1\u201d\u2026").arg(QString::fromStdString(pack.name)));
}

void ActionsPanel::onStop()
{
    stopPreview();
}

void ActionsPanel::onSelectionChanged()
{
    const bool usable = !ui->stopButton->isEnabled() && ui->packList->currentRow() >= 0;
    for(QPushButton* button : {ui->previewButton, ui->editButton, ui->deleteButton, ui->exportButton})
    {
        button->setEnabled(usable);
    }
}

void ActionsPanel::onDelete()
{
    QListWidgetItem* item = ui->packList->currentItem();
    if(!item)
    {
        return;
    }
    const QString path_q = pathFromItem(item);
    const QString name = QFileInfo(path_q).fileName();
    if(QMessageBox::question(this, tr("Delete action pack"),
                             tr("Delete \"%1\" from disk?").arg(name))
       != QMessageBox::Yes)
    {
        return;
    }
    stopPreview();
    if(editor_)
    {
        editor_->stopPreview();
    }
    if(!QFile::remove(path_q))
    {
        QMessageBox::warning(this, tr("Delete action pack"),
                             tr("Failed to delete:\n%1").arg(path_q));
        return;
    }
    rebuildCategoryCombo();
    populateList();
    ui->statusLabel->setText(tr("Deleted %1").arg(name));
}

void ActionsPanel::onTick()
{
    if(!tab_ || !player_.IsPlaying())
    {
        stopPreview();
        return;
    }

    const int elapsed = (int)wall_.elapsed();
    const int dt = std::max(0, elapsed - last_elapsed_ms_);
    last_elapsed_ms_ = elapsed;

    if(!player_.Tick(dt, true))
    {
        stopPreview(tr("Finished"));
        return;
    }

    tab_->ApplyActionPreviewFrame(player_);

    const int local = player_.LocalMs();
    const int dur = std::max(1, player_.GetPack().duration_ms);
    ui->statusLabel->setText(tr("Playing %1 / %2 ms").arg(local).arg(dur));
}
