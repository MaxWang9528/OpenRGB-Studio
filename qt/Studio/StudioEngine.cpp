/*---------------------------------------------------------*\
| StudioEngine.cpp                                          |
|                                                           |
|   SPDX-License-Identifier: GPL-2.0-or-later               |
\*---------------------------------------------------------*/

#include "StudioEngine.h"

#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSet>
#include <chrono>
#include <algorithm>
#include <cmath>
#include <initializer_list>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#ifndef CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
#define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 0x00000002
#endif
#endif

#include "ResourceManager.h"
#include "RGBController.h"

static const char*  PRESET_PAUSED   = "Paused";     /* hands LEDs back to classic pages */
static const double PI              = 3.14159265358979;
static const int    TARGET_FPS      = 60;

QStringList StudioEngine::PresetNames()
{
    return { "Rainbow Wave", "Aurora", "Lava Lamp", "Ocean", "Plasma", "Starfield", "Sunset",
             "Spectrum Cycle", "Color Wave", "Breathing", "Static", "Off", PRESET_PAUSED };
}

static bool IsStaticPreset(const QString& p)
{
    return p == "Static" || p == "Off";
}

static QString ConfigPath()
{
    filesystem::path p = ResourceManager::get()->GetConfigurationDirectory() / "studio.json";
    return QString::fromStdWString(p.wstring());
}

static double Wrap01(double v)
{
    return v - std::floor(v);
}

QPointF StudioZone::LedPos(unsigned int i) const
{
    double f   = (used_leds == 0) ? 0.0 : (i + 0.5) / used_leds - 0.5;
    double rad = angle * PI / 180.0;
    return center + QPointF(std::cos(rad), std::sin(rad)) * (f * length);
}

/*---------------------------------------------------------*\
| Lifetime                                                  |
\*---------------------------------------------------------*/
StudioEngine::StudioEngine(QObject* parent) : QObject(parent)
{
    Load();
    clock.start();
    running         = true;
    render_thread   = std::thread(&StudioEngine::RenderLoop, this);
}

StudioEngine::~StudioEngine()
{
    running = false;
    if(render_thread.joinable())
    {
        render_thread.join();
    }
    Save();
}

double StudioEngine::Now() const
{
    return clock.elapsed() / 1000.0;
}

StudioParams StudioEngine::Params() const
{
    std::lock_guard<std::mutex> lock(mtx);
    return params;
}

/*---------------------------------------------------------*\
| Zones                                                     |
\*---------------------------------------------------------*/
void StudioEngine::ClearZones()
{
    zones.clear();
    PushToRenderer();
    emit ZonesChanged();
}

void StudioEngine::RebuildZones()
{
    zones.clear();

    int row = 0;
    for(RGBController* c : ResourceManager::get()->GetRGBControllers())
    {
        if(c == nullptr || c->GetHidden())
        {
            continue;
        }

        QString dev_key = QString::fromStdString(c->GetName() + "|" + c->GetLocation());

        for(unsigned int z = 0; z < c->GetZoneCount(); z++)
        {
            unsigned int n = c->GetZoneLEDsCount(z);
            if(n == 0)
            {
                continue;
            }

            StudioZone sz;
            sz.key          = dev_key + "|" + QString::fromStdString(c->GetZoneName(z));
            sz.label        = QString::fromStdString(c->GetName() + " - " + c->GetZoneName(z));
            sz.controller   = c;
            sz.zone_idx     = z;
            sz.start_idx    = c->GetZoneStartIndex(z);
            sz.led_count    = n;

            if(saved.contains(sz.key))
            {
                sz.center   = saved[sz.key].center;
                sz.length   = saved[sz.key].length;
                sz.angle    = saved[sz.key].angle;
                unsigned int u = saved[sz.key].used_leds;
                sz.used_leds   = (u == 0 || u > n) ? n : u;
                sz.enabled     = saved[sz.key].enabled;
            }
            else
            {
                /* default: one row per zone, length grows with LED count */
                sz.length   = qBound(120.0, n * 12.0, 900.0);
                sz.center   = QPointF(50 + sz.length / 2, 50 + (row % 9) * 62);
                sz.angle    = 0.0;
                sz.used_leds= n;
                sz.enabled  = true;
            }
            row++;
            zones.push_back(sz);
        }
    }

    ApplyCustomModes();
    PushToRenderer();
    emit ZonesChanged();
}

void StudioEngine::ApplyCustomModes()
{
    if(Params().preset == PRESET_PAUSED)
    {
        return;
    }

    QSet<RGBController*> done;
    for(StudioZone& z : zones)
    {
        if(!done.contains(z.controller))
        {
            z.controller->SetCustomMode();
            done.insert(z.controller);
        }
    }
}

void StudioEngine::PushToRenderer()
{
    std::lock_guard<std::mutex> lock(mtx);
    render_zones = zones;
    dirty_static = true;
}

void StudioEngine::ZoneEdited()
{
    PushToRenderer();
}

void StudioEngine::ZoneMoved()
{
    for(const StudioZone& z : zones)
    {
        saved[z.key] = { z.center, z.length, z.angle, z.used_leds, z.enabled };
    }
    PushToRenderer();
    Save();
}

/*---------------------------------------------------------*\
| Settings                                                  |
\*---------------------------------------------------------*/
void StudioEngine::SetPreset(const QString& name)
{
    bool was_paused;
    {
        std::lock_guard<std::mutex> lock(mtx);
        was_paused      = (params.preset == PRESET_PAUSED);
        params.preset   = name;
        dirty_static    = true;
    }
    if(was_paused && name != PRESET_PAUSED)
    {
        ApplyCustomModes();
    }
    Save();
}

void StudioEngine::SetSpeed(int value)
{
    { std::lock_guard<std::mutex> lock(mtx); params.speed = value; }
    Save();
}

void StudioEngine::SetBrightness(int value)
{
    { std::lock_guard<std::mutex> lock(mtx); params.brightness = value; dirty_static = true; }
    Save();
}

void StudioEngine::SetColor(const QColor& value)
{
    { std::lock_guard<std::mutex> lock(mtx); params.color = value; dirty_static = true; }
    Save();
}

void StudioEngine::SetShowPreview(bool value)
{
    show_preview = value;
    Save();
}

/*---------------------------------------------------------*\
| Layout <-> JSON                                           |
\*---------------------------------------------------------*/
QJsonObject StudioEngine::LayoutJson() const
{
    QJsonObject zs;
    for(auto it = saved.begin(); it != saved.end(); ++it)
    {
        QJsonObject z;
        z["cx"]         = it.value().center.x();
        z["cy"]         = it.value().center.y();
        z["length"]     = it.value().length;
        z["angle"]      = it.value().angle;
        z["leds"]       = (int)it.value().used_leds;
        z["enabled"]    = it.value().enabled;
        zs[it.key()]    = z;
    }
    return zs;
}

void StudioEngine::ApplyLayoutJson(const QJsonObject& zs)
{
    saved.clear();
    for(auto it = zs.begin(); it != zs.end(); ++it)
    {
        QJsonObject z = it.value().toObject();
        if(z.contains("length"))
        {
            saved[it.key()] = { QPointF(z["cx"].toDouble(), z["cy"].toDouble()), z["length"].toDouble(), z["angle"].toDouble(), (unsigned int)z["leds"].toInt(0), z["enabled"].toBool(true) };
        }
        else
        {
            /* first-version format: rect + vertical flag */
            double x = z["x"].toDouble(), y = z["y"].toDouble(), w = z["w"].toDouble(), h = z["h"].toDouble();
            bool   v = z["vertical"].toBool();
            saved[it.key()] = { QPointF(x + w / 2, y + h / 2), v ? h : w, v ? 90.0 : 0.0, 0u, true };
        }
    }
}

/* Re-apply the saved placements to the live zones (zones not in
   the layout keep their current placement) */
void StudioEngine::ApplySavedToZones()
{
    for(StudioZone& z : zones)
    {
        if(saved.contains(z.key))
        {
            const SavedPlacement& s = saved[z.key];
            z.center    = s.center;
            z.length    = s.length;
            z.angle     = s.angle;
            z.used_leds = (s.used_leds == 0 || s.used_leds > z.led_count) ? z.led_count : s.used_leds;
            z.enabled   = s.enabled;
        }
        else
        {
            saved[z.key] = { z.center, z.length, z.angle, z.used_leds, z.enabled };
        }
    }
    PushToRenderer();
    emit ZonesChanged();
}

/*---------------------------------------------------------*\
| Presets                                                   |
\*---------------------------------------------------------*/
void StudioEngine::SaveUserPreset(const QString& name)
{
    StudioParams p = Params();
    QJsonObject  o;
    o["preset"]     = p.preset;
    o["speed"]      = p.speed;
    o["brightness"] = p.brightness;
    o["color"]      = p.color.name();
    if(!current_layout.isEmpty())
    {
        /* by name: editing that layout later also changes this preset */
        o["layout_name"] = current_layout;
    }
    user_presets[name] = o;
    Save();
}

bool StudioEngine::LoadUserPreset(const QString& name)
{
    if(!user_presets.contains(name))
    {
        return false;
    }
    QJsonObject o = user_presets[name];
    bool was_paused;
    {
        std::lock_guard<std::mutex> lock(mtx);
        was_paused = (params.preset == PRESET_PAUSED);
        if(PresetNames().contains(o["preset"].toString()))
        {
            params.preset = o["preset"].toString();
        }
        params.speed        = o["speed"].toInt(params.speed);
        params.brightness   = o["brightness"].toInt(params.brightness);
        params.color        = QColor(o["color"].toString(params.color.name()));
        dirty_static        = true;
    }
    QString layout_name = o["layout_name"].toString();
    if(layout_presets.contains(layout_name))
    {
        ApplyLayoutJson(layout_presets[layout_name]);
        ApplySavedToZones();
        current_layout = layout_name;
    }
    if(was_paused)
    {
        ApplyCustomModes();
    }
    Save();
    emit ParamsChanged();
    return true;
}

void StudioEngine::DeleteUserPreset(const QString& name)
{
    user_presets.remove(name);
    Save();
}

void StudioEngine::SaveLayoutPreset(const QString& name)
{
    layout_presets[name] = LayoutJson();
    current_layout       = name;
    Save();
}

bool StudioEngine::LoadLayoutPreset(const QString& name)
{
    if(!layout_presets.contains(name))
    {
        return false;
    }
    ApplyLayoutJson(layout_presets[name]);
    ApplySavedToZones();
    current_layout = name;
    Save();
    return true;
}

void StudioEngine::DeleteLayoutPreset(const QString& name)
{
    layout_presets.remove(name);
    if(current_layout == name)
    {
        current_layout.clear();
    }
    Save();
}

/*---------------------------------------------------------*\
| studio.json                                               |
\*---------------------------------------------------------*/
void StudioEngine::Load()
{
    QFile f(ConfigPath());
    if(!f.open(QIODevice::ReadOnly))
    {
        return;
    }
    /* const: operator[] on a non-const QJsonObject inserts missing keys */
    const QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();

    if(PresetNames().contains(o.value("preset").toString()))
    {
        params.preset = o.value("preset").toString();
    }
    params.speed        = o.value("speed").toInt(params.speed);
    params.brightness   = o.value("brightness").toInt(params.brightness);
    if(o.contains("color"))
    {
        params.color = QColor(o.value("color").toString());
    }
    show_preview = o.value("show_preview").toBool(false);
    current_layout = o.value("current_layout").toString();

    ApplyLayoutJson(o.value("zones").toObject());

    const QJsonObject up = o.value("user_presets").toObject();
    for(auto it = up.begin(); it != up.end(); ++it)
    {
        user_presets[it.key()] = it.value().toObject();
    }
    const QJsonObject lp = o.value("layout_presets").toObject();
    for(auto it = lp.begin(); it != lp.end(); ++it)
    {
        layout_presets[it.key()] = it.value().toObject();
    }

    /*-----------------------------------------------------*\
    | One-time migration (no presets_version yet): keep the |
    | existing setup as "My Layout" / "My Setup"            |
    \*-----------------------------------------------------*/
    if(o.value("presets_version").toInt(0) < 1 && !saved.isEmpty())
    {
        if(!layout_presets.contains("My Layout"))
        {
            layout_presets["My Layout"] = LayoutJson();
        }
        if(!user_presets.contains("My Setup"))
        {
            QJsonObject u;
            u["preset"]     = params.preset;
            u["speed"]      = params.speed;
            u["brightness"] = params.brightness;
            u["color"]      = params.color.name();
            u["layout"]     = LayoutJson();
            user_presets["My Setup"] = u;
        }
        Save();     /* persist right away (also writes presets_version) */
    }

    /*-----------------------------------------------------*\
    | presets_version 2: presets refer to a layout preset   |
    | by name instead of carrying their own coordinates.    |
    \*-----------------------------------------------------*/
    if(o.value("presets_version").toInt(0) < 2)
    {
        auto find_layout = [this](const QJsonObject& l) -> QString
        {
            for(auto it = layout_presets.begin(); it != layout_presets.end(); ++it)
            {
                if(it.value() == l) return it.key();
            }
            return QString();
        };
        for(auto it = user_presets.begin(); it != user_presets.end(); ++it)
        {
            QJsonObject u = it.value();
            if(!u.contains("layout")) continue;
            QJsonObject l    = u.value("layout").toObject();
            QString     name = find_layout(l);
            if(name.isEmpty())
            {
                name = it.key() + " layout";
                layout_presets[name] = l;
            }
            u.remove("layout");
            u["layout_name"] = name;
            it.value() = u;
        }
        if(current_layout.isEmpty())
        {
            current_layout = find_layout(LayoutJson());
        }
        Save();
    }
}

void StudioEngine::Save()
{
    QJsonObject up, lp;
    for(auto it = user_presets.begin(); it != user_presets.end(); ++it)     up[it.key()] = it.value();
    for(auto it = layout_presets.begin(); it != layout_presets.end(); ++it) lp[it.key()] = it.value();

    StudioParams p = Params();
    QJsonObject o;
    o["preset"]         = p.preset;
    o["speed"]          = p.speed;
    o["brightness"]     = p.brightness;
    o["color"]          = p.color.name();
    o["show_preview"]   = show_preview;
    o["zones"]          = LayoutJson();
    o["user_presets"]   = up;
    o["layout_presets"] = lp;
    o["current_layout"] = current_layout;
    o["presets_version"]= 2;

    QFile f(ConfigPath());
    if(f.open(QIODevice::WriteOnly | QIODevice::Truncate))
    {
        f.write(QJsonDocument(o).toJson());
    }
}

/*---------------------------------------------------------*\
| Effects (brightness applied)                              |
\*---------------------------------------------------------*/
/*---------------------------------------------------------*\
| Smooth 3D value noise in [0,1], for organic effects       |
\*---------------------------------------------------------*/
static double Hash3(int x, int y, int z)
{
    unsigned int h = (unsigned int)x * 374761393u + (unsigned int)y * 668265263u + (unsigned int)z * 2147483647u;
    h = (h ^ (h >> 13)) * 1274126177u;
    h ^= h >> 16;
    return (h & 0xFFFFFF) / double(0xFFFFFF);
}

static double Smooth(double t) { return t * t * (3.0 - 2.0 * t); }
static double Lerp(double a, double b, double t) { return a + (b - a) * t; }

static double Noise3(double x, double y, double z)
{
    int    xi = (int)std::floor(x), yi = (int)std::floor(y), zi = (int)std::floor(z);
    double xf = Smooth(x - xi),     yf = Smooth(y - yi),     zf = Smooth(z - zi);

    double c000 = Hash3(xi, yi, zi),         c100 = Hash3(xi + 1, yi, zi);
    double c010 = Hash3(xi, yi + 1, zi),     c110 = Hash3(xi + 1, yi + 1, zi);
    double c001 = Hash3(xi, yi, zi + 1),     c101 = Hash3(xi + 1, yi, zi + 1);
    double c011 = Hash3(xi, yi + 1, zi + 1), c111 = Hash3(xi + 1, yi + 1, zi + 1);

    return Lerp(Lerp(Lerp(c000, c100, xf), Lerp(c010, c110, xf), yf),
                Lerp(Lerp(c001, c101, xf), Lerp(c011, c111, xf), yf), zf);
}

/* two octaves: big shapes + fine detail */
static double Fbm(double x, double y, double z)
{
    return 0.65 * Noise3(x, y, z) + 0.35 * Noise3(x * 2.3 + 17.0, y * 2.3 + 5.0, z * 1.7);
}

static QColor MixColor(const QColor& a, const QColor& b, double t)
{
    t = std::clamp(t, 0.0, 1.0);
    return QColor::fromRgbF(Lerp(a.redF(), b.redF(), t), Lerp(a.greenF(), b.greenF(), t), Lerp(a.blueF(), b.blueF(), t));
}

/* sample a list of color stops at t in [0,1] */
static QColor Palette(std::initializer_list<QColor> stops, double t)
{
    std::vector<QColor> c(stops);
    t = std::clamp(t, 0.0, 1.0) * (c.size() - 1);
    size_t i = std::min((size_t)t, c.size() - 2);
    return MixColor(c[i], c[i + 1], t - i);
}

/*---------------------------------------------------------*\
| Base color: every effect is shifted toward the chosen     |
| color.  Palette effects are rotated so their native hue   |
| lands on it; spectrum effects sweep a band centred on it. |
| Saturation of the chosen color scales the effect's.       |
\*---------------------------------------------------------*/
struct BaseColor { double hue; double sat; };

static BaseColor GetBase(const QColor& col)
{
    double h = col.hsvHueF();
    return { (h < 0.0) ? 0.0 : h, col.hsvSaturationF() };
}

static QColor Rehue(const QColor& c, double native_hue, const BaseColor& base)
{
    double h = c.hsvHueF();
    if(h < 0.0) h = native_hue;                       /* gray stop */
    return QColor::fromHsvF((float)Wrap01(h + base.hue - native_hue),
                            (float)(c.hsvSaturationF() * base.sat),
                            (float)c.valueF());
}

/* phase 0..1 -> hue swinging smoothly around the base hue (no seam) */
static QColor SpectrumAround(double phase, const BaseColor& base, double span, double value = 1.0)
{
    double tri = 1.0 - std::fabs(2.0 * Wrap01(phase) - 1.0);
    return QColor::fromHsvF((float)Wrap01(base.hue + (tri - 0.5) * span), (float)base.sat, (float)value);
}

QColor StudioEngine::Render(const StudioParams& prm, const QPointF& p, double t)
{
    double  rate = 0.05 + (prm.speed / 100.0) * 0.95;   /* cycles per second */
    double  x    = p.x() / STUDIO_CANVAS_W;
    double  y    = p.y() / STUDIO_CANVAS_H;
    double  b    = prm.brightness / 100.0;
    BaseColor base = GetBase(prm.color);
    QColor  c(0, 0, 0);

    if(prm.preset == "Rainbow Wave")
    {
        c = SpectrumAround(x - t * rate * 0.5, base, 0.7);
    }
    else if(prm.preset == "Aurora")
    {
        /* drifting curtains of green / teal / violet with dark gaps */
        double s        = t * rate * 0.35;
        double curtain  = Fbm(x * 3.0 + s * 0.6, y * 0.8, s * 0.5);
        double glow     = std::pow(std::clamp((curtain - 0.32) / 0.5, 0.0, 1.0), 1.6);
        double tint     = Fbm(x * 1.5 - s * 0.3, y * 1.2 + 9.0, s * 0.3);
        QColor hue      = Palette({ QColor(20, 255, 120), QColor(0, 220, 200), QColor(60, 120, 255), QColor(170, 60, 255) }, tint);
        double k        = 0.06 + 0.94 * glow;
        hue = Rehue(hue, 0.42, base);
        c = QColor::fromRgbF(hue.redF() * k, hue.greenF() * k, hue.blueF() * k);
    }
    else if(prm.preset == "Lava Lamp")
    {
        /* slow blobs rising, deep red through orange to yellow */
        double s = t * rate * 0.3;
        double n = Fbm(x * 2.2, y * 2.2 + s, s * 0.4);
        c = Rehue(Palette({ QColor(25, 0, 0), QColor(170, 0, 10), QColor(255, 60, 0), QColor(255, 170, 20) }, std::pow(n, 1.3) * 1.15), 0.03, base);
    }
    else if(prm.preset == "Ocean")
    {
        /* rolling swells with foam on the crests */
        double s    = t * rate * 0.5;
        double wave = 0.5 + 0.5 * std::sin((x * 3.0 + y * 1.5 - s) * 2.0 * PI);
        double n    = Fbm(x * 3.0 - s * 0.4, y * 2.0, s * 0.3);
        double v    = 0.55 * wave + 0.45 * n;
        c = Rehue(Palette({ QColor(0, 10, 60), QColor(0, 70, 170), QColor(0, 170, 220), QColor(200, 245, 255) }, std::pow(v, 1.4)), 0.56, base);
    }
    else if(prm.preset == "Plasma")
    {
        double s = t * rate * 0.6;
        double v = std::sin(x * 9.0 + s)
                 + std::sin((y * 7.0 + s) * 0.9)
                 + std::sin((x * 6.0 + y * 6.0 + s * 1.3))
                 + std::sin(std::sqrt((x - 0.5) * (x - 0.5) * 80.0 + (y - 0.5) * (y - 0.5) * 80.0) - s);
        c = SpectrumAround(v / 8.0 + s * 0.05, base, 0.6);
        c = QColor::fromHsvF(c.hsvHueF(), (float)(c.hsvSaturationF() * 0.9), 1.0f);
    }
    else if(prm.preset == "Starfield")
    {
        /* dim night tint of the chosen color with stars twinkling in and out */
        int     gx      = (int)std::floor(p.x() / 22.0), gy = (int)std::floor(p.y() / 22.0);
        double  seed    = Hash3(gx, gy, 7);
        double  phase   = t * rate * (0.25 + seed * 0.5) + seed * 13.0;
        double  tw      = std::pow(std::max(0.0, std::sin(phase * 2.0 * PI)), 12.0);
        QColor  night   = QColor::fromRgbF(prm.color.redF() * 0.08, prm.color.greenF() * 0.08, prm.color.blueF() * 0.08);
        QColor  star    = MixColor(QColor(255, 255, 255), prm.color, seed * 0.5);
        c = (seed > 0.45) ? MixColor(night, star, tw) : night;
    }
    else if(prm.preset == "Sunset")
    {
        /* warm horizon gradient (top to bottom) that slowly breathes */
        double s = t * rate * 0.2;
        double v = y + 0.12 * std::sin(s * 2.0 * PI + x * 3.0) + 0.1 * (Fbm(x * 2.0, y * 2.0, s) - 0.5);
        c = Rehue(Palette({ QColor(40, 0, 90), QColor(200, 20, 120), QColor(255, 70, 40), QColor(255, 170, 0) }, v), 0.0, base);
    }
    else if(prm.preset == "Spectrum Cycle")
    {
        c = SpectrumAround(t * rate * 0.25, base, 0.7);
    }
    else if(prm.preset == "Color Wave")
    {
        /* a soft band of the chosen color sweeping left to right */
        double pos  = Wrap01(t * rate * 0.35) * 1.4 - 0.2;
        double k    = std::max(0.0, 1.0 - std::fabs(x - pos) / 0.2);
        c = QColor::fromRgbF(prm.color.redF() * k, prm.color.greenF() * k, prm.color.blueF() * k);
    }
    else if(prm.preset == "Breathing")
    {
        double k = 0.5 - 0.5 * std::cos(2.0 * PI * t * rate * 0.5);
        k = k * k;
        c = QColor::fromRgbF(prm.color.redF() * k, prm.color.greenF() * k, prm.color.blueF() * k);
    }
    else if(prm.preset == "Static")
    {
        c = prm.color;
    }

    /*-----------------------------------------------------*\
    | Scale by brightness.  Above 100% a channel would pass |
    | full, so the color is scaled back to keep its hue:    |
    | dim LEDs brighten, already-full colors stay as-is.    |
    \*-----------------------------------------------------*/
    double r  = c.redF() * b, g = c.greenF() * b, bl = c.blueF() * b;
    double mx = std::max({ r, g, bl });
    if(mx > 1.0)
    {
        r /= mx; g /= mx; bl /= mx;
    }
    return QColor::fromRgbF((float)r, (float)g, (float)bl);
}

/*---------------------------------------------------------*\
| Render thread: steady 60 FPS, unaffected by UI work.      |
| Each device's own update thread sends what it can; slow   |
| buses (RAM over SMBus) simply skip intermediate frames.   |
\*---------------------------------------------------------*/
void StudioEngine::RenderLoop()
{
    using namespace std::chrono;

#ifdef _WIN32
    HANDLE wait_timer = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
#endif

    const auto  frame   = microseconds(1000000 / TARGET_FPS);
    auto        next    = steady_clock::now();

    while(running)
    {
        {
            std::lock_guard<std::mutex> lock(mtx);

            bool active = (params.preset != PRESET_PAUSED) && !render_zones.empty()
                       && !(IsStaticPreset(params.preset) && !dirty_static);
            if(active)
            {
                double t = Now();
                QSet<RGBController*> touched;
                for(const StudioZone& z : render_zones)
                {
                    unsigned int lit = z.enabled ? z.used_leds : 0;   /* disabled: all black */
                    for(unsigned int i = 0; i < lit; i++)
                    {
                        QColor c = Render(params, z.LedPos(i), t);
                        z.controller->SetColor(z.start_idx + i, ToRGBColor(c.red(), c.green(), c.blue()));
                    }
                    for(unsigned int i = lit; i < z.led_count; i++)
                    {
                        z.controller->SetColor(z.start_idx + i, 0);   /* not connected */
                    }
                    touched.insert(z.controller);
                }
                for(RGBController* c : touched)
                {
                    c->UpdateLEDs();
                }
                dirty_static = false;
            }
        }

        next += frame;
        auto now = steady_clock::now();
        if(next < now - milliseconds(100))
        {
            next = now;     /* fell far behind: don't try to catch up */
        }

#ifdef _WIN32
        if(wait_timer)
        {
            LARGE_INTEGER due;
            due.QuadPart = -(LONGLONG)(duration_cast<nanoseconds>(next - steady_clock::now()).count() / 100);
            if(due.QuadPart < 0)
            {
                SetWaitableTimer(wait_timer, &due, 0, nullptr, nullptr, FALSE);
                WaitForSingleObject(wait_timer, INFINITE);
            }
            continue;
        }
#endif
        std::this_thread::sleep_until(next);
    }

#ifdef _WIN32
    if(wait_timer)
    {
        CloseHandle(wait_timer);
    }
#endif
}
