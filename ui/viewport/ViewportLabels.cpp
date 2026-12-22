// SPDX-License-Identifier: GPL-2.0-or-later

#include "ViewportLabels.h"

#include "gpu/GpuSupport.h"

#include <QCoreApplication>
#include <QLabel>
#include <QPainter>
#include <QVBoxLayout>

void AddQtMismatchNote(QWidget* view)
{
    if(GpuSupport::QtMatches())
    {
        return;
    }
    QLabel* note = new QLabel(QCoreApplication::translate("ViewportLabels", "No 3D picture: this plugin was built for Qt %1, but OpenRGB runs Qt %2.").arg(QStringLiteral(QT_VERSION_STR), QString::fromLatin1(qVersion())), view);
    note->setAlignment(Qt::AlignCenter);
    note->setWordWrap(true);
    note->setAutoFillBackground(true);
    QVBoxLayout* layout = new QVBoxLayout(view);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(note);
}

ViewportLabels::ViewportLabels(QWidget* view) : QWidget(view)
{
    setAttribute(Qt::WA_TransparentForMouseEvents);
    setFocusPolicy(Qt::NoFocus);
}

QFont ViewportLabels::LabelFont()
{
    return QFont(QStringLiteral("Arial"), 10, QFont::Bold);
}

void ViewportLabels::SetLabels(std::vector<Label> labels)
{
    const QRect area = parentWidget()->rect();
    if(geometry() != area)
    {
        setGeometry(area);
    }
    if(labels == labels_)
    {
        return;
    }
    labels_ = std::move(labels);
    update();
}

void ViewportLabels::paintEvent(QPaintEvent* /*event*/)
{
    if(labels_.empty())
    {
        return;
    }
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setFont(LabelFont());
    for(const Label& label : labels_)
    {
        int align = Qt::AlignLeft | Qt::AlignTop;
        if(label.on_panel)
        {
            painter.setPen(Qt::NoPen);
            painter.setBrush(QColor(20, 24, 30, 205));
            painter.drawRoundedRect(label.box, 5.0, 5.0);
            align = Qt::AlignCenter;
        }
        painter.setPen(label.color);
        painter.drawText(label.box, align | Qt::TextDontClip, label.text);
    }
}
