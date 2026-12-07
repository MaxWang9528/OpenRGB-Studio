/*---------------------------------------------------------*\
| StudioEngine.h                                            |
|                                                           |
|   Canvas-based effect engine: every LED gets a position   |
|   on a shared 2D canvas, so one effect can sweep across   |
|   all devices.  Frames are rendered on a dedicated        |
|   thread at a steady rate, independent of the UI.         |
|                                                           |
|   SPDX-License-Identifier: GPL-2.0-or-later               |
\*---------------------------------------------------------*/

#pragma once

#include <QObject>
#include <QColor>
#include <QElapsedTimer>
#include <QHash>
#include <QJsonObject>
#include <QMap>
#include <QPointF>
#include <QString>
#include <QStringList>
#include <atomic>
#include <mutex>
#include <thread>
#include <vector>

class RGBController;

/*---------------------------------------------------------*\
| Canvas size in scene units                                |
\*---------------------------------------------------------*/
static const double STUDIO_CANVAS_W     = 1000.0;
static const double STUDIO_CANVAS_H     = 600.0;
static const double STUDIO_BAR_HEIGHT   = 30.0;

/*---------------------------------------------------------*\
| A zone is drawn as a bar of LEDs: a center point, a       |
| length and an angle (degrees, clockwise, 0 = left->right) |
\*---------------------------------------------------------*/
struct StudioZone
{
    QString         key;            /* stable id: device|location|zone */
    QString         label;
    RGBController*  controller;
    unsigned int    zone_idx;
    unsigned int    start_idx;      /* index of first LED in device    */
    unsigned int    led_count;      /* LEDs the device reports         */
    unsigned int    used_leds;      /* LEDs really connected (<= count) */
    bool            enabled;        /* false: zone is kept dark         */

    QPointF         center;
    double          length;
    double          angle;

    QPointF         LedPos(unsigned int i) const;   /* canvas coords   */
};

struct StudioParams
{
    QString     preset      = "Rainbow Wave";
    int         speed       = 50;   /* 1..100  */
    int         brightness  = 100;  /* 0..100  */
    QColor      color       = QColor(0, 140, 255);
};

class StudioEngine : public QObject
{
    Q_OBJECT

public:
    explicit StudioEngine(QObject* parent = nullptr);
    ~StudioEngine();

    static QStringList  PresetNames();
    static QColor       Render(const StudioParams& params, const QPointF& p, double t);

    /*-----------------------------------------------------*\
    | GUI-thread copy of the zones.  After editing one,     |
    | call ZoneEdited() (live) or ZoneMoved() (also saves). |
    \*-----------------------------------------------------*/
    std::vector<StudioZone>&    Zones() { return zones; }
    void        ZoneEdited();
    void        ZoneMoved();

    StudioParams Params() const;
    double      Now() const;

    void        SetPreset(const QString& name);
    void        SetSpeed(int value);
    void        SetBrightness(int value);
    void        SetColor(const QColor& value);

    bool        ShowPreview() const { return show_preview; }
    void        SetShowPreview(bool value);

    void        Save();

    /*-----------------------------------------------------*    | User presets = effect + speed + brightness + color +  |
    | layout.  Layout presets = placements only.            |
    \*-----------------------------------------------------*/
    QStringList UserPresetNames() const     { return user_presets.keys(); }
    QStringList LayoutPresetNames() const   { return layout_presets.keys(); }
    QString     CurrentLayout() const       { return current_layout; }   /* last loaded/saved layout preset */
    void        SaveUserPreset(const QString& name);
    bool        LoadUserPreset(const QString& name);
    void        DeleteUserPreset(const QString& name);
    void        SaveLayoutPreset(const QString& name);
    bool        LoadLayoutPreset(const QString& name);
    void        DeleteLayoutPreset(const QString& name);

public slots:
    void        RebuildZones();     /* after device list changes        */
    void        ClearZones();       /* before devices go away           */

signals:
    void        ZonesChanged();
    void        ParamsChanged();

private:
    void        Load();
    QJsonObject LayoutJson() const;
    void        ApplyLayoutJson(const QJsonObject& zs);
    void        ApplySavedToZones();
    void        ApplyCustomModes();
    void        PushToRenderer();
    void        RenderLoop();

    std::vector<StudioZone>     zones;          /* GUI thread           */

    mutable std::mutex          mtx;            /* guards below         */
    std::vector<StudioZone>     render_zones;
    StudioParams                params;
    bool                        dirty_static    = true;

    std::thread                 render_thread;
    std::atomic<bool>           running         { false };
    QElapsedTimer               clock;

    struct SavedPlacement { QPointF center; double length; double angle; unsigned int used_leds; bool enabled; };
    QHash<QString, SavedPlacement>  saved;
    bool                            show_preview = false;
    QMap<QString, QJsonObject>      user_presets;
    QMap<QString, QJsonObject>      layout_presets;
    QString                         current_layout;
};
