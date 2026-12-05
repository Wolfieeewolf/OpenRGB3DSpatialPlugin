// SPDX-License-Identifier: GPL-2.0-or-later

#include "PluginCardSection.h"
#include "PluginTheme.h"

#include <QEnterEvent>
#include <algorithm>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLayout>
#include <QPainter>
#include <QToolButton>
#include <QVBoxLayout>

namespace
{
constexpr int kTileInset = 10;   /* left / right padding inside a tile */
constexpr qreal kTileRadius = PluginTheme::kTileRadius;
constexpr int kTileGap = 6;      /* space under a tile, so tiles never touch */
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

PluginCardSection* PluginCardSection::WrapGroupBox(QGroupBox* box, const QString& title, bool expanded)
{
    if(!box)
    {
        return nullptr;
    }
    QWidget* parent = box->parentWidget();
    PluginCardSection* section = new PluginCardSection(title.isEmpty() ? box->title() : title, parent);
    section->setHeaderToolTip(box->toolTip());
    if(parent && parent->layout())
    {
        delete parent->layout()->replaceWidget(box, section);
    }
    box->setTitle(QString());
    box->setFlat(true);
    box->setToolTip(QString());
    if(QLayout* inner = box->layout())
    {
        inner->setContentsMargins(0, 0, 0, 0);
    }
    section->body()->addWidget(box);
    section->setExpanded(expanded);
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

void PluginCardSection::setExpanded(bool /*expanded*/)
{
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
