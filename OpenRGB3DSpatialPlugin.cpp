// SPDX-License-Identifier: GPL-2.0-or-later

#include "OpenRGB3DSpatialPlugin.h"
#include "OpenRGB3DSpatialTab.h"
#include "FolderVolumeEffect.h"
#include "PlayerEngines.h"
#include "Game/GameTelemetryBridge.h"
#include "Game/GameLightingBridge.h"
#include "Game/AmbxHapticsOutput.h"
#include "Game/GameWrapperSdk.h"
#include "MovieSyncListener.h"
#include "ResourceManagerCallback.h"
#include "ProfileManager.h"
#include "PluginLog.h"
#include "DeviceLedSender.h"
#include "gpu/GpuSupport.h"

#include <QApplication>
#include <QMetaObject>
#include <QSizePolicy>
#include <QThread>
#include <QtGlobal>
#include <cstdio>
#include <utility>

OpenRGBPluginAPIInterface* OpenRGB3DSpatialPlugin::APIPointer = nullptr;

OpenRGBPluginAPIInterface* g_3dspatial_plugin_api = nullptr;

/* Turning a plugin off unloads its library, so what must survive until it is turned on again is
   kept on the application object. It is gone when OpenRGB closes. */
static const char* const kSessionProperty = "OpenRGB3DSpatialPluginSession";

template<typename Fn>
static void RunOnUiThread(QObject* obj, Fn&& fn)
{
    if(!obj)
    {
        return;
    }

    if(QThread::currentThread() == obj->thread())
    {
        fn();
    }
    else
    {
        QMetaObject::invokeMethod(obj, std::forward<Fn>(fn), Qt::BlockingQueuedConnection);
    }
}

OpenRGB3DSpatialPlugin::OpenRGB3DSpatialPlugin() = default;

OpenRGB3DSpatialPlugin::~OpenRGB3DSpatialPlugin() = default;

OpenRGBPluginInfo OpenRGB3DSpatialPlugin::GetPluginInfo()
{
    OpenRGBPluginInfo info;

    info.Name           = "OpenRGB 3D Spatial LED Control";
    info.Description    = "Organize and control RGB devices in a 3D grid with spatial effects";
    info.Version        = VERSION_STRING;
    info.Commit         = GIT_COMMIT_ID;
    info.URL            = "https://github.com/Wolfieeewolf/OpenRGB3DSpatialPlugin";

    info.Label          = "Spatial";
    info.Location       = OPENRGB_PLUGIN_LOCATION_TOP;

    info.Icon.load(":/images/OpenRGB3DSpatialPlugin.png");

    return info;
}

unsigned int OpenRGB3DSpatialPlugin::GetPluginAPIVersion()
{
    return OPENRGB_PLUGIN_API_VERSION;
}

void OpenRGB3DSpatialPlugin::Load(OpenRGBPluginAPIInterface* plugin_api_ptr)
{
    APIPointer             = plugin_api_ptr;
    g_3dspatial_plugin_api = plugin_api_ptr;

    /* One line that says what this build expects, for install troubleshooting (Linux distro
       OpenRGB builds use the system Qt; a plugin built for another Qt misbehaves or crashes). */
    LOG_INFO("[OpenRGB3DSpatialPlugin] %s loaded: built with Qt %s, running Qt %s, plugin API %u",
             VERSION_STRING, QT_VERSION_STR, qVersion(), (unsigned int)OPENRGB_PLUGIN_API_VERSION);
    if(!GpuSupport::QtMatches())
    {
        LOG_WARNING("[OpenRGB3DSpatialPlugin] Qt mismatch: this plugin was built for Qt %s but OpenRGB runs "
                    "Qt %s, so parts of the 3D drawing are off. Rebuild for your system "
                    "(scripts/install-linux-user.sh on Linux) or use the matching release.",
                    QT_VERSION_STR, qVersion());
    }

    if(!game_lighting_bridge)
    {
        game_lighting_bridge = std::make_unique<GameLightingBridge>();
    }
    game_lighting_bridge->Register(APIPointer);
    AmbxHapticsOutput::Start(APIPointer);
    DeviceLedSender::Start();

    RegisterFolderVolumeEffects();
    RegisterPlayerEngines();

    ui = new OpenRGB3DSpatialTab(APIPointer);
    ui->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);

    const QByteArray session = qApp->property(kSessionProperty).toByteArray();
    if(!session.isEmpty())
    {
        ui->RestoreSessionLater(nlohmann::json::parse(session.constData(), nullptr, false));
        qApp->setProperty(kSessionProperty, QVariant());
    }
}

QWidget* OpenRGB3DSpatialPlugin::GetWidget()
{
    return ui;
}

QMenu* OpenRGB3DSpatialPlugin::GetTrayMenu()
{
    return nullptr;
}

void OpenRGB3DSpatialPlugin::Unload()
{
    AmbxHapticsOutput::Stop(); /* fans and rumble off */

    if(ui)
    {
        const nlohmann::json session = ui->SessionState();
        if(session.is_object())
        {
            qApp->setProperty(kSessionProperty, QByteArray::fromStdString(
                session.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace)));
        }
    }

    /* OpenRGB only takes the tab out of its window and never deletes it. Left alive, its timers and
       3D view keep running inside OpenRGB after the plugin is gone. Its destructor saves settings. */
    delete ui;
    ui = nullptr;

    DeviceLedSender::Shutdown();
    GameTelemetryBridge::SetWanted(false); /* drop the game's SDK packets from here on */

    if(game_lighting_bridge)
    {
        game_lighting_bridge->Unregister(APIPointer);
        game_lighting_bridge.reset();
    }
}

void OpenRGB3DSpatialPlugin::OnProfileAboutToLoad()
{
    RunOnUiThread(ui, [this]()
    {
        if(ui)
        {
            ui->OnProfileAboutToLoad();
        }
    });
}

void OpenRGB3DSpatialPlugin::OnProfileLoad(nlohmann::json profile_data)
{
    RunOnUiThread(ui, [this, data = std::move(profile_data)]() mutable
    {
        if(ui)
        {
            ui->OnProfileLoad(data);
        }
    });
}

nlohmann::json OpenRGB3DSpatialPlugin::OnProfileSave()
{
    nlohmann::json result = nlohmann::json::object();
    RunOnUiThread(ui, [this, &result]()
    {
        if(ui)
        {
            result = ui->OnProfileSave();
        }
    });
    return result;
}

/* OpenRGB's SDK server: plugin-specific packets from SDK clients (the Minecraft mod). Runs on the
   server's client threads; the game bridge is thread-safe. */
unsigned char* OpenRGB3DSpatialPlugin::OnSDKCommand(unsigned int pkt_id, unsigned char* pkt_data, unsigned int* pkt_size)
{
    if(pkt_id == MovieSync::kSdkRequest)
    {
        return MovieSync::ScriptListener::HandleSdkRequest(pkt_data, pkt_size);
    }
    if(unsigned char* gw = GameWrapperSdk::HandleSdkCommand(pkt_id, pkt_data, pkt_size))
    {
        return gw;
    }
    return GameTelemetryBridge::HandleSdkCommand(pkt_id, pkt_data, pkt_size);
}

void OpenRGB3DSpatialPlugin::ProfileManagerUpdated(unsigned int update_reason)
{
    if(!ui)
    {
        return;
    }

    if(update_reason == PROFILEMANAGER_UPDATE_REASON_ACTIVE_PROFILE_CHANGED)
    {
        QMetaObject::invokeMethod(ui, "TryAttachMissingLayoutControllers", Qt::QueuedConnection);
    }
}

void OpenRGB3DSpatialPlugin::ResourceManagerUpdated(unsigned int update_reason)
{
    /* OpenRGB's rule: release controllers on DETECTION_STARTED (they may be freed after).
       DEVICE_LIST_UPDATED too: when a device is unplugged (or drops off USB) OpenRGB signals it
       and then deletes that controller at once, with no rescan around it. The LED sender threads
       stop here (before the delete) and start again once the scene has the new devices. */
    if(update_reason == RESOURCEMANAGER_UPDATE_REASON_DETECTION_STARTED
       || update_reason == RESOURCEMANAGER_UPDATE_REASON_DEVICE_LIST_UPDATED)
    {
        DeviceLedSender::Pause();
        AmbxHapticsOutput::Pause();
    }

    const bool list_settled = update_reason == RESOURCEMANAGER_UPDATE_REASON_DEVICE_LIST_UPDATED
                           || update_reason == RESOURCEMANAGER_UPDATE_REASON_DETECTION_COMPLETE;
    if(list_settled)
    {
        AmbxHapticsOutput::Resume();
    }

    if(!APIPointer || !ui)
    {
        if(list_settled)
        {
            DeviceLedSender::Resume();
        }
        return;
    }

    if(list_settled)
    {
        QMetaObject::invokeMethod(ui, "UpdateDeviceList", Qt::QueuedConnection);
        OpenRGB3DSpatialTab::OnOpenRgbDetectionEnded(ui);
        QMetaObject::invokeMethod(ui, "TryAttachMissingLayoutControllers", Qt::QueuedConnection);
        /* Queued after the rebuild above, so senders only ever get the new devices. */
        QMetaObject::invokeMethod(ui, []() { DeviceLedSender::Resume(); }, Qt::QueuedConnection);
    }
}

void OpenRGB3DSpatialPlugin::SettingsManagerUpdated(unsigned int /*update_reason*/)
{
}
