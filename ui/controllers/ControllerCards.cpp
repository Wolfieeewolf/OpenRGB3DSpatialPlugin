// SPDX-License-Identifier: GPL-2.0-or-later

#include "SpatialControllerCardWidget.h"
#include "SpatialControllerCardList.h"
#include "OpenRGB3DSpatialTab.h"
#include "RGBController/RGBController.h"
#include "PluginClickableLabel.h"
#include "PluginTheme.h"
#include "PluginUiUtils.h"
#include "ui_SpatialControllerCardWidget.h"
#include "ui_SpatialControllerCardList.h"
#include <QComboBox>
#include <QFontMetrics>
#include <QFrame>
#include <QMouseEvent>
#include <QResizeEvent>
#include <QShowEvent>
#include <QSizePolicy>
#include <QToolButton>
#include <algorithm>
#include <limits>

SpatialControllerCardWidget::SpatialControllerCardWidget(Mode mode,
                                                         const QString& title,
                                                         const QString& subtitle,
                                                         const SpatialControllerEntryKey& key,
                                                         OpenRGB3DSpatialTab* host,
                                                         int scene_list_row,
                                                         QWidget* parent)
    : QWidget(parent),
      ui(new Ui::SpatialControllerCardWidget),
      mode_(mode),
      title_text_(title),
      subtitle_text_(subtitle),
      key_(key),
      choose_part_(mode == Mode::Available && key.first >= 0),
      host_(host),
      scene_list_row_(scene_list_row)
{
    ui->setupUi(this);
    /* "[Custom] Desk" reads as "Desk" with "Custom controller" in the line under it. */
    if(title_text_.startsWith(QLatin1Char('[')))
    {
        const int close = title_text_.indexOf(QStringLiteral("] "));
        if(close > 1)
        {
            QString tag = title_text_.mid(1, close - 1);
            if(tag == QLatin1String("Custom"))
            {
                tag = tr("Custom controller");
            }
            else if(tag == QLatin1String("Ref Point"))
            {
                tag = tr("Reference point");
            }
            title_text_    = title_text_.mid(close + 2);
            subtitle_text_ = subtitle_text_.isEmpty() ? tag : tag + QStringLiteral(" · ") + subtitle_text_;
        }
    }

    applyColumnStretches();

    PluginUiApplyControllerCardChrome(ui->cardFrame, false);

    // Ignored horizontal policy lets the name shrink below its text sizeHint so the
    // +/− action button is not clipped when the list is narrow or a scrollbar appears.
    ui->nameLabel->setMinimumWidth(0);
    ui->nameLabel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    QFont name_font = ui->nameLabel->font();
    name_font.setBold(true);
    ui->nameLabel->setFont(name_font);
    /* The whole card is the click target (mousePressEvent), not just the name text. */
    ui->nameLabel->setAttribute(Qt::WA_TransparentForMouseEvents);

    ui->subtitleLabel->setMinimumWidth(0);
    ui->subtitleLabel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    PluginUiApplyMutedSecondaryLabel(ui->subtitleLabel);

    ui->actionButton->setToolButtonStyle(Qt::ToolButtonIconOnly);
    ui->actionButton->setAutoRaise(true);
    ui->actionButton->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    ui->actionButton->setFixedSize(28, 28);
    ui->actionButton->setIconSize(QSize(16, 16));
    ui->actionButton->setToolTip(mode_ == Mode::Available ? tr("Add to 3D scene") : tr("Remove from 3D scene"));
    connect(ui->actionButton, &QToolButton::clicked, this, &SpatialControllerCardWidget::actionClicked);

    /* In the scene: edit. Available OpenRGB device: place it with the setup wizard. */
    ui->editButton->setVisible(mode_ == Mode::InScene || key_.first >= 0);
    ui->editButton->setToolButtonStyle(Qt::ToolButtonIconOnly);
    ui->editButton->setAutoRaise(true);
    ui->editButton->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    ui->editButton->setFixedSize(28, 28);
    ui->editButton->setIconSize(QSize(16, 16));
    ui->editButton->setToolTip(mode_ == Mode::InScene ? tr("Edit position, rotation and LED gap")
                                                      : tr("Add with wizard: identify it, measure where it is"));
    connect(ui->editButton, &QToolButton::clicked, this, &SpatialControllerCardWidget::editClicked);

    ui->granularityCombo->addItem(tr("Device"));
    ui->granularityCombo->addItem(tr("Zone"));
    ui->granularityCombo->addItem(tr("LED"));
    applyGranularityComboStyle(ui->granularityCombo);
    ui->granularityCombo->setToolTip(tr("What to add: whole device, one zone, or one LED"));
    connect(ui->granularityCombo, &QComboBox::currentIndexChanged, this,
            &SpatialControllerCardWidget::granularityChanged);

    applyItemComboStyle(ui->itemCombo);
    ui->itemCombo->setToolTip(tr("Zone or LED to add to the 3D scene"));
    connect(ui->itemCombo, &QComboBox::currentIndexChanged, this,
            &SpatialControllerCardWidget::itemChanged);

    ui->granularityCombo->setVisible(choose_part_);
    ui->itemCombo->setVisible(choose_part_);

    updateActionIcon();
    updateNameLabelLayout();
    refreshFromHost();
}

SpatialControllerCardWidget::~SpatialControllerCardWidget()
{
    delete ui;
}

void SpatialControllerCardWidget::resizeEvent(QResizeEvent* event)
{
    QWidget::resizeEvent(event);
    updateNameLabelLayout();
}

void SpatialControllerCardWidget::showEvent(QShowEvent* event)
{
    QWidget::showEvent(event);
    PluginUiApplyControllerCardChrome(ui->cardFrame, row_selected_);
    updateActionIcon();   /* icons follow the current theme */
}

void SpatialControllerCardWidget::mousePressEvent(QMouseEvent* event)
{
    /* Presses on labels and empty card space land here; buttons, combos and spin boxes keep theirs. */
    if(event->button() == Qt::LeftButton)
    {
        emit cardActivated(key_);
        event->accept();
        return;
    }
    QWidget::mousePressEvent(event);
}

void SpatialControllerCardWidget::applyColumnStretches()
{
    for(int col = 0; col <= kActionColumn; col++)
    {
        ui->innerLayout->setColumnStretch(col, 0);
        ui->innerLayout->setColumnMinimumWidth(col, 0);
    }

    // Only the name column absorbs leftover width; Edit / +/− stay at fixed size.
    ui->innerLayout->setColumnStretch(0, 1);
    ui->innerLayout->setColumnMinimumWidth(kActionColumn, 28);
    if(mode_ == Mode::InScene)
    {
        ui->innerLayout->setColumnMinimumWidth(kLastContentColumn, 28);
    }
}

int SpatialControllerCardWidget::nameLabelContentWidth() const
{
    const QMargins margins = ui->innerLayout->contentsMargins();
    int width              = ui->cardFrame->width() - margins.left() - margins.right();

    const int spacing = ui->innerLayout->horizontalSpacing();
    if(ui->editButton->isVisible())
    {
        width -= ui->editButton->width() + spacing;
    }
    if(ui->actionButton->isVisible())
    {
        width -= ui->actionButton->width() + spacing;
    }

    return std::max(0, width);
}

void SpatialControllerCardWidget::updateNameLabelLayout()
{
    ui->nameLabel->setWordWrap(false);
    ui->nameLabel->setMinimumHeight(0);

    const int available_width = std::max(ui->nameLabel->width(), nameLabelContentWidth());
    if(available_width <= 0 || title_text_.isEmpty())
    {
        ui->nameLabel->setText(title_text_);
        ui->nameLabel->setToolTip(title_text_);
    }
    else
    {
        const QFontMetrics metrics(ui->nameLabel->font());
        const QString elided = metrics.elidedText(title_text_, Qt::ElideRight, available_width);
        ui->nameLabel->setText(elided);
        ui->nameLabel->setToolTip(elided != title_text_ ? title_text_ : QString());
    }

    ui->subtitleLabel->setVisible(!subtitle_text_.isEmpty());
    ui->subtitleLabel->setText(subtitle_text_);
    ui->subtitleLabel->setToolTip(subtitle_text_);

    updateGeometry();
}

void SpatialControllerCardWidget::applyGranularityComboStyle(QComboBox* combo)
{
    combo->setSizePolicy(QSizePolicy::Minimum, QSizePolicy::Fixed);

    const QFontMetrics metrics(combo->font());
    int text_width = 0;
    for(int i = 0; i < combo->count(); i++)
    {
        text_width = std::max(text_width, metrics.horizontalAdvance(combo->itemText(i)));
    }
    combo->setMinimumWidth(text_width + 40);
}

void SpatialControllerCardWidget::applyItemComboStyle(QComboBox* combo)
{
    combo->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    /* Long zone / device names must not widen the card past the list: the +/− would be cut off. */
    combo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    combo->setMinimumContentsLength(6);
}

void SpatialControllerCardWidget::rebuildItemCombo()
{
    if(choose_part_)
    {
        host_->PopulateAvailableItemCombo(key_, ui->granularityCombo->currentIndex(), ui->itemCombo);
    }
    updateActionEnabled();
}

void SpatialControllerCardWidget::updateActionIcon()
{
    const QPalette& pal = palette();
    ui->actionButton->setIcon(PluginTheme::MakeIcon(mode_ == Mode::Available ? PluginTheme::Icon::Add
                                                                             : PluginTheme::Icon::Remove,
                                                    pal, 16));
    ui->editButton->setIcon(PluginTheme::MakeIcon(mode_ == Mode::InScene ? PluginTheme::Icon::Edit
                                                                         : PluginTheme::Icon::Marker,
                                                  pal, 16));
}

void SpatialControllerCardWidget::updateActionEnabled()
{
    ui->actionButton->setEnabled(!choose_part_ || ui->itemCombo->currentIndex() >= 0);
}

void SpatialControllerCardWidget::setRowSelected(bool selected)
{
    row_selected_ = selected;
    PluginUiApplyControllerCardChrome(ui->cardFrame, selected);
}

void SpatialControllerCardWidget::refreshFromHost()
{
    rebuildItemCombo();
    updateNameLabelLayout();
}

void SpatialControllerCardWidget::granularityChanged(int)
{
    rebuildItemCombo();
    emit cardActivated(key_);
}

void SpatialControllerCardWidget::itemChanged(int)
{
    updateActionEnabled();
    emit cardActivated(key_);
}

void SpatialControllerCardWidget::editClicked()
{
    if(mode_ == Mode::InScene)
    {
        emit editRequested(scene_list_row_);
    }
    else
    {
        host_->OpenSetupWizardForDevice(key_.first);
    }
}

void SpatialControllerCardWidget::actionClicked()
{
    if(mode_ == Mode::InScene)
    {
        emit removeRequested(scene_list_row_);
        return;
    }

    int granularity = 0;
    int item_index  = 0;
    if(choose_part_)
    {
        if(!ui->itemCombo->currentData().isValid())
        {
            return;
        }
        granularity = ui->granularityCombo->currentIndex();
        item_index  = ui->itemCombo->currentData().value<QPair<int, int>>().second;
    }

    emit addRequested(key_, granularity, item_index);
}

SpatialControllerCardList::SpatialControllerCardList(QWidget* parent)
    : QWidget(parent),
      ui(new Ui::SpatialControllerCardList),
      selected_available_key_(std::numeric_limits<int>::min(), 0),
      selected_scene_row_(-1)
{
    ui->setupUi(this);
    scroll_area_     = ui->scrollArea;
    content_widget_  = ui->contentWidget;
    content_layout_  = ui->contentLayout;

    // Keep a stable gutter so appearing scrollbars do not cover the +/− buttons.
    scroll_area_->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOn);
    /* No frame: the cards are the boxes, a line round the list only clutters the heading. */
    scroll_area_->setFrameShape(QFrame::NoFrame);
    content_layout_->setContentsMargins(0, 0, 2, 0);
}

SpatialControllerCardList::~SpatialControllerCardList()
{
    delete ui;
}

void SpatialControllerCardList::clearWidgets()
{
    cards_.clear();
    while(QLayoutItem* item = content_layout_->takeAt(0))
    {
        if(QWidget* widget = item->widget())
        {
            widget->deleteLater();
        }
        delete item;
    }
}

SpatialControllerCardWidget* SpatialControllerCardList::widgetForAvailableKey(const SpatialControllerEntryKey& key) const
{
    for(SpatialControllerCardWidget* card : cards_)
    {
        if(card->mode() == SpatialControllerCardWidget::Mode::Available && card->key() == key)
        {
            return card;
        }
    }
    return nullptr;
}

SpatialControllerCardWidget* SpatialControllerCardList::widgetForSceneRow(int scene_list_row) const
{
    for(SpatialControllerCardWidget* card : cards_)
    {
        if(card->mode() == SpatialControllerCardWidget::Mode::InScene && card->sceneListRow() == scene_list_row)
        {
            return card;
        }
    }
    return nullptr;
}

void SpatialControllerCardList::applyAvailableSelection()
{
    for(SpatialControllerCardWidget* card : cards_)
    {
        card->setRowSelected(card->key() == selected_available_key_);
    }
}

void SpatialControllerCardList::applySceneSelection()
{
    for(SpatialControllerCardWidget* card : cards_)
    {
        card->setRowSelected(card->sceneListRow() == selected_scene_row_);
    }
}

void SpatialControllerCardList::rebuildAvailable(OpenRGB3DSpatialTab* host)
{
    clearWidgets();

    const SpatialControllerListBacking& available = host->availableControllers();
    cards_.reserve(available.count());

    for(int row = 0; row < available.count(); row++)
    {
        SpatialControllerCardWidget* card = new SpatialControllerCardWidget(SpatialControllerCardWidget::Mode::Available,
                                                                            available.textAt(row),
                                                                            available.subtitleAt(row),
                                                                            available.keyAt(row),
                                                                            host,
                                                                            -1,
                                                                            content_widget_);

        connect(card, &SpatialControllerCardWidget::cardActivated, this,
                [this](const SpatialControllerEntryKey& key)
                {
                    selected_available_key_ = key;
                    applyAvailableSelection();
                });
        connect(card, &SpatialControllerCardWidget::addRequested, host, &OpenRGB3DSpatialTab::availableCardAdd);

        content_layout_->addWidget(card);
        cards_.push_back(card);
    }

    content_layout_->addStretch();

    if(!cards_.empty() && !widgetForAvailableKey(selected_available_key_))
    {
        selected_available_key_ = cards_.front()->key();
    }

    applyAvailableSelection();
}

void SpatialControllerCardList::rebuildInScene(OpenRGB3DSpatialTab* host)
{
    clearWidgets();

    const int row_count = host->sceneControllerRowCount();
    cards_.reserve(row_count);

    for(int row = 0; row < row_count; row++)
    {
        SpatialControllerCardWidget* card = new SpatialControllerCardWidget(SpatialControllerCardWidget::Mode::InScene,
                                                                            host->sceneControllerRowText(row),
                                                                            QString(),
                                                                            host->sceneControllerRowKey(row),
                                                                            host,
                                                                            row,
                                                                            content_widget_);

        connect(card, &SpatialControllerCardWidget::cardActivated, this,
                [this, row](const SpatialControllerEntryKey&)
                {
                    selected_scene_row_ = row;
                    applySceneSelection();
                    emit sceneSelectionChanged(row);
                });
        connect(card, &SpatialControllerCardWidget::removeRequested, host, &OpenRGB3DSpatialTab::sceneCardRemove);
        connect(card, &SpatialControllerCardWidget::editRequested, host, &OpenRGB3DSpatialTab::sceneCardEdit);

        content_layout_->addWidget(card);
        cards_.push_back(card);
    }

    content_layout_->addStretch();

    setSelectedSceneRow(host->sceneControllerCurrentRow());
}

void SpatialControllerCardList::setSelectedSceneRow(int scene_list_row)
{
    selected_scene_row_ = scene_list_row;
    applySceneSelection();

    if(SpatialControllerCardWidget* card = widgetForSceneRow(scene_list_row))
    {
        scroll_area_->ensureWidgetVisible(card, 24);
    }
}

void SpatialControllerCardList::setSelectedAvailableKey(const SpatialControllerEntryKey& key)
{
    selected_available_key_ = key;
    applyAvailableSelection();
}
