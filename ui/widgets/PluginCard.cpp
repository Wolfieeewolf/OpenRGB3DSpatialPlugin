// SPDX-License-Identifier: GPL-2.0-or-later

#include "PluginCard.h"
#include "PluginStatusChip.h"

#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QVBoxLayout>

static constexpr int kIconSize = 22;

PluginCard::PluginCard(QWidget* parent)
    : QWidget(parent)
{
    QVBoxLayout* outer = new QVBoxLayout(this);
    outer->setContentsMargins(PluginTheme::kCardPadding, PluginTheme::kCardPadding,
                              PluginTheme::kCardPadding, PluginTheme::kCardPadding);
    outer->setSpacing(8);

    header_ = new QHBoxLayout();
    header_->setSpacing(8);
    icon_ = new QLabel(this);
    icon_->setFixedSize(kIconSize, kIconSize);
    icon_->hide();
    header_->addWidget(icon_, 0, Qt::AlignTop);

    QVBoxLayout* titles = new QVBoxLayout();
    titles->setSpacing(0);
    title_ = new QLabel(this);
    QFont title_font = title_->font();
    title_font.setBold(true);
    title_->setFont(title_font);
    title_->setTextFormat(Qt::PlainText);
    subtitle_ = new QLabel(this);
    subtitle_->setTextFormat(Qt::PlainText);
    subtitle_->setForegroundRole(QPalette::PlaceholderText);
    subtitle_->setWordWrap(true);
    subtitle_->hide();
    titles->addWidget(title_);
    titles->addWidget(subtitle_);
    header_->addLayout(titles, 1);

    chip_ = new PluginStatusChip(this);
    header_->addWidget(chip_, 0, Qt::AlignTop);
    outer->addLayout(header_);

    body_ = new QVBoxLayout();
    body_->setContentsMargins(0, 0, 0, 0);
    body_->setSpacing(4);
    outer->addLayout(body_);
}

void PluginCard::setIcon(const QIcon& icon)
{
    icon_->setPixmap(icon.isNull() ? QPixmap() : icon.pixmap(kIconSize, kIconSize));
    icon_->setVisible(!icon.isNull());
}

void PluginCard::setTitle(const QString& title)
{
    title_->setText(title);
    setAccessibleName(title);
}

void PluginCard::setSubtitle(const QString& subtitle)
{
    subtitle_->setText(subtitle);
    subtitle_->setVisible(!subtitle.isEmpty());
}

void PluginCard::setStatus(const QString& text, PluginTheme::Status status)
{
    chip_->setStatus(text, status);
}

void PluginCard::setHeaderWidget(QWidget* widget)
{
    if(header_widget_)
    {
        header_->removeWidget(header_widget_);
        header_widget_->deleteLater();
    }
    header_widget_ = widget;
    if(widget)
    {
        widget->setParent(this);
        header_->addWidget(widget, 0, Qt::AlignTop);
    }
}

void PluginCard::setSelected(bool selected)
{
    if(selected_ != selected)
    {
        selected_ = selected;
        update();
    }
}

void PluginCard::paintEvent(QPaintEvent* /*event*/)
{
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, true);
    const QRectF r = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
    const QColor base = PluginTheme::CardFill(palette());
    painter.setPen(Qt::NoPen);
    painter.setBrush(base);
    painter.drawRoundedRect(r, PluginTheme::kCardRadius, PluginTheme::kCardRadius);
    PluginTheme::PaintCardFrame(painter, r, base, selected_, false, palette(), PluginTheme::kCardRadius);
}
