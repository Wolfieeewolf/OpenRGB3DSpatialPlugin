// SPDX-License-Identifier: GPL-2.0-or-later

package me.wolfi.openrgb;

import java.util.ArrayList;
import java.util.List;
import java.util.Locale;
import net.minecraft.client.Minecraft;
import net.minecraft.client.gui.GuiGraphicsExtractor;
import net.minecraft.client.gui.components.AbstractSliderButton;
import net.minecraft.client.gui.components.AbstractWidget;
import net.minecraft.client.gui.components.Button;
import net.minecraft.client.gui.components.CycleButton;
import net.minecraft.client.gui.components.Tooltip;
import net.minecraft.client.gui.screens.Screen;
import net.minecraft.network.chat.Component;

/**
 * Mod Menu screen. Status: live lights, how Room Ambilight is doing, the front game picture and
 * the colours going to the LEDs. Settings: the switches that belong to the mod (the look is set in
 * OpenRGB).
 */
public class OpenRGBConfigScreen extends Screen
{
    private static final int GREEN = 0xFF3FBF5F;
    private static final int GREY = 0xFF7A7A7A;
    private static final int TEXT = 0xFFFFFFFF;
    private static final int MUTED = 0xFFA8A8A8;
    private static final int PANEL = 0xA0101010;

    private final Screen parent;
    private final OpenRGBSenderConfig config;
    /* The settings when the screen opened: put back unless Done is pressed. */
    private final boolean openedEnabled;
    private final boolean openedRoom;
    private final int openedTickDivisor;
    private boolean saved;
    private boolean statusTab = true;
    private final List<AbstractWidget> settingsWidgets = new ArrayList<>();
    private Button statusButton;
    private Button settingsButton;

    /* LED frames per second from two readings a second apart. */
    private long rateFrames;
    private long rateAtMs;
    private int framesPerSecond;

    public OpenRGBConfigScreen(Screen parent)
    {
        super(Component.literal("OpenRGB 3D Spatial — Minecraft"));
        this.parent = parent;
        this.config = OpenRGBSenderConfig.get();
        openedEnabled = config.enabled;
        openedRoom = config.sendRoomSampleFrames;
        openedTickDivisor = config.telemetryTickDivisor;
    }

    private int contentWidth()
    {
        return Math.min(420, width - 20);
    }

    private int left()
    {
        return width / 2 - contentWidth() / 2;
    }

    @Override
    protected void init()
    {
        settingsWidgets.clear();
        final int w = contentWidth();
        final int x = left();
        final int tabW = (w - 4) / 2;
        statusButton = addRenderableWidget(Button.builder(Component.literal("Status"), b -> showTab(true))
                .bounds(x, 22, tabW, 20).build());
        settingsButton = addRenderableWidget(Button.builder(Component.literal("Settings"), b -> showTab(false))
                .bounds(x + tabW + 4, 22, tabW, 20).build());

        int y = 56;
        final CycleButton<Boolean> telemetry = CycleButton.onOffBuilder(config.enabled)
                .create(x, y, w, 20, Component.literal("Send to OpenRGB"), (btn, val) -> config.enabled = val);
        telemetry.setTooltip(Tooltip.create(Component.literal(
                "Everything: vitals, damage and Room Ambilight. Off = the mod does nothing.")));
        settingsWidgets.add(addRenderableWidget(telemetry));
        y += 24;
        final CycleButton<Boolean> room = CycleButton.onOffBuilder(config.sendRoomSampleFrames)
                .create(x, y, w, 20, Component.literal("Room Ambilight"), (btn, val) -> config.sendRoomSampleFrames = val);
        room.setTooltip(Tooltip.create(Component.literal(
                "Room colours from the game pictures around you. Off = vitals and damage only.")));
        settingsWidgets.add(addRenderableWidget(room));
        y += 24;
        settingsWidgets.add(addRenderableWidget(new IntSlider(x, y, w, "Vitals every", 1, 20, config.telemetryTickDivisor,
                " tick(s)", v -> config.telemetryTickDivisor = v,
                "How often health, hunger, air and pose are sent (20 ticks = 1 second). Higher = less traffic.")));

        final int by = height - 28;
        addRenderableWidget(Button.builder(Component.literal("Done"), b -> closeAndSave())
                .bounds(x, by, (w - 4) / 2, 20).build());
        addRenderableWidget(Button.builder(Component.literal("Cancel"), b -> onClose())
                .bounds(x + (w - 4) / 2 + 4, by, (w - 4) / 2, 20).build());
        showTab(statusTab);
    }

    private void showTab(boolean status)
    {
        statusTab = status;
        for(AbstractWidget wdg : settingsWidgets)
        {
            wdg.visible = !status;
            wdg.active = !status;
        }
        statusButton.active = !status;
        settingsButton.active = status;
    }

    @Override
    public void extractRenderState(final GuiGraphicsExtractor g, final int mouseX, final int mouseY, final float a)
    {
        super.extractRenderState(g, mouseX, mouseY, a);
        g.centeredText(font, title, width / 2, 8, TEXT);
        if(statusTab)
        {
            drawStatus(g);
        }
        else
        {
            final int x = left();
            final int y = 56 + 24 * 3 + 6;
            g.text(font, "Facing, picture size and read-back size are set in OpenRGB:", x, y, MUTED);
            g.text(font, "Minecraft effect → Room Ambilight.", x, y + 11, MUTED);
        }
    }

    private void drawStatus(GuiGraphicsExtractor g)
    {
        final int x = left();
        final int w = contentWidth();
        int y = 52;
        final OpenRGBSenderMod.LiveStats s = OpenRGBSenderMod.liveStats();

        final long now = System.currentTimeMillis();
        if(rateAtMs == 0 || now - rateAtMs >= 1000)
        {
            if(rateAtMs != 0)
            {
                framesPerSecond = (int)Math.round((s.framesSent - rateFrames) * 1000.0 / (now - rateAtMs));
            }
            rateAtMs = now;
            rateFrames = s.framesSent;
        }
        final boolean sending = config.enabled && config.sendRoomSampleFrames && framesPerSecond > 0;

        int lx = x;
        lx = light(g, lx, y, s.link == OpenRGBSdkLink.State.CONNECTED, "OpenRGB link");
        lx = light(g, lx + 14, y, s.picturesOn && s.picturesPerSecond > 0, "Game pictures");
        light(g, lx + 14, y, sending, "Sending to LEDs");
        y += 16;

        if(s.link == OpenRGBSdkLink.State.NO_SERVER)
        {
            g.text(font, "Can't reach OpenRGB: in OpenRGB, open the SDK Server tab and press Start Server.", x, y, MUTED);
            return;
        }
        if(s.link == OpenRGBSdkLink.State.NO_PLUGIN)
        {
            g.text(font, "OpenRGB is running, but the OpenRGB 3D Spatial plugin is not loaded in it.", x, y, MUTED);
            return;
        }
        if(!s.linked)
        {
            g.text(font, "Waiting for OpenRGB: add Room Ambilight to the effect stack and start it.", x, y, MUTED);
            return;
        }
        String asked = String.format(Locale.US, "Pictures %d×%d, read back at %d×%d", s.pictureSize, s.pictureSize,
                s.readSize, s.readSize);
        if(Math.abs(s.headingDeg) > 0.05f)
        {
            asked += String.format(Locale.US, " · facing %.0f°", s.headingDeg);
        }
        g.text(font, asked, x, y, MUTED);
        y += 12;
        g.text(font, String.format(Locale.US, "%d pictures a second (each side %.1f×), %.1f ms each · %d LED updates a second",
                s.picturesPerSecond, s.picturesPerSecond / 6.0, s.msPerPicture, framesPerSecond), x, y, TEXT);
        y += 16;

        /* The front picture */
        final int thumb = Math.min(Math.min(w, 160), height - y - 40);
        if(thumb > 24)
        {
            g.fill(x - 2, y - 2, x + thumb + 2, y + thumb + 2, PANEL);
            if(s.front != null)
            {
                drawPicture(g, s.front, x, y, thumb, thumb);
                g.outline(x, y, thumb, thumb, 0x60FFFFFF);
                g.text(font, "Front", x + 3, y + 3, TEXT);
            }
            else
            {
                g.text(font, "No pictures yet", x + 6, y + thumb / 2 - 4, MUTED);
            }
        }

        /* LED colours, as sent */
        final int sx = x + Math.max(thumb, 0) + 10;
        final int sw = x + w - sx;
        if(sw >= 40 && s.leds > 0)
        {
            g.text(font, "LEDs", sx, y, MUTED);
            final int cell = 6;
            final int perRow = Math.max(1, (sw + 1) / (cell + 1));
            final int maxRows = Math.max(1, (Math.max(thumb, 60) - 12) / (cell + 1));
            for(int i = 0; i < s.leds && i / perRow < maxRows; i++)
            {
                final int cx = sx + (i % perRow) * (cell + 1);
                final int cy = y + 12 + (i / perRow) * (cell + 1);
                g.fill(cx, cy, cx + cell, cy + cell, ledColour(s.ledRgba, i));
            }
        }
    }

    private int light(GuiGraphicsExtractor g, int x, int y, boolean on, String label)
    {
        g.fill(x, y + 1, x + 7, y + 8, on ? GREEN : GREY);
        g.text(font, label, x + 11, y, on ? TEXT : MUTED);
        return x + 11 + font.width(label);
    }

    /** A game picture, in cells (row 0 of the picture is its bottom). */
    private static void drawPicture(GuiGraphicsExtractor g, SixViewCapture.Picture f, int x, int y, int w, int h)
    {
        final int cell = 3;
        for(int cy = 0; cy < h; cy += cell)
        {
            final int row = Math.min(f.height - 1, Math.max(0, f.height - 1 - (cy + cell / 2) * f.height / h));
            for(int cx = 0; cx < w; cx += cell)
            {
                final int col = Math.min(f.width - 1, (cx + cell / 2) * f.width / w);
                final int o = (row * f.width + col) * 4;
                final int argb = 0xFF000000 | ((f.rgba[o] & 0xFF) << 16) | ((f.rgba[o + 1] & 0xFF) << 8) | (f.rgba[o + 2] & 0xFF);
                g.fill(x + cx, y + cy, Math.min(x + w, x + cx + cell), Math.min(y + h, y + cy + cell), argb);
            }
        }
    }

    private static int ledColour(byte[] rgba, int i)
    {
        final int o = i * 4;
        if(o + 3 >= rgba.length)
        {
            return 0xFF000000;
        }
        return 0xFF000000 | ((rgba[o] & 0xFF) << 16) | ((rgba[o + 1] & 0xFF) << 8) | (rgba[o + 2] & 0xFF);
    }

    private void closeAndSave()
    {
        config.save();
        saved = true;
        onClose();
    }

    @Override
    public void onClose()
    {
        if(!saved)
        {
            config.enabled = openedEnabled;
            config.sendRoomSampleFrames = openedRoom;
            config.telemetryTickDivisor = openedTickDivisor;
        }
        Minecraft.getInstance().gui.setScreen(parent);
    }

    /** Whole-number slider with a label and unit. */
    private static final class IntSlider extends AbstractSliderButton
    {
        private final String label;
        private final int min;
        private final int max;
        private final String unit;
        private final java.util.function.IntConsumer apply;

        IntSlider(int x, int y, int w, String label, int min, int max, int value, String unit,
                  java.util.function.IntConsumer apply, String tooltip)
        {
            super(x, y, w, 20, Component.empty(), (Math.max(min, Math.min(max, value)) - min) / (double)(max - min));
            this.label = label;
            this.min = min;
            this.max = max;
            this.unit = unit;
            this.apply = apply;
            setTooltip(Tooltip.create(Component.literal(tooltip)));
            updateMessage();
        }

        private int current()
        {
            return min + (int)Math.round(value * (max - min));
        }

        @Override
        protected void updateMessage()
        {
            setMessage(Component.literal(label + ": " + current() + unit));
        }

        @Override
        protected void applyValue()
        {
            apply.accept(current());
        }
    }
}
