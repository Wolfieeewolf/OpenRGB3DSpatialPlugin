// SPDX-License-Identifier: GPL-2.0-or-later

package me.wolfi.openrgb;

import com.google.gson.Gson;
import com.google.gson.GsonBuilder;
import net.fabricmc.loader.api.FabricLoader;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;

import java.io.IOException;
import java.io.Reader;
import java.io.Writer;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Path;

public final class OpenRGBSenderConfig
{
    private static final Logger LOGGER = LoggerFactory.getLogger("openrgb-sender");
    private static final Gson GSON = new GsonBuilder().setPrettyPrinting().create();
    private static OpenRGBSenderConfig instance;

    public boolean enabled = true;
    public String host = "127.0.0.1";
    /** OpenRGB's SDK server (OpenRGB's default port). */
    public int port = 6742;
    /** Minecraft's own scale: 1 block = 1 m (true 1:1 with the room). */
    public float blocksPerMeter = 1.0f;
    /** 2 = blocksPerMeter defaults to 1:1 (older files had 4, which squashed heights 4x).
        3 = the mod talks to OpenRGB's SDK server (port 6742), not the old UDP port 9876. */
    public int configVersion = 0;
    /** Room Ambilight: LED colours from six game pictures, sent through OpenRGB's SDK server. */
    public boolean sendRoomSampleFrames = true;
    /** Client ticks between vitals batches (1 = 20 Hz at 20 tps). Room Ambilight goes out per new game picture. */
    public int telemetryTickDivisor = 1;

    public static OpenRGBSenderConfig get()
    {
        if(instance == null)
        {
            instance = new OpenRGBSenderConfig();
            instance.load();
        }
        return instance;
    }

    public void load()
    {
        Path path = configPath();
        if(!Files.isRegularFile(path))
        {
            configVersion = 3;
            clamp();
            return;
        }
        boolean migrated = false;
        try(Reader reader = Files.newBufferedReader(path, StandardCharsets.UTF_8))
        {
            OpenRGBSenderConfig loaded = GSON.fromJson(reader, OpenRGBSenderConfig.class);
            if(loaded != null)
            {
                enabled = loaded.enabled;
                host = loaded.host != null ? loaded.host : host;
                port = loaded.port;
                blocksPerMeter = loaded.blocksPerMeter;
                if(loaded.configVersion < 2)
                {
                    /* Older default was 4 blocks per metre; the game's scale is 1 block = 1 m. */
                    blocksPerMeter = 1.0f;
                    migrated = true;
                }
                if(loaded.configVersion < 3 && port == 9876)
                {
                    port = 6742; /* the old UDP port: now OpenRGB's SDK server */
                    migrated = true;
                }
                configVersion = 3;
                sendRoomSampleFrames = loaded.sendRoomSampleFrames;
                telemetryTickDivisor = loaded.telemetryTickDivisor > 0 ? loaded.telemetryTickDivisor : 1;
            }
        }
        catch(IOException | RuntimeException e)
        {
            LOGGER.warn("Failed to load OpenRGB sender config from {}: {}", path, e.toString());
        }
        clamp();
        if(migrated)
        {
            save();
        }
    }

    public void save()
    {
        clamp();
        Path path = configPath();
        try
        {
            Files.createDirectories(path.getParent());
            try(Writer writer = Files.newBufferedWriter(path, StandardCharsets.UTF_8))
            {
                GSON.toJson(this, writer);
            }
        }
        catch(IOException e)
        {
            LOGGER.warn("Failed to save OpenRGB sender config to {}: {}", path, e.toString());
        }
        OpenRGBSenderMod.linkSettingsChanged();
    }

    public void clamp()
    {
        if(host == null || host.isBlank())
        {
            host = "127.0.0.1";
        }
        host = host.trim();
        port = Math.max(1, Math.min(65535, port));
        blocksPerMeter = Math.max(0.25f, Math.min(16.0f, blocksPerMeter));
        telemetryTickDivisor = Math.max(1, Math.min(20, telemetryTickDivisor));
    }

    private static Path configPath()
    {
        return FabricLoader.getInstance().getConfigDir().resolve("openrgb-minecraft-sender.json");
    }
}
