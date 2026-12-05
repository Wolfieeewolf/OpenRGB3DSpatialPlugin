// SPDX-License-Identifier: GPL-2.0-or-later

#include "PluginCardSection.h"

#include <QEnterEvent>
#include <QGroupBox>
#include <QLayout>
#include "PluginTheme.h"

#include <QHBoxLayout>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QToolButton>
#include <QVBoxLayout>

/* The clickable header row: painted (chevron, title, dot, summary), with the Reset button laid
   out at its right end. */
class PluginCardSectionHeader : public QWidget
{
public:
    explicit PluginCardSectionHeader(PluginCardSection* section)
        : QWidget(section), section_(section)
    {
        setFixedHeight(PluginTheme::kSectionHeaderHeight);
        setCursor(Qt::PointingHandCursor);
        setFocusPolicy(Qt::TabFocus);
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

    void mousePressEvent(QMouseEvent* event) override
    {
        if(event->button() == Qt::LeftButton)
        {
            section_->setExpanded(!section_->isExpanded());
            event->accept();
            return;
        }
        QWidget::mousePressEvent(event);
    }

    void keyPressEvent(QKeyEvent* event) override
    {
        if(event->key() == Qt::Key_Space || event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter)
        {
            section_->setExpanded(!section_->isExpanded());
            event->accept();
            return;
        }
        QWidget::keyPressEvent(event);
    }

    void paintEvent(QPaintEvent* /*event*/) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing, true);
        const QPalette& pal = palette();

        /* Divider above every section. */
        painter.setPen(QPen(PluginTheme::Line(pal, 40, 55), 1.0));
        painter.drawLine(QPointF(0, 0.5), QPointF(width(), 0.5));

        const qreal mid = height() / 2.0;
        int x = 2;

        /* Chevron: right when folded, down when open. */
        QPainterPath chevron;
        if(section_->expanded_)
        {
            chevron.moveTo(x, mid - 2);
            chevron.lineTo(x + 4, mid + 2);
            chevron.lineTo(x + 8, mid - 2);
        }
        else
        {
            chevron.moveTo(x + 2, mid - 4);
            chevron.lineTo(x + 6, mid);
            chevron.lineTo(x + 2, mid + 4);
        }
        painter.setPen(QPen(PluginTheme::MutedText(pal), 1.4, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        painter.setBrush(Qt::NoBrush);
        painter.drawPath(chevron);
        x += 16;

        /* Title. */
        QFont title_font = font();
        title_font.setBold(true);
        painter.setFont(title_font);
        painter.setPen(pal.color(QPalette::WindowText));
        const int title_w = QFontMetrics(title_font).horizontalAdvance(section_->title_);
        painter.drawText(QRect(x, 0, title_w, height()), Qt::AlignVCenter | Qt::AlignLeft, section_->title_);
        x += title_w + 8;

        /* Changed dot. */
        if(section_->changed_)
        {
            painter.setPen(Qt::NoPen);
            painter.setBrush(PluginTheme::Accent(pal));
            painter.drawEllipse(QPointF(x + 3, mid), 3.0, 3.0);
            x += 12;
        }

        /* Summary, right-aligned in what's left (left of the Reset button). */
        int right = width() - 2;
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

        if(hasFocus())
        {
            painter.setPen(QPen(PluginTheme::Accent(pal), 1.0, Qt::DotLine));
            painter.setBrush(Qt::NoBrush);
            painter.drawRoundedRect(QRectF(rect()).adjusted(1.5, 2.5, -1.5, -1.5), 3.0, 3.0);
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
    header_layout->setContentsMargins(0, 0, 0, 0);
    header_layout->addStretch(1);
    reset_ = new QToolButton(header_);
    reset_->setText(tr("Reset"));
    reset_->setToolTip(tr("Put this section's settings back to their defaults"));
    reset_->setAutoRaise(true);
    reset_->setCursor(Qt::ArrowCursor);
    reset_->hide();
    header_layout->addWidget(reset_, 0, Qt::AlignVCenter);
    connect(reset_, &QToolButton::clicked, this, &PluginCardSection::resetRequested);
    outer->addWidget(header_);

    body_host_ = new QWidget(this);
    body_ = new QVBoxLayout(body_host_);
    body_->setContentsMargins(16, 2, 0, 8);
    body_->setSpacing(4);
    body_host_->hide();
    outer->addWidget(body_host_);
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

void PluginCardSection::setFlat(bool flat)
{
    header_->setVisible(!flat);
    body_->setContentsMargins(flat ? 0 : 16, flat ? 0 : 2, 0, flat ? 0 : 8);
    if(flat)
    {
        setExpanded(true);
    }
}

void PluginCardSection::setHeaderToolTip(const QString& tip)
{
    header_->setToolTip(tip);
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

void PluginCardSection::setExpanded(bool expanded)
{
    if(expanded_ == expanded)
    {
        return;
    }
    expanded_ = expanded;
    body_host_->setVisible(expanded);
    header_->update();
    emit expandedChanged(expanded);
}
