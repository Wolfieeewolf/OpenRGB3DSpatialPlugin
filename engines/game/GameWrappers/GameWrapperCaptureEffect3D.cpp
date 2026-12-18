// SPDX-License-Identifier: GPL-2.0-only

#include "GameWrapperCaptureEffect3D.h"
#include "GameArtLookup.h"
#include "Game/GameLightingBridge.h"
#include "Game/GameLightingFormat.h"
#include "EffectUiRows.h"
#include "GpuRoomGridOverlay.h"
#include "SpatialOffscreenGlPool.h"
#include "RGBController.h"
#include "ControllerDisplayUtils.h"
#include "LEDPosition3D.h"
#include "SpatialLighting/SpatialLightingSceneProvider.h"

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QColor>
#include <QComboBox>
#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QResizeEvent>
#include <QPixmap>
#include <QFrame>
#include <QKeySequence>
#include <QLabel>
#include <QMenu>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QShortcut>
#include <QSpinBox>
#include <QSignalBlocker>
#include <QSizePolicy>
#include <QTimer>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

REGISTER_EFFECT_3D(GameWrapperCaptureEffect3D);

namespace
{

QString AmbxAsideDir()
{
    QString base = QString::fromLocal8Bit(qgetenv("LOCALAPPDATA"));
    if(base.isEmpty())
    {
        base = QDir::homePath() + QStringLiteral("/AppData/Local");
    }
    return QDir::toNativeSeparators(base + QStringLiteral("/OpenRGB/ambx"));
}

bool AmbxAsideHas(const QString& file_name)
{
    return QFileInfo::exists(AmbxAsideDir() + QDir::separator() + file_name);
}

/** True when CamBXCOM InprocServer32 is our COM DLL and the file still exists. */
bool AmbxComLooksInstalled()
{
#ifdef _WIN32
    HKEY key = nullptr;
    const wchar_t* path =
        L"SOFTWARE\\Classes\\WOW6432Node\\CLSID\\{8C779023-BD0E-43A0-A876-C4A54E0A7D5C}\\InprocServer32";
    if(RegOpenKeyExW(HKEY_LOCAL_MACHINE, path, 0, KEY_READ, &key) != ERROR_SUCCESS)
    {
        path = L"SOFTWARE\\Classes\\CLSID\\{8C779023-BD0E-43A0-A876-C4A54E0A7D5C}\\InprocServer32";
        if(RegOpenKeyExW(HKEY_LOCAL_MACHINE, path, 0, KEY_READ, &key) != ERROR_SUCCESS)
        {
            return false;
        }
    }
    wchar_t buf[MAX_PATH]{};
    DWORD type = 0;
    DWORD bytes = sizeof(buf);
    const LONG st = RegQueryValueExW(key, nullptr, nullptr, &type, reinterpret_cast<LPBYTE>(buf), &bytes);
    RegCloseKey(key);
    if(st != ERROR_SUCCESS || (type != REG_SZ && type != REG_EXPAND_SZ))
    {
        return false;
    }
    const QString val = QDir::toNativeSeparators(QString::fromWCharArray(buf));
    const QFileInfo fi(val);
    if(!fi.exists())
    {
        return false;
    }
    /* Prefer durable aside path; also accept any our-named DLL (old build-tree regs). */
    if(fi.fileName().compare(QStringLiteral("amBX_InterfacesCOM.dll"), Qt::CaseInsensitive) != 0)
    {
        return false;
    }
    return val.contains(QStringLiteral("OpenRGB"), Qt::CaseInsensitive)
           || AmbxAsideHas(QStringLiteral("amBX_InterfacesCOM.dll"));
#else
    return false;
#endif
}

QString AmbxInstallCommand()
{
    return QStringLiteral(
        "powershell -ExecutionPolicy Bypass -File .\\tools\\game_wrappers\\ambx\\install_ambx_bridge.ps1 -Mode local");
}

} // namespace

/** Live Chroma channel matrix preview (not a full OpenRGB device view). */
class ChromaGridPreview : public QWidget
{
public:
    explicit ChromaGridPreview(QWidget* parent = nullptr)
        : QWidget(parent)
    {
        setToolTip(QStringLiteral("Live Chroma LED grid for this game channel (mouse / keyboard / menu)."));
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        setMinimumHeight(28);
        setMaximumHeight(48);
        setFixedHeight(36);
    }

    void setFromSample(const GameLightingBridge::DeviceSample& sample)
    {
        const int rows = sample.active && sample.has_grid ? (int)sample.grid_rows : (sample.active ? 1 : 0);
        const int cols = sample.active && sample.has_grid ? (int)sample.grid_cols : (sample.active ? 1 : 0);
        const int cells = std::max(0, rows * cols);
        bool changed = (rows != rows_) || (cols != cols_) || (sample.active != active_);
        if((int)rgb_.size() != cells * 3)
        {
            rgb_.assign((size_t)std::max(0, cells * 3), 0);
            changed = true;
        }
        if(cells > 0)
        {
            if(sample.has_grid)
            {
                const size_t nbytes = (size_t)cells * 3u;
                if(std::memcmp(rgb_.data(), sample.grid_rgb.data(), nbytes) != 0)
                {
                    std::memcpy(rgb_.data(), sample.grid_rgb.data(), nbytes);
                    changed = true;
                }
            }
            else
            {
                const std::uint8_t flat[3] = {(std::uint8_t)std::lround(std::clamp(sample.r, 0.0f, 1.0f) * 255.0f),
                                             (std::uint8_t)std::lround(std::clamp(sample.g, 0.0f, 1.0f) * 255.0f),
                                             (std::uint8_t)std::lround(std::clamp(sample.b, 0.0f, 1.0f) * 255.0f)};
                if(rgb_[0] != flat[0] || rgb_[1] != flat[1] || rgb_[2] != flat[2])
                {
                    rgb_[0] = flat[0];
                    rgb_[1] = flat[1];
                    rgb_[2] = flat[2];
                    changed = true;
                }
            }
        }
        rows_ = rows;
        cols_ = cols;
        active_ = sample.active;
        if(changed)
        {
            update();
        }
    }

    QSize sizeHint() const override
    {
        return QSize(160, 36);
    }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter p(this);
        p.fillRect(rect(), QColor(18, 18, 18));
        if(!active_ || rows_ <= 0 || cols_ <= 0 || rgb_.empty())
        {
            p.setPen(QColor(70, 70, 70));
            p.drawText(rect(), Qt::AlignCenter, QStringLiteral("—"));
            return;
        }

        const int gap = 1;
        const float cell_w = std::max(1.0f, (float)(width() - gap * (cols_ + 1)) / (float)cols_);
        const float cell_h = std::max(1.0f, (float)(height() - gap * (rows_ + 1)) / (float)rows_);
        const float cell = std::min(cell_w, cell_h);
        const float grid_w = cell * (float)cols_ + (float)gap * (float)(cols_ + 1);
        const float grid_h = cell * (float)rows_ + (float)gap * (float)(rows_ + 1);
        const float ox = std::max(0.0f, ((float)width() - grid_w) * 0.5f);
        const float oy = std::max(0.0f, ((float)height() - grid_h) * 0.5f);

        for(int row = 0; row < rows_; ++row)
        {
            for(int col = 0; col < cols_; ++col)
            {
                const int idx = (row * cols_ + col) * 3;
                if(idx + 2 >= (int)rgb_.size())
                {
                    continue;
                }
                const QColor c(rgb_[(size_t)idx], rgb_[(size_t)idx + 1], rgb_[(size_t)idx + 2]);
                const QRectF r(ox + (float)gap + (float)col * (cell + (float)gap),
                               oy + (float)gap + (float)row * (cell + (float)gap),
                               cell,
                               cell);
                p.fillRect(r, c);
            }
        }
    }

private:
    int rows_ = 0;
    int cols_ = 0;
    bool active_ = false;
    std::vector<std::uint8_t> rgb_;
};

/** Banner across the top of the panel, like Movie Sync's now-playing card: the
 *  game's own art (from the user's launchers, see GameArtLookup), which lighting
 *  system it talks, and whether it is live. Updated from the status timer. */
class GameWrapperBanner : public QFrame
{
public:
    explicit GameWrapperBanner(QWidget* parent = nullptr) : QFrame(parent)
    {
        setFrameShape(QFrame::StyledPanel);
        auto* col = new QVBoxLayout(this);
        col->setContentsMargins(8, 8, 8, 8);
        col->setSpacing(6);
        art_ = new QLabel(this);
        art_->setAlignment(Qt::AlignCenter);
        art_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        art_->setMinimumWidth(0);
        art_->hide();
        col->addWidget(art_);

        auto* row = new QHBoxLayout();
        row->setSpacing(10);
        thumb_ = new QLabel(this);
        thumb_->setFixedSize(kThumb, kThumb);
        thumb_->setAlignment(Qt::AlignCenter);
        row->addWidget(thumb_, 0, Qt::AlignTop);
        auto* info = new QVBoxLayout();
        info->setSpacing(2);
        auto* top = new QHBoxLayout();
        top->setSpacing(8);
        system_ = new QLabel(this);
        system_->setStyleSheet(QStringLiteral(
            "QLabel{background:palette(highlight);color:palette(highlighted-text);border-radius:3px;padding:1px 7px;}"));
        top->addWidget(system_);
        live_ = new QLabel(this);
        live_->setTextFormat(Qt::RichText);
        top->addWidget(live_);
        top->addStretch(1);
        info->addLayout(top);
        title_ = new QLabel(this);
        QFont tf = title_->font();
        tf.setBold(true);
        tf.setPointSizeF(tf.pointSizeF() * 1.25);
        title_->setFont(tf);
        title_->setWordWrap(true);
        info->addWidget(title_);
        detail_ = new QLabel(this);
        detail_->setWordWrap(true);
        QPalette pal = detail_->palette();
        pal.setColor(QPalette::WindowText, pal.color(QPalette::Disabled, QPalette::WindowText));
        detail_->setPalette(pal);
        info->addWidget(detail_);
        row->addLayout(info, 1);
        col->addLayout(row);
        setIdle();
    }

    void setIdle()
    {
        setGame(QString(), QString(), false);
    }

    /** system: "amBX", "Razer Chroma"…; exe: basename from the wire, may be empty. */
    void setGame(const QString& system, const QString& exe, bool live)
    {
        const QString key = system + QLatin1Char('|') + exe + (live ? QStringLiteral("|1") : QStringLiteral("|0"));
        GameArtLookup::GameInfo info;
        if(!exe.isEmpty())
            info = GameArtLookup::Lookup(exe);
        const QString art_key = info.art_path + info.exe_path;
        if(key == key_ && art_key == art_key_)
            return;
        key_ = key;

        system_->setText(system.isEmpty() ? QStringLiteral("No game") : system);
        live_->setText(live ? QStringLiteral("<span style=\"color:#3fbf5f\">●</span> Live")
                            : QStringLiteral("<span style=\"color:#7a7a7a\">●</span> Waiting"));
        if(exe.isEmpty())
        {
            title_->setText(system.isEmpty() ? QStringLiteral("Waiting for a game")
                                             : QStringLiteral("%1 game").arg(system));
            detail_->setText(system.isEmpty()
                                 ? QStringLiteral(
                                       "Start a game that uses amBX, Chroma, Lightsync, or LightFX; it shows here.")
                                 : QString());
        }
        else
        {
            title_->setText(info.name.isEmpty() ? exe : info.name);
            QStringList bits;
            if(!info.store.isEmpty())
                bits << info.store;
            bits << exe;
            detail_->setText(bits.join(QStringLiteral(" · ")));
        }

        if(art_key != art_key_)
        {
            art_key_ = art_key;
            art_src_ = info.art_path.isEmpty() ? QPixmap() : QPixmap(info.art_path);
            art_wide_ = info.art_wide && !art_src_.isNull();
            art_w_ = -1;
            if(art_wide_)
            {
                thumb_->hide();
            }
            else
            {
                QPixmap t = !art_src_.isNull() ? art_src_ : info.icon.pixmap(kThumb, kThumb);
                thumb_->setPixmap(t.isNull() ? QPixmap()
                                             : t.scaled(kThumb, kThumb, Qt::KeepAspectRatio, Qt::SmoothTransformation));
                thumb_->setVisible(!t.isNull());
            }
            rescale();
        }
    }

protected:
    void resizeEvent(QResizeEvent* e) override
    {
        QFrame::resizeEvent(e);
        rescale();
    }

private:
    static constexpr int kThumb = 48;
    static constexpr int kArtMaxH = 120;

    /** Wide art fills the banner width, cropped to at most kArtMaxH tall. */
    void rescale()
    {
        if(!art_wide_)
        {
            art_->hide();
            return;
        }
        const int w = std::max(1, art_->width() > 1 ? art_->width() : contentsRect().width() - 16);
        if(w == art_w_ && art_->isVisible())
            return;
        art_w_ = w;
        QPixmap scaled = art_src_.scaledToWidth(w, Qt::SmoothTransformation);
        if(scaled.height() > kArtMaxH)
            scaled = scaled.copy(0, (scaled.height() - kArtMaxH) / 2, w, kArtMaxH);
        art_->setFixedHeight(scaled.height());
        art_->setPixmap(scaled);
        art_->show();
    }

    QLabel* art_ = nullptr;
    QLabel* thumb_ = nullptr;
    QLabel* system_ = nullptr;
    QLabel* live_ = nullptr;
    QLabel* title_ = nullptr;
    QLabel* detail_ = nullptr;
    QPixmap art_src_;
    bool art_wide_ = false;
    int art_w_ = -1;
    QString key_;
    QString art_key_;
};

/** Live amBX room radar: eight wedges round the seat (N at top), heights max-blended. */
class AmbxCompassPreview : public QWidget
{
public:
    explicit AmbxCompassPreview(QWidget* parent = nullptr)
        : QWidget(parent)
    {
        setToolTip(QStringLiteral(
            "amBX room radar, seen from above. The middle (C) is this layer's Spatial Anchor: pick a "
            "User or Chair reference point there so C is you. N is the front wall ahead. Each room "
            "LED takes the colour of the wedge it sits in, seen from the anchor."));
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        setMinimumHeight(120);
        setFixedHeight(140);
    }

    void setFromCube(const GameLightingBridge::DeviceSample& sample)
    {
        bool changed = (sample.active != active_);
        active_ = sample.active && GameWrapperCapture::IsAmbxCubeGrid(sample);
        if(!active_)
        {
            for(int i = 0; i < 9; ++i)
            {
                if(rgb_[i][0] | rgb_[i][1] | rgb_[i][2])
                {
                    changed = true;
                }
                rgb_[i][0] = rgb_[i][1] = rgb_[i][2] = 0;
            }
            if(changed)
            {
                update();
            }
            return;
        }

        for(int compass = 0; compass < 9; ++compass)
        {
            const int crow = compass / 3;
            const int ccol = compass % 3;
            std::uint8_t br = 0, bg = 0, bb = 0;
            for(int layer = 0; layer < 3; ++layer)
            {
                const int row = layer * 3 + crow;
                const std::size_t off = ((std::size_t)row * 3u + (std::size_t)ccol) * 3u;
                br = std::max(br, sample.grid_rgb[off + 0]);
                bg = std::max(bg, sample.grid_rgb[off + 1]);
                bb = std::max(bb, sample.grid_rgb[off + 2]);
            }
            if(rgb_[compass][0] != br || rgb_[compass][1] != bg || rgb_[compass][2] != bb)
            {
                rgb_[compass][0] = br;
                rgb_[compass][1] = bg;
                rgb_[compass][2] = bb;
                changed = true;
            }
        }
        if(changed)
        {
            update();
        }
    }

    QSize sizeHint() const override
    {
        return QSize(200, 140);
    }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter p(this);
        p.fillRect(rect(), QColor(22, 28, 36));
        if(!active_)
        {
            p.setPen(QColor(90, 100, 110));
            p.drawText(rect(), Qt::AlignCenter, QStringLiteral("amBX compass — waiting"));
            return;
        }

        /* Room radar (the amBX picture): you in the middle oval (C), eight 45°
         * wedges around you, N = ahead at the top. Same layout the room uses. */
        static const int kSectorCell[8] = {1, 2, 5, 8, 7, 6, 3, 0}; /* N NE E SE S SW W NW */
        static const char* kSectorLabel[8] = {"N", "NE", "E", "SE", "S", "SW", "W", "NW"};
        const int label_h = 12;
        const qreal avail_h = (qreal)(height() - label_h - 4);
        const qreal rh = std::max<qreal>(16.0, avail_h);
        const qreal rw = std::min<qreal>((qreal)width() - 8.0, rh * 1.6);
        const QRectF outer(((qreal)width() - rw) * 0.5, 2.0, rw, rh);
        const QPointF mid = outer.center();

        p.setRenderHint(QPainter::Antialiasing, true);
        QFont f = font();
        f.setPointSize(std::max(7, f.pointSize() - 2));
        p.setFont(f);

        auto cell_color = [&](int cell) {
            return QColor(rgb_[cell][0], rgb_[cell][1], rgb_[cell][2]);
        };
        auto text_pen = [&](int cell) {
            const int lum = (int)rgb_[cell][0] + (int)rgb_[cell][1] + (int)rgb_[cell][2];
            return lum > 280 ? QColor(20, 20, 20) : QColor(210, 220, 230);
        };

        for(int k = 0; k < 8; ++k)
        {
            /* Qt angles: 0 = 3 o'clock, counter-clockwise, 1/16 degree. */
            const qreal centre_deg = 90.0 - 45.0 * (qreal)k;
            p.setPen(QPen(QColor(40, 48, 56), 1.5));
            p.setBrush(cell_color(kSectorCell[k]));
            p.drawPie(outer, (int)std::lround((centre_deg - 22.5) * 16.0), 45 * 16);
        }

        const QRectF inner(mid.x() - rw * 0.17, mid.y() - rh * 0.17, rw * 0.34, rh * 0.34);
        p.setPen(QPen(QColor(40, 48, 56), 1.5));
        p.setBrush(cell_color(4));
        p.drawEllipse(inner);
        p.setPen(text_pen(4));
        p.drawText(inner, Qt::AlignCenter, QStringLiteral("C"));

        for(int k = 0; k < 8; ++k)
        {
            const qreal rad = (90.0 - 45.0 * (qreal)k) * 3.14159265358979 / 180.0;
            const QPointF at(mid.x() + std::cos(rad) * rw * 0.36, mid.y() - std::sin(rad) * rh * 0.36);
            const QRectF box(at.x() - 14.0, at.y() - 7.0, 28.0, 14.0);
            p.setPen(text_pen(kSectorCell[k]));
            p.drawText(box, Qt::AlignCenter, QString::fromUtf8(kSectorLabel[k]));
        }

        p.setRenderHint(QPainter::Antialiasing, false);
        p.setPen(QColor(140, 155, 170));
        p.drawText(QRect(0, height() - label_h, width(), label_h),
                   Qt::AlignHCenter | Qt::AlignVCenter,
                   QStringLiteral("C = Spatial Anchor (set it to you) · N = front wall"));
    }

private:
    bool active_ = false;
    std::uint8_t rgb_[9][3] = {};
};

namespace
{
struct DestInfo
{
    GameWrapperCapture::TargetDevice target;
    const char* label;
    const char* short_name;
};

const DestInfo kDestinations[] = {
    {GameWrapperCapture::TargetDevice::Keyboard, "Keyboard", "keyboard"},
    {GameWrapperCapture::TargetDevice::Mouse, "Mouse", "mouse"},
    {GameWrapperCapture::TargetDevice::Mousepad, "Mousepad", "mousepad"},
    {GameWrapperCapture::TargetDevice::Headset, "Headset", "headset"},
    {GameWrapperCapture::TargetDevice::Keypad, "Keypad", "keypad"},
    {GameWrapperCapture::TargetDevice::RoomLights, "Room lights (all strips)", "room lights"},
    {GameWrapperCapture::TargetDevice::WholeRoom, "Whole room (any LED)", "whole room"},
    {GameWrapperCapture::TargetDevice::Desk, "Desk / mid band", "desk"},
    {GameWrapperCapture::TargetDevice::Floor, "Floor", "floor"},
    {GameWrapperCapture::TargetDevice::Ceiling, "Ceiling", "ceiling"},
    {GameWrapperCapture::TargetDevice::Left, "Left side", "left"},
    {GameWrapperCapture::TargetDevice::Right, "Right side", "right"},
};

QString TargetShortName(GameWrapperCapture::TargetDevice target)
{
    for(const DestInfo& d : kDestinations)
    {
        if(d.target == target)
        {
            return QString::fromUtf8(d.short_name);
        }
    }
    return QStringLiteral("?");
}

QString TargetsSummary(const GameWrapperCapture::DeviceMapping& map)
{
    if(!map.enabled || !map.HasAnyTarget())
    {
        return QStringLiteral("off");
    }
    QStringList parts;
    for(GameWrapperCapture::TargetDevice t : map.ListedTargets())
    {
        parts << TargetShortName(t);
    }
    return parts.join(QStringLiteral("+"));
}

nlohmann::json DeviceMapToJson(const GameWrapperCapture::DeviceMapArray& devices)
{
    nlohmann::json arr = nlohmann::json::array();
    for(std::uint8_t i = 0; i < GameLightingFormat::kDeviceCount; ++i)
    {
        nlohmann::json targets = nlohmann::json::array();
        for(GameWrapperCapture::TargetDevice t : devices[i].ListedTargets())
        {
            targets.push_back(static_cast<int>(t));
        }
        arr.push_back({
            {"enabled", devices[i].enabled},
            {"targets", targets},
        });
    }
    return arr;
}

bool IsValidDestination(int value)
{
    return value >= static_cast<int>(GameWrapperCapture::TargetDevice::Keyboard) &&
           value <= static_cast<int>(GameWrapperCapture::TargetDevice::Right);
}

void DeviceMapFromJson(const nlohmann::json& arr, GameWrapperCapture::DeviceMapArray& devices)
{
    if(!arr.is_array())
    {
        return;
    }
    for(std::uint8_t i = 0; i < GameLightingFormat::kDeviceCount && i < arr.size(); ++i)
    {
        const auto& d = arr[i];
        if(!d.is_object())
        {
            continue;
        }
        devices[i].enabled = d.value("enabled", devices[i].enabled);
        devices[i].ClearTargets();
        if(!d.contains("targets") || !d["targets"].is_array())
        {
            continue;
        }
        for(const auto& t : d["targets"])
        {
            if(!t.is_number_integer())
            {
                continue;
            }
            const int v = t.get<int>();
            if(IsValidDestination(v))
            {
                devices[i].SetTarget(static_cast<GameWrapperCapture::TargetDevice>(v), true);
            }
        }
    }
}

QString DescribeHue(float r, float g, float b)
{
    const float mx = std::max({r, g, b});
    if(mx < 0.04f)
    {
        return QStringLiteral("black");
    }
    const float mn = std::min({r, g, b});
    const float sat = (mx > 1e-4f) ? ((mx - mn) / mx) : 0.0f;
    if(sat < 0.18f)
    {
        if(mx > 0.85f)
        {
            return QStringLiteral("white");
        }
        if(mx > 0.45f)
        {
            return QStringLiteral("grey");
        }
        return QStringLiteral("dim");
    }
    if(r >= g && r >= b)
    {
        if(g > 0.45f * r && b < 0.35f * r)
        {
            return QStringLiteral("orange");
        }
        if(g > 0.55f * r)
        {
            return QStringLiteral("yellow");
        }
        return QStringLiteral("red");
    }
    if(g >= r && g >= b)
    {
        if(b > 0.45f * g && r < 0.35f * g)
        {
            return QStringLiteral("cyan");
        }
        return QStringLiteral("green");
    }
    if(r > 0.45f * b && g < 0.35f * b)
    {
        return QStringLiteral("magenta");
    }
    return QStringLiteral("blue");
}

struct ChannelLook
{
    QString label;
    QColor swatch;
    int lit = 0;
    float mean_r = 0;
    float mean_g = 0;
    float mean_b = 0;
    float variance = 0;
};

ChannelLook AnalyzeChannel(const GameLightingBridge::DeviceSample& sample)
{
    ChannelLook look;
    if(!sample.active)
    {
        look.label = QStringLiteral("idle");
        look.swatch = QColor(20, 20, 20);
        return look;
    }

    double ar = 0, ag = 0, ab = 0;
    int lit = 0;
    const int rows = sample.has_grid ? (int)sample.grid_rows : 1;
    const int cols = sample.has_grid ? (int)sample.grid_cols : 1;
    const int cells = std::max(1, rows * cols);

    auto accumulate = [&](float r, float g, float b) {
        if(r + g + b < 0.02f)
        {
            return;
        }
        ar += r;
        ag += g;
        ab += b;
        ++lit;
    };

    if(sample.has_grid && rows > 0 && cols > 0)
    {
        for(int i = 0; i < cells; ++i)
        {
            const float r = sample.grid_rgb[(size_t)i * 3u + 0] / 255.0f;
            const float g = sample.grid_rgb[(size_t)i * 3u + 1] / 255.0f;
            const float b = sample.grid_rgb[(size_t)i * 3u + 2] / 255.0f;
            accumulate(r, g, b);
        }
    }
    else
    {
        accumulate(sample.r, sample.g, sample.b);
    }

    look.lit = lit;
    if(lit <= 0)
    {
        look.label = QStringLiteral("off / black");
        look.swatch = QColor(12, 12, 12);
        return look;
    }

    look.mean_r = (float)(ar / lit);
    look.mean_g = (float)(ag / lit);
    look.mean_b = (float)(ab / lit);
    look.swatch = QColor((int)std::lround(look.mean_r * 255.0f),
                         (int)std::lround(look.mean_g * 255.0f),
                         (int)std::lround(look.mean_b * 255.0f));

    if(sample.has_grid && lit > 1)
    {
        double vr = 0, vg = 0, vb = 0;
        for(int i = 0; i < cells; ++i)
        {
            const float r = sample.grid_rgb[(size_t)i * 3u + 0] / 255.0f;
            const float g = sample.grid_rgb[(size_t)i * 3u + 1] / 255.0f;
            const float b = sample.grid_rgb[(size_t)i * 3u + 2] / 255.0f;
            if(r + g + b < 0.02f)
            {
                continue;
            }
            vr += (r - look.mean_r) * (r - look.mean_r);
            vg += (g - look.mean_g) * (g - look.mean_g);
            vb += (b - look.mean_b) * (b - look.mean_b);
        }
        look.variance = (float)std::sqrt((vr + vg + vb) / (double)lit);
    }

    const QString hue = DescribeHue(look.mean_r, look.mean_g, look.mean_b);
    const bool big_grid = sample.has_grid && cells >= 20;
    if(big_grid && look.variance > 0.12f)
    {
        look.label = QStringLiteral("anim/%1").arg(hue);
    }
    else if(big_grid)
    {
        look.label = QStringLiteral("wash/%1").arg(hue);
    }
    else if(sample.has_grid && cells > 1)
    {
        look.label = QStringLiteral("strip/%1").arg(hue);
    }
    else
    {
        look.label = QStringLiteral("solid/%1").arg(hue);
    }
    return look;
}

} // namespace

GameWrapperCaptureEffect3D::GameWrapperCaptureEffect3D(QWidget* parent) : SpatialEffect3D(parent)
{
    effect_intensity = 100;
    effect_sharpness = 100;
}

EffectInfo3D GameWrapperCaptureEffect3D::GetEffectInfo() const
{
    EffectInfo3D info{};
    info.effect_name = "Game wrapper capture";
    info.effect_description =
        "Chroma / amBX / Lightsync / LightFX → OpenRGB SDK :6742. Plugin maps destinations; wrappers only translate.";
    info.category = "Game";
    info.effect_type = SPATIAL_EFFECT_FOLDER_VOLUME;
    info.is_reversible = false;
    info.supports_random = false;
    info.max_speed = 200;
    info.min_speed = 0;
    info.user_colors = 0;
    info.has_custom_settings = true;
    info.needs_3d_origin = true;
    info.needs_direction = false;
    info.needs_frequency = false;
    info.use_size_parameter = false;
    info.show_speed_control = false;
    info.show_brightness_control = true;
    info.show_frequency_control = false;
    info.show_detail_control = false;
    info.show_size_control = false;
    info.show_scale_control = false;
    info.show_fps_control = false;
    info.show_color_controls = false;
    info.show_surface_control = false;
    info.show_position_offset_control = false;
    return info;
}

void GameWrapperCaptureEffect3D::ApplyControlVisibility()
{
    SpatialEffect3D::ApplyControlVisibility();
    if(speed_slider)
    {
        speed_slider->hide();
    }
    if(speed_label)
    {
        speed_label->hide();
    }
}

void GameWrapperCaptureEffect3D::SetupCustomUI(QWidget* parent)
{
    auto* root = new QWidget(parent);
    auto* layout = new QVBoxLayout(root);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(4);

    banner_ = new GameWrapperBanner(root);
    layout->addWidget(banner_);

    status_label_ = new QLabel(root);
    status_label_->setWordWrap(false);
    status_label_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    status_label_->setFixedHeight(status_label_->fontMetrics().height() + 2);
    status_label_->setToolTip(QStringLiteral("UDP listener status (updates live)."));
    layout->addWidget(status_label_);

    hint_label_ = new QLabel(
        QStringLiteral("Wrappers translate game SDKs into OpenRGB. Map destinations here; "
                       "profiles save per game. amBX uses a room compass when live."),
        root);
    hint_label_->setWordWrap(true);
    hint_label_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Minimum);
    layout->addWidget(hint_label_);

    GameWrapperCapture::Settings& s = capture_settings_;

    if(QVBoxLayout* ambx_body = EffectUiRows::AppendCollapsibleSectionBody(
           layout,
           QStringLiteral("amBX wrapper"),
           QStringLiteral("Thin interpreter: games keep talking amBX; we send the cube to OpenRGB. "
                          "Install the bridge once (elevated), then map destinations here."),
           true))
    {
        EnsureAmbxSetup(root, ambx_body);
    }

    if(QVBoxLayout* pins_body = EffectUiRows::AppendCollapsibleSectionBody(
           layout,
           QStringLiteral("amBX devices"),
           QStringLiteral("Lights follow where you placed them in the room. Pin one to a zone "
                          "(like moving an amBX light to a spot), leave it out, or dim it."),
           true))
    {
        auto* hint = new QLabel(
            QStringLiteral("Auto = by position round the Spatial Anchor. Pin a light to one zone "
                           "to override, untick to keep it out of amBX games."),
            root);
        hint->setWordWrap(true);
        pins_body->addWidget(hint);
        ambx_pins_host_ = new QWidget(root);
        ambx_pins_layout_ = new QVBoxLayout(ambx_pins_host_);
        ambx_pins_layout_->setContentsMargins(0, 0, 0, 0);
        ambx_pins_layout_->setSpacing(2);
        pins_body->addWidget(ambx_pins_host_);
        RebuildAmbxPinRows();
    }

    if(QVBoxLayout* live_body = EffectUiRows::AppendCollapsibleSectionBody(
           layout,
           QStringLiteral("Live feed"),
           QStringLiteral("Chroma matrices, or the amBX room compass when a cube is live."),
           true))
    {
        EnsureAmbxLane(root, live_body);
        EnsureChannelHud(root, live_body);
        activity_log_ = new QPlainTextEdit(root);
        activity_log_->setReadOnly(true);
        activity_log_->setMaximumBlockCount(40);
        activity_log_->setPlaceholderText(QStringLiteral("Activity appears here when channels change…"));
        activity_log_->setFixedHeight(90);
        activity_log_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        activity_log_->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOn);
        activity_log_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        activity_log_->setLineWrapMode(QPlainTextEdit::WidgetWidth);
        activity_log_->setToolTip(
            QStringLiteral("Visual log of Chroma channel look changes (mouse / keyboard / menu)."));
        live_body->addWidget(activity_log_);
    }

    if(QVBoxLayout* profile_body = EffectUiRows::AppendCollapsibleSectionBody(
           layout,
           QStringLiteral("Game profile"),
           QStringLiteral("Per-game destination maps. Auto-switches with the live shim source."),
           true))
    {
        active_game_label_ = new QLabel(profile_body->parentWidget());
        active_game_label_->setWordWrap(false);
        active_game_label_->setText(QStringLiteral("Active: —"));
        active_game_label_->setToolTip(QStringLiteral("Live game exe driving the current map."));
        profile_body->addWidget(active_game_label_);

        auto* copy_row = new QHBoxLayout();
        copy_row->setContentsMargins(0, 0, 0, 0);
        auto* copy_caption = new QLabel(QStringLiteral("Saved games"), profile_body->parentWidget());
        copy_caption->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        profile_games_combo_ = new QComboBox(profile_body->parentWidget());
        profile_games_combo_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        profile_games_combo_->setToolTip(
            QStringLiteral("Saved per-game maps. Select one then Copy to load it onto the active game."));
        profile_games_combo_->setAccessibleName(QStringLiteral("Saved game profiles"));
        copy_row->addWidget(copy_caption);
        copy_row->addWidget(profile_games_combo_, 1);
        profile_body->addLayout(copy_row);

        auto* btn_row = new QHBoxLayout();
        btn_row->setContentsMargins(0, 0, 0, 0);
        auto* save_btn = new QPushButton(QStringLiteral("Save"), profile_body->parentWidget());
        save_btn->setToolTip(QStringLiteral("Save current map under the active game (also Ctrl+S focus)."));
        save_btn->setAccessibleName(QStringLiteral("Save game profile"));
        auto* copy_btn = new QPushButton(QStringLiteral("Copy"), profile_body->parentWidget());
        copy_btn->setToolTip(QStringLiteral("Copy the selected saved game map onto the active game."));
        copy_btn->setAccessibleName(QStringLiteral("Copy profile onto active game"));
        auto* reset_btn = new QPushButton(QStringLiteral("Reset"), profile_body->parentWidget());
        reset_btn->setToolTip(QStringLiteral("Reset active game to peripheral identity (Keyboard→Keyboard, Mouse→Mouse, …)."));
        reset_btn->setAccessibleName(QStringLiteral("Reset game profile"));
        auto* template_btn = new QToolButton(profile_body->parentWidget());
        template_btn->setText(QStringLiteral("Template"));
        template_btn->setPopupMode(QToolButton::InstantPopup);
        template_btn->setToolTip(QStringLiteral("Apply a starter template to the active game map."));
        template_btn->setAccessibleName(QStringLiteral("Apply profile template"));
        auto* template_menu = new QMenu(template_btn);
        template_menu->addAction(QStringLiteral("Peripheral identity"), this, [this]() {
            GameWrapperCapture::ApplyPresetPeripheralIdentity(capture_settings_);
            RefreshProfileGamesCombo();
            RefreshMapRowWidgets();
            emit ParametersChanged();
        });
        template_menu->addAction(QStringLiteral("Keyboard → whole room"), this, [this]() {
            GameWrapperCapture::ApplyPresetKeyboardWholeRoom(capture_settings_);
            RefreshProfileGamesCombo();
            RefreshMapRowWidgets();
            emit ParametersChanged();
        });
        template_menu->addAction(QStringLiteral("All channels → whole room"), this, [this]() {
            GameWrapperCapture::ApplyPresetAllWholeRoom(capture_settings_);
            RefreshProfileGamesCombo();
            RefreshMapRowWidgets();
            emit ParametersChanged();
        });
        template_menu->addAction(QStringLiteral("amBX cube → whole room"), this, &GameWrapperCaptureEffect3D::ApplyAmbxWholeRoomMap);
        template_btn->setMenu(template_menu);
        btn_row->addWidget(save_btn);
        btn_row->addWidget(copy_btn);
        btn_row->addWidget(reset_btn);
        btn_row->addWidget(template_btn);
        profile_body->addLayout(btn_row);

        auto persist = [this]() {
            if(!capture_settings_.active_game.empty())
            {
                capture_settings_.game_profiles[capture_settings_.active_game] = capture_settings_.devices;
            }
            RefreshProfileGamesCombo();
            emit ParametersChanged();
        };
        QObject::connect(save_btn, &QPushButton::clicked, root, persist);
        auto* save_shortcut = new QShortcut(QKeySequence::Save, root);
        save_shortcut->setContext(Qt::WidgetWithChildrenShortcut);
        QObject::connect(save_shortcut, &QShortcut::activated, root, persist);
        QObject::connect(copy_btn, &QPushButton::clicked, root, [this, persist]() {
            if(!profile_games_combo_)
            {
                return;
            }
            const QString key = profile_games_combo_->currentData().toString();
            if(key.isEmpty())
            {
                return;
            }
            const auto it = capture_settings_.game_profiles.find(key.toStdString());
            if(it == capture_settings_.game_profiles.end())
            {
                return;
            }
            capture_settings_.devices = it->second;
            RefreshMapRowWidgets();
            persist();
        });
        QObject::connect(reset_btn, &QPushButton::clicked, root, [this, persist]() {
            GameWrapperCapture::ApplyPresetDefault(capture_settings_);
            RefreshMapRowWidgets();
            persist();
        });

        auto* profile_ctx = new QMenu(root);
        profile_ctx->addAction(QStringLiteral("Save"), root, persist);
        profile_ctx->addAction(QStringLiteral("Copy from selected"), copy_btn, &QPushButton::click);
        profile_ctx->addAction(QStringLiteral("Reset"), reset_btn, &QPushButton::click);
        root->setContextMenuPolicy(Qt::CustomContextMenu);
        QObject::connect(root, &QWidget::customContextMenuRequested, root, [root, profile_ctx](const QPoint& p) {
            profile_ctx->popup(root->mapToGlobal(p));
        });

        RefreshProfileGamesCombo();
    }

    if(QVBoxLayout* map_body = EffectUiRows::AppendCollapsibleSectionBody(
           layout,
           QStringLiteral("Game device → destinations"),
           QStringLiteral("Multi-select: one Chroma channel can light headset + ceiling + …"),
           true))
    {
        auto* max_blend = new QCheckBox(QStringLiteral("Max-blend overlapping destinations"), root);
        max_blend->setChecked(s.max_blend);
        max_blend->setToolTip(QStringLiteral("When two channels hit the same LED, keep the brighter colour."));
        map_body->addWidget(max_blend);
        QObject::connect(max_blend, &QCheckBox::toggled, this, [this, &s](bool on) {
            s.max_blend = on;
            if(!s.active_game.empty())
            {
                s.game_profiles[s.active_game] = s.devices;
            }
            emit ParametersChanged();
        });

        for(std::uint8_t i = 0; i < GameLightingFormat::kDeviceCount; ++i)
        {
            const auto id = static_cast<GameLightingFormat::DeviceId>(i);
            GameWrapperCapture::DeviceMapping& m = s.devices[i];
            ChannelMapRow& row = channel_map_[i];

            auto* row_w = new QWidget(root);
            auto* row_l = new QVBoxLayout(row_w);
            row_l->setContentsMargins(0, 2, 0, 2);
            row_l->setSpacing(2);

            row.enable = new QCheckBox(QString::fromUtf8(GameLightingFormat::DeviceName(id)), row_w);
            row.enable->setChecked(m.enabled);
            row.enable->setAccessibleName(
                QStringLiteral("Enable game %1 channel").arg(QString::fromUtf8(GameLightingFormat::DeviceName(id))));
            row.enable->setToolTip(QStringLiteral("Include this Chroma channel from the game."));
            row_l->addWidget(row.enable);
            QObject::connect(row.enable, &QCheckBox::toggled, root, [this, &s, &m, i](bool on) {
                m.enabled = on;
                if(!s.active_game.empty())
                {
                    s.game_profiles[s.active_game] = s.devices;
                }
                RefreshDestButtonFor(i);
                emit ParametersChanged();
            });

            auto* dest_row = new QHBoxLayout();
            dest_row->setContentsMargins(0, 0, 0, 0);
            auto* dest_caption = new QLabel(QStringLiteral("  → play on"), row_w);
            dest_caption->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
            row.dest_btn = new QToolButton(row_w);
            row.dest_btn->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
            row.dest_btn->setPopupMode(QToolButton::InstantPopup);
            row.dest_btn->setToolButtonStyle(Qt::ToolButtonTextOnly);
            row.dest_btn->setAccessibleName(
                QStringLiteral("%1 destinations").arg(QString::fromUtf8(GameLightingFormat::DeviceName(id))));
            row.dest_btn->setMenu(new QMenu(row.dest_btn));
            dest_row->addWidget(dest_caption);
            dest_row->addWidget(row.dest_btn, 1);
            row_l->addLayout(dest_row);

            auto* map_ctx = new QMenu(row_w);
            map_ctx->addAction(QStringLiteral("Toggle enable"), row.enable, &QCheckBox::click);
            map_ctx->addAction(QStringLiteral("Edit destinations"), this, [btn = row.dest_btn]() {
                if(btn)
                {
                    btn->showMenu();
                }
            });
            map_ctx->addAction(QStringLiteral("Clear destinations"), this, [this, i]() {
                capture_settings_.devices[i].ClearTargets();
                if(!capture_settings_.active_game.empty())
                {
                    capture_settings_.game_profiles[capture_settings_.active_game] = capture_settings_.devices;
                }
                RebuildDestMenu(i);
                emit ParametersChanged();
            });
            row_w->setContextMenuPolicy(Qt::CustomContextMenu);
            QObject::connect(row_w, &QWidget::customContextMenuRequested, row_w, [row_w, map_ctx](const QPoint& p) {
                map_ctx->popup(row_w->mapToGlobal(p));
            });

            row.row = row_w;
            map_body->addWidget(row_w);
            RebuildDestMenu(i);
        }
    }

    status_timer_ = new QTimer(root);
    status_timer_->setInterval(100);
    connect(status_timer_, &QTimer::timeout, this, &GameWrapperCaptureEffect3D::RefreshStatusLabel);
    status_timer_->start();
    RefreshStatusLabel();

    AddWidgetToParent(root, parent);
}

void GameWrapperCaptureEffect3D::RefreshDestButtonFor(std::uint8_t channel)
{
    if(channel >= GameLightingFormat::kDeviceCount)
    {
        return;
    }
    QToolButton* btn = channel_map_[channel].dest_btn;
    if(!btn)
    {
        return;
    }
    const GameWrapperCapture::DeviceMapping& map = capture_settings_.devices[channel];
    const QString summary = TargetsSummary(map);
    btn->setText(summary);
    btn->setToolTip(
        QStringLiteral("Play this Chroma channel on one or more destinations (check all that apply).\n"
                       "Current: %1\nMouse: open menu · Keyboard: Space/Enter · Menu: right-click")
            .arg(summary));
}

void GameWrapperCaptureEffect3D::RebuildDestMenu(std::uint8_t channel)
{
    if(channel >= GameLightingFormat::kDeviceCount)
    {
        return;
    }
    ChannelMapRow& row = channel_map_[channel];
    if(!row.dest_btn)
    {
        return;
    }
    GameWrapperCapture::DeviceMapping& m = capture_settings_.devices[channel];
    QMenu* menu = row.dest_btn->menu();
    if(!menu)
    {
        menu = new QMenu(row.dest_btn);
        row.dest_btn->setMenu(menu);
    }
    menu->clear();
    auto* clear_act = menu->addAction(QStringLiteral("Clear all"));
    QObject::connect(clear_act, &QAction::triggered, this, [this, channel]() {
        capture_settings_.devices[channel].ClearTargets();
        if(!capture_settings_.active_game.empty())
        {
            capture_settings_.game_profiles[capture_settings_.active_game] = capture_settings_.devices;
        }
        RebuildDestMenu(channel);
        emit ParametersChanged();
    });
    menu->addSeparator();
    for(const DestInfo& d : kDestinations)
    {
        QAction* act = menu->addAction(QString::fromUtf8(d.label));
        act->setCheckable(true);
        act->setChecked(m.HasTarget(d.target));
        const GameWrapperCapture::TargetDevice dest = d.target;
        QObject::connect(act, &QAction::toggled, this, [this, channel, dest](bool on) {
            capture_settings_.devices[channel].SetTarget(dest, on);
            if(!capture_settings_.active_game.empty())
            {
                capture_settings_.game_profiles[capture_settings_.active_game] = capture_settings_.devices;
            }
            RefreshDestButtonFor(channel);
            emit ParametersChanged();
        });
    }
    RefreshDestButtonFor(channel);
}

void GameWrapperCaptureEffect3D::RefreshProfileGamesCombo()
{
    if(active_game_label_)
    {
        const QString game = capture_settings_.active_game.empty()
                                 ? QStringLiteral("—")
                                 : QString::fromStdString(capture_settings_.active_game);
        active_game_label_->setText(QStringLiteral("Active: %1").arg(game));
    }
    if(!profile_games_combo_)
    {
        return;
    }
    const QString previous = profile_games_combo_->currentData().toString();
    QSignalBlocker block(profile_games_combo_);
    profile_games_combo_->clear();
    for(const auto& kv : capture_settings_.game_profiles)
    {
        profile_games_combo_->addItem(QString::fromStdString(kv.first), QString::fromStdString(kv.first));
    }
    int idx = profile_games_combo_->findData(previous);
    if(idx < 0 && !capture_settings_.active_game.empty())
    {
        idx = profile_games_combo_->findData(QString::fromStdString(capture_settings_.active_game));
    }
    if(idx >= 0)
    {
        profile_games_combo_->setCurrentIndex(idx);
    }
}

void GameWrapperCaptureEffect3D::RefreshMapRowWidgets()
{
    for(std::uint8_t i = 0; i < GameLightingFormat::kDeviceCount; ++i)
    {
        ChannelMapRow& row = channel_map_[i];
        if(row.enable)
        {
            QSignalBlocker block(row.enable);
            row.enable->setChecked(capture_settings_.devices[i].enabled);
        }
        RebuildDestMenu(i);
    }
}

void GameWrapperCaptureEffect3D::ApplyAmbxWholeRoomMap()
{
    GameWrapperCapture::ApplyPresetAmbxCube(capture_settings_);
    RefreshProfileGamesCombo();
    RefreshMapRowWidgets();
    emit ParametersChanged();
}

void GameWrapperCaptureEffect3D::EnsureAmbxSetup(QWidget* root, QVBoxLayout* body)
{
    if(!root || !body || ambx_setup_)
    {
        return;
    }
    ambx_setup_ = new QWidget(root);
    ambx_setup_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    auto* col = new QVBoxLayout(ambx_setup_);
    col->setContentsMargins(0, 0, 0, 0);
    col->setSpacing(4);

    ambx_setup_status_ = new QLabel(ambx_setup_);
    ambx_setup_status_->setWordWrap(true);
    ambx_setup_status_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    ambx_setup_status_->setToolTip(
        QStringLiteral("Bridge pieces under %LOCALAPPDATA%\\OpenRGB\\ambx and CamBXCOM registration. "
                       "Mouse / keyboard / menu share the same actions below."));
    col->addWidget(ambx_setup_status_);

    auto* btn_row = new QHBoxLayout();
    btn_row->setContentsMargins(0, 0, 0, 0);
    ambx_open_folder_btn_ = new QPushButton(QStringLiteral("Open folder"), ambx_setup_);
    ambx_open_folder_btn_->setToolTip(
        QStringLiteral("Open the amBX bridge folder (mouse). Keyboard: Tab then Enter. Menu: right-click."));
    ambx_open_folder_btn_->setAccessibleName(QStringLiteral("Open amBX bridge folder"));
    ambx_copy_install_btn_ = new QPushButton(QStringLiteral("Copy install"), ambx_setup_);
    ambx_copy_install_btn_->setToolTip(
        QStringLiteral("Copy the elevated install_ambx_bridge.ps1 command (run from the repo). "
                       "Keyboard: Tab then Enter. Menu: right-click."));
    ambx_copy_install_btn_->setAccessibleName(QStringLiteral("Copy amBX bridge install command"));
    ambx_map_btn_ = new QPushButton(QStringLiteral("Map cube"), ambx_setup_);
    ambx_map_btn_->setToolTip(
        QStringLiteral("Map the amBX cube (Keyboard slot) to whole room. Also under Template / context menu."));
    ambx_map_btn_->setAccessibleName(QStringLiteral("Map amBX cube to whole room"));
    btn_row->addWidget(ambx_open_folder_btn_);
    btn_row->addWidget(ambx_copy_install_btn_);
    btn_row->addWidget(ambx_map_btn_);
    col->addLayout(btn_row);

    auto open_folder = [this]() {
        QDir().mkpath(AmbxAsideDir());
        QDesktopServices::openUrl(QUrl::fromLocalFile(AmbxAsideDir()));
    };
    auto copy_install = []() {
        if(QClipboard* clip = QApplication::clipboard())
        {
            clip->setText(AmbxInstallCommand());
        }
    };

    QObject::connect(ambx_open_folder_btn_, &QPushButton::clicked, ambx_setup_, open_folder);
    QObject::connect(ambx_copy_install_btn_, &QPushButton::clicked, ambx_setup_, copy_install);
    QObject::connect(ambx_map_btn_, &QPushButton::clicked, this, &GameWrapperCaptureEffect3D::ApplyAmbxWholeRoomMap);

    ambx_setup_->setContextMenuPolicy(Qt::CustomContextMenu);
    QObject::connect(ambx_setup_, &QWidget::customContextMenuRequested, ambx_setup_, [this, open_folder, copy_install](const QPoint& pos) {
        QMenu menu(ambx_setup_);
        menu.addAction(QStringLiteral("Open bridge folder"), ambx_setup_, open_folder);
        menu.addAction(QStringLiteral("Copy install command"), ambx_setup_, copy_install);
        menu.addAction(QStringLiteral("Map amBX cube → whole room"), this, &GameWrapperCaptureEffect3D::ApplyAmbxWholeRoomMap);
        menu.exec(ambx_setup_->mapToGlobal(pos));
    });

    auto* folder_sc = new QShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+A")), ambx_setup_);
    folder_sc->setContext(Qt::WidgetWithChildrenShortcut);
    QObject::connect(folder_sc, &QShortcut::activated, ambx_setup_, open_folder);

    body->addWidget(ambx_setup_);
    RefreshAmbxSetupStatus();
}

void GameWrapperCaptureEffect3D::RefreshAmbxSetupStatus()
{
    if(!ambx_setup_status_)
    {
        return;
    }
    const bool com = AmbxComLooksInstalled();
    const bool soft = AmbxAsideHas(QStringLiteral("ambx_soft_capture.exe"));
    const bool watch = AmbxAsideHas(QStringLiteral("ambx_bridge_watch.exe"));
    const bool test_shim = AmbxAsideHas(QStringLiteral("TestTool") + QDir::separator() + QStringLiteral("ambxrt.dll"));
    const bool live = GameWrapperCapture::IsAmbxLive(GameLightingBridge::GetSnapshot());

    QStringList bits;
    bits << (com ? QStringLiteral("COM ready") : QStringLiteral("COM not installed"));
    bits << (soft ? QStringLiteral("soft capture") : QStringLiteral("no soft capture"));
    bits << (watch ? QStringLiteral("watcher") : QStringLiteral("no watcher"));
    bits << (test_shim ? QStringLiteral("Test Tool shim") : QStringLiteral("no Test Tool shim"));
    bits << (live ? QStringLiteral("feed live") : QStringLiteral("feed idle"));
    const QString line = QStringLiteral("Bridge: %1").arg(bits.join(QStringLiteral(" · ")));
    ambx_setup_status_->setToolTip(
        test_shim
            ? QStringLiteral("SDK Test Tool: run %LOCALAPPDATA%\\OpenRGB\\ambx\\Launch_amBX_TestTool.cmd "
                             "(not the Program Files copy). Map cube after the feed is live.")
            : QStringLiteral("Bridge pieces under %LOCALAPPDATA%\\OpenRGB\\ambx and CamBXCOM registration. "
                             "Mouse / keyboard / menu share the same actions below."));
    if(ambx_setup_status_->text() != line)
    {
        ambx_setup_status_->setText(line);
    }
}

/** Signature of the placed controller list; rows rebuild only when it changes. */
static QString AmbxPinListSignature()
{
    QString sig;
    SpatialLightingSceneProvider* provider = SpatialLightingSceneProvider::instance();
    const auto* list = provider ? provider->controllers() : nullptr;
    if(!list)
        return sig;
    for(const auto& t : *list)
        sig += QString::fromStdString(GameWrapperCapture::AmbxPinKey(t.get())) + QLatin1Char('\n');
    return sig;
}

void GameWrapperCaptureEffect3D::RebuildAmbxPinRows()
{
    if(!ambx_pins_layout_)
        return;
    const QString sig = AmbxPinListSignature();
    if(sig == ambx_pins_sig_ && ambx_pins_layout_->count() > 0)
        return;
    ambx_pins_sig_ = sig;
    while(QLayoutItem* item = ambx_pins_layout_->takeAt(0))
    {
        if(item->widget())
            item->widget()->deleteLater();
        delete item;
    }

    SpatialLightingSceneProvider* provider = SpatialLightingSceneProvider::instance();
    const auto* list = provider ? provider->controllers() : nullptr;
    if(!list || list->empty())
    {
        ambx_pins_layout_->addWidget(new QLabel(QStringLiteral("No lights placed in the room yet."), ambx_pins_host_));
        return;
    }

    /* Combo order: Auto, then clockwise from N, then Centre → compass cell. */
    static const struct { const char* label; int cell; } kZones[] = {
        {"Auto", -1}, {"N", 1}, {"NE", 2}, {"E", 5}, {"SE", 8}, {"S", 7},
        {"SW", 6}, {"W", 3}, {"NW", 0}, {"Centre", 4}};

    int index = 0;
    for(const auto& t : *list)
    {
        const std::string key = GameWrapperCapture::AmbxPinKey(t.get());
        const int my_index = index++;
        if(key.empty())
            continue;
        GameWrapperCapture::AmbxPin pin;
        const auto found = capture_settings_.ambx_pins.find(key);
        if(found != capture_settings_.ambx_pins.end())
            pin = found->second;

        auto* row = new QWidget(ambx_pins_host_);
        auto* h = new QHBoxLayout(row);
        h->setContentsMargins(0, 0, 0, 0);
        h->setSpacing(6);
        auto* use = new QCheckBox(row);
        use->setChecked(pin.enabled);
        use->setToolTip(QStringLiteral("Light this device in amBX games"));
        h->addWidget(use);
        auto* name = new QLabel(ControllerDisplay::FormatControllerTransformLabel(t.get(), my_index), row);
        name->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        name->setToolTip(name->text());
        h->addWidget(name, 1);
        auto* zone = new QComboBox(row);
        for(const auto& z : kZones)
            zone->addItem(QString::fromLatin1(z.label), z.cell);
        zone->setCurrentIndex(std::max(0, zone->findData(pin.zone)));
        zone->setToolTip(QStringLiteral("Auto follows the light's room position; a zone pins it there."));
        h->addWidget(zone);
        auto* bright = new QSpinBox(row);
        bright->setRange(0, 100);
        bright->setSuffix(QStringLiteral(" %"));
        bright->setValue(pin.brightness);
        bright->setToolTip(QStringLiteral("Brightness in amBX games"));
        h->addWidget(bright);
        zone->setEnabled(pin.enabled);
        bright->setEnabled(pin.enabled);

        auto apply = [this, key, use, zone, bright]() {
            GameWrapperCapture::AmbxPin p;
            p.enabled = use->isChecked();
            p.zone = zone->currentData().toInt();
            p.brightness = bright->value();
            zone->setEnabled(p.enabled);
            bright->setEnabled(p.enabled);
            if(p.IsDefault())
                capture_settings_.ambx_pins.erase(key);
            else
                capture_settings_.ambx_pins[key] = p;
            emit ParametersChanged();
        };
        QObject::connect(use, &QCheckBox::toggled, this, apply);
        QObject::connect(zone, QOverload<int>::of(&QComboBox::currentIndexChanged), this, apply);
        QObject::connect(bright, QOverload<int>::of(&QSpinBox::valueChanged), this, apply);
        ambx_pins_layout_->addWidget(row);
    }
}

void GameWrapperCaptureEffect3D::EnsureAmbxLane(QWidget* root, QVBoxLayout* body)
{
    if(!root || !body || ambx_lane_)
    {
        return;
    }
    ambx_lane_ = new QWidget(root);
    ambx_lane_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    auto* col = new QVBoxLayout(ambx_lane_);
    col->setContentsMargins(0, 2, 0, 4);
    col->setSpacing(4);

    ambx_status_ = new QLabel(ambx_lane_);
    ambx_status_->setWordWrap(false);
    ambx_status_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    ambx_status_->setText(QStringLiteral("amBX cube → —"));
    ambx_status_->setToolTip(QStringLiteral("Live amBX cube → OpenRGB destinations."));
    col->addWidget(ambx_status_);

    ambx_compass_ = new AmbxCompassPreview(ambx_lane_);
    col->addWidget(ambx_compass_);

    ambx_cube_grid_ = new ChromaGridPreview(ambx_lane_);
    ambx_cube_grid_->setFixedHeight(54);
    ambx_cube_grid_->setToolTip(
        QStringLiteral("Raw 9×3 amBX cube (3 height bands × 3 compass rows). Same feed as the room grid."));
    col->addWidget(ambx_cube_grid_);

    body->addWidget(ambx_lane_);
    ambx_lane_->hide();
}

void GameWrapperCaptureEffect3D::EnsureChannelHud(QWidget* root, QVBoxLayout* body)
{
    if(!root || !body)
    {
        return;
    }
    for(std::uint8_t i = 0; i < GameLightingFormat::kDeviceCount; ++i)
    {
        ChannelHud& hud = channel_hud_[i];
        if(hud.row)
        {
            continue;
        }
        hud.row = new QWidget(root);
        hud.row->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        /* Fixed height so the Live feed does not jump when labels change. */
        constexpr int kHeadH = 18;
        constexpr int kMatrixH = 36;
        constexpr int kRowH = kHeadH + kMatrixH + 8;
        hud.row->setFixedHeight(kRowH);
        auto* col = new QVBoxLayout(hud.row);
        col->setContentsMargins(0, 2, 0, 2);
        col->setSpacing(2);

        auto* head = new QWidget(hud.row);
        head->setFixedHeight(kHeadH);
        head->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        auto* head_layout = new QHBoxLayout(head);
        head_layout->setContentsMargins(0, 0, 0, 0);
        head_layout->setSpacing(6);

        hud.swatch = new QLabel(head);
        hud.swatch->setFixedSize(14, 14);
        hud.swatch->setToolTip(QStringLiteral("Average colour for this Chroma channel"));
        hud.swatch->setStyleSheet(QStringLiteral("background:#111; border:1px solid #666;"));
        head_layout->addWidget(hud.swatch, 0, Qt::AlignVCenter);

        hud.text = new QLabel(head);
        hud.text->setWordWrap(false);
        hud.text->setFixedHeight(kHeadH);
        hud.text->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        hud.text->setTextInteractionFlags(Qt::TextSelectableByMouse);
        hud.text->setToolTip(QStringLiteral("Channel look + destination (single line; full text selectable)."));
        head_layout->addWidget(hud.text, 1);
        col->addWidget(head);

        hud.matrix = new ChromaGridPreview(hud.row);
        hud.matrix->setFixedHeight(kMatrixH);
        col->addWidget(hud.matrix);

        body->addWidget(hud.row);
    }
}

void GameWrapperCaptureEffect3D::ApplyLiveMode(bool ambx_live)
{
    if(hint_label_)
    {
        hint_label_->setText(
            ambx_live
                ? QStringLiteral("amBX is live. Each room LED takes the colour of its compass "
                                 "direction from your seat, like the amBX room radar: N is the front "
                                 "wall, LEDs near the seat are C, floor/desk/ceiling height picks "
                                 "Bottom/Middle/Top. C is this layer's Spatial Anchor: add a User or "
                                 "Chair reference point where you sit and pick it as the Spatial Anchor.")
                : QStringLiteral("Wrappers translate game SDKs into OpenRGB. Map destinations here; "
                                 "profiles save per game. amBX uses a room compass when live."));
    }
    if(ambx_lane_)
    {
        ambx_lane_->setVisible(ambx_live);
    }
    for(std::uint8_t i = 0; i < GameLightingFormat::kDeviceCount; ++i)
    {
        ChannelHud& hud = channel_hud_[i];
        if(hud.row)
        {
            /* amBX: hide Chroma matrices (compass + cube grid replace them). */
            hud.row->setVisible(!ambx_live);
        }
        ChannelMapRow& map = channel_map_[i];
        if(map.row)
        {
            /* Keep Keyboard mapping visible for the cube; hide idle Chroma slots. */
            const bool show = !ambx_live || i == static_cast<std::uint8_t>(GameLightingFormat::DeviceId::Keyboard);
            map.row->setVisible(show);
        }
    }
    /* First transition to live: ensure cube maps to the room so LEDs/grid actually paint. */
    if(ambx_live && !last_ambx_live_)
    {
        const GameWrapperCapture::DeviceMapping& kb =
            capture_settings_.devices[static_cast<size_t>(GameLightingFormat::DeviceId::Keyboard)];
        const bool mapped =
            kb.enabled && (kb.HasTarget(GameWrapperCapture::TargetDevice::WholeRoom)
                           || kb.HasTarget(GameWrapperCapture::TargetDevice::Desk)
                           || kb.HasTarget(GameWrapperCapture::TargetDevice::Floor)
                           || kb.HasTarget(GameWrapperCapture::TargetDevice::Ceiling)
                           || kb.HasTarget(GameWrapperCapture::TargetDevice::Left)
                           || kb.HasTarget(GameWrapperCapture::TargetDevice::Right));
        if(!mapped)
        {
            ApplyAmbxWholeRoomMap();
        }
    }
    last_ambx_live_ = ambx_live;
}

void GameWrapperCaptureEffect3D::RefreshStatusLabel()
{
    if(!status_label_)
    {
        return;
    }

    unsigned int total = 0, valid = 0, err = 0;
    std::string source;
    GameLightingBridge::GetStats(total, valid, err, source);

    const bool connected = GameLightingBridge::IsConnected();
    const auto snap = GameLightingBridge::GetSnapshot();
    const std::string prev_game = capture_settings_.active_game;
    /* Sync from the live GW01 source only (never empty / end-session clears). */
    const bool feed_live = !snap.source.empty() && (snap.has_devices || snap.has_ambx_aux);
    if(feed_live)
    {
        GameWrapperCapture::SyncActiveGameProfile(capture_settings_, snap.source, &snap);
        if(capture_settings_.active_game != prev_game)
        {
            RefreshProfileGamesCombo();
            RefreshMapRowWidgets();
        }
    }
    (void)source;

    const QString game = capture_settings_.active_game.empty()
                             ? QStringLiteral("—")
                             : QString::fromStdString(capture_settings_.active_game);
    const bool ambx_live = GameWrapperCapture::IsAmbxLive(snap);
    if(ambx_live != last_ambx_live_)
    {
        ApplyLiveMode(ambx_live);
    }
    RefreshAmbxSetupStatus();
    RebuildAmbxPinRows();

    if(banner_)
    {
        /* Keep showing the last game between frames; only a new live source changes it. */
        if(feed_live)
            banner_last_source_ = snap.source;
        const QString src = QString::fromStdString(banner_last_source_);
        const QString system = src.isEmpty()
                                   ? QString()
                                   : QString::fromUtf8(GameWrapperCapture::VendorSystemLabel(banner_last_source_));
        banner_->setGame(system, GameArtLookup::ExeFromSource(src), feed_live);
    }

    {
        const char* vendor = GameWrapperCapture::VendorSystemLabel(
            feed_live ? snap.source : banner_last_source_);
        const QString mode = (vendor && vendor[0]) ? QString::fromUtf8(vendor)
                             : ambx_live          ? QStringLiteral("amBX")
                                                  : QStringLiteral("Chroma");
        const QString feed = feed_live ? QStringLiteral("live")
                                       : (connected ? QStringLiteral("hold") : QStringLiteral("wait"));
        const QString status = QStringLiteral("SDK :6742 | %1 | %2 | %3 | %4 ok / %5 err")
                                   .arg(feed)
                                   .arg(mode)
                                   .arg(game)
                                   .arg(valid)
                                   .arg(err);
        if(status_label_->text() != status)
        {
            status_label_->setText(status);
            status_label_->setToolTip(
                QStringLiteral("%1\nActivity log updates when a live source appears "
                               "(not on game exit).")
                    .arg(status));
        }
    }

    if(activity_log_ && feed_live && capture_settings_.active_game != last_activity_game_)
    {
        last_activity_game_ = capture_settings_.active_game;
        activity_log_->appendPlainText(QStringLiteral("— live %1 —").arg(game));
        for(auto& hud : channel_hud_)
        {
            hud.last_sig.clear();
            hud.last_line.clear();
            hud.anim_latch = false;
        }
    }

    const GameLightingBridge::DeviceSample& kb_sample =
        snap.devices[static_cast<size_t>(GameLightingFormat::DeviceId::Keyboard)];
    if(ambx_live && ambx_compass_)
    {
        ambx_compass_->setFromCube(kb_sample);
    }
    if(ambx_live && ambx_cube_grid_)
    {
        ambx_cube_grid_->setFromSample(kb_sample);
    }
    /* Drive overlay / LED re-eval off the UDP feed, not only settings changes. */
    if(ambx_live && kb_sample.active && kb_sample.has_grid && kb_sample.grid_rgb.size() >= 27u * 3u)
    {
        const std::size_t nbytes = 27u * 3u;
        if(last_feed_rgb_.size() != nbytes
           || std::memcmp(last_feed_rgb_.data(), kb_sample.grid_rgb.data(), nbytes) != 0)
        {
            last_feed_rgb_.assign(kb_sample.grid_rgb.begin(), kb_sample.grid_rgb.begin() + (std::ptrdiff_t)nbytes);
            emit ParametersChanged();
        }
    }
    else if(!ambx_live && !last_feed_rgb_.empty())
    {
        last_feed_rgb_.clear();
        emit ParametersChanged();
    }
    if(ambx_live && ambx_status_)
    {
        const GameWrapperCapture::DeviceMapping& kb_map =
            capture_settings_.devices[static_cast<size_t>(GameLightingFormat::DeviceId::Keyboard)];
        const ChannelLook look = AnalyzeChannel(kb_sample);
        const QString dest = TargetsSummary(kb_map);
        QString line = kb_sample.active
                           ? QStringLiteral("amBX cube 9×3 %1 → %2").arg(look.label, dest)
                           : QStringLiteral("amBX cube idle → %1").arg(dest);
        if(snap.has_ambx_aux)
        {
            float fmax = 0.f, rmax = 0.f;
            std::uint8_t wave = 0;
            for(int i = 0; i < 9; ++i)
            {
                fmax = std::max(fmax, snap.ambx_fan[(size_t)i]);
                if(snap.ambx_rumble[(size_t)i] >= rmax)
                {
                    rmax = snap.ambx_rumble[(size_t)i];
                    if(snap.has_ambx_waveforms)
                        wave = snap.ambx_rumble_wave[(size_t)i];
                }
            }
            line += QStringLiteral(" | fan %.0f%% rumble %.0f%%").arg(fmax * 100.f).arg(rmax * 100.f);
            if(snap.has_ambx_waveforms && wave != 0)
            {
                const char* wn = "";
                switch(wave)
                {
                    case 1: wn = "hit"; break;
                    case 2: wn = "thud"; break;
                    case 3: wn = "explosion"; break;
                    case 4: wn = "shot"; break;
                    case 5: wn = "road"; break;
                    case 6: wn = "soft"; break;
                    case 7: wn = "hard"; break;
                    default: wn = "other"; break;
                }
                line += QStringLiteral(" (%1)").arg(QLatin1String(wn));
            }
        }
        if(ambx_status_->text() != line)
        {
            ambx_status_->setText(line);
            ambx_status_->setToolTip(line);
        }
    }

    for(std::uint8_t i = 0; i < GameLightingFormat::kDeviceCount; ++i)
    {
        if(ambx_live && i != static_cast<std::uint8_t>(GameLightingFormat::DeviceId::Keyboard))
        {
            continue;
        }

        ChannelHud& hud = channel_hud_[i];
        if(!hud.text || !hud.swatch)
        {
            continue;
        }

        const auto id = static_cast<GameLightingFormat::DeviceId>(i);
        const QString name = (ambx_live && id == GameLightingFormat::DeviceId::Keyboard)
                                 ? QStringLiteral("amBX cube")
                                 : QString::fromUtf8(GameLightingFormat::DeviceName(id));
        const GameWrapperCapture::DeviceMapping& map = capture_settings_.devices[i];
        const GameLightingBridge::DeviceSample& sample = snap.devices[i];
        ChannelLook look = AnalyzeChannel(sample);

        if(hud.row)
        {
            hud.row->setEnabled(sample.active);
        }
        if(channel_map_[i].enable)
        {
            channel_map_[i].enable->setText(sample.active ? name
                                                          : QStringLiteral("%1 (idle)").arg(name));
        }

        /* Hysteresis so fire flicker does not flip anim/wash every tick. */
        const int cells = sample.has_grid ? (int)sample.grid_rows * (int)sample.grid_cols : 0;
        if(sample.active && sample.has_grid && cells >= 20)
        {
            if(look.variance > 0.16f)
            {
                hud.anim_latch = true;
            }
            else if(look.variance < 0.08f)
            {
                hud.anim_latch = false;
            }
            const QString hue = DescribeHue(look.mean_r, look.mean_g, look.mean_b);
            look.label = hud.anim_latch ? QStringLiteral("anim/%1").arg(hue)
                                        : QStringLiteral("wash/%1").arg(hue);
            /* amBX 9×3: show how many compass cells are lit (heights max-blended). */
            if(ambx_live && GameWrapperCapture::IsAmbxCubeGrid(sample))
            {
                int compass_lit = 0;
                for(int compass = 0; compass < 9; ++compass)
                {
                    const int crow = compass / 3;
                    const int ccol = compass % 3;
                    float lum = 0.f;
                    for(int layer = 0; layer < 3; ++layer)
                    {
                        const std::size_t off =
                            ((std::size_t)(layer * 3 + crow) * 3u + (std::size_t)ccol) * 3u;
                        lum = std::max(lum,
                                       (sample.grid_rgb[off] + sample.grid_rgb[off + 1] +
                                        sample.grid_rgb[off + 2]) /
                                           255.0f);
                    }
                    if(lum > 0.06f)
                    {
                        ++compass_lit;
                    }
                }
                look.label = QStringLiteral("%1 %2/9").arg(look.label).arg(compass_lit);
            }
        }

        QString grid;
        if(sample.active && sample.has_grid)
        {
            grid = QStringLiteral("%1×%2").arg(sample.grid_rows).arg(sample.grid_cols);
        }
        else if(sample.active)
        {
            grid = QStringLiteral("1×1");
        }
        else
        {
            grid = QStringLiteral("—");
        }

        const QString dest = TargetsSummary(map);
        const QString line = sample.active ? QStringLiteral("%1 %2 %3 → %4").arg(name, grid, look.label, dest)
                                           : QStringLiteral("%1 idle → %2").arg(name, dest);
        if(line != hud.last_line)
        {
            hud.last_line = line;
            hud.text->setText(line);
            hud.text->setToolTip(
                QStringLiteral("%1\nlit %2  var %3")
                    .arg(line)
                    .arg(look.lit)
                    .arg(look.variance, 0, 'f', 3));
        }

        const QString css =
            QStringLiteral("background:%1; border:1px solid #888;").arg(look.swatch.name());
        if(css != hud.last_swatch_css)
        {
            hud.last_swatch_css = css;
            hud.swatch->setStyleSheet(css);
        }
        if(hud.matrix)
        {
            hud.matrix->setFromSample(sample);
        }

        /* Bucket RGB so fire flicker does not spam the activity log. */
        const QString sig =
            QStringLiteral("%1|%2|%3/%4/%5")
                .arg(look.label, grid)
                .arg(look.swatch.red() / 40)
                .arg(look.swatch.green() / 40)
                .arg(look.swatch.blue() / 40);
        if(activity_log_ && sig != hud.last_sig)
        {
            const bool first = hud.last_sig.isEmpty();
            hud.last_sig = sig;
            if(!first || sample.active)
            {
                activity_log_->appendPlainText(
                    QStringLiteral("%1: %2 → %3").arg(name, look.label, dest));
            }
        }
    }
}

nlohmann::json GameWrapperCaptureEffect3D::SaveSettings() const
{
    nlohmann::json j = SpatialEffect3D::SaveSettings();
    auto& g = j["game_wrapper_capture"];
    g["max_blend"] = capture_settings_.max_blend;
    g["active_game"] = capture_settings_.active_game;
    g["devices"] = DeviceMapToJson(capture_settings_.devices);

    nlohmann::json profiles = nlohmann::json::object();
    for(const auto& kv : capture_settings_.game_profiles)
    {
        profiles[kv.first] = DeviceMapToJson(kv.second);
    }
    if(!capture_settings_.active_game.empty())
    {
        profiles[capture_settings_.active_game] = DeviceMapToJson(capture_settings_.devices);
    }
    g["game_profiles"] = profiles;

    nlohmann::json pins = nlohmann::json::object();
    for(const auto& kv : capture_settings_.ambx_pins)
    {
        if(kv.second.IsDefault())
            continue;
        pins[kv.first] = {{"zone", kv.second.zone},
                          {"enabled", kv.second.enabled},
                          {"brightness", kv.second.brightness}};
    }
    g["ambx_pins"] = pins;
    return j;
}

void GameWrapperCaptureEffect3D::LoadSettings(const nlohmann::json& settings)
{
    SpatialEffect3D::LoadSettings(settings);
    if(!settings.contains("game_wrapper_capture") || !settings["game_wrapper_capture"].is_object())
    {
        return;
    }
    const nlohmann::json& g = settings["game_wrapper_capture"];
    capture_settings_.max_blend = g.value("max_blend", capture_settings_.max_blend);
    capture_settings_.active_game =
        GameWrapperCapture::NormalizeGameKey(g.value("active_game", capture_settings_.active_game));

    if(g.contains("devices"))
    {
        DeviceMapFromJson(g["devices"], capture_settings_.devices);
    }

    capture_settings_.ambx_pins.clear();
    if(g.contains("ambx_pins") && g["ambx_pins"].is_object())
    {
        constexpr std::size_t kMaxPins = 512;
        for(auto it = g["ambx_pins"].begin();
            it != g["ambx_pins"].end() && capture_settings_.ambx_pins.size() < kMaxPins;
            ++it)
        {
            if(!it.value().is_object() || it.key().empty() || it.key().size() > 512)
                continue;
            GameWrapperCapture::AmbxPin pin;
            const auto zone = it.value().value("zone", -1);
            pin.zone = (zone >= 0 && zone < 9) ? zone : -1;
            pin.enabled = it.value().value("enabled", true);
            pin.brightness = std::clamp(it.value().value("brightness", 100), 0, 100);
            if(!pin.IsDefault())
                capture_settings_.ambx_pins[it.key()] = pin;
        }
    }

    ambx_pins_sig_.clear(); /* show loaded pins on the next refresh */

    capture_settings_.game_profiles.clear();
    if(g.contains("game_profiles") && g["game_profiles"].is_object())
    {
        constexpr std::size_t kMaxProfiles = 64;
        for(auto it = g["game_profiles"].begin();
            it != g["game_profiles"].end() && capture_settings_.game_profiles.size() < kMaxProfiles;
            ++it)
        {
            const std::string key = GameWrapperCapture::NormalizeGameKey(it.key());
            if(key.empty() || key.size() > 96)
            {
                continue;
            }
            GameWrapperCapture::DeviceMapArray map{};
            GameWrapperCapture::Settings::ApplyIdentityMap(map);
            DeviceMapFromJson(it.value(), map);
            capture_settings_.game_profiles[key] = map;
        }
    }
    if(!capture_settings_.active_game.empty())
    {
        const auto it = capture_settings_.game_profiles.find(capture_settings_.active_game);
        if(it != capture_settings_.game_profiles.end())
        {
            capture_settings_.devices = it->second;
        }
        else
        {
            capture_settings_.game_profiles[capture_settings_.active_game] = capture_settings_.devices;
        }
    }
}

/**
 * This runs once per LED (and per overlay voxel), so copying the whole snapshot — six
 * device grids — and re-saving the profile each time was the dominant cost. The snapshot is
 * re-read only when the bridge revision changes; the profile sync runs on a new frame, a
 * different settings owner, or at most every 100 ms.
 */
static const GameLightingBridge::LightingSnapshot& SnapshotForRender(GameWrapperCapture::Settings& settings,
                                                                     bool& out_has_content)
{
    struct Cache
    {
        std::uint64_t rev = ~0ull;
        GameLightingBridge::LightingSnapshot snap;
        const void* synced_for = nullptr;
        std::uint64_t synced_rev = ~0ull;
        long long synced_ms = 0;
    };
    static thread_local Cache cache;

    const std::uint64_t rev = GameLightingBridge::DataRevision();
    if(rev != cache.rev)
    {
        cache.snap = GameLightingBridge::GetSnapshot();
        cache.rev = rev;
    }
    out_has_content = cache.snap.has_devices || cache.snap.has_ambx_aux;
    if(!out_has_content)
        return cache.snap;

    const long long now_ms = (long long)std::chrono::duration_cast<std::chrono::milliseconds>(
                                 std::chrono::steady_clock::now().time_since_epoch())
                                 .count();
    if(cache.synced_for != &settings || cache.synced_rev != cache.rev || now_ms - cache.synced_ms >= 100)
    {
        GameWrapperCapture::SyncActiveGameProfile(settings, cache.snap.source, &cache.snap);
        cache.synced_for = &settings;
        cache.synced_rev = cache.rev;
        cache.synced_ms = now_ms;
    }
    return cache.snap;
}

RGBColor GameWrapperCaptureEffect3D::CalculateColorGrid(float gx, float gy, float gz, float time, const GridContext3D& grid)
{
    (void)time;
    /* Hold last frame between sparse Chroma updates. Exit clears via pkt 13. */
    bool has_content = false;
    const GameLightingBridge::LightingSnapshot& snap = SnapshotForRender(capture_settings_, has_content);
    if(!has_content)
        return (RGBColor)0x00000000;

    const Vector3D effect_origin = GetEffectOriginGrid(grid);
    return GameWrapperCapture::RenderColor(snap,
                                           gx,
                                           gy,
                                           gz,
                                           effect_origin.x,
                                           effect_origin.y,
                                           effect_origin.z,
                                           grid,
                                           capture_settings_);
}

bool GameWrapperCaptureEffect3D::TryFillGpuRoomGridOverlayLayer(GpuRoomGridOverlayLayer& out,
                                                                const GridContext3D& grid,
                                                                float /*time_sec*/)
{
    if(!OverlayLayerAbiOk(out))
    {
        return false;
    }

    bool has_content = false;
    const GameLightingBridge::LightingSnapshot& snap = SnapshotForRender(capture_settings_, has_content);
    if(!snap.has_devices)
    {
        return false;
    }

    /* RGB volume so the room-grid overlay matches CalculateColorGrid / LEDs. 20 like the
     * action overlays: 8 was too coarse to show the amBX radar wedges and height bands. */
    constexpr int n = 20;
    std::vector<unsigned char> rgba((size_t)n * (size_t)n * (size_t)n * 4u, 0);
    const Vector3D origin = GetEffectOriginGrid(grid);
    const float dx = (grid.max_x > grid.min_x) ? (grid.max_x - grid.min_x) : 1.f;
    const float dy = (grid.max_y > grid.min_y) ? (grid.max_y - grid.min_y) : 1.f;
    const float dz = (grid.max_z > grid.min_z) ? (grid.max_z - grid.min_z) : 1.f;
    bool any_lit = false;
    for(int iz = 0; iz < n; ++iz)
    {
        const float gz = grid.min_z + ((float)iz + 0.5f) / (float)n * dz;
        for(int iy = 0; iy < n; ++iy)
        {
            const float gy = grid.min_y + ((float)iy + 0.5f) / (float)n * dy;
            for(int ix = 0; ix < n; ++ix)
            {
                const float gx = grid.min_x + ((float)ix + 0.5f) / (float)n * dx;
                const RGBColor c = GameWrapperCapture::RenderColor(snap,
                                                                  gx,
                                                                  gy,
                                                                  gz,
                                                                  origin.x,
                                                                  origin.y,
                                                                  origin.z,
                                                                  grid,
                                                                  capture_settings_);
                const unsigned char r = (unsigned char)RGBGetRValue(c);
                const unsigned char g = (unsigned char)RGBGetGValue(c);
                const unsigned char b = (unsigned char)RGBGetBValue(c);
                if(r | g | b)
                {
                    any_lit = true;
                }
                /* Atlas layout: width=n, height=n*n, row = iz*n + iy, col = ix. */
                const std::size_t pix = ((std::size_t)(iz * n + iy) * (std::size_t)n + (std::size_t)ix) * 4u;
                rgba[pix + 0] = r;
                rgba[pix + 1] = g;
                rgba[pix + 2] = b;
                rgba[pix + 3] = 255;
            }
        }
    }
    if(!any_lit)
    {
        return false;
    }

    out = GpuRoomGridOverlayLayer{};
    out.kind = GpuRoomGridOverlayLayer::KindVolumeAtlas;
    out.finish_mode = GpuRoomGridOverlayLayer::FinishRgb;
    out.atlas_n = n;
    FillOverlayVolumeFrame(out, grid);
    /* Atlas is baked across the full room grid — sample that, not the (often small)
       effect-volume box, or the overlay lattice stays black outside the box. */
    out.sample_room = true;

    if(SpatialOffscreenGlPool::hostContextReady())
    {
        SpatialOffscreenGlPool::Session gl;
        if(!gl)
        {
            return false;
        }
        room_overlay_handoff_.releaseDeferred();
        if(!room_overlay_handoff_.beginCompositeRgba8(n, n * n))
        {
            return false;
        }
        if(!room_overlay_handoff_.compositePlaneRgba8(rgba.data(), n, n * n, 0, 0, n, n * n))
        {
            return false;
        }
        if(room_overlay_handoff_.empty())
        {
            return false;
        }
        out.pool_src_tex = room_overlay_handoff_.textureId();
        out.pool_src_w = n;
        out.pool_src_h = n * n;
    }
    else
    {
        out.atlas_rgba = std::move(rgba);
    }
    return true;
}

bool GameWrapperCaptureEffect3D::IsPointOnActiveSurface(float, float, float, const GridContext3D&) const
{
    return true;
}
