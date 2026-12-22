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
#include <QLabel>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QSignalBlocker>
#include <QTimer>

#include <algorithm>
#include <set>
#include <system_error>

static QString PathToQString(const filesystem::path& path)
{
#ifdef _WIN32
    return QString::fromStdWString(path.wstring());
#else
    return QString::fromStdString(path.string());
#endif
}

static filesystem::path QStringToPath(const QString& s)
{
#ifdef _WIN32
    return filesystem::path(s.toStdWString());
#else
    return filesystem::path(s.toStdString());
#endif
}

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
    if(!tab || bound_)
    {
        return;
    }
    tab_ = tab;
    bound_ = true;

    PluginUiApplyMutedSecondaryLabel(ui->hintLabel);
    PluginUiApplyMutedSecondaryLabel(ui->statusLabel);

    connect(ui->refreshButton, &QPushButton::clicked, this, &ActionsPanel::onRefresh);
    connect(ui->categoryCombo, QOverload<int>::of(&QComboBox::currentIndexChanged),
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
    if(!tab_ || !tab_->resource_manager)
    {
        return {};
    }
    return PluginSettingsPaths::TriggerEffectsDir(tab_->resource_manager);
}

QString ActionsPanel::pathFromItem(QListWidgetItem* item) const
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
    if(!ui || !ui->categoryCombo)
    {
        return QString::fromUtf8(kCategoryAll);
    }
    return ui->categoryCombo->currentData().toString();
}

filesystem::path ActionsPanel::selectedEffectsSaveDir() const
{
    const filesystem::path root = triggerEffectsDir();
    if(root.empty())
    {
        return {};
    }
    const QString filter = selectedCategoryFilter();
    if(filter.isEmpty() || filter == QLatin1String(kCategoryAll))
    {
        return root;
    }
    const filesystem::path cat = QStringToPath(filter);
    if(cat.empty() || cat.is_absolute() || PluginSettingsPaths::PathHasDotDot(cat)
       || !PluginSettingsPaths::IsSafePathLeaf(cat.generic_string()))
    {
        return {};
    }
    const filesystem::path dest = root / cat;
    if(!PluginSettingsPaths::PathStaysUnderRoot(root, dest))
    {
        return {};
    }
    return dest;
}

void ActionsPanel::rebuildCategoryCombo()
{
    if(!ui || !ui->categoryCombo)
    {
        return;
    }
    const QString previous = selectedCategoryFilter();
    QSignalBlocker blocker(ui->categoryCombo);
    ui->categoryCombo->clear();
    ui->categoryCombo->addItem(tr("All"), QString::fromUtf8(kCategoryAll));
    ui->categoryCombo->addItem(tr("(root)"), QString());

    const filesystem::path dir = triggerEffectsDir();
    std::set<std::string> cats;
    if(!dir.empty())
    {
        for(const Action::ActionListEntry& e : Action::ListActions(dir))
        {
            if(!e.category.empty())
            {
                cats.insert(e.category);
            }
        }
    }
    for(const std::string& cat : cats)
    {
        ui->categoryCombo->addItem(QString::fromStdString(cat), QString::fromStdString(cat));
    }

    int idx = ui->categoryCombo->findData(previous);
    if(idx < 0)
    {
        idx = 0;
    }
    ui->categoryCombo->setCurrentIndex(idx);
}

void ActionsPanel::populateList()
{
    ui->packList->clear();
    const filesystem::path dir = triggerEffectsDir();
    if(dir.empty())
    {
        ui->statusLabel->setText(tr("No plugin data path"));
        return;
    }

    const QString filter = selectedCategoryFilter();
    const std::vector<Action::ActionListEntry> packs = Action::ListActions(dir);
    int shown = 0;
    for(const Action::ActionListEntry& entry : packs)
    {
        const QString cat = QString::fromStdString(entry.category);
        if(filter != QLatin1String(kCategoryAll))
        {
            if(filter.isEmpty())
            {
                if(!entry.category.empty())
                {
                    continue;
                }
            }
            else if(cat != filter)
            {
                continue;
            }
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
        item->setData(Qt::UserRole, PathToQString(entry.path));
        item->setData(Qt::UserRole + 1, QString::fromStdString(entry.id));
        item->setData(Qt::UserRole + 2, cat);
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
    ui->previewButton->setEnabled(!playing);
    ui->stopButton->setEnabled(playing);
    ui->refreshButton->setEnabled(!playing);
    if(ui->categoryCombo)
    {
        ui->categoryCombo->setEnabled(!playing);
    }
    ui->newButton->setEnabled(!playing);
    ui->editButton->setEnabled(!playing);
    ui->deleteButton->setEnabled(!playing && ui->packList->currentRow() >= 0);
    ui->importButton->setEnabled(!playing);
    ui->exportButton->setEnabled(!playing);
}

void ActionsPanel::stopPreview(const QString& status)
{
    const bool was_playing = player_.IsPlaying();
    if(timer_ && timer_->isActive())
    {
        timer_->stop();
    }
    player_.Stop();
    if(was_playing && tab_)
    {
        tab_->ClearActionPreview(true);
    }
    setPlayingUi(false);
    if(ui)
    {
        ui->statusLabel->setText(status.isEmpty() ? tr("Stopped") : status);
    }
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
    if(!tab_ || !tab_->resource_manager)
    {
        return nullptr;
    }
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
        QMessageBox::information(this, QStringLiteral("Actions"),
                                 QStringLiteral("Select a pack to export."));
        return;
    }

    const filesystem::path src = QStringToPath(pathFromItem(item));
    const QString default_name = PathToQString(src.filename());
    const QString dest_q = QFileDialog::getSaveFileName(
        this,
        QStringLiteral("Export Actions"),
        PathToQString(triggerEffectsDir() / src.filename()),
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

    const QString src_q = PathToQString(src);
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
    if(dir.empty())
    {
        return;
    }
    std::error_code ec;
    filesystem::create_directories(dir, ec);

    const QStringList sources = QFileDialog::getOpenFileNames(
        this,
        QStringLiteral("Import Actions"),
        PathToQString(dir),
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
        if(!Action::LoadActionByPath(QStringToPath(src_q), &pack, &err))
        {
            ++failed;
            continue;
        }

        const filesystem::path leaf = QStringToPath(src_info.fileName());
        if(leaf.empty() || leaf.is_absolute() || PluginSettingsPaths::PathHasDotDot(leaf)
           || !PluginSettingsPaths::IsSafePathLeaf(leaf.generic_string()))
        {
            ++failed;
            continue;
        }
        const filesystem::path dest = dir / leaf;
        if(!PluginSettingsPaths::PathStaysUnderRoot(dir, dest))
        {
            ++failed;
            continue;
        }
        const QString dest_q = PathToQString(dest);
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
        if(ActionEditorDialog* editor = ensureEditor())
        {
            editor->EditPack(QStringToPath(last_path));
        }
    }
}

void ActionsPanel::onNew()
{
    if(!tab_ || !tab_->resource_manager)
    {
        QMessageBox::warning(this, QStringLiteral("Actions"),
                             QStringLiteral("Plugin data path is not available."));
        return;
    }
    ActionEditorDialog* editor = ensureEditor();
    if(!editor)
    {
        return;
    }
    stopPreview();
    const filesystem::path save_dir = selectedEffectsSaveDir();
    if(save_dir.empty())
    {
        QMessageBox::warning(this, QStringLiteral("Actions"),
                             QStringLiteral("Cannot create a pack outside the triggers effects folder."));
        return;
    }
    std::error_code ec;
    filesystem::create_directories(save_dir, ec);
    editor->NewPack(save_dir);
}

void ActionsPanel::onEdit()
{
    QListWidgetItem* item = ui->packList->currentItem();
    if(!item)
    {
        QMessageBox::information(this, QStringLiteral("Actions"),
                                 QStringLiteral("Select a pack to edit, or click New."));
        return;
    }
    ActionEditorDialog* editor = ensureEditor();
    if(!editor)
    {
        return;
    }
    stopPreview();
    editor->EditPack(QStringToPath(pathFromItem(item)));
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
    if(tab_)
    {
        tab_->PrepareActionPreview();
    }
}

void ActionsPanel::onPreview()
{
    if(!tab_ || !tab_->resource_manager)
    {
        return;
    }
    QListWidgetItem* item = ui->packList->currentItem();
    if(!item)
    {
        QMessageBox::information(this, tr("Actions"),
                                 tr("Select a pack to preview."));
        return;
    }

    if(editor_)
    {
        editor_->stopPreview();
    }

    const filesystem::path path = QStringToPath(pathFromItem(item));
    Action::Pack pack;
    std::string err;
    if(!Action::LoadActionByPath(path, &pack, &err))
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
    ui->deleteButton->setEnabled(!player_.IsPlaying() && ui->packList->currentRow() >= 0);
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
    if(!tab_ || !tab_->resource_manager || !player_.IsPlaying())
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

    Action::SetGpuAnimMs(player_.ElapsedMs());
    tab_->ApplyActionPreviewFrame(player_.GetPack(), player_.LocalMs());
    Action::SetGpuAnimMs(-1);

    const int local = player_.LocalMs();
    const int dur = std::max(1, player_.GetPack().duration_ms);
    ui->statusLabel->setText(tr("Playing %1 / %2 ms").arg(local).arg(dur));
}
