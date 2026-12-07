/*---------------------------------------------------------*\
| StudioWindow.h                                            |
|                                                           |
|   Minimal dark front end: Presets page + Layout canvas.   |
|                                                           |
|   SPDX-License-Identifier: GPL-2.0-or-later               |
\*---------------------------------------------------------*/

#pragma once

#include <QWidget>
#include <QTimer>

class QButtonGroup;
class QCheckBox;
class QComboBox;
class QSlider;
class QDoubleSpinBox;
class QLabel;
class QSpinBox;
class QGraphicsScene;
class QPushButton;
class QStackedWidget;
class StudioEngine;
class StudioLayoutView;

class StudioWindow : public QWidget
{
    Q_OBJECT

public:
    explicit StudioWindow(QWidget* classic_window, QWidget* parent = nullptr);
    ~StudioWindow();

    void    OnDeviceListUpdated();
    void    OnDetectionStarted();

protected:
    void    closeEvent(QCloseEvent* event) override;
    void    resizeEvent(QResizeEvent* event) override;

private:
    QWidget*    BuildPresetsPage();
    QWidget*    BuildLayoutPage();
    void        RebuildLayoutScene();
    void        UpdateColorButton();
    void        FitLayout();
    void        RefreshProps();
    void        SyncControls();
    QWidget*    BuildPresetBar(QComboBox*& combo, bool layout);
    void        RefreshPresetCombos();

    StudioEngine*       engine;
    QWidget*            classic;
    QStackedWidget*     stack;
    QButtonGroup*       nav_group;
    QButtonGroup*       preset_group;
    QPushButton*        color_button;
    QSlider*            speed_slider;
    QSlider*            bright_slider;
    QComboBox*          user_combo;
    QComboBox*          layout_combo;
    QGraphicsScene*     scene;
    StudioLayoutView*   view;
    QTimer              repaint_timer;

    QWidget*            props_row;
    QCheckBox*          props_enabled;
    QLabel*             props_name;
    QLabel*             props_leds_hint;
    QSpinBox*           props_leds;
    QDoubleSpinBox*     props_length;
    QDoubleSpinBox*     props_angle;
    int                 selected_zone   = -1;
    bool                loading_props   = false;
};
