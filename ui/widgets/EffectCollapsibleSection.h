// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef EFFECTCOLLAPSIBLESECTION_H
#define EFFECTCOLLAPSIBLESECTION_H

#include "PluginCardSection.h"

/** The older name for a folding card section; kept so existing panels need no changes.
    Unlike PluginCardSection it starts open, as it always did. */
class EffectCollapsibleSection : public PluginCardSection
{
    Q_OBJECT

public:
    explicit EffectCollapsibleSection(const QString& title,
                                      const QString& tooltip = QString(),
                                      QWidget* parent = nullptr);

    QVBoxLayout* bodyLayout() const { return body(); }
};

#endif
