// SPDX-License-Identifier: GPL-2.0-or-later

#include "PluginCardSection.h"
#include "PluginTheme.h"
#include "PluginTabBar.h"

#include <QEnterEvent>
#include <algorithm>
#include <QGroupBox>
#include <QLabel>
#include <QGridLayout>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLayout>
#include <QPainter>
#include <QToolButton>
#include <QVBoxLayout>

static constexpr int kTileInset = 10;   /* left / right padding inside a tile */
static constexpr qreal kTileRadius = PluginTheme::kTileRadius;
static constexpr int kTileGap = 6;      /* space under a tile, so tiles never touch */

/* Card rules for panels from .ui forms: captions on the left without a colon, and a muted
   paragraph at the top of a tile becomes that tile's (i) help. Safe to run again. */
static void TidyCaption(QLabel* label)
{
    if(!label)
    {
        return;
    }
    label->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    const QString text = label->text();
    if(text.endsWith(QLatin1Char(':')) && !text.contains(QLatin1Char('<')))
    {
        label->setText(text.left(text.size() - 1).trimmed());
    }
}

/* The header row: painted (title, dot, summary), with Reset at its right end while hovered. */
class PluginCardSectionHeader : public QWidget
{
public:
    explicit PluginCardSectionHeader(PluginCardSection* section)
        : QWidget(section), section_(section)
    {
        setFixedHeight(PluginTheme::kSectionHeaderHeight);
    }

protected:
    void enterEvent(QEnterEvent* event) override
    {
        QWidget::enterEvent(event);
        section_->reset_->setVisible(section_->changed_);
        update();
    }

    void leaveEvent(QEvent* event) override
    {
        QWidget::leaveEvent(event);
        section_->reset_->setVisible(false);
        update();
    }

    void paintEvent(QPaintEvent* /*event*/) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing, true);
        const QPalette& pal = palette();
        const bool tile = section_->isTile();
        const qreal mid = height() / 2.0;
        int x = tile ? kTileInset : 0;

        /* Title: bold in a tile; a muted bold sub-heading inside one. */
        QFont title_font = font();
        title_font.setBold(true);
        painter.setFont(title_font);
        painter.setPen(tile ? pal.color(QPalette::WindowText) : PluginTheme::MutedText(pal));
        const int title_w = QFontMetrics(title_font).horizontalAdvance(section_->title_);
        painter.drawText(QRect(x, 0, title_w, height()), Qt::AlignVCenter | Qt::AlignLeft, section_->title_);
        x += title_w + 8;

        /* (i): hover the header for the help text. */
        if(!section_->help_.isEmpty())
        {
            const QRectF ring(x, mid - 6.5, 13.0, 13.0);
            painter.setPen(QPen(PluginTheme::MutedText(pal), 1.1));
            painter.setBrush(Qt::NoBrush);
            painter.drawEllipse(ring);
            QFont small = font();
            small.setBold(true);
            small.setPointSizeF(std::max(6.0, small.pointSizeF() - 2.0));
            painter.setFont(small);
            painter.drawText(ring, Qt::AlignCenter, QStringLiteral("i"));
            x += 19;
        }

        if(section_->changed_)
        {
            painter.setPen(Qt::NoPen);
            painter.setBrush(PluginTheme::Accent(pal));
            painter.drawEllipse(QPointF(x + 3, mid), 3.0, 3.0);
            x += 12;
        }

        /* Summary, right-aligned in what's left (left of Reset). */
        int right = width() - (tile ? kTileInset : 2);
        if(section_->reset_ && section_->reset_->isVisible())
        {
            right = section_->reset_->geometry().left() - 6;
        }
        if(right > x && !section_->summary_.isEmpty())
        {
            painter.setFont(font());
            painter.setPen(PluginTheme::MutedText(pal));
            const QFontMetrics fm(font());
            const QString text = fm.elidedText(section_->summary_, Qt::ElideRight, right - x);
            painter.drawText(QRect(x, 0, right - x, height()), Qt::AlignVCenter | Qt::AlignRight, text);
        }
    }

private:
    PluginCardSection* section_;
};

PluginCardSection::PluginCardSection(const QString& title, QWidget* parent)
    : QWidget(parent), title_(title)
{
    QVBoxLayout* outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(0);

    header_ = new PluginCardSectionHeader(this);
    header_->setAccessibleName(title);
    QHBoxLayout* header_layout = new QHBoxLayout(header_);
    header_layout->setContentsMargins(0, 0, 4, 0);
    header_layout->addStretch(1);
    reset_ = new QToolButton(header_);
    reset_->setText(tr("Reset"));
    reset_->setToolTip(tr("Put these settings back to their defaults"));
    reset_->setAutoRaise(true);
    reset_->hide();
    header_layout->addWidget(reset_, 0, Qt::AlignVCenter);
    connect(reset_, &QToolButton::clicked, this, &PluginCardSection::resetRequested);
    outer->addWidget(header_);

    body_host_ = new QWidget(this);
    body_ = new QVBoxLayout(body_host_);
    body_->setSpacing(6);
    outer->addWidget(body_host_);
    updateMargins();
}

PluginCardSection* PluginCardSection::WrapGroupBox(QGroupBox* box, const QString& title)
{
    if(!box)
    {
        return nullptr;
    }
    QWidget* parent = box->parentWidget();
    if(!parent || !parent->layout())
    {
        return nullptr;
    }
    PluginCardSection* section = new PluginCardSection(title.isEmpty() ? box->title() : title, parent);
    section->setHeaderToolTip(box->toolTip());
    QLayoutItem* old = parent->layout()->replaceWidget(box, section);
    if(!old)
    {
        delete section;
        return nullptr;
    }
    delete old;
    if(box->isHidden() && box->testAttribute(Qt::WA_WState_ExplicitShowHide))
    {
        section->setVisible(false);   /* the box was hidden on purpose */
    }
    /* Code that hides or shows the box now hides or shows the whole tile. */
    box->installEventFilter(section);
    box->setTitle(QString());
    box->setFlat(true);
    box->setToolTip(QString());
    HideGroupBoxFrame(box);
    if(QLayout* inner = box->layout())
    {
        inner->setContentsMargins(0, 0, 0, 0);
    }
    section->body()->addWidget(box);
    return section;
}

void PluginCardSection::SetTabFor(QWidget* inside, const QString& tab)
{
    for(QWidget* w = inside; w; w = w->parentWidget())
    {
        if(PluginCardSection* section = qobject_cast<PluginCardSection*>(w))
        {
            section->setTab(tab);
            return;
        }
    }
}

void PluginCardSection::TidyPanel(QWidget* root)
{
    if(!root)
    {
        return;
    }
    for(QFormLayout* form : root->findChildren<QFormLayout*>())
    {
        form->setLabelAlignment(Qt::AlignLeft | Qt::AlignVCenter);
        for(int row = 0; row < form->rowCount(); ++row)
        {
            if(QLayoutItem* item = form->itemAt(row, QFormLayout::LabelRole))
            {
                TidyCaption(qobject_cast<QLabel*>(item->widget()));
            }
        }
    }
    for(QGridLayout* grid : root->findChildren<QGridLayout*>())
    {
        for(int i = 0; i < grid->count(); ++i)
        {
            int row = 0, col = 0, rs = 0, cs = 0;
            grid->getItemPosition(i, &row, &col, &rs, &cs);
            if(col == 0 && cs == 1 && grid->itemAt(i))
            {
                TidyCaption(qobject_cast<QLabel*>(grid->itemAt(i)->widget()));
            }
        }
    }
    for(QLabel* label : root->findChildren<QLabel*>())
    {
        if(label->objectName().endsWith(QLatin1String("Caption")) || label->objectName() == QLatin1String("captionLabel"))
        {
            TidyCaption(label);
        }
    }
    for(QLabel* label : root->findChildren<QLabel*>())
    {
        if(!label->property("pluginMuted").toBool() || !label->wordWrap() || label->text().isEmpty()
           || label->property("pluginHelpMoved").toBool() || label->isHidden())
        {
            continue;
        }
        /* Italic muted text is a state message ("No ... yet"), not help: it stays. */
        if(label->font().italic())
        {
            continue;
        }
        /* A holder that only carries this text (e.g. EffectInfoLabel) moves with it. */
        QWidget* slot = label;
        QWidget* holder = label->parentWidget();
        if(holder && holder->layout() && holder->layout()->count() == 1 && qobject_cast<QGroupBox*>(holder) == nullptr
           && qobject_cast<PluginCardSection*>(holder) == nullptr)
        {
            slot = holder;
        }
        QWidget* parent = slot->parentWidget();
        if(!parent || !parent->layout() || parent->layout()->indexOf(slot) != 0)
        {
            continue;
        }
        PluginCardSection* tile = nullptr;
        for(QWidget* w = parent; w && w != root; w = w->parentWidget())
        {
            if(PluginCardSection* section = qobject_cast<PluginCardSection*>(w))
            {
                if(!section->isFlat())
                {
                    tile = section;
                    break;
                }
            }
        }
        if(tile)
        {
            tile->addHelp(label->text());
            label->setProperty("pluginHelpMoved", true);
            slot->hide();
        }
    }
}

namespace
{
class NoGroupBoxFrame : public QObject
{
public:
    using QObject::QObject;

protected:
    bool eventFilter(QObject* /*watched*/, QEvent* event) override
    {
        return event->type() == QEvent::Paint;
    }
};
}

void PluginCardSection::HideGroupBoxFrame(QGroupBox* box)
{
    static NoGroupBoxFrame* filter = new NoGroupBoxFrame();
    if(box && !box->property("pluginNoFrame").toBool())
    {
        box->setProperty("pluginNoFrame", true);
        box->installEventFilter(filter);
        box->update();
    }
}

void PluginCardSection::TileGroupBoxes(QWidget* root)
{
    if(!root)
    {
        return;
    }
    for(QGroupBox* box : root->findChildren<QGroupBox*>())
    {
        /* Checkable boxes keep their title checkbox; untitled ones are already wrapped or plain. */
        if(box->title().isEmpty() || box->isCheckable() || box->property("pluginNoTile").toBool())
        {
            continue;
        }
        WrapGroupBox(box, QString());
    }
}

namespace
{
class CardStyleOnShow : public QObject
{
public:
    using QObject::QObject;

protected:
    bool eventFilter(QObject* watched, QEvent* event) override
    {
        if(event->type() == QEvent::Show)
        {
            QWidget* dialog = qobject_cast<QWidget*>(watched);
            for(QTabWidget* tabs : dialog->findChildren<QTabWidget*>())
            {
                if(tabs->tabBar()->isVisible() || tabs->tabBar()->isVisibleTo(tabs))
                {
                    PluginTabWidgetAccess::Adopt(tabs);
                }
            }
            PluginCardSection::TileGroupBoxes(dialog);
            PluginCardSection::TidyPanel(dialog);
        }
        return false;
    }
};
}

void PluginCardSection::ApplyCardStyleOnShow(QWidget* dialog)
{
    if(dialog)
    {
        dialog->installEventFilter(new CardStyleOnShow(dialog));
    }
}

bool PluginCardSection::eventFilter(QObject* watched, QEvent* event)
{
    if(event->type() == QEvent::HideToParent && watched->parent() == body_host_)
    {
        setVisible(false);
    }
    else if(event->type() == QEvent::ShowToParent && watched->parent() == body_host_)
    {
        setVisible(true);
    }
    return QWidget::eventFilter(watched, event);
}

bool PluginCardSection::isTile() const
{
    if(flat_)
    {
        return false;
    }
    for(QWidget* w = parentWidget(); w && !w->isWindow(); w = w->parentWidget())
    {
        PluginCardSection* outer = qobject_cast<PluginCardSection*>(w);
        if(outer && !outer->flat_)
        {
            return false;
        }
    }
    return true;
}

void PluginCardSection::updateMargins()
{
    const bool tile = isTile();
    layout()->setContentsMargins(0, 0, 0, tile ? kTileGap : 0);
    if(flat_)
    {
        body_->setContentsMargins(0, 0, 0, 0);
    }
    else if(tile)
    {
        body_->setContentsMargins(kTileInset, 0, kTileInset, 8);
    }
    else
    {
        body_->setContentsMargins(0, 0, 0, 6);
    }
    header_->update();
    update();
}

bool PluginCardSection::event(QEvent* event)
{
    if(event->type() == QEvent::ParentChange || event->type() == QEvent::Show)
    {
        updateMargins();
    }
    return QWidget::event(event);
}

void PluginCardSection::paintEvent(QPaintEvent* /*event*/)
{
    if(!isTile())
    {
        return;
    }
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, true);
    const QPalette& pal = palette();
    const QRectF r = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5 - kTileGap);
    painter.setPen(QPen(PluginTheme::Line(pal, 30, 34), 1.0));
    painter.setBrush(PluginTheme::TileFill(pal));
    painter.drawRoundedRect(r, kTileRadius, kTileRadius);
}

void PluginCardSection::setFlat(bool flat)
{
    flat_ = flat;
    header_->setVisible(!flat);
    updateMargins();
}

void PluginCardSection::setHeaderToolTip(const QString& tip)
{
    header_->setToolTip(tip);
}

void PluginCardSection::addHelp(const QString& text)
{
    const QString t = text.trimmed();
    if(t.isEmpty() || help_.contains(t))
    {
        return;
    }
    help_ = help_.isEmpty() ? t : help_ + QStringLiteral("\n\n") + t;
    header_->setToolTip(help_);
    header_->update();
}

void PluginCardSection::setTitle(const QString& title)
{
    title_ = title;
    header_->setAccessibleName(title);
    header_->update();
}

void PluginCardSection::setSummary(const QString& summary)
{
    if(summary_ != summary)
    {
        summary_ = summary;
        header_->update();
    }
}

void PluginCardSection::setChanged(bool changed)
{
    if(changed_ != changed)
    {
        changed_ = changed;
        reset_->setVisible(changed && header_->underMouse());
        header_->update();
    }
}

void PluginCardSection::setVisible(bool visible)
{
    wanted_ = visible;
    QWidget::setVisible(visible && !tab_hidden_);
}

void PluginCardSection::setTabHidden(bool hidden)
{
    if(tab_hidden_ == hidden)
    {
        return;
    }
    tab_hidden_ = hidden;
    QWidget::setVisible(wanted_ && !tab_hidden_);
}
