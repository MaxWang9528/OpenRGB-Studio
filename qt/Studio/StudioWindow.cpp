/*---------------------------------------------------------*\
| StudioWindow.cpp                                          |
|                                                           |
|   SPDX-License-Identifier: GPL-2.0-or-later               |
\*---------------------------------------------------------*/

#include "StudioWindow.h"
#include "StudioEngine.h"

#include <QApplication>
#include <QButtonGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QInputDialog>
#include <QLineEdit>
#include <QMessageBox>
#include <QCloseEvent>
#include <QColorDialog>
#include <QGraphicsItem>
#include <QGraphicsScene>
#include <QGraphicsSceneHoverEvent>
#include <QGraphicsSceneMouseEvent>
#include <QGraphicsSceneWheelEvent>
#include <QGraphicsSimpleTextItem>
#include <QGraphicsView>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QImage>
#include <QLabel>
#include <QPainter>
#include <QPushButton>
#include <QSlider>
#include <QSpinBox>
#include <QDoubleSpinBox>
#include <QStackedWidget>
#include <QThread>
#include <QVBoxLayout>
#include <cmath>
#include <functional>

#include "ResourceManager.h"
#include "RGBController.h"

/*---------------------------------------------------------*\
| Style                                                     |
\*---------------------------------------------------------*/
static const char* STUDIO_QSS = R"(
QWidget            { background: #15161b; color: #e6e6ea; font-size: 10pt; }
#Sidebar           { background: #0e0f13; }
#Sidebar QPushButton { text-align: left; padding: 10px 16px; border: none; border-radius: 8px; background: transparent; color: #b8b9c2; }
#Sidebar QPushButton:hover   { background: #1d1f27; }
#Sidebar QPushButton:checked { background: #262938; color: #ffffff; }
#Brand             { font-size: 15pt; font-weight: 600; padding: 14px 16px 18px 16px; background: transparent; }
#PageTitle         { font-size: 17pt; font-weight: 600; background: transparent; }
#Hint              { color: #8a8b95; background: transparent; }
#Tile              { border: 2px solid #262938; border-radius: 12px; padding: 0px; color: #ffffff; font-weight: 600; text-align: bottom left; }
#Tile:checked      { border: 2px solid #ffffff; }
#Card              { background: #1c1d24; border-radius: 12px; }
QLabel, QCheckBox  { background: transparent; }
QCheckBox::indicator { width: 16px; height: 16px; border-radius: 4px; border: 1px solid #4a4d5d; background: #1c1d24; }
QCheckBox::indicator:checked { background: #7c5cff; border: 1px solid #7c5cff; }
QSlider::groove:horizontal { height: 6px; background: #2a2c38; border-radius: 3px; }
QSlider::sub-page:horizontal { background: #7c5cff; border-radius: 3px; }
QSlider::handle:horizontal { width: 16px; margin: -6px 0; border-radius: 8px; background: #ffffff; }
QGraphicsView      { border: none; background: #101116; }
)";

static QString TileGradient(const QString& preset)
{
    if(preset == "Rainbow Wave")   return "qlineargradient(x1:0,y1:0,x2:1,y2:0, stop:0 #ff0040, stop:0.25 #ffd000, stop:0.5 #00ff80, stop:0.75 #0080ff, stop:1 #c000ff)";
    if(preset == "Aurora")         return "qlineargradient(x1:0,y1:1,x2:1,y2:0, stop:0 #04140c, stop:0.35 #14ff78, stop:0.6 #00c8c8, stop:0.85 #8a3cff, stop:1 #0a0618)";
    if(preset == "Lava Lamp")      return "qradialgradient(cx:0.35,cy:0.7,radius:0.9, stop:0 #ffaa14, stop:0.35 #ff3c00, stop:0.7 #a0000a, stop:1 #190000)";
    if(preset == "Ocean")          return "qlineargradient(x1:0,y1:0,x2:0,y2:1, stop:0 #c8f5ff, stop:0.3 #00aadc, stop:0.7 #0046aa, stop:1 #000a3c)";
    if(preset == "Plasma")         return "qlineargradient(x1:0,y1:0,x2:1,y2:1, stop:0 #ff00c8, stop:0.33 #ffd200, stop:0.66 #00e6ff, stop:1 #7800ff)";
    if(preset == "Starfield")      return "qradialgradient(cx:0.7,cy:0.3,radius:0.25, stop:0 #ffffff, stop:0.15 #8cb4ff, stop:1 #050814)";
    if(preset == "Sunset")         return "qlineargradient(x1:0,y1:0,x2:0,y2:1, stop:0 #28005a, stop:0.4 #c81478, stop:0.7 #ff4628, stop:1 #ffaa00)";
    if(preset == "Spectrum Cycle") return "qlineargradient(x1:0,y1:0,x2:1,y2:1, stop:0 #ff3d7f, stop:1 #3d7fff)";
    if(preset == "Color Wave")     return "qlineargradient(x1:0,y1:0,x2:1,y2:0, stop:0 #10131c, stop:0.5 #00a0ff, stop:1 #10131c)";
    if(preset == "Breathing")      return "qradialgradient(cx:0.5,cy:0.5,radius:0.7, stop:0 #00a0ff, stop:1 #10131c)";
    if(preset == "Static")         return "#0088ff";
    if(preset == "Off")            return "#0b0b0e";
    return "#2a2c38";   /* Paused */
}

/*---------------------------------------------------------*\
| Layout view: optionally paints the live effect itself as  |
| the canvas background                                     |
\*---------------------------------------------------------*/
class StudioLayoutView : public QGraphicsView
{
public:
    StudioLayoutView(QGraphicsScene* s, StudioEngine* e) : QGraphicsView(s), engine(e) {}

    void UpdatePreview()
    {
        const int       W   = 200;
        const int       H   = 120;
        StudioParams    p   = engine->Params();
        double          t   = engine->Now();

        if(image.size() != QSize(W, H))
        {
            image = QImage(W, H, QImage::Format_RGB32);
        }
        for(int y = 0; y < H; y++)
        {
            QRgb* line = (QRgb*)image.scanLine(y);
            for(int x = 0; x < W; x++)
            {
                QPointF pt((x + 0.5) * STUDIO_CANVAS_W / W, (y + 0.5) * STUDIO_CANVAS_H / H);
                line[x] = StudioEngine::Render(p, pt, t).rgb();
            }
        }
    }

protected:
    void drawBackground(QPainter* painter, const QRectF& rect) override
    {
        painter->fillRect(rect, QColor("#0b0c10"));
        QRectF canvas(0, 0, STUDIO_CANVAS_W, STUDIO_CANVAS_H);
        if(engine->ShowPreview() && !image.isNull())
        {
            painter->fillRect(canvas, QColor("#101116"));
            painter->setRenderHint(QPainter::SmoothPixmapTransform);
            painter->setOpacity(0.22);
            painter->drawImage(canvas, image);
            painter->setOpacity(1.0);
        }
        else
        {
            painter->fillRect(canvas, QColor("#101116"));
        }
        painter->setPen(QPen(QColor("#2a2c38"), 2, Qt::DashLine));
        painter->setBrush(Qt::NoBrush);
        painter->drawRect(canvas);
    }

private:
    StudioEngine*   engine;
    QImage          image;
};

/*---------------------------------------------------------*\
| Layout canvas item: one zone, drawn as a bar of LEDs.     |
|   drag body           move                                |
|   drag round handle   rotate freely + set length          |
|                       (hold Shift to snap to 15 degrees)  |
|   scroll              longer / shorter                    |
|   Ctrl + scroll       rotate 5 degrees                    |
|   double-click        rotate 90 degrees                   |
\*---------------------------------------------------------*/
class ZoneItem : public QGraphicsItem
{
public:
    static constexpr double HANDLE_R   = 8.0;
    static constexpr double HANDLE_GAP = 14.0;

    ZoneItem(StudioEngine* e, int idx) : engine(e), index(idx)
    {
        setFlags(ItemIsMovable | ItemIsSelectable | ItemSendsGeometryChanges);
        setAcceptHoverEvents(true);
        setToolTip(Zone().label);

        label = new QGraphicsSimpleTextItem(Zone().label, this);
        label->setBrush(QColor("#c9cad3"));
        label->setFlag(ItemIgnoresTransformations);

        Sync();
    }

    StudioZone& Zone() { return engine->Zones()[index]; }
    int         Index() const { return index; }

    QRectF boundingRect() const override
    {
        const StudioZone& z = engine->Zones()[index];
        double h = STUDIO_BAR_HEIGHT / 2 + 2;
        return QRectF(-z.length / 2 - 2, -h, z.length + HANDLE_GAP + HANDLE_R + 4, 2 * h);
    }

    void paint(QPainter* p, const QStyleOptionGraphicsItem*, QWidget*) override
    {
        StudioZone& z       = Zone();
        bool        preview = engine->ShowPreview();
        QRectF      bar(-z.length / 2, -STUDIO_BAR_HEIGHT / 2, z.length, STUDIO_BAR_HEIGHT);
        QColor      accent  = isSelected() ? QColor("#7c5cff") : QColor(preview ? "#ffffff" : "#3a3d4d");

        p->setRenderHint(QPainter::Antialiasing);
        p->setOpacity(z.enabled ? 1.0 : 0.3);
        p->setPen(QPen(accent, preview ? 1.5 : 2));
        p->setBrush(preview ? QBrush(Qt::NoBrush) : QBrush(QColor("#1c1d24")));
        p->drawRoundedRect(bar, 6, 6);

        if(!preview)
        {
            /* LEDs, live colors read back from the device */
            double dot = qBound(3.0, z.length / z.used_leds * 0.8, 14.0);
            dot        = qMin(dot, STUDIO_BAR_HEIGHT * 0.6);
            p->setPen(Qt::NoPen);
            for(unsigned int i = 0; i < z.used_leds; i++)
            {
                RGBColor c = z.controller->GetColor(z.start_idx + i);
                double   x = -z.length / 2 + (i + 0.5) * z.length / z.used_leds;
                p->setBrush(QColor(RGBGetRValue(c), RGBGetGValue(c), RGBGetBValue(c)));
                p->drawEllipse(QPointF(x, 0), dot / 2, dot / 2);
            }
        }

        /* rotate handle */
        p->setPen(QPen(accent, 1.5));
        p->drawLine(QPointF(z.length / 2, 0), HandleCenter() - QPointF(HANDLE_R, 0));
        p->setBrush(QColor("#15161b"));
        p->drawEllipse(HandleCenter(), HANDLE_R, HANDLE_R);
    }

    /* Push zone geometry into the item */
    void Sync()
    {
        prepareGeometryChange();
        StudioZone& z = Zone();
        setPos(z.center);
        setRotation(z.angle);
        /* label stays upright and screen-sized; lift it above the bar in pixels */
        label->setPos(-z.length / 2, -STUDIO_BAR_HEIGHT / 2);
        label->setText(z.enabled ? z.label : z.label + "  (disabled)");
        label->setOpacity(z.enabled ? 1.0 : 0.5);
        label->setTransform(QTransform::fromTranslate(0, -20));
        update();
    }

protected:
    QPointF HandleCenter() const
    {
        return QPointF(engine->Zones()[index].length / 2 + HANDLE_GAP, 0);
    }

    bool OnHandle(const QPointF& local) const
    {
        QPointF d = local - HandleCenter();
        return (d.x() * d.x() + d.y() * d.y()) <= (HANDLE_R + 4) * (HANDLE_R + 4);
    }

    QVariant itemChange(GraphicsItemChange change, const QVariant& value) override
    {
        if(change == ItemPositionChange)
        {
            QPointF c = value.toPointF();
            c.setX(qBound(0.0, c.x(), STUDIO_CANVAS_W));
            c.setY(qBound(0.0, c.y(), STUDIO_CANVAS_H));
            return c;
        }
        if(change == ItemPositionHasChanged && !rotating)
        {
            Zone().center = pos();
            engine->ZoneEdited();
        }
        return QGraphicsItem::itemChange(change, value);
    }

    void hoverMoveEvent(QGraphicsSceneHoverEvent* e) override
    {
        setCursor(OnHandle(e->pos()) ? Qt::CrossCursor : Qt::SizeAllCursor);
    }

    void mousePressEvent(QGraphicsSceneMouseEvent* e) override
    {
        if(e->button() == Qt::LeftButton && OnHandle(e->pos()))
        {
            rotating = true;
            setSelected(true);
            e->accept();
            return;
        }
        QGraphicsItem::mousePressEvent(e);
    }

    void mouseMoveEvent(QGraphicsSceneMouseEvent* e) override
    {
        if(!rotating)
        {
            QGraphicsItem::mouseMoveEvent(e);
            return;
        }
        StudioZone& z   = Zone();
        QPointF     v   = e->scenePos() - z.center;
        double      ang = std::atan2(v.y(), v.x()) * 180.0 / 3.14159265358979;
        if(e->modifiers() & Qt::ShiftModifier)
        {
            ang = std::round(ang / 15.0) * 15.0;
        }
        double len  = 2.0 * (std::hypot(v.x(), v.y()) - HANDLE_GAP);
        z.angle     = ang;
        z.length    = qBound(30.0, len, 1100.0);
        Sync();
        engine->ZoneEdited();
    }

    void mouseReleaseEvent(QGraphicsSceneMouseEvent* e) override
    {
        rotating = false;
        QGraphicsItem::mouseReleaseEvent(e);
        engine->ZoneMoved();
    }

    void wheelEvent(QGraphicsSceneWheelEvent* e) override
    {
        StudioZone& z = Zone();
        if(e->modifiers() & Qt::ControlModifier)
        {
            z.angle += (e->delta() > 0 ? 5.0 : -5.0);
        }
        else
        {
            z.length = qBound(30.0, z.length * (e->delta() > 0 ? 1.1 : 1.0 / 1.1), 1100.0);
        }
        Sync();
        engine->ZoneMoved();
        e->accept();
    }

    void mouseDoubleClickEvent(QGraphicsSceneMouseEvent*) override
    {
        Zone().angle = std::fmod(Zone().angle + 90.0, 360.0);
        Sync();
        engine->ZoneMoved();
    }

private:
    StudioEngine*               engine;
    int                         index;
    QGraphicsSimpleTextItem*    label;
    bool                        rotating = false;
};

/*---------------------------------------------------------*\
| Device list changes come from detection threads; handle   |
| them on the GUI thread before the old controllers go away |
\*---------------------------------------------------------*/
static void StudioResourceManagerCallback(void* this_ptr, unsigned int update_reason)
{
    StudioWindow* w = (StudioWindow*)this_ptr;
    std::function<void()> fn;

    if(update_reason == RESOURCEMANAGER_UPDATE_REASON_DEVICE_LIST_UPDATED)
    {
        fn = [w]() { w->OnDeviceListUpdated(); };
    }
    else if(update_reason == RESOURCEMANAGER_UPDATE_REASON_DETECTION_STARTED)
    {
        fn = [w]() { w->OnDetectionStarted(); };
    }
    else
    {
        return;
    }

    if(QThread::currentThread() != qApp->thread())
    {
        QMetaObject::invokeMethod(w, fn, Qt::BlockingQueuedConnection);
    }
    else
    {
        fn();
    }
}

/*---------------------------------------------------------*\
| Window                                                    |
\*---------------------------------------------------------*/
StudioWindow::StudioWindow(QWidget* classic_window, QWidget* parent) : QWidget(parent), classic(classic_window)
{
    setWindowTitle("OpenRGB Studio");
    setStyleSheet(STUDIO_QSS);
    resize(1180, 720);

    engine = new StudioEngine(this);

    /* sidebar */
    QWidget*        sidebar = new QWidget(this);
    sidebar->setObjectName("Sidebar");
    sidebar->setFixedWidth(200);
    QVBoxLayout*    side    = new QVBoxLayout(sidebar);
    side->setContentsMargins(10, 10, 10, 14);
    QLabel*         brand   = new QLabel("OpenRGB Studio");
    brand->setObjectName("Brand");
    side->addWidget(brand);

    stack     = new QStackedWidget(this);
    nav_group = new QButtonGroup(this);
    const QStringList pages = { "Presets", "Layout" };
    for(int i = 0; i < pages.size(); i++)
    {
        QPushButton* b = new QPushButton(pages[i]);
        b->setCheckable(true);
        b->setChecked(i == 0);
        nav_group->addButton(b, i);
        side->addWidget(b);
    }
    side->addStretch();
    QPushButton* classic_btn = new QPushButton("Classic OpenRGB");
    side->addWidget(classic_btn);
    connect(classic_btn, &QPushButton::clicked, this, [this]() { if(classic) { classic->showNormal(); classic->raise(); } });

    stack->addWidget(BuildPresetsPage());
    stack->addWidget(BuildLayoutPage());
    connect(nav_group, &QButtonGroup::idClicked, this, [this](int id)
    {
        stack->setCurrentIndex(id);
        FitLayout();
    });

    QHBoxLayout* root = new QHBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);
    root->addWidget(sidebar);
    root->addWidget(stack, 1);

    connect(engine, &StudioEngine::ZonesChanged, this, &StudioWindow::RebuildLayoutScene);
    connect(engine, &StudioEngine::ParamsChanged, this, &StudioWindow::SyncControls);

    /* UI repaint only; LEDs are driven by the engine's own thread */
    repaint_timer.setTimerType(Qt::PreciseTimer);
    connect(&repaint_timer, &QTimer::timeout, this, [this]()
    {
        if(stack->currentIndex() != 1 || !isVisible())
        {
            return;
        }
        if(engine->ShowPreview())
        {
            view->UpdatePreview();
        }
        view->viewport()->update();
        RefreshProps();
    });
    repaint_timer.start(33);

    ResourceManager::get()->RegisterResourceManagerCallback(StudioResourceManagerCallback, this);
    engine->RebuildZones();
    RefreshPresetCombos();
    if(!engine->CurrentLayout().isEmpty())
    {
        layout_combo->setCurrentText(engine->CurrentLayout());
    }
}

StudioWindow::~StudioWindow()
{
    ResourceManager::get()->UnregisterResourceManagerCallback(StudioResourceManagerCallback, this);
}

void StudioWindow::OnDeviceListUpdated()
{
    engine->RebuildZones();
}

void StudioWindow::OnDetectionStarted()
{
    engine->ClearZones();
}

void StudioWindow::FitLayout()
{
    view->fitInView(QRectF(-10, -30, STUDIO_CANVAS_W + 20, STUDIO_CANVAS_H + 40), Qt::KeepAspectRatio);
    for(QGraphicsItem* item : scene->items())
    {
        if(ZoneItem* zi = dynamic_cast<ZoneItem*>(item))
        {
            zi->Sync();
        }
    }
}

void StudioWindow::resizeEvent(QResizeEvent* event)
{
    QWidget::resizeEvent(event);
    FitLayout();
}

void StudioWindow::closeEvent(QCloseEvent* event)
{
    /* The X button hides to the tray and effects keep running; tray Exit quits for real */
    engine->Save();
    if(event->spontaneous())
    {
        hide();
        event->ignore();
    }
    else
    {
        event->accept();
    }
}

QWidget* StudioWindow::BuildPresetsPage()
{
    QWidget*        page    = new QWidget;
    QVBoxLayout*    v       = new QVBoxLayout(page);
    v->setContentsMargins(32, 26, 32, 26);
    v->setSpacing(16);

    QLabel* title = new QLabel("Presets");
    title->setObjectName("PageTitle");
    v->addWidget(title);
    QLabel* hint = new QLabel("One effect across every device. Arrange devices on the Layout page so waves flow in the right order.");
    hint->setObjectName("Hint");
    hint->setWordWrap(true);
    v->addWidget(hint);
    v->addWidget(BuildPresetBar(user_combo, false));

    /* tiles */
    QGridLayout* grid = new QGridLayout;
    grid->setSpacing(14);
    preset_group = new QButtonGroup(this);
    const QStringList   names   = StudioEngine::PresetNames();
    const QString       current = engine->Params().preset;
    for(int i = 0; i < names.size(); i++)
    {
        QPushButton* tile = new QPushButton(names[i]);
        tile->setObjectName("Tile");
        tile->setCheckable(true);
        tile->setFixedSize(168, 92);
        tile->setStyleSheet(QString("#Tile { background: %1; }").arg(TileGradient(names[i])));
        tile->setChecked(names[i] == current);
        preset_group->addButton(tile, i);
        grid->addWidget(tile, i / 5, i % 5);
    }
    connect(preset_group, &QButtonGroup::idClicked, this, [this, names](int id) { engine->SetPreset(names[id]); });
    v->addLayout(grid);

    /* controls card */
    StudioParams    prm     = engine->Params();
    QWidget*        card    = new QWidget;
    card->setObjectName("Card");
    QGridLayout*    cg      = new QGridLayout(card);
    cg->setContentsMargins(20, 16, 20, 16);
    cg->setHorizontalSpacing(18);

    QSlider* speed = speed_slider = new QSlider(Qt::Horizontal);
    speed->setRange(1, 400);
    speed->setValue(prm.speed);
    connect(speed, &QSlider::valueChanged, engine, &StudioEngine::SetSpeed);

    /*-----------------------------------------------------*\
    | Above 100% the effect is boosted: dim parts get       |
    | brighter, already-full colors stay as they are.       |
    \*-----------------------------------------------------*/
    QSlider* bright = bright_slider = new QSlider(Qt::Horizontal);
    bright->setRange(0, 300);
    bright->setValue(prm.brightness);
    connect(bright, &QSlider::valueChanged, engine, &StudioEngine::SetBrightness);

    QLabel* speed_val  = new QLabel;
    QLabel* bright_val = new QLabel;
    speed_val->setMinimumWidth(44);
    bright_val->setMinimumWidth(44);
    auto update_vals = [speed, bright, speed_val, bright_val]()
    {
        speed_val->setText(QString::number(speed->value()));
        bright_val->setText(QString::number(bright->value()) + "%");
    };
    update_vals();
    connect(speed,  &QSlider::valueChanged, this, update_vals);
    connect(bright, &QSlider::valueChanged, this, update_vals);
    connect(engine, &StudioEngine::ParamsChanged, this, [this, speed_val, bright_val]()
    {
        StudioParams p = engine->Params();
        speed_val->setText(QString::number(p.speed));
        bright_val->setText(QString::number(p.brightness) + "%");
    });

    color_button = new QPushButton;
    color_button->setFixedSize(64, 28);
    UpdateColorButton();
    connect(color_button, &QPushButton::clicked, this, [this]()
    {
        QColor c = QColorDialog::getColor(engine->Params().color, this, "Preset color");
        if(c.isValid())
        {
            engine->SetColor(c);
            UpdateColorButton();
        }
    });

    cg->addWidget(new QLabel("Speed"),      0, 0);
    cg->addWidget(speed,                    0, 1);
    cg->addWidget(speed_val,                0, 2);
    cg->addWidget(new QLabel("Brightness"), 1, 0);
    cg->addWidget(bright,                   1, 1);
    cg->addWidget(bright_val,               1, 2);
    cg->addWidget(new QLabel("Color"),      2, 0);
    cg->addWidget(color_button,             2, 1, Qt::AlignLeft);
    QLabel* chint = new QLabel("Color is the base color for every effect.");
    chint->setObjectName("Hint");
    cg->addWidget(chint,                    3, 1);
    cg->setColumnStretch(1, 1);
    card->setMaximumWidth(860);
    v->addWidget(card);
    v->addStretch();
    return page;
}

/*---------------------------------------------------------*\
| Saved presets bar: [combo] Load  Save as...  Delete       |
|   layout == false: full presets (effect+settings+layout)  |
|   layout == true:  layout presets (placements only)       |
\*---------------------------------------------------------*/
QWidget* StudioWindow::BuildPresetBar(QComboBox*& combo, bool layout)
{
    QWidget*        bar = new QWidget;
    QHBoxLayout*    h   = new QHBoxLayout(bar);
    h->setContentsMargins(0, 0, 0, 0);
    h->setSpacing(8);

    QLabel* lbl = new QLabel(layout ? "Layout preset" : "My presets");
    combo       = new QComboBox;
    combo->setMinimumWidth(180);
    QPushButton* load = new QPushButton("Load");
    QPushButton* save = new QPushButton("Save as...");
    QPushButton* del  = new QPushButton("Delete");
    for(QPushButton* b : { load, save, del })
    {
        b->setStyleSheet("QPushButton { background: #262938; border: none; border-radius: 6px; padding: 6px 12px; }"
                         "QPushButton:hover { background: #33374a; }");
    }
    combo->setStyleSheet("QComboBox { background: #1c1d24; border: 1px solid #33374a; border-radius: 6px; padding: 4px 8px; }");
    h->addWidget(lbl);
    h->addWidget(combo);
    h->addWidget(load);
    h->addWidget(save);
    h->addWidget(del);
    if(!layout)
    {
        h->addStretch();
    }

    QComboBox* cb = combo;
    connect(load, &QPushButton::clicked, this, [this, cb, layout]()
    {
        QString name = cb->currentText();
        if(name.isEmpty()) return;
        if(layout) engine->LoadLayoutPreset(name);
        else       engine->LoadUserPreset(name);
    });
    connect(save, &QPushButton::clicked, this, [this, cb, layout]()
    {
        bool    ok;
        QString name = QInputDialog::getText(this, layout ? "Save layout preset" : "Save preset",
                                             layout ? "Name for this layout:"
                                                    : (engine->CurrentLayout().isEmpty()
                                                       ? QString("Name for this preset (effect, speed, brightness, color).\nNo saved layout is active, so the layout is not included.")
                                                       : QString("Name for this preset (effect, speed, brightness, color and layout \"%1\"):").arg(engine->CurrentLayout())),
                                             QLineEdit::Normal, cb->currentText(), &ok).trimmed();
        if(!ok || name.isEmpty()) return;
        QStringList existing = layout ? engine->LayoutPresetNames() : engine->UserPresetNames();
        if(existing.contains(name) &&
           QMessageBox::question(this, "Overwrite", QString("Replace \"%1\"?").arg(name)) != QMessageBox::Yes)
        {
            return;
        }
        if(layout) engine->SaveLayoutPreset(name);
        else       engine->SaveUserPreset(name);
        RefreshPresetCombos();
        cb->setCurrentText(name);
    });
    connect(del, &QPushButton::clicked, this, [this, cb, layout]()
    {
        QString name = cb->currentText();
        if(name.isEmpty() || QMessageBox::question(this, "Delete", QString("Delete \"%1\"?").arg(name)) != QMessageBox::Yes) return;
        if(layout) engine->DeleteLayoutPreset(name);
        else       engine->DeleteUserPreset(name);
        RefreshPresetCombos();
    });
    return bar;
}

void StudioWindow::RefreshPresetCombos()
{
    for(auto pair : { std::make_pair(user_combo, engine->UserPresetNames()), std::make_pair(layout_combo, engine->LayoutPresetNames()) })
    {
        QString cur = pair.first->currentText();
        pair.first->clear();
        pair.first->addItems(pair.second);
        if(pair.second.contains(cur)) pair.first->setCurrentText(cur);
    }
}

/* After a preset loads: reflect its settings in the controls */
void StudioWindow::SyncControls()
{
    StudioParams p = engine->Params();
    QSignalBlocker b1(speed_slider), b2(bright_slider);
    speed_slider->setValue(p.speed);
    bright_slider->setValue(p.brightness);
    int idx = StudioEngine::PresetNames().indexOf(p.preset);
    if(QAbstractButton* tile = preset_group->button(idx))
    {
        tile->setChecked(true);
    }
    UpdateColorButton();
    if(!engine->CurrentLayout().isEmpty())
    {
        layout_combo->setCurrentText(engine->CurrentLayout());
    }
}

void StudioWindow::UpdateColorButton()
{
    color_button->setStyleSheet(QString("background: %1; border-radius: 6px; border: 1px solid #3a3d4d;").arg(engine->Params().color.name()));
}

QWidget* StudioWindow::BuildLayoutPage()
{
    QWidget*        page    = new QWidget;
    QVBoxLayout*    v       = new QVBoxLayout(page);
    v->setContentsMargins(32, 26, 32, 26);
    v->setSpacing(12);

    QHBoxLayout* head = new QHBoxLayout;
    QLabel* title = new QLabel("Layout");
    title->setObjectName("PageTitle");
    head->addWidget(title);
    head->addStretch();
    head->addSpacing(16);
    head->addWidget(BuildPresetBar(layout_combo, true));
    head->addSpacing(16);
    QCheckBox* preview = new QCheckBox("Show effect in background");
    preview->setChecked(engine->ShowPreview());
    head->addWidget(preview);
    v->addLayout(head);

    QLabel* hint = new QLabel("Place each device where it sits in your case.  Drag to move  ·  drag the round handle to rotate and stretch (Shift snaps to 15°)  ·  "
                              "scroll to resize  ·  Ctrl+scroll to rotate  ·  double-click to turn 90°.");
    hint->setObjectName("Hint");
    hint->setWordWrap(true);
    v->addWidget(hint);

    /* properties of the selected zone */
    props_row               = new QWidget;
    props_row->setObjectName("Card");
    QHBoxLayout* pr         = new QHBoxLayout(props_row);
    pr->setContentsMargins(16, 8, 16, 8);
    pr->setSpacing(10);
    props_name              = new QLabel;
    props_name->setStyleSheet("font-weight: 600;");
    props_leds              = new QSpinBox;
    props_length            = new QDoubleSpinBox;
    props_angle             = new QDoubleSpinBox;
    props_length->setRange(30, 1100);
    props_length->setDecimals(0);
    props_length->setSingleStep(10);
    props_angle->setRange(-360, 360);
    props_angle->setDecimals(0);
    props_angle->setSuffix(QString::fromUtf8("°"));
    props_angle->setWrapping(true);
    props_enabled           = new QCheckBox("Enabled");
    pr->addWidget(props_enabled);
    pr->addSpacing(8);
    pr->addWidget(props_name, 1);
    pr->addWidget(new QLabel("LEDs"));
    pr->addWidget(props_leds);
    props_leds_hint         = new QLabel;
    props_leds_hint->setObjectName("Hint");
    pr->addWidget(props_leds_hint);
    pr->addSpacing(12);
    pr->addWidget(new QLabel("Length"));
    pr->addWidget(props_length);
    pr->addSpacing(12);
    pr->addWidget(new QLabel("Angle"));
    pr->addWidget(props_angle);
    props_row->setVisible(false);
    v->addWidget(props_row);

    auto edit = [this](std::function<void(StudioZone&)> fn)
    {
        if(loading_props || selected_zone < 0 || selected_zone >= (int)engine->Zones().size())
        {
            return;
        }
        fn(engine->Zones()[selected_zone]);
        for(QGraphicsItem* item : scene->items())
        {
            if(ZoneItem* zi = dynamic_cast<ZoneItem*>(item))
            {
                if(zi->Index() == selected_zone) zi->Sync();
            }
        }
        engine->ZoneMoved();
    };
    connect(props_enabled, &QCheckBox::toggled, this, [edit](bool on)
    {
        edit([on](StudioZone& z) { z.enabled = on; });
    });
    connect(props_leds,   QOverload<int>::of(&QSpinBox::valueChanged),          this, [edit](int n)    { edit([n](StudioZone& z) { z.used_leds = (unsigned int)n; }); });
    connect(props_length, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, [edit](double l) { edit([l](StudioZone& z) { z.length = l; }); });
    connect(props_angle,  QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, [edit](double a) { edit([a](StudioZone& z) { z.angle = a; }); });

    scene = new QGraphicsScene(-10, -30, STUDIO_CANVAS_W + 20, STUDIO_CANVAS_H + 40, this);
    connect(scene, &QGraphicsScene::selectionChanged, this, [this]()
    {
        selected_zone = -1;
        for(QGraphicsItem* item : scene->selectedItems())
        {
            if(ZoneItem* zi = dynamic_cast<ZoneItem*>(item)) { selected_zone = zi->Index(); break; }
        }
        RefreshProps();
    });
    view  = new StudioLayoutView(scene, engine);
    view->setRenderHint(QPainter::Antialiasing);
    view->setViewportUpdateMode(QGraphicsView::FullViewportUpdate);
    view->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    view->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    v->addWidget(view, 1);

    connect(preview, &QCheckBox::toggled, this, [this](bool on)
    {
        engine->SetShowPreview(on);
        if(on)
        {
            view->UpdatePreview();
        }
        view->viewport()->update();
    });
    return page;
}

void StudioWindow::RefreshProps()
{
    bool valid = selected_zone >= 0 && selected_zone < (int)engine->Zones().size();
    props_row->setVisible(valid);
    if(!valid)
    {
        return;
    }
    const StudioZone& z = engine->Zones()[selected_zone];
    loading_props = true;
    props_name->setText(z.label);
    props_enabled->setChecked(z.enabled);
    props_leds->setEnabled(z.enabled);
    props_length->setEnabled(z.enabled);
    props_angle->setEnabled(z.enabled);
    props_leds->setRange(1, (int)z.led_count);
    props_leds_hint->setText(QString("of %1").arg(z.led_count));
    if(!props_leds->hasFocus())   props_leds->setValue((int)z.used_leds);
    if(!props_length->hasFocus()) props_length->setValue(z.length);
    if(!props_angle->hasFocus())  props_angle->setValue(z.angle);
    loading_props = false;
}

void StudioWindow::RebuildLayoutScene()
{
    selected_zone = -1;
    scene->clear();
    for(int i = 0; i < (int)engine->Zones().size(); i++)
    {
        scene->addItem(new ZoneItem(engine, i));
    }
    FitLayout();
}
