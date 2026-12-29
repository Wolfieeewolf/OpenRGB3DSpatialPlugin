// SPDX-License-Identifier: GPL-2.0-or-later

#include "PressesUi.h"
#include "EffectCheckRow.h"
#include "EffectLabeledComboRow.h"
#include "EffectSliderRow.h"
#include "EffectUiRows.h"
#include "EffectUiSync.h"
#include "Presses.h"
#include "ReactiveInputManager.h"

#include <QCheckBox>
#include <QComboBox>
#include <QSignalBlocker>

static constexpr const char* kKeyboardCheck = "listenKeyboardCheck";
static constexpr const char* kMouseCheck    = "listenMouseCheck";
static constexpr const char* kGamepadCheck  = "listenGamepadCheck";
static constexpr const char* kStartsRow     = "pressStartsRow";
static constexpr const char* kRepeatRow     = "pressRepeatRow";

static QString PerSecond(int deci_hz)
{
    return QStringLiteral("%1 / s").arg(deci_hz / 10.0, 0, 'f', 1);
}

static void AppendListenRow(QVBoxLayout* layout, const char* name, const QString& text, bool* on, const QString& tip,
                            QObject* owner, const std::function<void()>& on_changed)
{
    EffectCheckRow* const row = EffectUiRows::AppendCheckRow(layout, text, *on, tip);
    row->checkBox()->setObjectName(QLatin1String(name));
    row->bindToggled(owner, [on](bool now) { *on = now; }, on_changed);
}

static void ShowRepeatRow(QWidget* host, int starts)
{
    if(EffectSliderRow* const row = EffectUiSync::sliderRow(host, kRepeatRow))
    {
        row->setVisible(starts == Presses::WhileHeld);
    }
}

void PressesUi::AppendSection(QVBoxLayout* layout, Presses& presses, QObject* owner, const std::function<void()>& on_changed)
{
    EffectUiRows::AppendSectionBody(layout, QStringLiteral("Keys and buttons"));

    ReactiveInputManager* const input = ReactiveInputManager::instance();
    QCheckBox* const allow = EffectUiRows::AppendCheckRow(
        layout, QStringLiteral("Allow reading keys and buttons"), input->isInputAllowed(),
        QStringLiteral("For all Reactive effects. Off: the plugin never reads your keyboard, mouse or gamepad, and "
                       "Reactive effects stay dark."))->checkBox();
    QObject::connect(allow, &QCheckBox::toggled, input, [input](bool on) { input->setInputAllowed(on); });
    QObject::connect(input, &ReactiveInputManager::inputAllowedChanged, allow, [allow](bool on) {
        const QSignalBlocker block(allow);
        allow->setChecked(on);
    });

    AppendListenRow(layout, kKeyboardCheck, QStringLiteral("Keyboard"), &presses.keyboard,
                    QStringLiteral("Keys, from their own light on the keyboard or keypad."), owner, on_changed);
    AppendListenRow(layout, kMouseCheck, QStringLiteral("Mouse"), &presses.mouse,
                    QStringLiteral("The left, right and middle mouse button, from their own light."), owner, on_changed);
    AppendListenRow(layout, kGamepadCheck, QStringLiteral("Gamepad"), &presses.gamepad,
                    QStringLiteral("Gamepad buttons, from their own light."), owner, on_changed);

    EffectLabeledComboRow* const starts_row = EffectUiRows::AppendComboRow(layout, QStringLiteral("Starts:"));
    starts_row->setObjectName(QLatin1String(kStartsRow));
    QComboBox* const starts = starts_row->combo();
    starts->addItems({QStringLiteral("When pressed"), QStringLiteral("When let go"), QStringLiteral("Again and again while held")});
    starts->setCurrentIndex(presses.starts);

    EffectSliderRow* const repeat = EffectUiRows::AppendSliderRow(
        layout, QStringLiteral("How often:"), Presses::kMinRepeatDeciHz, Presses::kMaxRepeatDeciHz, presses.repeats_deci_hz,
        QStringLiteral("How often a key you hold starts again. At most 3 times a second: faster would strobe."));
    repeat->setObjectName(QLatin1String(kRepeatRow));
    repeat->bindValueChanged(owner, [&presses](int value) { presses.repeats_deci_hz = value; }, PerSecond, on_changed);
    repeat->setVisible(presses.starts == Presses::WhileHeld);
    QObject::connect(starts, &QComboBox::currentIndexChanged, owner, [&presses, repeat, on_changed](int index) {
        presses.starts = index;
        repeat->setVisible(index == Presses::WhileHeld);
        on_changed();
    });

    EffectUiRows::AppendInfoLabel(
        layout,
        QStringLiteral("While this effect plays, the plugin sees what you press on the devices ticked above, "
                       "in any app, to know where to start the light. The effect only learns where it was, not which "
                       "key. Presses are never saved, logged or sent anywhere, and nothing is read while the effect "
                       "is stopped. Keys typed in password fields are ignored (on Linux, in apps that support "
                       "accessibility). Other private text, such as card numbers or a password typed in a terminal, "
                       "looks like any other text and cannot be detected."));
#if defined(__linux__)
    EffectUiRows::AppendInfoLabel(
        layout,
        QStringLiteral("Linux: needs your user in the \"input\" group (sudo usermod -aG input $USER, then log "
                       "out and back in). That group lets any program you run read the keyboard, not just "
                       "OpenRGB. Reading pauses while the screen is locked."));
#elif defined(__APPLE__)
    EffectUiRows::AppendInfoLabel(layout, QStringLiteral("macOS: key and button presses aren't available yet."));
#endif
}

void PressesUi::Sync(QWidget* host, const Presses& presses)
{
    EffectUiSync::setCheckBox(host, kKeyboardCheck, presses.keyboard);
    EffectUiSync::setCheckBox(host, kMouseCheck, presses.mouse);
    EffectUiSync::setCheckBox(host, kGamepadCheck, presses.gamepad);
    EffectUiSync::setComboIndex(host, kStartsRow, presses.starts);
    EffectUiSync::setSliderValue(host, kRepeatRow, presses.repeats_deci_hz, PerSecond);
    ShowRepeatRow(host, presses.starts);
}
