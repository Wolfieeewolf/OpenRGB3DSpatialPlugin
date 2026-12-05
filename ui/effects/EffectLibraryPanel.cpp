// SPDX-License-Identifier: GPL-2.0-or-later

#include "EffectLibraryPanel.h"
#include "OpenRGB3DSpatialTab.h"
#include "PluginUiUtils.h"
#include "ui_EffectLibraryPanel.h"

#include <QCheckBox>
#include <QComboBox>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QSizePolicy>

EffectLibraryPanel::EffectLibraryPanel(QWidget* parent)
    : QGroupBox(parent)
    , ui(new Ui::EffectLibraryPanel)
{
    ui->setupUi(this);
    setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Minimum);
    PluginUiConfigureListInOuterScroll(ui->libraryList, 140, 420);
}

EffectLibraryPanel::~EffectLibraryPanel()
{
    delete ui;
}

void EffectLibraryPanel::bindTab(OpenRGB3DSpatialTab* tab)
{
    if(!tab || bound_)
    {
        return;
    }
    bound_ = true;

    PluginUiApplyMutedSecondaryLabel(ui->categoryLabel);
    PluginUiApplyMutedSecondaryLabel(ui->gameLabel);
    if(ui->unlockVolumeHint)
    {
        PluginUiApplyMutedSecondaryLabel(ui->unlockVolumeHint);
    }

    connect(ui->categoryCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), tab,
            &OpenRGB3DSpatialTab::effectLibraryCategoryChanged);
    connect(ui->gameCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), tab,
            &OpenRGB3DSpatialTab::effectLibraryGameChanged);
    connect(ui->searchEdit, &QLineEdit::textChanged, tab, &OpenRGB3DSpatialTab::effectLibrarySearchChanged);
    connect(ui->libraryList, &QListWidget::currentRowChanged, tab,
            &OpenRGB3DSpatialTab::effectLibrarySelectionChanged);
    /* The tab moves the search box, game filter and list into the Add layer picker
       (EffectLibraryPicker), which handles adding; this box itself is never shown. */
    ui->unlockVolumeOnAddCheck->hide();
    ui->unlockVolumeHint->hide();
    ui->addToStackButton->hide();
    connect(ui->addToStackButton, &QPushButton::clicked, tab, &OpenRGB3DSpatialTab::effectLibraryAddClicked);
    connect(ui->unlockVolumeOnAddCheck, &QCheckBox::toggled, tab,
            &OpenRGB3DSpatialTab::effectLibraryUnlockVolumeOnAddToggled);

    tab->PopulateEffectLibraryCategories();
    tab->PopulateEffectLibrary();
    tab->SyncEffectLibraryUnlockVolumePreference();
}

QComboBox* EffectLibraryPanel::categoryCombo() const { return ui->categoryCombo; }
QLabel* EffectLibraryPanel::gameLabel() const { return ui->gameLabel; }
QComboBox* EffectLibraryPanel::gameCombo() const { return ui->gameCombo; }
QLineEdit* EffectLibraryPanel::searchEdit() const { return ui->searchEdit; }
QListWidget* EffectLibraryPanel::libraryList() const { return ui->libraryList; }
QCheckBox* EffectLibraryPanel::unlockVolumeOnAddCheck() const { return ui->unlockVolumeOnAddCheck; }
QPushButton* EffectLibraryPanel::addToStackButton() const { return ui->addToStackButton; }
