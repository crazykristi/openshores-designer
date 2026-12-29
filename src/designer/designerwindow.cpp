#include <QActionGroup>
//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|
// shipgen designer - draw a ship with triangles and turn it into a blueprint.
//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|

#include <memory>
#include "mesh.h"
#include "designerwindow.h"
#include "../bridgeshape.h"
#include "interiorstyle.h"
#include "effects.h"
#include "folders.h"
#include "livedisplay.h"
#include "standins.h"
#include "texturepreview.h"
#include "windowhelp.h"
#include <QMouseEvent>
#include "texcompressdialog.h"
#include "texcompress.h"
#include "updater.h"
#include "interior.h"
#include "plangen.h"
#include "pieceparts.h"
#include "pieces.h"
#include "auscface.h"
#include <QStandardItemModel>


#include <QApplication>
#include <QCheckBox>
#include <QColorDialog>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPainter>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QMimeData>
#include <QMutex>
#include <QTimer>
#include <thread>
#include <functional>
#include <cmath>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QImage>
#include <QToolButton>
#include <QProgressDialog>
#include <QPushButton>
#include <QRadioButton>
#include <QLocale>
#include <QRegularExpression>
#include <QScrollArea>
#include <QScrollBar>
#include <QSet>
#include <QDateTime>
#include <QDir>
#include <QSettings>
#include <QSlider>
#include <QSpinBox>
#include <QSplitter>
#include <QStatusBar>
#include <QTabWidget>
#include <QTextBrowser>
#include <QThread>
#include <exception>
#include <new>
#include <QTreeWidget>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>
#include <atomic>

#include "aufilever.h"
#include "auscdesign.h"
#include "building.h"
#include "decal.h"
#include "generate.h"
#include "names.h"
#include "plantools.h"
#include "paint.h"
#include "proctex.h"
#include "styleguide.h"
#include "stylepaint.h"
#include "planview.h"
#include "sketchview.h"
#include "stats.h"
#include "preview.h"
#include "shipgen.h"
#include "version.h"

// Metric unless the system's locale measures in US units: a guess at what
// the user prefers, until they choose under View > Metric units.
static bool LocaleIsMetric()
{
	return QLocale::system().measurementSystem() != QLocale::ImperialUSSystem;
}

static QString MetresText(double feet)
{
	const double m = feet * 0.3048;
	return m < 10 ? QString::number(m, 'f', 1).replace(".0", "") : QString::number(qRound(m));
}

// The lengths in feet in a text shown to the user, in meters (lengths are
// kept, and the build's report written, in feet, the game's own unit).
static QString MetricText(QString t)
{
	static const QString num = "(\\d+(?:[.,]\\d+)?)";
	auto feet = [](const QString& n) { QString c = n; c.remove(','); return c.toDouble(); };
	// Where meters are already given beside the feet, only the meters.
	t.replace(QRegularExpression(num + " ft \\(about " + num + " m\\)"), "\\2 m");
	t.replace(QRegularExpression(" m \\(" + num + " ft\\)"), " m");
	t.replace(QRegularExpression(", about " + num + " by " + num + " ft"), "");
	QRegularExpression re(num + "(?: by " + num + ")? (sq ft|ft|feet|foot)\\b");
	QString out;
	int at = 0;
	QRegularExpressionMatchIterator it = re.globalMatch(t);
	while(it.hasNext())
	{
		const QRegularExpressionMatch m = it.next();
		out += t.mid(at, m.capturedStart() - at);
		if(m.captured(3) == "sq ft")
			out += QString("%L1 m²").arg(qRound(feet(m.captured(1)) * 0.09290304));
		else
		{
			out += MetresText(feet(m.captured(1)));
			if(!m.captured(2).isEmpty())
				out += " by " + MetresText(feet(m.captured(2)));
			out += " m";
		}
		at = m.capturedEnd();
	}
	return out + t.mid(at);
}

// The room types of a spacecraft, in three groups by what the game does with
// them, each with a tip saying what (ShipRoomUse). The game only reads a room's
// hold access (SetRoomUse); the name is a label (2026-11-07).
static void FillShipRoomTypes(QComboBox* box, bool building = false)
{
	// The list is longer than a screen (a building's above all): a popup that
	// scrolls with the wheel and a scroll bar, not one that shows every item.
	box->setStyleSheet("QComboBox { combobox-popup: 0; }");
	box->setMaxVisibleItems(20);
	// The engine's room table has no turbolift (audef.h, RoomTypeNameInSpacecraft):
	// the designer offers it itself, or it can never be picked.
	QStringList roomTypes = SpacecraftRoomTypes();
	roomTypes << "Turbo Lift";
	if(building)
	{
		// A building's rooms: the names the game's own buildings use, and
		// the types that get a shape (turbolifts, open rooms).
		QStringList shapes;
		for(const QString& type : roomTypes + QStringList("Public Lift"))
			if(IsOpenToDeckBelowType(type) || IsZeroGRoomType(type) || IsLiftRoomType(type))
				shapes << type;
		box->addItem("Building rooms");
		if(QStandardItemModel* model = qobject_cast<QStandardItemModel*>(box->model()))
			if(QStandardItem* item = model->item(box->count() - 1))
				item->setFlags(item->flags() & ~(Qt::ItemIsSelectable | Qt::ItemIsEnabled));
		for(const QString& type : BuildingRoomTypes())
			if(!shapes.contains(type))
				box->addItem("    " + type, type);
		box->insertSeparator(box->count());
		box->addItem("Gets a shape");
		if(QStandardItemModel* model = qobject_cast<QStandardItemModel*>(box->model()))
			if(QStandardItem* item = model->item(box->count() - 1))
				item->setFlags(item->flags() & ~(Qt::ItemIsSelectable | Qt::ItemIsEnabled));
		for(const QString& type : shapes)
			box->addItem("    " + type, type);
		return;
	}
	QStringList uses, stations, names;
	for(const QString& type : roomTypes)
	{
		const QString t = type.toLower();
		if(ShipRoomHoldAccess(type) != HOLD_Inaccessible)
			uses << type;
		else if(t == "bridge" || t == "transporter room" || t == "sensor room" || t == "shield room" || t == "weapon bay"
				|| IsOpenToDeckBelowType(type) || IsZeroGRoomType(type) || IsLiftRoomType(type))
			stations << type;
		else
			names << type;
	}
	auto group = [box](const QString& title, const QStringList& types) {
		if(types.isEmpty())
			return;
		if(box->count() > 0)
			box->insertSeparator(box->count());
		box->addItem(title);
		// A heading, not a choice.
		if(QStandardItemModel* model = qobject_cast<QStandardItemModel*>(box->model()))
			if(QStandardItem* item = model->item(box->count() - 1))
				item->setFlags(item->flags() & ~(Qt::ItemIsSelectable | Qt::ItemIsEnabled));
		for(const QString& type : types)
		{
			box->addItem("    " + type, type);
			box->setItemData(box->count() - 1, ShipRoomUse(type), Qt::ToolTipRole);
		}
	};
	group("Does something in the game", uses);
	group("Gets its stations, or a shape", stations);
	group("Only a name (a corridor in the game)", names);
}

// Picks a room type in such a list, adding it at the end if it is not there
// (an older or a building's type).
static void PickRoomType(QComboBox* box, const QString& type)
{
	int i = box->findData(type);
	if(i < 0)
	{
		box->addItem("    " + type, type);
		box->setItemData(box->count() - 1, ShipRoomUse(type), Qt::ToolTipRole);
		i = box->count() - 1;
	}
	box->setCurrentIndex(i);
}

namespace {

enum Step { StepShip, StepHull, StepRooms, StepCrew, StepPaint, StepBuild };

// A few words on a colour's finish, for the list.
QString FinishSummary(const PlanPaint& p)
{
	QStringList parts;
	if(p.opacity < 1.f)
		parts << QString("%1 % see-through").arg(qRound((1.f - p.opacity) * 100.f));
	if(p.reflect > 0.f)
		parts << (p.reflect >= .8f && p.shine >= 50.f ? "polished" : "sheen");
	if(p.selfLit > 0.f)
		parts << "self-lit";
	if(p.HasGlow())
		parts << "glows";
	if(p.effect > 0 && p.effect < EFF_Count)
		parts << SurfaceEffectName(SURFACE_EFFECT(p.effect)) +
				(p.effectDensity < 1.f ? QString(" %1 %").arg(qRound(p.effectDensity * 100.f)) : QString());
	return parts.join(", ");
}

QIcon Swatch(const QColor& colour)
{
	QPixmap pm(16, 16);
	pm.fill(colour);
	return QIcon(pm);
}

QWidget* Scrolled(QWidget* page)
{
	QScrollArea* area = new QScrollArea;
	area->setWidget(page);
	area->setWidgetResizable(true);
	area->setFrameShape(QFrame::NoFrame);
	return area;
}

// What a holographic display shows (LiveDisplayKinds), for people.
QString DisplayTitle(const QString& kind)
{
	return kind == "nav" ? "Star chart" : kind == "ship" ? "The ship" : kind == "tactical" ? "Sensor plot" : kind == "status" ? "Systems status"
			: kind == "ftl" ? "FTL" : kind == "damage" ? "Damage control" : kind == LiveViewKind ? "Viewscreen: the view outside" : kind;
}

// The 'index'th item of a Build page kind (TriPlan::BuildKinds): its skip
// flag, and its deck and a line about it. 0 past the end, or for a kind
// that has no single items.
bool* BuildItemSkip(TriPlan& plan, const QString& key, int index, int* deck, QString* text)
{
	int n = 0;
	auto cell = [](int d, int x, int y) { return QString("deck %1, cell %2,%3").arg(d + 1).arg(x).arg(y); };
	auto found = [&](bool& skip, int d, const QString& line) -> bool* {
		if(deck)
			*deck = d;
		if(text)
			*text = line;
		return &skip;
	};
	if(key == "doors" || key == "innerWindows" || key == "balconies" || key == "doorButtons" || key == "openings")
	{
		const QString kind = key == "innerWindows" ? "window" : key == "balconies" ? "balcony" : "";
		for(PlanDoor& d : plan.doors)
			if((key == "openings" ? (d.kind == "open" || d.kind == "shield" || d.kind == "shieldDoor") : d.kind == kind) && (key != "doorButtons" || !d.buttons.isEmpty()) && n++ == index)
			{
				if(key == "doorButtons")
					return 0;		// Buttons go with their door.
				return found(d.skip, d.deck, cell(d.deck, d.cx, d.cy) + (d.row ? QString(", row %1").arg(d.row) : QString()));
			}
		return 0;
	}
	if(key == "decals")
	{
		for(DecalOptions& d : plan.decals)
			if(n++ == index)
				return found(d.skip, 0, QString("%1, %2 ft%3").arg(DecalLabel(d)).arg(d.width, 0, 'f', 0)
						.arg(d.marking ? QString() : ", " + DecalProjectionName(d.projection)));
		return 0;
	}
	if(key == "windows")
	{
		for(PlanDoor& w : plan.windows)
			if(n++ == index)
				return found(w.skip, w.deck, cell(w.deck, w.cx, w.cy) + (plan.WindowIsHull(w) ? ", follows the hull" : ", framed"));
		return 0;
	}
	if(key == "skylights")
	{
		for(PlanSkylight& w : plan.skylights)
			if(n++ == index)
				return found(w.skip, w.deck, cell(w.deck, w.cx, w.cy));
		return 0;
	}
	if(key == "ladders")
	{
		for(PlanLadder& l : plan.ladders)
			if(n++ == index)
				return found(l.skip, l.deck, cell(l.deck, l.cx, l.cy) + QString(" up to deck %1").arg(l.deck + 2));
		return 0;
	}
	if(key == "hatches")
	{
		for(PlanHatch& h : plan.hatches)
			if(n++ == index)
			{
				// Out through the hull: named from the room's deck (#22, #23).
				bool out = false;
				plan.HatchFits(h.deck, h.cx, h.cy, &out);
				const bool roomBelow = h.deck >= 0 && plan.CellRoom(h.deck, h.cx, h.cy) >= 0;
				const QString what = !out ? cell(h.deck, h.cx, h.cy) + QString(" to deck %1").arg(h.deck + 2)
						: roomBelow ? cell(h.deck, h.cx, h.cy) + ", out through the ceiling"
						: cell(h.deck + 1, h.cx, h.cy) + ", out through the floor";
				return found(h.skip, qMax(0, roomBelow || !out ? h.deck : h.deck + 1), what
						+ (h.row ? QString(", door %1").arg(h.row) : QString()) + (h.open ? ", starts open" : "")
						+ (h.way.isEmpty() ? QString() : ", " + h.way));
			}
		return 0;
	}
	if(key == "stairs")
	{
		for(PlanStair& st : plan.stairs)
			if(n++ == index)
				return found(st.skip, st.deck, cell(st.deck, st.cx, st.cy) + QString(" up to deck %1").arg(st.deck + 2)
						+ (plan.StairOutdoor(st) ? ", outdoors" : "") + (st.IsRamp() ? ", ramp" : "") + (st.width > 1 ? QString(", %1 wide").arg(st.width) : QString())
						+ (st.slope.isEmpty() ? QString() : ", " + st.slope));
		return 0;
	}
	if(key == "parking")
	{
		for(PlanParking& p : plan.parking)
			if(n++ == index)
				return found(p.skip, p.deck, QString(p.spacecraft ? "landing spot" : p.space ? "space vehicle" : "ground vehicle")
						+ ", " + cell(p.deck, p.cx, p.cy));
		return 0;
	}
	if(key == "contrails" || key == "weapons" || key == "markings")
	{
		for(PlanEmitter& e : plan.emitters)
		{
			const QString kind = e.marking ? "markings" : e.weapon ? "weapons" : "contrails";
			if(kind == key && n++ == index)
				return found(e.skip, e.deck, cell(e.deck, e.cx, e.cy)
						+ (e.marking == 1 ? ", flag" : e.marking == 2 ? ", empire name" : e.marking == 3 ? ", ship name"
								: e.marking == 4 ? ", captain's name" : QString()));
		}
		return 0;
	}
	if(key == "stations")
	{
		for(PlanStation& st : plan.stations)
			if(n++ == index)
				return found(st.skip, st.deck, st.type + (st.seat.isEmpty() ? QString() : " (" + st.seat + ")")
						+ QString(", deck %1").arg(st.deck + 1));
		return 0;
	}
	if(key == "berths")
	{
		for(PlanBerth& b : plan.berths)
			if(n++ == index)
				return found(b.skip, b.deck, b.kind + QString(" berth, deck %1").arg(b.deck + 1));
		return 0;
	}
	if(key == "pads")
	{
		for(PlanPad& pad : plan.pads)
			if(n++ == index)
				return found(pad.skip, pad.deck, QString("pad, deck %1").arg(pad.deck + 1));
		return 0;
	}
	if(key == "holograms")
	{
		for(PlanHolo& h : plan.holos)
			if(n++ == index)
				return found(h.skip, h.deck, QString("%1, %2 ft, deck %3").arg(h.Shows())
						.arg(h.size).arg(h.deck + 1));
		return 0;
	}
	if(key == "displays")
	{
		for(PlanDisplay& d : plan.displays)
			if(n++ == index)
				return found(d.skip, d.deck, (d.kind == LiveViewKind && d.width <= 0 ? QString("%1, whole wall, deck %2").arg(DisplayTitle(d.kind))
						: QString("%1, %2 ft, deck %3").arg(DisplayTitle(d.kind)).arg(d.width)).arg(d.deck + 1));
		return 0;
	}
	if(key == "paths")
	{
		for(PlanPath& path : plan.paths)
			if(n++ == index)
				return found(path.skip, path.deck, QString("deck %1, cell %2,%3 to %4,%5").arg(path.deck + 1)
						.arg(path.ax).arg(path.ay).arg(path.bx).arg(path.by));
		return 0;
	}
	return 0;
}

QLabel* Help(const QString& text)
{
	QLabel* label = new QLabel(text);
	label->setWordWrap(true);
	label->setStyleSheet("color: palette(mid);");
	return label;
}

}	// namespace

DesignerWindow::DesignerWindow(QWidget* parent) : QMainWindow(parent)
{
	setWindowTitle("Shipgen designer " SHIPGEN_VERSION);
	setAcceptDrops(true);

	m_view = new PlanView;
	m_preview = new DesignPreview;
	m_preview->SetHullOpacity(0.9f);

	QSplitter* split = new QSplitter(Qt::Horizontal);
	m_split = split;
	split->addWidget(m_view);
	split->addWidget(m_preview);
	split->setStretchFactor(0, 3);
	split->setStretchFactor(1, 2);

	// The side panel: the deck and the brush, which every step uses, and the steps.
	QWidget* side = new QWidget;
	QVBoxLayout* sideLayout = new QVBoxLayout(side);
	{
		QGroupBox* box = new QGroupBox("Drawing");
		QFormLayout* form = new QFormLayout(box);
		QHBoxLayout* deckRow = new QHBoxLayout;
		m_deck = new QSpinBox;
		m_deck->setMinimum(1);
		m_deck->setToolTip("The deck that is drawn on. Deck 1 is the lowest.");
		m_deckLabel = new QLabel;
		deckRow->addWidget(m_deck);
		deckRow->addWidget(m_deckLabel);
		form->addRow("Deck", deckRow);
		m_brush = new QComboBox;
		m_brush->addItem("One triangle");
		m_brush->addItem("One cell (4 triangles)");
		m_brush->addItem("Wide (3 x 3 cells)");
		m_brush->setCurrentIndex(1);
		m_brush->setToolTip("How much one stroke draws. The left button draws, the right button rubs out.");
		form->addRow("Brush", m_brush);
		m_mirror = new QCheckBox("Mirror port and starboard");
		m_mirror->setChecked(true);
		m_mirror->setToolTip("Whatever is drawn on one side of the centre line is drawn on the other side too.");
		form->addRow(m_mirror);
		// The decks below and above, see-through (the user, 2026-11-30).
		QHBoxLayout* neighbours = new QHBoxLayout;
		m_showBelow = new QCheckBox("Deck below");
		m_showBelow->setStyleSheet("QCheckBox { color: rgb(110, 180, 255); }");
		m_showBelow->setToolTip("Shows the deck under this one see-through over it, in blue: its rooms and hull "
								"filled faintly, its walls and the hull's edge dashed. For putting rooms over the "
								"ones below, or a hatch or ladder where they meet.");
		m_showAbove = new QCheckBox("Deck above");
		m_showAbove->setStyleSheet("QCheckBox { color: rgb(255, 175, 90); }");
		m_showAbove->setToolTip("Shows the deck over this one see-through over it, in orange: its rooms and hull "
								"filled faintly, its walls and the hull's edge dashed.");
		m_showBelow->setChecked(QSettings().value("designer/showDeckBelow", false).toBool());
		m_showAbove->setChecked(QSettings().value("designer/showDeckAbove", false).toBool());
		neighbours->addWidget(m_showBelow);
		neighbours->addWidget(m_showAbove);
		m_showFields = new QCheckBox("Fields of fire");
		m_showFields->setObjectName("showFields");
		m_showFields->setToolTip("Where the working turrets can fire. On the plan a disc round each turret of this deck: the middle is straight "
								 "up (straight down for one that hangs under the hull), the white ring is level, the edge the other way. "
								 "Green: it can fire. Red: the ship itself is in the way. In the 3D view the blocked ways are red patches round "
								 "each turret. A turret with a weapon chosen shows it before it is placed.");
		m_showFields->setChecked(QSettings().value("designer/showFieldsOfFire", false).toBool());
		neighbours->addWidget(m_showFields);
		neighbours->addStretch();
		form->addRow("Show", neighbours);
		sideLayout->addWidget(box);
	}
	m_steps = new QTabWidget;
	m_steps->addTab(Scrolled(MakeShipPage()), "1 Ship");
	m_steps->addTab(Scrolled(MakeHullPage()), "2 Hull");
	m_steps->addTab(Scrolled(MakeRoomPage()), "3 Rooms");
	m_steps->addTab(Scrolled(MakeCrewPage()), "4 Crew");
	m_steps->addTab(Scrolled(MakePaintPage()), "5 Paint");
	m_steps->addTab(Scrolled(MakeBuildPage()), "6 Build");
	m_steps->setTabToolTip(StepShip, "The ship's name, kind, grid and decks; turning or flipping it round.");
	m_steps->setTabToolTip(StepHull, "Drawing the outside of the ship, and how the hull is shaped.");
	m_steps->setTabToolTip(StepRooms, "Rooms, doors, windows, ladders, stairs, parking and emitters.");
	m_steps->setTabToolTip(StepCrew, "Optional: stations, berths, transporter pads, holograms and walk paths placed by hand; "
										"whatever is not placed here is put in automatically.");
	m_steps->setTabToolTip(StepPaint, "The colours of the hull.");
	m_steps->setTabToolTip(StepBuild, "Turning the plan into a blueprint the game can use, and saving it.");
	sideLayout->addWidget(m_steps, 1);
	side->setMinimumWidth(320);
	side->setMaximumWidth(420);

	QWidget* central = new QWidget;
	QHBoxLayout* centralLayout = new QHBoxLayout(central);
	centralLayout->setContentsMargins(0, 0, 0, 0);
	m_side = side;
	centralLayout->addWidget(side);
	centralLayout->addWidget(split, 1);
	setCentralWidget(central);

	m_status = new QLabel;
	statusBar()->addWidget(m_status, 1);
	m_aiStatus = new QLabel;
	m_aiStatus->setStyleSheet("QLabel { color: #2a7; font-weight: bold; }");
	m_aiStatus->hide();
	statusBar()->addPermanentWidget(m_aiStatus);
	// The task bar: hidden until something takes a while.
	m_taskBox = new QWidget;
	QHBoxLayout* taskLayout = new QHBoxLayout(m_taskBox);
	taskLayout->setContentsMargins(0, 0, 0, 0);
	m_taskLabel = new QLabel;
	m_taskBar = new QProgressBar;
	m_taskBar->setMinimumWidth(220);
	m_taskBar->setMaximumHeight(16);
	m_taskBar->setTextVisible(true);
	m_taskStop = new QToolButton;
	m_taskStop->setText("Stop");
	taskLayout->addWidget(m_taskLabel);
	taskLayout->addWidget(m_taskBar);
	taskLayout->addWidget(m_taskStop);
	statusBar()->addPermanentWidget(m_taskBox);
	m_taskBox->hide();
	m_taskTimer = new QTimer(this);
	m_taskTimer->setInterval(150);
	connect(m_taskTimer, &QTimer::timeout, this, &DesignerWindow::RefreshTask);
	connect(m_taskStop, &QToolButton::clicked, this, [this]() {
		m_taskStopAsked = true;
		m_taskStop->setEnabled(false);
		RefreshTask();
	});
	m_autoRedraw = QSettings().value("designer/autoRedraw", true).toBool();
	m_autoRedrawBox = new QCheckBox("Redraw 3D while drawing");
	m_autoRedrawBox->setToolTip("Reshape the hull and redraw the 3D view after every change. On a big model "
								"that takes a while; turn it off and press F5 (View, Redraw the 3D view) when "
								"you want to see the changes.");
	m_autoRedrawBox->setChecked(m_autoRedraw);
	statusBar()->addPermanentWidget(m_autoRedrawBox);

	// Menus.
	QMenu* file = menuBar()->addMenu("&File");
	file->addAction("&New spaceship", this, SLOT(OnNew()), QKeySequence::New);
	file->addAction("New spaceship from a 3D &model...", this, SLOT(OnNewFromModel()));
	file->addAction("New &fighter (experimental)", this, SLOT(OnNewFighter()));
	file->addAction("New fighter from a 3D model (experimental)...", this, SLOT(OnNewFighterFromModel()));
	file->addAction("New &building...", this, SLOT(OnNewBuilding()));
	file->addAction("New building from a 3D model...", this, [this]() {
		QStringList labels, keys;
		for(const BuildingTemplate& t : AllBuildingTemplates())
		{
			labels << t.label;
			keys << t.key;
		}
		bool ok = false;
		const QString picked = QInputDialog::getItem(this, "New building from a 3D model", "What kind of building? (It "
				"can be changed later, on the first page.)", labels, qMax(0, keys.indexOf("office_block")), false, &ok);
		if(!ok)
			return;
		m_importBuilding = keys.value(labels.indexOf(picked), "office_block");
		NewFromModel(false);
		m_importBuilding.clear();
	});
	file->addAction("&Generate a building or ship...", this, SLOT(OnGenerate()));
	file->addAction("&Open plan...", this, SLOT(OnOpen()), QKeySequence::Open);
	file->addAction("Open &blueprint (.SoH)...", this, SLOT(OnOpenBlueprint()));
	file->addAction("&Save plan", this, SLOT(OnSave()), QKeySequence::Save);
	file->addAction("Save plan &as...", this, SLOT(OnSaveAs()), QKeySequence::SaveAs);
	file->addSeparator();
	file->addAction("&Export blueprint (.SoH)...", this, SLOT(OnExport()), QKeySequence("Ctrl+E"));
	file->addSeparator();
	file->addAction("&Library folders...", this, [this]() { EditLibraryFolders(this); });
	file->addSeparator();
	file->addAction("&Quit", this, SLOT(close()), QKeySequence::Quit);
	QMenu* edit = menuBar()->addMenu("&Edit");
	edit->addAction("&Undo", this, SLOT(OnUndo()), QKeySequence::Undo);
	edit->addAction("&Redo", this, SLOT(OnRedo()), QKeySequence::Redo);
	edit->addSeparator();
	edit->addAction("&Turn the ship around (fore and aft)", this, [this]() { Flip(true, true, false, false); });
	edit->addAction("&Mirror the ship (port and starboard)", this, [this]() { Flip(false, true, false, false); });
	edit->addAction("Turn the ship &upside down", this, [this]() { Flip(false, false, true, false); });
	edit->addAction("Turn this &deck around", this, [this]() { Flip(true, true, false, true); });
	edit->addAction("M&irror this deck", this, [this]() { Flip(false, true, false, true); });
	edit->addSeparator();
	edit->addAction("Turn the ship 90° &clockwise", this, [this]() { Rotate(true, false); });
	edit->addAction("Turn the ship 90° a&nticlockwise", this, [this]() { Rotate(false, false); });
	edit->addAction("Turn this deck 90° clock&wise", this, [this]() { Rotate(true, true); });
	edit->addAction("Turn this deck 90° anticloc&kwise", this, [this]() { Rotate(false, true); });
	QMenu* view = menuBar()->addMenu("&View");
	QAction* metric = view->addAction("&Metric units");
	metric->setCheckable(true);
	metric->setChecked(QSettings().value("designer/metric", LocaleIsMetric()).toBool());
	connect(metric, &QAction::toggled, this, &DesignerWindow::OnMetric);
	m_metric = metric->isChecked();
	QTimer::singleShot(0, this, [this]() { ApplyTextUnits(); });
	view->addSeparator();
	QAction* autoRedraw = view->addAction("Redraw the 3D view &while drawing");
	autoRedraw->setCheckable(true);
	autoRedraw->setChecked(m_autoRedraw);
	connect(autoRedraw, &QAction::toggled, this, &DesignerWindow::OnAutoRedraw);
	connect(m_autoRedrawBox, &QCheckBox::toggled, autoRedraw, &QAction::setChecked);
	connect(autoRedraw, &QAction::toggled, m_autoRedrawBox, &QCheckBox::setChecked);
	view->addSeparator();
	for(QCheckBox* box : { m_showBelow, m_showAbove })
	{
		QAction* a = view->addAction(box == m_showBelow ? "Show the deck &below (blue)" : "Show the deck &above (orange)");
		a->setCheckable(true);
		a->setChecked(box->isChecked());
		a->setShortcut(QKeySequence(box == m_showBelow ? "Ctrl+Shift+B" : "Ctrl+Shift+A"));
		connect(a, &QAction::toggled, box, &QCheckBox::setChecked);
		connect(box, &QCheckBox::toggled, a, &QAction::setChecked);
	}
	{
		QAction* a = view->addAction("Show the turrets' &fields of fire");
		a->setCheckable(true);
		a->setChecked(m_showFields->isChecked());
		a->setShortcut(QKeySequence("Ctrl+Shift+T"));
		connect(a, &QAction::toggled, m_showFields, &QCheckBox::setChecked);
		connect(m_showFields, &QCheckBox::toggled, a, &QAction::setChecked);
	}
	QMenu* help = menuBar()->addMenu("&Help");
	m_updater = new Updater(this, [this]() { return SaveIfChanged(); });
	help->addAction("Check for a &new version...", this, [this]() { m_updater->Check(false); });
	QAction* updateAtStart = help->addAction("Look for new versions at start");
	updateAtStart->setCheckable(true);
	updateAtStart->setChecked(Updater::CheckAtStart());
	updateAtStart->setToolTip("Once a day, when the designer starts, it asks GitHub whether there is a newer "
			"release, and says so if there is.");
	connect(updateAtStart, &QAction::toggled, this, [](bool on) { Updater::SetCheckAtStart(on); });
	QAction* updatePreviews = help->addAction("Offer preview builds too");
	updatePreviews->setCheckable(true);
	updatePreviews->setChecked(Updater::Previews());
	updatePreviews->setToolTip("Preview builds have the newest features before a release, and have been tried "
			"less. Off: only full releases are offered.");
	connect(updatePreviews, &QAction::toggled, this, [](bool on) { Updater::SetPreviews(on); });
	connect(help, &QMenu::aboutToShow, updateAtStart, [updateAtStart, updatePreviews]() {
		updateAtStart->setChecked(Updater::CheckAtStart());
		updatePreviews->setChecked(Updater::Previews());
	});
	help->addSeparator();
	help->addAction("&About", this, [this]() {
		QMessageBox::about(this, "About the Shipgen designer",
				SHIPGEN_ABOUT_HTML("Shipgen designer", "Draw a ship with triangles and turn it into a Shores of Hazeron "
								   "blueprint."));
	});
	view->addAction("&Redraw the 3D view", this, SLOT(OnShape()), QKeySequence(Qt::Key_F5));
	QAction* fly = view->addAction("&Fly through the 3D view");
	fly->setCheckable(true);
	fly->setShortcut(QKeySequence(Qt::Key_F6));
	fly->setToolTip("Fly through the model in the 3D view: W A S D move, Q and E down and up, Shift faster, "
					"drag to look round, the wheel sets the speed, Esc leaves.");
	connect(fly, &QAction::toggled, m_preview, &DesignPreview::SetFreeFly);
	connect(m_preview, &DesignPreview::FreeFlyChanged, fly, &QAction::setChecked);
	m_showProps = view->addAction("Parked &vehicles and holograms while flying");
	m_showProps->setCheckable(true);
	m_showProps->setChecked(QSettings().value("designer/flightProps", true).toBool());
	m_showProps->setToolTip("While flying through the 3D view: a vehicle on each parking spot, facing the way it parks, and a hologram with "
							"made-up data over each pad. The vehicles are the game's own models where it is installed (plain shapes "
							"for those it has no model of). They are only shown here, never put in the design.");
	connect(m_showProps, &QAction::toggled, this, [this](bool on) {
		QSettings().setValue("designer/flightProps", on);
		ShowPropsIn3D();
	});
	connect(m_preview, &DesignPreview::FreeFlyChanged, this, [this](bool) { ShowPropsIn3D(); });
	{
		// How the 3D view draws: the working view, or as the game does.
		DesignPreview::LibraryPicture = [](int id) {
			const QIcon icon = GameTextureIcon(id);
			const QList<QSize> sizes = icon.availableSizes();
			return sizes.isEmpty() ? QImage() : icon.pixmap(sizes.last()).toImage();
		};
		QMenu* look = view->addMenu("3D view &look");
		look->setToolTipsVisible(true);
		QActionGroup* group = new QActionGroup(this);
		const int now = QSettings().value("designer/look", 0).toInt();
		auto add = [&](const QString& text, DesignPreview::Look which, const QString& tip) {
			QAction* a = look->addAction(text);
			a->setCheckable(true);
			a->setToolTip(tip);
			a->setChecked(now == int(which));
			group->addAction(a);
			connect(a, &QAction::toggled, this, [this, which](bool on) {
				if(!on)
					return;
				m_preview->SetLook(which);
				QSettings().setValue("designer/look", int(which));
			});
			return a;
		};
		QAction* working = add("&Working view", DesignPreview::LookWorking,
				"The hull see-through and evenly lit, for designing.");
		QAction* normal = add("As the game, &normal", DesignPreview::LookGame,
				"As OpenShores draws it in space with its usual graphics: a solid hull in sunlight, with glow, "
				"self-lit colours and shine.");
		QAction* experimental = add("As the game, &experimental", DesignPreview::LookGameExperimental,
				"As with OpenShores' Experimental graphics: HDR light, automatic exposure, bloom and its softer "
				"colours. The game's own designer does not show this; its Preview and the world do.");
		if(!working->isChecked() && !normal->isChecked() && !experimental->isChecked())
			working->setChecked(true);
		m_preview->SetLook(experimental->isChecked() ? DesignPreview::LookGameExperimental
				: normal->isChecked() ? DesignPreview::LookGame : DesignPreview::LookWorking);
		look->addSeparator();
		QAction* swap = look->addAction("&Switch normal / experimental", this, [normal, experimental]() {
			(normal->isChecked() ? experimental : normal)->setChecked(true);
		}, QKeySequence(Qt::Key_F7));
		swap->setToolTip("Goes back and forth between the two, to compare them.");
	}
	{
		// The game's animated surfaces in the 3D view: each runs only as the
		// game would run it, in the situation chosen here.
		QMenu* effects = view->addMenu("Surface &effects");
		effects->setToolTipsVisible(true);
		QSettings settings;
		auto option = [&](const QString& text, const QString& key, bool on, const QString& tip) {
			QAction* a = effects->addAction(text);
			a->setCheckable(true);
			a->setChecked(settings.value("designer/effects/" + key, on).toBool());
			a->setToolTip(tip);
			return a;
		};
		QAction* animate = option("&Animate surface effects", "animate", true,
				"Shows the game's animated surfaces (Paint page, Effect) moving in the 3D view, each only when the "
				"game would run it in the situation ticked below.");
		effects->addSeparator();
		QAction* power = option("Systems &powered up", "power", true,
				"The power plant, capacitor, life support and sensors work; the drives and transporters stand by. "
				"Off, nothing runs, as in a ship laid up.");
		QAction* shields = option("&Shields up", "shields", true, "The shield effect runs while the shields are up.");
		QAction* underWay = option("&Under way", "underway", false,
				"The maneuver drive at full power (its bright look); otherwise it holds still (its dim look). "
				"An aerial platform always runs it dim.");
		QAction* ftl = option("&FTL drives charged", "ftl", false,
				"The FTL drives charged: their bright look, and the hull's FTL Hot look (warp or wormhole, by the "
				"drive). Otherwise they are on: their dim look. Buildings never run them.");
		QAction* weapons = option("&Weapons firing", "weapons", false,
				"A weapon's effect runs for two seconds after it fires: this shows them all firing.");
		QAction* transporting = option("&Transporters sending", "transporting", false,
				"The transporter pads' bright look; otherwise the transporters are on: their dim look.");
		effects->addSeparator();
		QAction* mark = option("&Tint effects that never run", "mark", true,
				"Faces with an effect the game never runs on this design (no fire control station for that weapon, "
				"an FTL effect on a building, ...) are tinted pink, and the view says why.");
		effects->addAction("&Which effects run, and when...", this, [this]() {
			const DesignEffects& fx = m_preview->Effects();
			QStringList lines;
			for(int e = 1; e < EFF_Count; ++e)
				if(fx.faces[e])
					lines << QString("%1 (%2 faces): %3").arg(SurfaceEffectName(SURFACE_EFFECT(e))).arg(fx.faces[e])
							.arg(fx.possible[e] ? fx.need[e] : "never: " + fx.need[e]);
			QMessageBox::information(this, "Surface effects", lines.isEmpty()
					? QString("No face of the design in the 3D view has an effect. Effects are set on the Paint page "
							  "(Effect), and show once the 3D view is redrawn.")
					: lines.join("\n"));
		});
		QList<QAction*> all;
		all << animate << power << shields << underWay << ftl << weapons << transporting << mark;
		auto apply = [this, animate, power, shields, underWay, ftl, weapons, transporting, mark]() {
			EffectSituation situation;
			situation.power = power->isChecked();
			situation.shieldsUp = shields->isChecked();
			situation.underWay = underWay->isChecked();
			situation.ftlCharged = ftl->isChecked();
			situation.weaponsFiring = weapons->isChecked();
			situation.transporting = transporting->isChecked();
			for(QAction* a : { power, shields, underWay, ftl, weapons, transporting, mark })
				a->setEnabled(animate->isChecked());
			m_preview->SetEffects(animate->isChecked(), situation, mark->isChecked());
			QSettings settings;
			settings.setValue("designer/effects/animate", animate->isChecked());
			settings.setValue("designer/effects/power", power->isChecked());
			settings.setValue("designer/effects/shields", shields->isChecked());
			settings.setValue("designer/effects/underway", underWay->isChecked());
			settings.setValue("designer/effects/ftl", ftl->isChecked());
			settings.setValue("designer/effects/weapons", weapons->isChecked());
			settings.setValue("designer/effects/transporting", transporting->isChecked());
			settings.setValue("designer/effects/mark", mark->isChecked());
		};
		for(QAction* a : all)
			connect(a, &QAction::toggled, this, apply);
		apply();
	}
	view->addAction("The game's &texture pictures...", this, [this]() {
		const QString now = GameTextureLibrary();
		if(!now.isEmpty())
		{
			QMessageBox::information(this, "The game's textures", "The texture boxes show the game's textures, from " + now + ".");
			return;
		}
		const QString file = QFileDialog::getOpenFileName(this, "The game's texture library (libAuTexture.so.7 or "
				"AuTexture.dll, in the game's folder)", QDir::homePath(), "Libraries (*.so* *.dll);;All files (*)");
		if(file.isEmpty())
			return;
		QString error;
		if(!SetGameTextureLibrary(file, error))
		{
			QMessageBox::warning(this, "The game's textures", error);
			return;
		}
		ApplyTextureIcons();
		m_status->setText("The texture boxes now show the game's textures.");
	});

	m_shapeTimer = new QTimer(this);
	m_shapeTimer->setSingleShot(true);
	m_shapeTimer->setInterval(400);
	connect(m_shapeTimer, &QTimer::timeout, this, &DesignerWindow::ShapeSoon);

	connect(m_view, &PlanView::AboutToChange, this, &DesignerWindow::OnAboutToChange);
	connect(m_view, &PlanView::PlanChanged, this, &DesignerWindow::OnPlanChanged);
	connect(m_view, &PlanView::Hover, this, [this](const QString& t) { m_status->setText(m_metric ? MetricText(t) : t); });
	connect(m_steps, &QTabWidget::currentChanged, this, &DesignerWindow::OnStepChanged);
	connect(m_deck, QOverload<int>::of(&QSpinBox::valueChanged), this, &DesignerWindow::OnDeckChanged);
	connect(m_brush, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int i) {
		m_view->SetBrush(PlanView::Brush(i));
	});
	connect(m_mirror, &QCheckBox::toggled, m_view, &PlanView::SetMirror);
	m_view->SetShowFields(m_showFields->isChecked());
	connect(m_showFields, &QCheckBox::toggled, this, [this](bool on) {
		QSettings().setValue("designer/showFieldsOfFire", on);
		m_view->SetShowFields(on);
		ShowFieldsIn3D();
	});
	{
		auto neighbours = [this]() {
			m_view->SetShowNeighbourDecks(m_showBelow->isChecked(), m_showAbove->isChecked());
			QSettings settings;
			settings.setValue("designer/showDeckBelow", m_showBelow->isChecked());
			settings.setValue("designer/showDeckAbove", m_showAbove->isChecked());
		};
		connect(m_showBelow, &QCheckBox::toggled, this, neighbours);
		connect(m_showAbove, &QCheckBox::toggled, this, neighbours);
		m_view->SetShowNeighbourDecks(m_showBelow->isChecked(), m_showAbove->isChecked());
	}

	resize(1500, 900);
	SetPlan(TriPlan::Example());
	m_dirty = false;
	RefreshTitle();
}

DesignerWindow::~DesignerWindow()
{
	if(m_shapeWorker)
	{
		m_shapeWorker->wait();
		delete m_shapeWorker;
		m_shapeWorker = 0;
		if(m_shapeJob)
			delete m_shapeJob->design;
	}
	m_preview->SetDesign(0);
	delete m_design;
}

// The deck buttons, on the Ship page and again on the Hull page, so that
// decks can be added while drawing the hull.
QGroupBox* DesignerWindow::MakeDeckBox()
{
	QGroupBox* decks = new QGroupBox("Decks");
	QGridLayout* deckButtons = new QGridLayout(decks);
	QPushButton* above = new QPushButton("Add above");
	above->setToolTip("A new, empty deck on top of the ship.");
	QPushButton* below = new QPushButton("Add below");
	below->setToolTip("A new, empty deck under the ship. The decks above it move up one.");
	QPushButton* remove = new QPushButton("Remove this deck");
	remove->setToolTip("Takes away the deck shown, with its rooms, doors, ladders and stairs.");
	QPushButton* turnDeck = new QPushButton("Turn this deck around");
	turnDeck->setToolTip("Swaps fore and aft on the deck shown only (and port and starboard, as a real half "
						 "turn does). Ladders and stairs to the decks next to it go when they no longer meet. "
						 "A hull that is the 3D model itself does not change: untick that on the hull page to "
						 "see it.");
	QPushButton* mirrorDeck = new QPushButton("Mirror this deck");
	mirrorDeck->setToolTip("Swaps port and starboard on the deck shown only.");
	deckButtons->addWidget(above, 0, 0);
	deckButtons->addWidget(below, 0, 1);
	deckButtons->addWidget(remove, 0, 2);
	QPushButton* deckCw = new QPushButton("Turn 90° ↻");
	deckCw->setToolTip("Turns the deck shown a quarter turn clockwise (seen from above) about the grid's middle, "
					   "with its rooms, doors, windows and paint. The grid is made bigger when the turned deck "
					   "would not fit. Ladders and stairs to the decks next to it go when they no longer meet.");
	QPushButton* deckCcw = new QPushButton("Turn 90° ↺");
	deckCcw->setToolTip("Turns the deck shown a quarter turn anticlockwise (seen from above).");
	deckButtons->addWidget(turnDeck, 1, 0, 1, 2);
	deckButtons->addWidget(mirrorDeck, 1, 2);
	deckButtons->addWidget(deckCw, 2, 0);
	deckButtons->addWidget(deckCcw, 2, 1);
	QPushButton* copyDeck = new QPushButton("Copy this deck...");
	copyDeck->setToolTip("Puts copies of the deck shown straight on top of it, as many as you say; the decks "
						 "above move up. The copies have its hull, paint, rooms (as new rooms with their own "
						 "names; a turbolift stays one shaft and goes on up), doors, windows, parking, "
						 "stations and the rest.");
	QPushButton* copyFloor = new QPushButton("Copy the floor...");
	copyFloor->setToolTip("Puts copies of the deck shown's hull outline and paint straight on top of it, as many "
						  "as you say, with no rooms: the same shape, deck after deck, to draw rooms into.");
	deckButtons->addWidget(copyDeck, 3, 0, 1, 2);
	deckButtons->addWidget(copyFloor, 3, 2);
	connect(copyDeck, &QPushButton::clicked, this, [this]() { OnCopyDeck(true); });
	connect(copyFloor, &QPushButton::clicked, this, [this]() { OnCopyDeck(false); });
	connect(deckCw, &QPushButton::clicked, this, [this]() { Rotate(true, true); });
	connect(deckCcw, &QPushButton::clicked, this, [this]() { Rotate(false, true); });
	connect(above, &QPushButton::clicked, this, &DesignerWindow::OnAddDeckAbove);
	connect(below, &QPushButton::clicked, this, &DesignerWindow::OnAddDeckBelow);
	connect(remove, &QPushButton::clicked, this, &DesignerWindow::OnRemoveDeck);
	connect(turnDeck, &QPushButton::clicked, this, [this]() { Flip(true, true, false, true); });
	connect(mirrorDeck, &QPushButton::clicked, this, [this]() { Flip(false, true, false, true); });
	return decks;
}

QWidget* DesignerWindow::MakeShipPage()
{
	QWidget* page = new QWidget;
	QVBoxLayout* layout = new QVBoxLayout(page);
	m_fighterBanner = new QLabel("<b>Fighter mode - EXPERIMENTAL.</b> For small craft such as fighters: small cells "
			"and low decks, one cockpit (a Bridge room) for the pilot, no FTL drive and no automatic berths. Draw the "
			"cockpit, give it a hull door on its side (a ramp or ladder goes down from it, and the game puts a button "
			"by it), a canopy of windows or ceiling windows that follow the hull, and place the pilot's seat in the "
			"Crew step. A hatch in the belly is not possible yet. Try every fighter in the game before relying on it.");
	m_fighterBanner->setWordWrap(true);
	m_fighterBanner->setStyleSheet("QLabel { background: #fff3c4; color: #5a4300; border: 1px solid #d8b13a; "
								   "border-radius: 4px; padding: 6px; }");
	m_fighterBanner->setVisible(false);
	layout->addWidget(m_fighterBanner);
	m_buildingBanner = new QLabel("<b>Building mode.</b> Deck 1 stands on the ground. Draw the outside, the rooms "
			"(building room types) and the doors; a hull door on deck 1 opens at ground level. What the building is "
			"for, its volumes and its parking are set in the Building box below; the build makes a building "
			"blueprint with a site.");
	m_buildingBanner->setWordWrap(true);
	m_buildingBanner->setStyleSheet("QLabel { background: #e3f0ff; color: #1d3c66; border: 1px solid #8fb3e0; "
									"border-radius: 4px; padding: 6px; }");
	m_buildingBanner->setVisible(false);
	layout->addWidget(m_buildingBanner);
	layout->addWidget(Help("The size of the drawing grid and what the ship is for. A cell is a square of four "
						   "triangles; a deck is one floor of the ship."));
	QFormLayout* form = new QFormLayout;
	// What the plan is: picked here at any time (the user, 2026-11-25: a
	// building must not turn into a ship unseen, and must be able to change).
	m_planKind = new QComboBox;
	m_planKind->addItem("Spaceship", "ship");
	m_planKind->addItem("Space station", "station");
	m_planKind->addItem("Fighter (experimental)", "fighter");
	m_planKind->addItem("Building", "building");
	m_planKind->setToolTip("What this plan is. A change keeps the hull, the rooms and the paint; the page shows the "
						   "settings of what was picked (a building's purpose in the Building box, a ship's drives "
						   "and template). Undo changes it back.");
	form->addRow("What is it", m_planKind);
	connect(m_planKind, QOverload<int>::of(&QComboBox::activated), this, [this]() {
		const QString kind = m_planKind->currentData().toString();
		const QString now = m_plan.IsBuilding() ? "building" : m_plan.IsFighter() ? "fighter"
				: m_plan.station ? "station" : "ship";
		if(m_updating || kind == now)
			return;
		OnAboutToChange();
		if(m_plan.IsBuilding())
		{
			m_shelvedBrief = m_plan.building;		// Back if it is made a building again.
			m_hasShelvedBrief = true;
		}
		if(kind == "building")
		{
			m_plan.station = false;
			m_plan.MakeBuilding(QString(), false);
			if(m_hasShelvedBrief)
				m_plan.building = m_shelvedBrief;
		}
		else if(kind == "fighter")
		{
			m_plan.station = false;
			m_plan.MakeFighter(false);
		}
		else
		{
			const bool wasBuilding = m_plan.IsBuilding();
			m_plan.mode.clear();
			if(m_plan.templateKey == "fighter")
				m_plan.templateKey = "shuttle";
			m_plan.autoBerths = true;
			m_plan.autoStations = true;
			m_plan.station = kind == "station";
			if(wasBuilding && m_plan.ftlDrive == "none" && !m_plan.station)
				m_plan.ftlDrive = TriPlan().ftlDrive;
		}
		RefreshAll();
		OnPlanChanged(true);
		RefreshTitle();
		m_status->setText(QString("This plan is now a %1.").arg(m_planKind->currentText().toLower()));
	});
	m_fighter = new QCheckBox("Fighter mode (experimental)");
	m_fighter->setToolTip("A small craft for one pilot (or a few, with seats placed by hand): the fighter kind of "
						  "ship, no FTL drive (it would not fit), windows that follow the hull for the canopy, no "
						  "automatic berths, and decks as low as 4 ft. The cell and deck sizes stay as they are; File, "
						  "New fighter sets them for a new plan (2.5 ft cells, 4.5 ft decks). Experimental: try it in "
						  "the game.");
	form->addRow(m_fighter);
	connect(m_fighter, &QCheckBox::toggled, this, [this](bool on) {
		if(m_updating || on == m_plan.IsFighter())
			return;
		OnAboutToChange();
		if(on)
			m_plan.MakeFighter(false);
		else
		{
			m_plan.mode.clear();
			if(m_plan.templateKey == "fighter")
				m_plan.templateKey = "shuttle";
			m_plan.autoBerths = true;
		}
		RefreshAll();
		OnPlanChanged(false);
		m_status->setText(on ? "Fighter mode is on (experimental)." : "Fighter mode is off.");
	});
	m_name = new QLineEdit;
	m_name->setToolTip("The ship's design name, as the game shows it in the blueprint list.");
	form->addRow("Name", m_name);
	m_template = new QComboBox;
	for(const ShipTemplate& t : AllTemplates())
		m_template->addItem(t.label, t.key);
	m_template->setToolTip("The stations, berths and systems are put in the way this kind of ship has them.");
	form->addRow("Kind of ship", m_template);
	m_ftl = new QComboBox;
	for(const auto& choice : FtlDriveChoices())
		m_ftl->addItem(choice.second, choice.first);
	m_ftl->setToolTip("The FTL drive the engineer station runs.");
	form->addRow("FTL drive", m_ftl);
	m_maneuver = new QComboBox;
	m_maneuver->addItem("Gravity drive", "gravity");
	m_maneuver->addItem("Rocket drive", "rocket");
	m_maneuver->setToolTip("The drive that moves the ship at sublight speed. A gravity drive runs on the power plant; "
						   "a rocket drive burns fuel and uses no power, so the ship needs more fuel and less power. "
						   "The Expected stats on the Build page show the difference.");
	form->addRow("Maneuver drive", m_maneuver);
	m_hullType = new QComboBox;
	for(const auto& choice : HullTypeChoices())
		m_hullType->addItem(choice.second, choice.first);
	m_hullType->setToolTip("What the hull stands. Unstreamlined: the lightest, but slow in an atmosphere, and it corrodes "
						   "there. Atmospheric: flies through air. Sea Surface: lands on the sea too. Submersible: goes "
						   "under water too. Each step is faster in an atmosphere and makes the hull 10 % heavier.");
	form->addRow("Hull type", m_hullType);
	connect(m_hullType, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &DesignerWindow::OnSettingsChanged);
	m_station = new QCheckBox("Space station");
	m_station->setToolTip("A space station: the game builds it in space, and it gets no FTL drive (experimental).");
	form->addRow(m_station);
	m_noShields = new QCheckBox("No shields");
	m_noWeapons = new QCheckBox("No weapon bay");
	m_noTransporter = new QCheckBox("No transporter");
	for(QCheckBox* box : { m_noShields, m_noWeapons, m_noTransporter })
	{
		box->setToolTip("Leave this out of what the template puts in: its station and the system it runs.");
		form->addRow(box);
	}
	m_fireControl = new QComboBox;
	for(const QPair<int, QString>& choice : FireControlModules())
		m_fireControl->addItem(choice.second, choice.first);
	m_fireControl->setToolTip("What the fire control station runs, and every weapon emitter whose bay is 'the "
							  "ship's'. It is harder to change in the game's designer.");
	form->addRow("Fire control", m_fireControl);
	connect(m_fireControl, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &DesignerWindow::OnSettingsChanged);
	m_shipForm = form;
	// The fire control choice stays for buildings: a weapons base's bays.
	m_shipOnly = { m_template, m_ftl, m_maneuver, m_hullType, m_noShields, m_noWeapons, m_noTransporter };
	// Both are in "What is it" now; kept (hidden) for the settings they hold.
	m_fighter->setVisible(false);
	m_station->setVisible(false);
	m_cellFeet = new QDoubleSpinBox;
	m_cellFeet->setRange(2, TriPlan::kBiggestCellFeet);
	m_cellFeet->setSingleStep(0.5);
	m_cellFeet->setSuffix(" ft");
	m_cellFeet->setToolTip("The side of one cell. A door is as wide as a cell, so 5 feet or more is best.");
	form->addRow("Cell size", m_cellFeet);
	m_deckFeet = new QDoubleSpinBox;
	m_deckFeet->setRange(8, 40);
	m_deckFeet->setSuffix(" ft");
	m_deckFeet->setToolTip("From one deck floor to the next. A room needs 7 feet of headroom.");
	form->addRow("Deck height", m_deckFeet);
	m_floorFeet = new QDoubleSpinBox;
	m_floorFeet->setRange(0.5, 4);
	m_floorFeet->setSingleStep(0.5);
	m_floorFeet->setSuffix(" ft");
	m_floorFeet->setToolTip("The structure between the rooms of one deck and the next.");
	form->addRow("Floor thickness", m_floorFeet);
	layout->addLayout(form);
	layout->addWidget(MakeBuildingBox());

	QGroupBox* grid = new QGroupBox("Grid");
	QFormLayout* gridForm = new QFormLayout(grid);
	m_width = new QSpinBox;
	m_width->setRange(4, TriPlan::kMaxCells);
	m_width->setToolTip("Cells from aft to fore. At most 400 cells each way (610 m at 5 ft cells); for a longer "
						"ship make the cells bigger.");
	gridForm->addRow("Length (cells)", m_width);
	m_depth = new QSpinBox;
	m_depth->setRange(4, TriPlan::kMaxCells);
	m_depth->setToolTip("Cells from starboard to port.");
	gridForm->addRow("Beam (cells)", m_depth);
	QPushButton* resizeButton = new QPushButton("Change the grid size");
	resizeButton->setToolTip("Makes the grid this many cells long and wide. What is drawn stays in the middle; "
							 "whatever falls off the edge of a smaller grid is lost (Undo brings it back).");
	gridForm->addRow(resizeButton);
	connect(resizeButton, &QPushButton::clicked, this, &DesignerWindow::OnResize);
	layout->addWidget(grid);

	layout->addWidget(MakeDeckBox());

	// The whole design: for a model that came in the wrong way round.
	QGroupBox* flips = new QGroupBox("Turn and flip the whole ship");
	QGridLayout* flipButtons = new QGridLayout(flips);
	QPushButton* turn = new QPushButton("Turn around (fore and aft)");
	turn->setToolTip("A half turn: the bow becomes the stern. For a 3D model that came in backwards. Every "
					 "deck, room, door, window, ladder, stairs, parking spot, emitter and the paint go with "
					 "it, and so does the model itself when it is the hull.");
	QPushButton* mirror = new QPushButton("Mirror port and starboard");
	mirror->setToolTip("Swaps the left and right sides of the ship, like a mirror image.");
	QPushButton* upside = new QPushButton("Turn upside down");
	upside->setToolTip("The top deck becomes the bottom one. For a 3D model that came in upside down. Stairs "
					   "would climb down, so they are taken away; draw them again.");
	flipButtons->addWidget(turn, 0, 0);
	flipButtons->addWidget(mirror, 0, 1);
	flipButtons->addWidget(upside, 1, 0);
	QPushButton* shipCw = new QPushButton("Turn 90° clockwise");
	shipCw->setToolTip("A quarter turn clockwise, seen from above: what pointed fore points to starboard. For a "
					   "3D model that came in sideways. The grid's width and depth swap; everything drawn, and "
					   "the model itself when it is the hull, goes with it.");
	QPushButton* shipCcw = new QPushButton("Turn 90° anticlockwise");
	shipCcw->setToolTip("A quarter turn anticlockwise, seen from above: what pointed fore points to port.");
	flipButtons->addWidget(shipCw, 2, 0);
	flipButtons->addWidget(shipCcw, 2, 1);
	connect(shipCw, &QPushButton::clicked, this, [this]() { Rotate(true, false); });
	connect(shipCcw, &QPushButton::clicked, this, [this]() { Rotate(false, false); });
	connect(turn, &QPushButton::clicked, this, [this]() { Flip(true, true, false, false); });
	connect(mirror, &QPushButton::clicked, this, [this]() { Flip(false, true, false, false); });
	connect(upside, &QPushButton::clicked, this, [this]() { Flip(false, false, true, false); });
	layout->addWidget(flips);
	layout->addStretch(1);

	connect(m_name, &QLineEdit::editingFinished, this, &DesignerWindow::OnSettingsChanged);
	connect(m_template, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &DesignerWindow::OnSettingsChanged);
	connect(m_ftl, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &DesignerWindow::OnSettingsChanged);
	connect(m_maneuver, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &DesignerWindow::OnSettingsChanged);
	for(QCheckBox* box : { m_station, m_noShields, m_noWeapons, m_noTransporter })
		connect(box, &QCheckBox::toggled, this, &DesignerWindow::OnSettingsChanged);
	for(QDoubleSpinBox* box : { m_cellFeet, m_deckFeet, m_floorFeet })
		connect(box, &QDoubleSpinBox::editingFinished, this, &DesignerWindow::OnSettingsChanged);
	return page;
}

QWidget* DesignerWindow::MakeHullPage()
{
	QWidget* page = new QWidget;
	QVBoxLayout* layout = new QVBoxLayout(page);
	layout->addWidget(Help("Draw the outside of the ship, deck by deck. The drawn triangles are the inside of the "
						   "hull; the skin goes round them, and the smoothing rounds its edges and the steps "
						   "between decks. The 3D view follows as you draw. The deck below shows faintly."));
	layout->addWidget(MakeDeckBox());
	m_hullTool = new QComboBox;
	m_hullTool->addItem("Draw the hull", "hull");
	m_hullTool->setItemData(0, "The left button draws hull triangles with the brush, the right button rubs them out.",
							Qt::ToolTipRole);
	m_hullTool->addItem("Draw straight edges and slopes", "lines");
	m_hullTool->setItemData(1, "Click a grid corner, then another: on the same deck the hull's side follows that "
							"straight line (a shallow diagonal as one flat side, not a staircase); on another deck "
							"(change the deck between the clicks) the hull slopes from the lower deck's floor to "
							"the upper deck's ceiling along it (a raked bow, a sloped deck). Draw the hull roughly "
							"along the line first: it says which side is inside. The right button takes a line away.",
							Qt::ToolTipRole);
	m_hullTool->setToolTip("What the mouse does on the plan. Hover over a choice in the list for how it works.");
	connect(m_hullTool, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) { ApplyDrawMode(); });
	layout->addWidget(m_hullTool);
	QFormLayout* form = new QFormLayout;
	m_hullStyle = new QComboBox;
	m_hullStyle->addItem("Smooth", "smooth");
	m_hullStyle->addItem("Angular (experimental)", "angular");
	m_hullStyle->addItem("Classic", "classic");
	m_hullStyle->setToolTip("How the hull is made from the drawn triangles (not used when the 3D model is the "
							"hull). Smooth: the hull is pushed out round the drawn triangles and its edges rounded. "
							"Angular: the hull slopes from deck to deck and keeps sharp edges, so flat areas "
							"stay flat panels (the smoothing is not used). Classic: like the old Shores of "
							"Hazeron designer, straight walls up from the drawn outline and flat tops and "
							"bottoms, deck by deck.");
	form->addRow("Hull style", m_hullStyle);
	m_skin = new QDoubleSpinBox;
	m_skin->setRange(0.5, 10);
	m_skin->setSingleStep(0.5);
	m_skin->setSuffix(" ft");
	m_skin->setToolTip("How far the hull surface stands out from the drawn triangles. More skin allows more rounding.");
	form->addRow("Skin", m_skin);
	m_smoothing = new QSlider(Qt::Horizontal);
	m_smoothing->setRange(0, 15);
	m_smoothing->setToolTip("How much the edges are rounded. 0 keeps every edge sharp.");
	form->addRow("Smoothing", m_smoothing);
	m_maxFaces = new QSpinBox;
	m_maxFaces->setRange(500, 15000);
	m_maxFaces->setSingleStep(500);
	m_maxFaces->setToolTip("The game copes with about 15,000 faces, is comfortable with 5,000 and happy with 2,000.");
	form->addRow("Face budget", m_maxFaces);
	m_panels = new QSpinBox;
	m_panels->setRange(0, 2000);
	m_panels->setSingleStep(25);
	m_panels->setSpecialValueText("Smooth");
	m_panels->setToolTip("Experimental. A hull of about this many flat panels, like armour plating: fewer "
						 "faces and a low-poly look, though the panels still come out a little crumpled. The "
						 "panels keep the paint edges and a wall round every room. Smooth (0) keeps the "
						 "rounded hull, and is the better choice for now.");
	form->addRow("Flat panels", m_panels);
	m_modelHull = new QCheckBox("Use the 3D model as the hull");
	m_modelHull->setToolTip("For a plan made from a 3D model: the hull is the model itself, with a wall "
							"round every room (a room drawn out past the model still gets its hull). Truer to the "
							"model than the triangles. Hull triangles drawn or rubbed out do not change it: untick "
							"this to go back to the drawn hull. Thin parts of the model (antennas) go, and a "
							"detailed model loses detail at a low face budget.");
	form->addRow(m_modelHull);
	m_modelHullShape = new QComboBox;
	m_modelHullShape->addItem("Sharp: follows the model's edges and faces", true);
	m_modelHullShape->addItem("Smooth: rounded", false);
	m_modelHullShape->setToolTip("How the 3D model is made the hull. Sharp keeps the model's edges sharp and its "
								 "flat faces flat, so the hull looks like the model. Smooth rounds it (edges by "
								 "about a quarter of a cell).");
	m_modelHullShapeLabel = new QLabel("Model hull");
	form->addRow(m_modelHullShapeLabel, m_modelHullShape);
	m_modelHullFrom = new QComboBox;
	m_modelHullFrom->addItem("Model's faces, when it fits", "fit");
	m_modelHullFrom->setItemData(0, "The model's own faces, simplified to the face budget, when the model is one closed "
								 "surface and nothing drawn stands out of it (hull drawn by hand, a room poking out); "
								 "otherwise the grid of cubes, and the notes say why.", Qt::ToolTipRole);
	m_modelHullFrom->addItem("Model's faces + extra parts", "parts");
	m_modelHullFrom->setItemData(1, "The model's own faces, and what stands out of it (hull drawn by hand, the walls of "
								 "rooms poking out) as hull parts of their own, overlapping the model. The face "
								 "budget is shared between them.", Qt::ToolTipRole);
	m_modelHullFrom->addItem("Model's faces + extra, joined", "joined");
	m_modelHullFrom->setItemData(2, "As with extra parts, but what stands out of the model is joined to it in one "
								 "surface, one hull part. If they cannot be joined, the notes say why "
								 "and it is built as extra parts.", Qt::ToolTipRole);
	m_modelHullFrom->addItem("Grid of cubes", "grid");
	m_modelHullFrom->setItemData(3, "The model rebuilt from cubes a quarter of a cell across, with the rooms' walls: "
								 "works for any model (open ones too), but rounds the edges a little and fills "
								 "hollows.", Qt::ToolTipRole);
	m_modelHullFrom->setToolTip("What a sharp model hull is built from. Hover over a choice in the list for how it works.");
	m_modelHullFromLabel = new QLabel("Built from");
	form->addRow(m_modelHullFromLabel, m_modelHullFrom);
	m_modelFillHollow = new QCheckBox("Fill hollow models");
	m_modelFillHollow->setToolTip("Fill hollow models: for models made for 3D printing that are hollow inside. Keeps only "
								  "the outside skin and fills everything inside it solid, so the hull uses the model's own "
								  "faces instead of the grid. Inner tubes, cavities and rooms inside the model are lost. "
								  "Off: such models use the blockier grid hull.");
	form->addRow(m_modelFillHollow);
	m_slopedDecks = new QCheckBox("Slope the hull between decks");
	m_slopedDecks->setToolTip("Where a deck is narrower than the one below, the hull slopes up to it instead of "
							  "stepping in (and under a wider deck it slopes down). The drawn triangles stay the "
							  "least the hull may be: sloping only adds hull. Sleeker, and usually fewer faces.");
	form->addRow(m_slopedDecks);
	m_roofsWalkable = new QCheckBox("Roofs are walkways (experimental)");
	m_roofsWalkable->setToolTip("Every top of the hull with no deck over it is a walkway: people can stand and walk "
								"on it outdoors. The game only carries people outdoors on invisible barriers, so each "
								"walkway gets one, with the hull's clearance taken away over it. More walkways "
								"(terraces, paths, balconies, with railings or without) are drawn as areas on the "
								"Rooms page.");
	form->addRow(m_roofsWalkable);
	layout->addLayout(form);
	QPushButton* shape = new QPushButton("Shape the hull now");
	shape->setToolTip("The hull is shaped by itself a moment after each change; this does it at once.");
	layout->addWidget(shape);
	m_hullInfo = new QLabel;
	m_hullInfo->setWordWrap(true);
	layout->addWidget(m_hullInfo);
	m_hullLimit = new QLabel;
	m_hullLimit->setWordWrap(true);
	m_hullLimit->hide();
	layout->addWidget(m_hullLimit);
	layout->addStretch(1);

	connect(shape, &QPushButton::clicked, this, &DesignerWindow::OnShape);
	connect(m_skin, &QDoubleSpinBox::editingFinished, this, &DesignerWindow::OnSettingsChanged);
	connect(m_smoothing, &QSlider::valueChanged, this, &DesignerWindow::OnSettingsChanged);
	connect(m_maxFaces, &QSpinBox::editingFinished, this, &DesignerWindow::OnSettingsChanged);
	connect(m_panels, &QSpinBox::editingFinished, this, &DesignerWindow::OnSettingsChanged);
	connect(m_modelHull, &QCheckBox::toggled, this, &DesignerWindow::OnSettingsChanged);
	connect(m_slopedDecks, &QCheckBox::toggled, this, &DesignerWindow::OnSettingsChanged);
	connect(m_roofsWalkable, &QCheckBox::toggled, this, &DesignerWindow::OnSettingsChanged);
	connect(m_hullStyle, QOverload<int>::of(&QComboBox::activated), this, [this](int) { OnSettingsChanged(); });
	connect(m_modelHullShape, QOverload<int>::of(&QComboBox::activated), this, [this](int) { OnSettingsChanged(); });
	connect(m_modelHullFrom, QOverload<int>::of(&QComboBox::activated), this, [this](int) { OnSettingsChanged(); });
	connect(m_modelFillHollow, &QCheckBox::toggled, this, &DesignerWindow::OnSettingsChanged);
	return page;
}

QWidget* DesignerWindow::MakeRoomPage()
{
	QWidget* page = new QWidget;
	QVBoxLayout* layout = new QVBoxLayout(page);
	layout->addWidget(Help("Pick a room and draw it on the hull triangles; pick a tool for the rest (hover over a "
						   "control for what it does). Red hatching marks triangles that are "
						   "outside the shaped hull, where a room cannot go. Doors go on the edge between two "
						   "rooms, or between a room and the outside for a hull door: click the triangle that "
						   "stands on that edge. A ladder goes up from a cell into the room above it. Windows go on the "
						   "edge between a room and the outside; they are cut through the room wall and the hull. "
						   "Drag along a wall for one wide door, as tall as the room: a bay door for vehicles; drag over "
						   "separate doors to join them. A click makes a door of its own, and a click on a door takes it "
						   "away. A right click on a door gives its row the door texture picked below. Vehicle parking spots go on the floor of a room, centred on the "
						   "grid corner you click. Stairs climb to the deck above over a few cells of one room: click the "
						   "triangle of the first cell on the side they climb towards. On the deck above, the cells "
						   "over them and the cell they come out on have to be in one room."));
	m_roomTool = new QComboBox;
	// The longest tool name must not make the whole panel wider than its box.
	m_roomTool->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
	m_roomTool->setMinimumContentsLength(20);
	// Each tool has a key (Qt::UserRole) that ApplyDrawMode goes by.
	const QList<QPair<QString, QString> > tools = {
		{ "Draw rooms", "The left button paints the triangles of the room picked in the list below; the right "
						"button takes them out of it." },
		{ "Place doors", "Click the triangle that stands on the cell edge the door goes on: between two rooms, "
						 "or between a room and the outside for a hull door. Click again to take it away." },
		{ "Place windows between rooms", "Click the triangle of a room cell that stands on the edge between two "
										 "rooms: a pane from the ship's window sill to its top (drawn light blue and "
										 "dashed). Nobody walks through it. Drag along the wall for a wide one; click "
										 "it again to take it away. A click on a door or balcony makes it a window." },
		{ "Place balconies", "Click the triangle of a room cell that stands on the edge between two rooms: open above "
							 "a wall a third of the room's height (over a room open to the deck below, a gallery; "
							 "drawn orange and dotted). Nobody walks through it. Drag for a wide one; click it again "
							 "to take it away. A click on a door or window makes it a balcony." },
		{ "Place openings (no door)", "Click the triangle of a room cell on the edge between two rooms, or between a "
									  "room and the outside: an opening with no door, always there, that everyone walks "
									  "through (drawn grey and dotted). Drag along the whole wall to take the wall away. "
									  "A wide one in the hull takes vehicles, as a bay door does. A click on a door "
									  "makes it an opening." },
		{ "Place shields", "As an opening, with a field of light in it (the colour on the Hull page, under Shields; "
						   "drawn in that colour, dotted): everyone, and vehicles through a wide one, passes through "
						   "it, as at a docking bay. Experimental." },
		{ "Place shield doors", "A door that looks like a field of light (drawn in the shields' colour): it opens and "
								"closes, and blocks the way while closed, as a door does. Experimental." },
		{ "Place ladders", "Click a cell of a room; the ladder goes up into the room above it." },
		{ "Place doors in the ceiling", "Click a cell of a room with a room over it, on the deck above: a door in the "
										"ceiling (a hatch, drawn amber and dashed). Drag over cells for a rectangle "
										"that becomes one door. A ladder may stand in the same cell: it can only be "
										"climbed while the door is open. Click a door again to take it (all of it) "
										"away; a right click gives it the door texture and the start open or closed "
										"picked below." },
		{ "Place doors in the floor", "Click a cell of a room with a room under it, on the deck below: a door in the "
									  "floor (a hatch, drawn amber). Drag over cells for a rectangle that becomes "
									  "one door. Place a ladder up from the deck below to climb through it. Click a "
									  "door again to take it (all of it) away; a right click gives it the door "
									  "texture and the start open or closed picked below." },
		{ "Place windows", "Click near the edge between a room and the outside, or drag along the walls for a row of "
						   "windows that builds as one window. A click or drag from a window takes them out." },
		{ "Place ground vehicle parking", "A 6 by 12 m spot on the floor of a room, centred on the grid corner "
										  "nearest the click; its outline follows the mouse, and R turns it a quarter turn (Shift+R the other way); the solid side with the wedge is where the vehicle's front goes. The room "
										  "needs a bay door to get vehicles out." },
		{ "Place space vehicle parking", "A 12 by 17 m spot for a shuttle or fighter, centred on the grid "
										 "corner nearest the click; its outline follows the mouse, and R turns it a quarter turn (Shift+R the other way); the solid side with the wedge is where the vehicle's front goes." },
		{ "Place stairs", "Click the triangle of the first cell on the side the stairs climb towards." },
		{ "Place contrail emitters", "Click a hull triangle: a contrail emitter goes on the hull straight aft of "
									 "it at mid-deck height, where the engine trail comes out (a ball on the "
									 "plan at that spot, and on the 3D view, with an arrow the way the trail goes). "
									 "Click the triangle or the ball again to take it away." },
		{ "Place weapon emitters", "Place the fire control stations first (Crew page, Stations, Fire control), each "
								   "with its bay type. Then pick one below and click a hull triangle: that station's "
								   "weapon bay fires from the nearest point of the hull (a ring with a cross and the "
								   "bay's number). Each station takes one emitter; with mirroring on, the mirror image "
								   "goes to the station mirroring it, or another free one. A right click makes an "
								   "emitter fire for the station picked. A ship whose fire control is left out (Ship "
								   "page) has no weapon bays." },
		{ "Place ceiling windows (experimental)", "Click a triangle of a room with no room on any deck above it: a window "
												  "goes straight up through the hull there (Shift+click: the whole cell). "
												  "Click one again to take it away. Following the hull, neighbouring "
												  "triangles make one window of any shape; flat, with Join windows, "
												  "neighbouring whole cells make one pane. Try these in the game before "
												  "relying on them." },
		{ "Place spacecraft landing spots", "A 238 ft (about 73 m) square where a whole ship can land, centred on the "
											"grid corner nearest the click: on a deck, or on top of the hull from the "
											"deck above it. It does not need a room. Click on one to take it away." },
		{ "Place rocket pads (buildings)", "A 10 by 10 m space rocket spot, centred on the grid corner nearest the click: "
										   "outside on the ground, on a roof, or on a room's floor. The aircraft "
										   "factory wants one. Click it again to take it away." },
		{ "Place water vehicle parking (buildings)", "A 24 by 12 m spot for a boat, centred on the grid corner nearest "
													 "the click, outside or on a room's floor; R turns it a quarter turn (Shift+R the other way); the solid side with the wedge is where the vehicle's front goes." },
		{ "Draw ground areas (buildings)", "Drag a rectangle on the grid: a field (the game counts one per 4,000 m², "
										   "about 216 by 216 ft), a lawn, paving, cobbles, tarmac, or a build zone "
										   "(platforms only, on top of the deck below). Click an area of the same "
										   "kind, or right click any, to take it away." },
		{ "Place vehicle spots", "A spot for one vehicle, picked below, as the game designer's generic Vehicle "
								 "Spot: a vehicle from the road or air vehicle factory. The box is the vehicle's "
								 "size. Centred on the grid corner nearest the click, on a room's floor (or, for a "
								 "building, outside); R turns it a quarter turn (Shift+R the other way); the solid side with the wedge is where the vehicle's front goes. Click it again to take it away." },
		{ "Space vehicle launchers", "Click to place a launcher pad (12 by 17 m) on a room's floor, centred on the grid "
									 "corner nearest the click. It launches a space vehicle the way the arrow points; R "
									 "turns it a quarter turn (Shift+R the other way). The room needs a bay door that way "
									 "in front of it: the game opens it for the launch. Click it again to take it away." },
		{ "Space vehicle recovery runways", "Click to place a recovery runway's starting point on a room's floor. The "
											"runway is 20 m wide and runs 500 m the way the arrows point, mostly outside "
											"the ship; R turns it (Shift+R the other way). A space fighter, transport or "
											"rocket that asks to be recovered and flies along it is taken aboard onto a "
											"free space vehicle spot, so place those too. Click its point again to take it away." },
		{ "Place trees, lamps and posts (buildings)", "Click to put the thing picked below on the ground, a roof or a "
													  "room's floor: a tree, a shrub, a street lamp, or a post for a "
													  "citizen, a guard or livestock. Click one again to take it away." },
		{ "Place building pieces (experimental)", "Domes, spires, crystal shards, columns, arches, roofs and glass "
												  "vaults, picked below. Click or drag: from the middle of a dome out "
												  "to its radius, from one end of a colonnade, arch or light strip to "
												  "the other, from one corner of a roof or vault to the other. A piece "
												  "stands on its deck's floor level: outside the hull that is the roof "
												  "of the deck below, or the ground on deck 1. Click one of its points "
												  "again, or right click, to take it away. They are hull parts, so they "
												  "block, and they count against the face budget." },
	};
	const QStringList toolKeys = { "rooms", "doors", "innerWindows", "balconies", "openings", "shields", "shieldDoors", "ladders", "ceilingHatches",
			"floorHatches", "windows", "groundParking",
			"spaceParking", "stairs", "contrails", "weapons", "skylights", "spacecraftParking",
			"rocketParking", "waterParking", "areas", "vehicleParking", "launchers", "recoveries", "props", "pieces" };
	for(int i = 0; i < tools.size(); ++i)
	{
		m_roomTool->addItem(tools.at(i).first, toolKeys.at(i));
		m_roomTool->setItemData(m_roomTool->count() - 1, tools.at(i).second, Qt::ToolTipRole);
	}
	m_roomTool->setToolTip("What the mouse puts on the plan. Hover over a choice in the list for how it works.");
	layout->addWidget(m_roomTool);
	// What the wall tools do, in a line or two, shown while the tool is picked.
	m_toolInfo = new QLabel;
	m_toolInfo->setWordWrap(true);
	m_toolInfo->setMaximumWidth(350);		// The panel is wider than its box at the usual window size.
	m_toolInfo->setVisible(false);
	layout->addWidget(m_toolInfo);
	m_emitterRow = new QWidget;
	{
		QFormLayout* emitterForm = new QFormLayout(m_emitterRow);
		emitterForm->setContentsMargins(0, 0, 0, 0);
		m_emitterSize = new QDoubleSpinBox;
		m_emitterSize->setRange(1, 200);
		m_emitterSize->setDecimals(1);
		m_emitterSize->setValue(6.6);
		m_emitterSize->setSuffix(" ft");
		m_emitterSize->setToolTip("How wide the contrail is, for the emitters placed from now on. The game's own "
								  "is 2 m (6.6 ft); match it to the engine nozzle.");
		emitterForm->addRow("Contrail width", m_emitterSize);
		connect(m_emitterSize, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, [this](double v) {
			m_view->SetEmitterSize(m_metric ? v / 0.3048 : v);
		});
	}
	m_emitterRow->setVisible(false);
	layout->addWidget(m_emitterRow);
	m_weaponRow = new QWidget;
	{
		QFormLayout* weaponForm = new QFormLayout(m_weaponRow);
		weaponForm->setContentsMargins(0, 0, 0, 0);
		m_weaponBay = new QComboBox;
		m_weaponBay->setToolTip("Each weapon emitter is a weapon bay of its own, run by one fire control station: "
								"place the stations on the Crew page first (Stations, Fire control), each with its "
								"bay type. The emitters placed from now on fire for the station picked here; a "
								"right click on an emitter makes it fire for this one. The bay's number shows by "
								"the emitter and by its station.");
		weaponForm->addRow("Fire control station", m_weaponBay);
		connect(m_weaponBay, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) {
			m_view->SetWeaponBay(m_weaponBay->currentData().toInt());
		});
	}
	m_weaponRow->setVisible(false);
	layout->addWidget(m_weaponRow);
	m_areaRow = new QWidget;
	{
		QFormLayout* f = new QFormLayout(m_areaRow);
		f->setContentsMargins(0, 0, 0, 0);
		QComboBox* box = new QComboBox;
		m_areaKind = box;
		for(const auto& c : QList<QPair<QString, QString> >{ { "field", "Field (cracked earth)" }, { "grass", "Lawn" },
				{ "paving", "Paving (concrete)" }, { "cobbles", "Cobbles" }, { "tarmac", "Tarmac" },
				{ "buildzone", "Build zone (platforms)" }, { "site", "Site (the building's plot)" },
				{ "walkway", "Walkway (outdoors)" }, { "walkway_railed", "Walkway with railings" } })
			box->addItem(c.second, c.first);
		box->setToolTip("What the rectangles drawn from now on are.\n\nSite: the building's plot, the game's build site. "
				"There is one, on every deck; drawing a new one moves it, a click on it takes it away. Everything "
				"drawn has to be inside it (the hull with its skin, parking, areas, things on the ground): what is "
				"outside shows in red and stops the build. Without a site, the build makes the closest rectangle "
				"round all of it. Sea and aerial platforms have no site.\n\nWalkway (experimental, ships too): "
				"outdoors where people can stand and walk, on its deck's floor outside the hull: a terrace on the "
				"roof below, a path on the ground, or a balcony out in the air with a floor of its own. With "
				"railings: along its open edges. Roofs are walkways by themselves (Hull page).");
		f->addRow("Area", box);
		connect(box, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this, box](int) {
			m_view->SetAreaKind(box->currentData().toString());
		});
	}
	m_areaRow->setVisible(false);
	layout->addWidget(m_areaRow);
	m_propRow = new QWidget;
	{
		QFormLayout* f = new QFormLayout(m_propRow);
		f->setContentsMargins(0, 0, 0, 0);
		QComboBox* box = new QComboBox;
		for(const auto& c : QList<QPair<QString, QString> >{ { "tree", "Tree" }, { "shrub", "Shrub" },
				{ "lamp", "Street lamp" }, { "citizen", "Citizen post" }, { "guard", "Guard post" },
				{ "livestock", "Livestock post" } })
			box->addItem(c.second, c.first);
		box->setToolTip("What a click puts in from now on. Posts placed here take the place of the Building box's counts.");
		f->addRow("Thing", box);
		connect(box, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this, box](int) {
			m_view->SetPropKind(box->currentData().toString());
		});
	}
	m_propRow->setVisible(false);
	layout->addWidget(m_propRow);
	m_pieceRow = new QWidget;
	{
		QFormLayout* f = new QFormLayout(m_pieceRow);
		f->setContentsMargins(0, 0, 0, 0);
		QComboBox* kind = new QComboBox;
		kind->setObjectName("pieceKind");	// ScriptRoomTool().
		for(const PieceKindInfo& k : PieceKinds())
			kind->addItem(k.label, QString(k.kind));
		QComboBox* shape = new QComboBox;
		QComboBox* style = new QComboBox;
		QSpinBox* paint = new QSpinBox;
		paint->setRange(0, 99);
		paint->setToolTip("The palette entry of the solid parts (columns, ribs, arches, roofs); 0 is the base coat. "
						  "Count from the top of the Paint page's list, from 0.");
		QSpinBox* tint = new QSpinBox;
		tint->setRange(-1, 99);
		tint->setSpecialValueText("its own");
		tint->setValue(-1);
		tint->setToolTip("The palette entry whose colour tints the glass, crystal or light; -1 is the piece's own "
						 "(pale blue glass, cyan crystal, warm light).");
		f->addRow("Piece", kind);
		f->addRow("Shape", shape);
		f->addRow("Style", style);
		f->addRow("Paint entry", paint);
		f->addRow("Tint entry", tint);
		// Only the parts have these (engines, turrets, fins, masts ...).
		QWidget* part = new QWidget;
		QFormLayout* pf = new QFormLayout(part);
		pf->setContentsMargins(0, 0, 0, 0);
		QSpinBox* trim = new QSpinBox;
		trim->setRange(-1, 99);
		trim->setSpecialValueText("dark metal");
		trim->setValue(-1);
		trim->setToolTip("The palette entry of the part's second material: barrels, exhaust bells, bands.");
		QComboBox* base = new QComboBox;
		base->addItem("What is under it", QString());
		base->addItem("The roof of this deck", QString("roof"));
		base->addItem("This deck's floor level", QString("deck"));
		base->addItem("Hangs under this deck (turrets)", QString("under"));
		base->setToolTip("What the part stands on. The floor level is for what is fixed to the hull's side, such as an engine or "
						 "a wing: it does not matter what is under it.");
		QDoubleSpinBox* lift = new QDoubleSpinBox;
		lift->setRange(-100, 500);
		lift->setDecimals(1);
		lift->setSuffix(" ft");
		lift->setToolTip("How far above that it stands.");
		QDoubleSpinBox* lean = new QDoubleSpinBox;
		lean->setRange(-180, 180);
		lean->setDecimals(0);
		lean->setSuffix(" deg");
		lean->setToolTip("A turret's guns raised, a fin leaning to the left of its line (90: a wing), a panel or dish tilted.");
		pf->addRow("Second paint", trim);
		pf->addRow("Stands on", base);
		pf->addRow("Raised", lift);
		pf->addRow("Lean", lean);
		f->addRow(part);
		// Only turrets.
		QWidget* gun = new QWidget;
		QFormLayout* gf = new QFormLayout(gun);
		gf->setContentsMargins(0, 0, 0, 0);
		QComboBox* weapon = new QComboBox;
		weapon->setObjectName("turretWeapon");
		weapon->addItem("None (a shape on the hull)", QString());
		weapon->addItem("Energy weapon", QString("energy"));
		weapon->addItem("Ballistic weapon", QString("ballistic"));
		weapon->addItem("Rocket and missile launcher", QString("launcher"));
		weapon->setToolTip("Experimental, for ships and stations. With a weapon it is the game's own turret: a gunner inside turns "
						   "and fires it. It rests looking fore, wherever it is aimed here, and reaches what is above the roof it "
						   "stands on. A Gunner station is put in for it (move it on the Crew page), and the build adds a troop "
						   "berth. An energy weapon needs no ammunition; the others take theirs from the hold. The turrets already "
						   "on the ship are listed on the Crew page.");
		gf->addRow("Weapon", weapon);
		f->addRow(gun);
		connect(weapon, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this, weapon](int) {
			m_view->SetPieceWeapon(weapon->currentData().toString());
		});
		auto applyPart = [this, trim, lift, lean, base]() {
			m_view->SetPiecePart(trim->value(), lift->value(), lean->value(), base->currentData().toString());
		};
		connect(trim, QOverload<int>::of(&QSpinBox::valueChanged), this, [applyPart](int) { applyPart(); });
		connect(lift, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, [applyPart](double) { applyPart(); });
		connect(lean, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, [applyPart](double) { applyPart(); });
		connect(base, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [applyPart](int) { applyPart(); });
		QCheckBox* snap = new QCheckBox("Snap arches to doors");
		snap->setChecked(true);
		snap->setToolTip("An arch put by a door is fitted to that doorway: its width, height and place come from the door. "
						 "Off, or with no door near the click, an arch is dragged out from one end to the other.");
		f->addRow(snap);
		connect(snap, &QCheckBox::toggled, this, [this](bool on) { m_view->SetSnapArches(on); });
		auto apply = [this, kind, shape, style, paint, tint]() {
			m_view->SetPiece(kind->currentData().toString(), shape->currentData().toString(), style->currentData().toString(),
					paint->value(), tint->value());
		};
		connect(kind, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [kind, shape, style, part, gun, apply](int) {
			const QString key = kind->currentData().toString();
			const PieceKindInfo* info = FindPieceKind(key);
			shape->blockSignals(true);
			style->blockSignals(true);
			shape->clear();
			style->clear();
			for(const QString& n : PieceShapes(key))
				shape->addItem(n, n);
			for(const QString& n : PieceStyles(key))
				style->addItem(n, n);
			shape->setEnabled(shape->count() > 0);
			style->setEnabled(style->count() > 0);
			shape->blockSignals(false);
			style->blockSignals(false);
			if(info)
				kind->setToolTip(info->about);
			part->setVisible(IsPartKind(key));
			gun->setVisible(key == "turret");
			apply();
		});
		connect(shape, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [apply](int) { apply(); });
		connect(style, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [apply](int) { apply(); });
		connect(paint, QOverload<int>::of(&QSpinBox::valueChanged), this, [apply](int) { apply(); });
		connect(tint, QOverload<int>::of(&QSpinBox::valueChanged), this, [apply](int) { apply(); });
		kind->currentIndexChanged(0);
	}
	m_pieceRow->setVisible(false);
	layout->addWidget(m_pieceRow);
	m_vehicleRow = new QWidget;
	{
		QFormLayout* f = new QFormLayout(m_vehicleRow);
		f->setContentsMargins(0, 0, 0, 0);
		QComboBox* box = new QComboBox;
		static const QHash<QString, QString> kinds = { { "ground", "road" }, { "space", "air" }, { "water", "water" },
				{ "rocket", "rocket" } };
		for(const PlanVehicle& v : PlanVehicles())
		{
			box->addItem(QString("%1 (%2, %3 x %4 ft%5)").arg(v.name).arg(kinds.value(v.kind)).arg(v.length, 0, 'f', 0)
					.arg(v.width, 0, 'f', 0).arg(v.measured ? "" : ", size of the typed spot"), QString(v.key));
		}
		box->setCurrentIndex(box->findData(QString("SUV")));
		box->setToolTip("The vehicle the spots placed from now on are for. The sizes are the game's own models with "
						"a foot to spare; where the model is not known, the typed spot's size.");
		f->addRow("Vehicle", box);
		connect(box, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this, box](int) {
			m_view->SetParkingVehicle(box->currentData().toString());
		});
	}
	m_vehicleRow->setVisible(false);
	layout->addWidget(m_vehicleRow);
	m_wallWindowRow = new QWidget;
	{
		QFormLayout* winForm = new QFormLayout(m_wallWindowRow);
		winForm->setContentsMargins(0, 0, 0, 0);
		m_wallWindowStyle = new QComboBox;
		m_wallWindowStyle->addItem("As the ship (Hull page)", "");
		m_wallWindowStyle->addItem("Window frame", "frame");
		m_wallWindowStyle->addItem("Follow the hull (Hull page's glass)", "hull");
		m_wallWindowStyle->addItem("Follow the hull: flat pane, upright", "pane");
		m_wallWindowStyle->addItem("Follow the hull: flat pane on its slope", "slope");
		m_wallWindowStyle->addItem("Follow the hull: its own faces", "faces");
		m_wallWindowStyle->addItem("Screen: the hull left whole, seen through from inside (experimental)", "screen");
		m_wallWindowStyle->setToolTip("For windows placed from now on. A window frame is cut through the hull as a box, "
									  "with a frame round it; following the hull, the hull's own triangles inside the "
									  "window's outline become the glass, so it keeps the hull's shape and edges, with no "
									  "frame outside (where too few whole triangles fit, it is cut with a frame). As the "
									  "ship: the Hull page's setting. Drawn dotted when following the hull, dashed when "
									  "framed. To change a window, take it out and put it in again.\n"
									  "Screen: only the room's wall is cut, the hull stays whole, and a faint glowing pane "
									  "faces into the room. The game draws the hull from outside only, so from inside the "
									  "room looks out (as a bridge deep inside the ship with a view on screens) and from "
									  "outside nothing shows. Anything between the room's wall and the hull that is drawn "
									  "from inside, such as another room's floor or ceiling or a part of odd shape, stands "
									  "in the view.");
		m_wallWindowStyle->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
		m_wallWindowStyle->setMinimumContentsLength(18);
		winForm->addRow("Glass", m_wallWindowStyle);
		// What the choice does, under it: a cut through wall and hull, and the words.
		QVBoxLayout* helpRow = new QVBoxLayout;
		m_windowDiagram = new WindowDiagram;
		m_windowDiagram->setFixedSize(150, 150);
		m_windowInfo = new QLabel;
		m_windowInfo->setWordWrap(true);
		m_windowInfo->setMaximumWidth(350);
		m_windowInfo->setTextFormat(Qt::RichText);
		m_windowInfo->setAlignment(Qt::AlignTop | Qt::AlignLeft);
		helpRow->addWidget(m_windowDiagram, 0, Qt::AlignLeft);
		helpRow->addWidget(m_windowInfo);
		winForm->addRow(helpRow);
		connect(m_wallWindowStyle, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) {
			m_view->SetWindowStyle(m_wallWindowStyle->currentData().toString());
			UpdateWindowHelp();
		});
	}
	m_wallWindowRow->setVisible(false);
	layout->addWidget(m_wallWindowRow);
	m_skylightRow = new QWidget;
	{
		QFormLayout* skyForm = new QFormLayout(m_skylightRow);
		skyForm->setContentsMargins(0, 0, 0, 0);
		m_skylightShape = new QComboBox;
		m_skylightShape->addItem("Like the wall windows", "");
		m_skylightShape->addItem("Follow the hull", "hull");
		m_skylightShape->addItem("Flat", "flat");
		m_skylightShape->addItem("Canopy", "canopy");
		m_skylightShape->setToolTip("For ceiling windows placed from now on. Following the hull, the glass is the "
									"hull's own surface over the window, in the hull's shape; flat, a level pane in a "
									"cutout. Like the wall windows follows Windows follow the hull's own triangles. "
									"Drawn dotted when following the hull, dashed when flat.\n\n"
									"Canopy: for a cockpit under a bubble of glass (a fighter's). Draw it over the "
									"room's cells under the hull's canopy. The hull over them is glass from the window "
									"sill up, its sides too, and the room's walls there are open above the sill, so "
									"the pilot sees out all round. Drawn filled.");
		skyForm->addRow("Glass", m_skylightShape);
		m_canopyInside = new QComboBox;
		m_canopyInside->addItem("Closed cockpit", false);
		m_canopyInside->addItem("Open all round", true);
		m_canopyInside->setToolTip("What the pilot sees inside a canopy, for the whole craft.\n\n"
				"Closed cockpit: the walls stay, up to just under the pilot's eyes, and the hull is seen from inside.\n\n"
				"Open all round: the walls are open from the window sill up and the hull is not seen from inside, so "
				"the pilot looks out through the craft, as with a VR helmet.");
		skyForm->addRow("Canopy inside", m_canopyInside);
		connect(m_canopyInside, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &DesignerWindow::OnSettingsChanged);
		m_pilotEye = new QDoubleSpinBox;
		m_pilotEye->setToolTip("How high the pilot's eyes are above the seat, for the whole craft: about 2.4 ft (0.73 m) for "
				"a human. Races differ a lot; set it for yours. The cockpit's walls and the build's word on the "
				"view ahead go by it.");
		skyForm->addRow("Pilot's eye height", m_pilotEye);
		connect(m_pilotEye, &QDoubleSpinBox::editingFinished, this, &DesignerWindow::OnSettingsChanged);
		QVBoxLayout* helpRow = new QVBoxLayout;
		m_skylightDiagram = new WindowDiagram;
		m_skylightDiagram->setFixedSize(150, 150);
		m_skylightInfo = new QLabel;
		m_skylightInfo->setWordWrap(true);
		m_skylightInfo->setMaximumWidth(350);
		m_skylightInfo->setTextFormat(Qt::RichText);
		m_skylightInfo->setAlignment(Qt::AlignTop | Qt::AlignLeft);
		helpRow->addWidget(m_skylightDiagram, 0, Qt::AlignLeft);
		helpRow->addWidget(m_skylightInfo);
		skyForm->addRow(helpRow);
		connect(m_skylightShape, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) {
			m_view->SetSkylightShape(m_skylightShape->currentData().toString());
			UpdateWindowHelp();
		});
	}
	m_skylightRow->setVisible(false);
	layout->addWidget(m_skylightRow);
	m_rooms = new QListWidget;
	m_rooms->setMinimumHeight(180);
	m_rooms->setToolTip("The rooms of the ship. Pick one to draw it, or to change its type and name below.");
	layout->addWidget(m_rooms);
	QHBoxLayout* buttons = new QHBoxLayout;
	QPushButton* add = new QPushButton("Add a room...");
	add->setToolTip("Asks for the new room's type and name, then picks it for drawing.");
	QPushButton* remove = new QPushButton("Remove it");
	remove->setToolTip("Takes away the room picked in the list, and its doors, ladders and parking.");
	buttons->addWidget(add);
	buttons->addWidget(remove);
	layout->addLayout(buttons);
	QGroupBox* selected = new QGroupBox("The room picked");
	QFormLayout* form = new QFormLayout(selected);
	m_roomType = new QComboBox;
	FillShipRoomTypes(m_roomType);
	m_roomType->setToolTip("What the room picked in the list is for. In the game only a few types do something "
						   "(hover over a type to see what); the stations of the ship go into rooms of the right type.");
	form->addRow("Type", m_roomType);
	auto textureBox = [this](const QString& tip, const QString& none = "Same as the ship") {
		QComboBox* box = new QComboBox;
		box->setIconSize(QSize(32, 32));
		// Not as wide as the longest texture name: that made the Rooms panel
		// wider than its box, and the texts under the tools were cut off.
		box->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
		box->setMinimumContentsLength(12);
		box->addItem(none, -1);
		for(const QPair<int, QString>& texture : InteriorTextures())
			box->addItem(GameTextureIcon(texture.first), texture.second, texture.first);
		box->setToolTip(tip + " The pictures are the game's own textures, when the designer finds the game "
				"(View, The game's texture pictures).");
		m_textureBoxes << box;
		return box;
	};
	const QString textureTip = "A texture from the game's library for this room. A ship's palette holds 15 textures "
			"between its hull, rooms and doors.";
	m_roomWallTex = textureBox(textureTip);
	m_roomFloorTex = textureBox(textureTip);
	m_roomCeilingTex = textureBox(textureTip);
	form->addRow("Walls", m_roomWallTex);
	form->addRow("Floor", m_roomFloorTex);
	form->addRow("Ceiling", m_roomCeilingTex);
	m_roomInteriorStyle = new QComboBox;
	m_roomInteriorStyle->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLength);
	m_roomInteriorStyle->setMinimumContentsLength(12);
	m_roomInteriorStyle->addItem("Same as the ship", QString());
	m_roomInteriorStyle->addItem("None (the usual look)", QString("none"));
	for(const InteriorStyle& s : InteriorStyles())
	{
		m_roomInteriorStyle->addItem(s.label, s.key);
		m_roomInteriorStyle->setItemData(m_roomInteriorStyle->count() - 1, s.help, Qt::ToolTipRole);
	}
	m_roomInteriorStyle->setToolTip("This room's interior style: drawn walls, floor and ceiling, and its ceiling "
			"lights' colour. A texture picked above for a surface comes first.");
	form->addRow("Style", m_roomInteriorStyle);
	m_roomShapes = new QComboBox;
	m_roomShapes->addItem("Same as the ship", QString());
	m_roomShapes->addItem("On", QString("on"));
	m_roomShapes->addItem("Off", QString("off"));
	m_roomShapes->setToolTip("The room shapes of this room's interior style (corners, pipes, handles, trim), which "
			"cost faces: as the ship has them, or on or off for this room.");
	form->addRow("Room shapes", m_roomShapes);
	for(QComboBox* box : { m_roomWallTex, m_roomFloorTex, m_roomCeilingTex, m_roomInteriorStyle, m_roomShapes })
		connect(box, QOverload<int>::of(&QComboBox::activated), this, &DesignerWindow::OnRoomEdited);
	m_bridgeLayout = new QComboBox;
	m_bridgeLayout->setObjectName("bridgeLayout");
	m_bridgeLayout->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLength);
	m_bridgeLayout->setMinimumContentsLength(12);
	for(const auto& c : BridgeLayoutChoices())
		m_bridgeLayout->addItem(c.second, c.first);
	m_bridgeLayout->setToolTip("Lays this bridge out anew: its stations and star map get new places, and the build puts a "
			"structure to match round them. Stations can be moved afterwards. Undo takes it back.");
	m_bridgeLayoutLabel = new QLabel("Bridge layout");
	form->addRow(m_bridgeLayoutLabel, m_bridgeLayout);
	m_bridgeLayout->setVisible(false);
	m_bridgeLayoutLabel->setVisible(false);
	connect(m_bridgeLayout, QOverload<int>::of(&QComboBox::activated), this, [this]() {
		const int row = m_rooms->currentRow();
		if(row < 0 || row >= m_plan.rooms.size())
			return;
		TriPlan to = m_plan;
		QString why;
		const QString text = RearrangeBridge(to, row, m_bridgeLayout->currentData().toString(), &why);
		if(text.isEmpty())
		{
			m_bridgeLayout->setCurrentIndex(qMax(0, m_bridgeLayout->findData(m_plan.rooms.at(row).bridgeLayout)));
			m_status->setText(QString("That bridge layout does not fit: %1.").arg(why));
			return;
		}
		OnAboutToChange();
		m_plan = to;
		OnRoomSelected(row);
		m_view->update();
		OnPlanChanged(false);
		m_status->setText(text);
	});
	m_carHeight = new QDoubleSpinBox;
	m_carHeight->setRange(0, 60);
	m_carHeight->setDecimals(1);
	m_carHeight->setSuffix(" ft");
	m_carHeight->setSpecialValueText("The deck's height");
	m_carHeight->setToolTip("A turbolift is drawn on the same cells of every deck it serves, and stops on each deck "
							"where it has a door (place them with the door tool; doors side by side make one wide "
							"door, for vehicles). Its car carries everyone and everything standing in it. For "
							"vehicles taller than a deck, make the car taller: then draw the lift's cells on the "
							"decks above its highest stop as well, as high as the car reaches.");
	m_carHeightLabel = new QLabel("Car height");
	form->addRow(m_carHeightLabel, m_carHeight);
	m_carHeight->setVisible(false);
	m_carHeightLabel->setVisible(false);
	connect(m_carHeight, &QDoubleSpinBox::editingFinished, this, &DesignerWindow::OnRoomEdited);
	{
		QWidget* row = new QWidget;
		QHBoxLayout* lay = new QHBoxLayout(row);
		lay->setContentsMargins(0, 0, 0, 0);
		const char* names[4] = { "Officers", "Crew", "Passengers", "Troops" };
		for(int i = 0; i < 4; ++i)
		{
			m_access[i] = new QCheckBox(names[i]);
			m_access[i]->setChecked(true);
			m_access[i]->setToolTip("Who may be in this room: officers (the captain and officers), crew, passengers, "
									"troops. All four is everyone, as before. The game keeps this on the room and shows "
									"it in its own designer (\"Restricted to ...\"), but the game client does not hold "
									"anyone to it yet.");
			lay->addWidget(m_access[i]);
			connect(m_access[i], &QCheckBox::toggled, this, &DesignerWindow::OnRoomEdited);
		}
		lay->addStretch();
		form->addRow("Who may enter", row);
	}
	m_roomLight = new QPushButton("The plan's");
	m_roomLight->setToolTip("This room's ceiling lights' colour (Build page: Ceiling lights). Click to pick one; "
							"right-click to go back to the plan's.");
	m_roomLight->setContextMenuPolicy(Qt::CustomContextMenu);
	form->addRow("Light colour", m_roomLight);
	connect(m_roomLight, &QPushButton::clicked, this, [this]() {
		const int row = m_rooms->currentRow();
		if(row < 0 || row >= m_plan.rooms.size())
			return;
		const QColor now = m_plan.rooms.at(row).lightColour.isValid() ? m_plan.rooms.at(row).lightColour : m_plan.lightColour;
		const QColor c = QColorDialog::getColor(now, this, "This room's light colour");
		if(!c.isValid())
			return;
		OnAboutToChange();
		m_plan.rooms[row].lightColour = c;
		ShowRoomLight(row);
		OnPlanChanged(false);
	});
	connect(m_roomLight, &QPushButton::customContextMenuRequested, this, [this]() {
		const int row = m_rooms->currentRow();
		if(row < 0 || row >= m_plan.rooms.size() || !m_plan.rooms.at(row).lightColour.isValid())
			return;
		OnAboutToChange();
		m_plan.rooms[row].lightColour = QColor();
		ShowRoomLight(row);
		OnPlanChanged(false);
	});
	m_roomLabel = new QLineEdit;
	m_roomLabel->setToolTip("The name of the room picked in the list, as the blueprint has it. Every room needs "
							"its own.");
	form->addRow("Name", m_roomLabel);
	layout->addWidget(selected);
	// What the door, floor door and stairs tools place: not the room's own
	// (the user took them for the room's, 2026-11-30).
	QGroupBox* placing = new QGroupBox("Doors and stairs placed from now on (all rooms)");
	form = new QFormLayout(placing);
	m_doorTex = textureBox("The texture for doors you place from now on. With the door tool, a right click on a door "
			"gives it and the rest of its row this texture, and the way down below.");
	form->addRow("Door texture", m_doorTex);
	connect(m_doorTex, QOverload<int>::of(&QComboBox::activated), this, [this]() {
		m_view->SetDoorTexture(m_doorTex->currentData().toInt());
	});
	const QString doorExitTip = "For hull doors you place from now on. With the door tool, a right click on a door gives "
			"it and the rest of its row these settings, and its texture. A door with a way of its own shows a letter in the "
			"plan: L ladder, R ramp, D docking, A ramp or ladder, S same as the ship.";
	m_doorExit = new QComboBox;
	m_doorExit->addItem("Same as the ship", "");
	m_doorExit->addItem("A ramp or a ladder down", "auto");
	m_doorExit->addItem("A ladder down", "ladder");
	m_doorExit->addItem("A ramp down", "ramp");
	m_doorExit->addItem("None (docking door)", "none");
	m_doorExit->setToolTip(doorExitTip);
	form->addRow("Door's way down", m_doorExit);
	m_doorRampRun = new QDoubleSpinBox;
	m_doorRampRun->setRange(1.0, 8.0);
	m_doorRampRun->setSingleStep(.5);
	m_doorRampRun->setDecimals(1);
	m_doorRampRun->setValue(SHIPGEN_RAMP_RUN_PER_RISE);
	m_doorRampRun->setToolTip(doorExitTip + " Feet of ramp for each foot it falls: more is longer and gentler.");
	form->addRow("Ramp length per height", m_doorRampRun);
	auto doorExitChanged = [this]() {
		const double run = m_doorRampRun->value();
		m_view->SetDoorExit(m_doorExit->currentData().toString(),
				qFuzzyCompare(run, SHIPGEN_RAMP_RUN_PER_RISE) ? 0.0 : run);
	};
	connect(m_doorExit, QOverload<int>::of(&QComboBox::activated), this, doorExitChanged);
	connect(m_doorRampRun, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, doorExitChanged);
	m_doorOpen = new QComboBox;
	m_doorOpen->addItem("Closed", false);
	m_doorOpen->addItem("Open", true);
	m_doorOpen->setToolTip("How doors you place from now on (in walls, floors and ceilings) are when the blueprint is "
			"built. With the door tool or a floor or ceiling door tool, a right click on a door gives it and the rest of "
			"its row this. A door that starts open shows an O in the plan.");
	form->addRow("Doors start", m_doorOpen);
	connect(m_doorOpen, QOverload<int>::of(&QComboBox::activated), this, [this]() {
		m_view->SetDoorOpen(m_doorOpen->currentData().toBool());
	});
	{
		// Doors in floors and ceilings (#22, #23): how they are climbed.
		const QString tip = "For the floor and ceiling door tools: how the doors placed from now on are climbed; a "
				"right click on one gives it and the rest of its row this. A ladder or ramp goes where the drop is: "
				"between two rooms from the lower floor up; through a ceiling out of the hull, from the room's floor "
				"up onto the roof; through a floor out of the hull, from the ground up into the room. A ramp is only "
				"for doors out through the hull (between rooms, use the Stairs tool).";
		QWidget* row = new QWidget;
		QHBoxLayout* h = new QHBoxLayout(row);
		h->setContentsMargins(0, 0, 0, 0);
		QComboBox* way = new QComboBox;
		way->addItem("Nothing", QString());
		way->addItem("Ladder", QString("ladder"));
		way->addItem("Ramp", QString("ramp"));
		way->setToolTip(tip);
		QComboBox* at = new QComboBox;
		at->addItem("Ladder: where there is floor", -1);
		const char* spots[8] = { "starboard (S)", "starboard-fore (SE)", "fore (E)", "port-fore (NE)", "port (N)",
				"port-aft (NW)", "aft (W)", "starboard-aft (SW)" };
		for(int i = 0; i < 8; ++i)
			at->addItem(QString("Ladder at the %1").arg(spots[i]), i);
		at->setToolTip(tip + "\n\nWhere in the opening the ladder stands: the middle of an edge, or a corner (against "
				"the port or starboard edge there). The climber faces out over that edge and steps off onto what is "
				"beyond it at the top.");
		QComboBox* side = new QComboBox;
		side->addItem("Ramp: where there is floor", -1);
		side->addItem("Ramp meets the deck fore", int(TRI_E));
		side->addItem("Ramp meets the deck aft", int(TRI_W));
		side->addItem("Ramp meets the deck port", int(TRI_N));
		side->addItem("Ramp meets the deck starboard", int(TRI_S));
		side->setToolTip(tip + "\n\nThe edge of the opening where the ramp meets the deck (the roof, or the room's "
				"floor); it runs away from there across the opening and on, down into the room or to the ground. "
				"Someone on it needs headroom, so the opening has to be long enough that way (the build says how long).");
		h->addWidget(way);
		h->addWidget(at);
		h->addWidget(side);
		form->addRow("Floor/ceiling doors", row);
		auto changed = [this, way, at, side]() {
			at->setEnabled(way->currentData().toString() == "ladder");
			side->setEnabled(way->currentData().toString() == "ramp");
			m_view->SetHatchWay(way->currentData().toString(), at->currentData().toInt(), side->currentData().toInt());
		};
		connect(way, QOverload<int>::of(&QComboBox::activated), this, changed);
		connect(at, QOverload<int>::of(&QComboBox::activated), this, changed);
		connect(side, QOverload<int>::of(&QComboBox::activated), this, changed);
		at->setEnabled(false);
		side->setEnabled(false);
	}
	{
		const QString tip = "For the Stairs tool: what the stairs placed from now on are like. A right click on stairs "
				"or a ramp gives it this, where it still fits. A flight climbs from the cell clicked towards the "
				"side clicked; more cells wide go to the left of the way up.\n\nOutdoors (experimental): a flight "
				"that starts outside the hull climbs from the ground, a roof or a walkway (or a room's hull door) up "
				"to a roof or walkway a deck up, or to a room's hull door there, which then gets no ramp or ladder "
				"of its own.";
		QWidget* row = new QWidget;
		QHBoxLayout* h = new QHBoxLayout(row);
		h->setContentsMargins(0, 0, 0, 0);
		m_stairKind = new QComboBox;
		m_stairKind->addItem("Stairs", QString());
		m_stairKind->addItem("Ramp", QString("ramp"));
		m_stairKind->setToolTip(tip);
		m_stairWidth = new QSpinBox;
		m_stairWidth->setRange(1, 3);
		m_stairWidth->setSuffix(" wide");
		m_stairWidth->setToolTip(tip + " Cells across.");
		m_stairSlope = new QComboBox;
		m_stairSlope->addItem("Steep", QString("steep"));
		m_stairSlope->addItem("Normal", QString());
		m_stairSlope->addItem("Gentle", QString("gentle"));
		m_stairSlope->setCurrentIndex(1);
		m_stairSlope->setToolTip(tip + " Steeper is shorter.");
		h->addWidget(m_stairKind);
		h->addWidget(m_stairWidth);
		h->addWidget(m_stairSlope);
		form->addRow("Stairs", row);
		m_stairInfo = new QLabel;
		m_stairInfo->setWordWrap(true);		// Unwrapped it made the Rooms panel wider than its box.
		m_stairInfo->setToolTip(tip);
		form->addRow("", m_stairInfo);
		connect(m_stairKind, QOverload<int>::of(&QComboBox::activated), this, [this]() { UpdateStairStyle(); });
		connect(m_stairSlope, QOverload<int>::of(&QComboBox::activated), this, [this]() { UpdateStairStyle(); });
		connect(m_stairWidth, QOverload<int>::of(&QSpinBox::valueChanged), this, [this]() { UpdateStairStyle(); });
	}
	layout->addWidget(placing);
	QGroupBox* windowBox = new QGroupBox("Windows (all rooms)");
	QFormLayout* windowForm = new QFormLayout(windowBox);
	m_windowSill = new QDoubleSpinBox;
	m_windowSill->setToolTip("How high above the floor the windows start. Lower suits short characters.");
	windowForm->addRow("Window sill", m_windowSill);
	m_windowTop = new QDoubleSpinBox;
	m_windowTop->setToolTip("How high above the floor the windows end (less in a low room).");
	windowForm->addRow("Window top", m_windowTop);
	m_joinWindows = new QCheckBox("Join windows side by side");
	m_joinWindows->setToolTip("Windows next to each other on one straight wall of a room become one long window.");
	windowForm->addRow(m_joinWindows);
	m_flatWindows = new QCheckBox("One flat pane across a zigzag wall");
	m_flatWindows->setToolTip("Joined windows along a wall that zigzags over the triangles become one flat pane on a "
			"straight line. Off, each tooth is cut by itself, with its own frame, and the panes follow the hull.");
	windowForm->addRow(m_flatWindows);
	m_hullWindows = new QCheckBox("Windows follow the hull's own triangles (unless set per window)");
	m_hullWindows->setToolTip("For a hull from a 3D model: the hull's own triangles inside a window's outline become "
			"the glass, so the window follows the model's shape and edges and blends in, with no frame on the outside. "
			"Where too few whole triangles fit, the window is cut as usual.");
	windowForm->addRow(m_hullWindows);
	connect(m_hullWindows, &QCheckBox::toggled, this, &DesignerWindow::OnSettingsChanged);
	m_hullWindowGlass = new QComboBox;
	m_hullWindowGlass->addItem("Flat pane, upright (hull pressed flat round it)", "pane");
	m_hullWindowGlass->addItem("Flat pane on the hull's slope", "slope");
	m_hullWindowGlass->addItem("The hull's own faces as they are", "faces");
	m_hullWindowGlass->setToolTip("How a window that follows the hull gets its glass.\n"
			"Flat pane, upright: the hull in front of the window is pressed flat onto one upright plane, set in to the "
			"nearest point of the hull, and the glass is one clean pane; the hull round it bends in to meet it. Full "
			"view out, nothing of the hull in the middle of the window.\n"
			"Flat pane on the hull's slope: the same, on a plane that leans with the hull there (at most 50 degrees).\n"
			"The hull's own faces: the faces inside the outline become the glass as they are. Keeps the hull's shape "
			"exactly, but a model's thinned hull has big odd faces, which can stand in the view.");
	windowForm->addRow("Hull window glass", m_hullWindowGlass);
	connect(m_hullWindowGlass, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &DesignerWindow::OnSettingsChanged);
	// What each choice does, under it; it follows the choice.
	m_hullWindowInfo = new QLabel;
	m_hullWindowInfo->setWordWrap(true);
	m_hullWindowInfo->setMaximumWidth(350);		// The panel is wider than its box at the usual window size.
	m_hullWindowInfo->setTextFormat(Qt::RichText);
	windowForm->addRow(m_hullWindowInfo);
	m_windowLining = new QCheckBox("Line the hull seen from inside through windows");
	m_windowLining->setToolTip("The game does not draw the hull from inside, so the sky shows through it where it is "
			"seen through a window. On, each such face gets an inward copy (a mesh part, Window Lining). Off saves "
			"those faces.");
	windowForm->addRow(m_windowLining);
	connect(m_windowLining, &QCheckBox::toggled, this, &DesignerWindow::OnSettingsChanged);
	m_shieldColour = new QPushButton;
	m_shieldColour->setToolTip("The colour of shields (the openings and doors placed with the shield tools) and of the "
			"faint panes of screen windows. They glow in it.");
	connect(m_shieldColour, &QPushButton::clicked, this, [this]() {
		const QColor c = QColorDialog::getColor(m_shieldColourNow, this, "The shields' colour");
		if(!c.isValid())
			return;
		m_shieldColourNow = c;
		m_shieldColour->setText(c.name());
		m_shieldColour->setStyleSheet(QString("background-color: %1; color: %2").arg(c.name(), c.lightness() > 128 ? "black" : "white"));
		OnSettingsChanged();
	});
	m_shieldOpacity = new QDoubleSpinBox;
	m_shieldOpacity->setRange(2, 100);
	m_shieldOpacity->setDecimals(0);
	m_shieldOpacity->setSuffix(" %");
	m_shieldOpacity->setToolTip("How solid a shield looks: low is nearly clear. Screen windows' panes are fainter "
			"still (two fifths of this).");
	connect(m_shieldOpacity, &QDoubleSpinBox::editingFinished, this, &DesignerWindow::OnSettingsChanged);
	{
		QHBoxLayout* shieldRow = new QHBoxLayout;
		shieldRow->addWidget(m_shieldColour);
		shieldRow->addWidget(m_shieldOpacity);
		shieldRow->addStretch(1);
		windowForm->addRow("Shields", shieldRow);
	}
	m_hullDoorExit = new QComboBox;
	m_hullDoorExit->addItem("A ramp or a ladder down", "auto");
	m_hullDoorExit->addItem("A ladder down", "ladder");
	m_hullDoorExit->addItem("None (docking door)", "none");
	m_hullDoorExit->setToolTip("How people get from the hull doors down to the ground: a ramp where the door is "
							   "low enough and a ladder otherwise, always a ladder, or no way down at all, for a "
							   "ship that stays in space (no ladder, and nothing cleared below the door). A door can have "
							   "its own way down: see *Door's way down* above.");
	windowForm->addRow("Hull doors (ship)", m_hullDoorExit);
	layout->addWidget(windowBox);
	QGroupBox* shipTexBox = new QGroupBox("Textures (whole ship)");
	QFormLayout* shipTexForm = new QFormLayout(shipTexBox);
	const QString shipTexTip = "A texture from the game's library for every room or door that does not have one of "
			"its own (the room's own choice comes first).";
	m_shipWallTex = textureBox(shipTexTip, "Usual");
	m_shipFloorTex = textureBox(shipTexTip, "Usual");
	m_shipCeilingTex = textureBox(shipTexTip, "Usual");
	m_shipDoorTex = textureBox(shipTexTip + " Pictures: each door shows a metal door of its kind, drawn for "
			"the designer (a door through the hull unlike one between rooms, one cell wide unlike wider, a round or "
			"long hatch in floors and ceilings), all in one texture slot. Plain: the old tinted metal.",
			"Pictures (door of its kind)");
	m_shipDoorTex->insertItem(1, "Plain (tinted metal)", -2);
	m_shipInteriorStyle = new QComboBox;
	m_shipInteriorStyle->addItem("None (the usual look)", QString());
	for(const InteriorStyle& s : InteriorStyles())
	{
		m_shipInteriorStyle->addItem(s.label, s.key);
		m_shipInteriorStyle->setItemData(m_shipInteriorStyle->count() - 1, s.help, Qt::ToolTipRole);
	}
	m_shipInteriorStyle->setToolTip("A look for every room: walls, floors and ceilings in drawn textures, door "
			"pictures in its colours, and the ceiling lights' colour (unless you pick one). Each style takes three "
			"texture slots. A texture from the game's library picked below, or for a room, comes first; a room can "
			"have a style of its own on the Rooms page.");
	connect(m_shipInteriorStyle, QOverload<int>::of(&QComboBox::activated), this, [this](int) { OnSettingsChanged(); });
	shipTexForm->addRow("Interior style", m_shipInteriorStyle);
	m_shipShapes = new QCheckBox("Room shapes of the style");
	m_shipShapes->setToolTip("Bevelled or rounded corners, pipes, handles, trim and light strips of the interior "
			"style, as parts of their own. They cost faces (the build report counts them); a room can switch them "
			"on or off for itself on the Rooms page.");
	connect(m_shipShapes, &QCheckBox::toggled, this, &DesignerWindow::OnSettingsChanged);
	shipTexForm->addRow("", m_shipShapes);
	shipTexForm->addRow("Walls", m_shipWallTex);
	shipTexForm->addRow("Floors", m_shipFloorTex);
	shipTexForm->addRow("Ceilings", m_shipCeilingTex);
	shipTexForm->addRow("Doors", m_shipDoorTex);
	for(QComboBox* box : { m_shipWallTex, m_shipFloorTex, m_shipCeilingTex, m_shipDoorTex })
		connect(box, QOverload<int>::of(&QComboBox::activated), this, [this](int) { OnSettingsChanged(); });
	{
		// The user's own defaults: what new and generated plans start with.
		QWidget* row = new QWidget;
		QHBoxLayout* lay = new QHBoxLayout(row);
		lay->setContentsMargins(0, 0, 0, 0);
		QPushButton* save = new QPushButton("Save as my defaults");
		save->setToolTip("New ships, fighters and buildings, plans made from a model and generated plans start with "
				"these four textures from now on (plans you open keep their own).");
		QPushButton* clear = new QPushButton("Clear my defaults");
		clear->setToolTip("New plans start with the usual look again.");
		lay->addWidget(save);
		lay->addWidget(clear);
		lay->addStretch();
		shipTexForm->addRow(row);
		connect(save, &QPushButton::clicked, this, [this]() {
			QSettings settings;
			settings.setValue("designer/defaultWallTex", m_shipWallTex->currentData().toInt());
			settings.setValue("designer/defaultFloorTex", m_shipFloorTex->currentData().toInt());
			settings.setValue("designer/defaultCeilingTex", m_shipCeilingTex->currentData().toInt());
			settings.setValue("designer/defaultDoorTex", m_shipDoorTex->currentData().toInt());
			statusBar()->showMessage("New and generated plans start with these textures from now on.", 5000);
		});
		connect(clear, &QPushButton::clicked, this, [this]() {
			QSettings settings;
			for(const char* key : { "designer/defaultWallTex", "designer/defaultFloorTex", "designer/defaultCeilingTex",
					"designer/defaultDoorTex" })
				settings.remove(key);
			statusBar()->showMessage("New plans start with the usual look again.", 5000);
		});
	}
	layout->addWidget(shipTexBox);
	layout->addStretch(1);

	connect(m_roomTool, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) { ApplyDrawMode(); });
	connect(m_rooms, &QListWidget::currentRowChanged, this, &DesignerWindow::OnRoomSelected);
	connect(m_roomType, QOverload<int>::of(&QComboBox::activated), this, &DesignerWindow::OnRoomEdited);
	connect(m_roomLabel, &QLineEdit::editingFinished, this, &DesignerWindow::OnRoomEdited);
	connect(m_windowSill, &QDoubleSpinBox::editingFinished, this, &DesignerWindow::OnSettingsChanged);
	connect(m_windowTop, &QDoubleSpinBox::editingFinished, this, &DesignerWindow::OnSettingsChanged);
	connect(m_joinWindows, &QCheckBox::toggled, this, &DesignerWindow::OnSettingsChanged);
	connect(m_flatWindows, &QCheckBox::toggled, this, &DesignerWindow::OnSettingsChanged);
	connect(m_hullDoorExit, QOverload<int>::of(&QComboBox::activated), this, [this](int) { OnSettingsChanged(); });
	connect(add, &QPushButton::clicked, this, &DesignerWindow::OnAddRoom);
	connect(remove, &QPushButton::clicked, this, &DesignerWindow::OnRemoveRoom);
	return page;
}

QWidget* DesignerWindow::MakeCrewPage()
{
	QWidget* page = new QWidget;
	QVBoxLayout* layout = new QVBoxLayout(page);
	layout->addWidget(Help("<b>All of this is optional.</b> Left alone, the build puts in the stations, berths, "
						   "transporter pads and walk paths the kind of ship needs (Ship page) by itself. Here you can "
						   "place any of them by hand instead: what you place is kept where you put it, and the build "
						   "adds only what is still missing, unless you switch that kind off below. Pick a tool, then "
						   "click on a room's floor; the outline shows green where it fits in one room. R turns it (Shift+R "
						   "the other way), a click on one takes it away. Ladders and stairs always get their paths."));
	m_crewTool = new QComboBox;
	m_crewTool->addItem("Place stations", "stations");
	m_crewTool->addItem("Place berths", "berths");
	m_crewTool->addItem("Place transporter pads", "pads");
	m_crewTool->addItem("Place hologram tables and pads", "holograms");
	m_crewTool->addItem("Draw walk paths", "paths");
	m_crewTool->setItemData(0, "A station (console) with its seat, facing the way of the arrow.", Qt::ToolTipRole);
	m_crewTool->setItemData(1, "A bed for one of the crew, officers, captain, passengers or troops.", Qt::ToolTipRole);
	m_crewTool->setItemData(2, "A 3 ft pad for the transporter station of the same room. A room with pads placed by hand "
							   "gets no others.", Qt::ToolTipRole);
	m_crewTool->setItemData(3, "A star map, sensor or damage control hologram, on a table, on the floor or floating, as big as you like, "
							   "in any room. It takes the place of the automatic ones of its kind on the bridge.", Qt::ToolTipRole);
	m_crewTool->setItemData(4, "Drag from one triangle of a room to another of the same room: people walk straight "
							   "between their middles, on the floor. The automatic paths run through triangle middles "
							   "too, so the two meet.", Qt::ToolTipRole);
	m_crewTool->setToolTip("What the mouse puts on the plan. Hover over a choice in the list for how it works.");
	layout->addWidget(m_crewTool);

	m_stationRow = new QWidget;
	{
		QFormLayout* form = new QFormLayout(m_stationRow);
		form->setContentsMargins(0, 0, 0, 0);
		m_stationType = new QComboBox;
		const QList<QPair<QString, QString> > types = {
			{ "helm", "Helm" }, { "navigator", "Navigator" }, { "command", "Command (captain)" },
			{ "engineer", "Engineer" }, { "firecontrol", "Fire control" }, { "sensor", "Sensors" },
			{ "shield", "Shields" }, { "medic", "Medic" }, { "transporter", "Transporter" },
			{ "powerrelay", "Power relay" }, { "gunner", "Gunner (a working turret's)" } };
		for(const QPair<QString, QString>& t : types)
			m_stationType->addItem(t.second, t.first);
		m_stationType->setToolTip("Which station. One placed by hand counts towards those the ship needs: the build "
								  "puts in only the rest.");
		form->addRow("Station", m_stationType);
		m_stationSeat = new QComboBox;
		m_stationSeat->addItem("As the bridge style (Build page)", "");
		m_stationSeat->addItem("Swivel chair", "chair");
		m_stationSeat->addItem("Integrated desk", "desk");
		m_stationSeat->setToolTip("How this station looks: the game's swivel chair with its console, or an integrated "
								  "desk with built-in screens.");
		form->addRow("Seat", m_stationSeat);
		m_stationModule = new QComboBox;
		m_stationModule->addItem("The ship's (Ship page)", 0);
		for(const QPair<int, QString>& choice : FireControlModules())
			m_stationModule->addItem(choice.second, choice.first);
		m_stationModule->setToolTip("Fire control only: the weapon bay this station runs.");
		form->addRow("Weapon bay", m_stationModule);
		m_stationDrive = new QComboBox;
		m_stationDrive->addItem("The ship's (Ship page)", 0);
		for(const auto& choice : FtlDriveChoices())
			if(FtlDriveModule(choice.first) != CID_Invalid)
				m_stationDrive->addItem(choice.second, int(FtlDriveModule(choice.first)));
		m_stationDrive->setToolTip("Engineer only: the FTL drive this station runs. The ship's is the Ship page's "
								   "FTL drive. A drive picked here is fitted even when the Ship page says none, as "
								   "long as the hull is big enough for one.");
		form->addRow("FTL drive", m_stationDrive);
	}
	layout->addWidget(m_stationRow);
	m_berthRow = new QWidget;
	{
		QFormLayout* form = new QFormLayout(m_berthRow);
		form->setContentsMargins(0, 0, 0, 0);
		m_berthKind = new QComboBox;
		m_berthKind->addItem("Crew", "crew");
		m_berthKind->addItem("Officer", "officer");
		m_berthKind->addItem("Captain", "capt");
		m_berthKind->addItem("Passenger", "passenger");
		m_berthKind->addItem("Troops", "troop");
		m_berthKind->setToolTip("Who sleeps in it. Berths placed by hand count towards those the ship needs.");
		form->addRow("Berth for", m_berthKind);
	}
	m_berthRow->setVisible(false);
	layout->addWidget(m_berthRow);
	m_holoRow = new QWidget;
	{
		QFormLayout* form = new QFormLayout(m_holoRow);
		form->setContentsMargins(0, 0, 0, 0);
		m_holoKind = new QComboBox;
		m_holoKind->addItem("Star map", "nav");
		m_holoKind->addItem("Sensors", "sensors");
		m_holoKind->addItem("Damage control", "damage");
		m_holoKind->setToolTip("What the hologram shows, live with the Linux hook in the game's client: the stars around, what "
							   "the sensors see, or the ship itself with its damage in red.");
		form->addRow("Shows", m_holoKind);
		m_holoPlace = new QComboBox;
		m_holoPlace->addItem("On a table", "table");
		m_holoPlace->addItem("On the floor", "floor");
		m_holoPlace->addItem("Floating over its pad", "floating");
		m_holoPlace->setToolTip("A table is about 2.8 ft high, so its hologram has less room under the ceiling.");
		form->addRow("Stands", m_holoPlace);
		m_holoSize = new QDoubleSpinBox;
		m_holoSize->setDecimals(1);		// (Its range and unit: RefreshCrew.)
		m_holoSize->setToolTip("How wide the table or pad is. The hologram is a ball of the same width, so the ceiling of the "
							   "deck limits it. To change one already placed, take it away with a click and place it anew.");
		form->addRow("Size", m_holoSize);
		m_holoHeight = new QDoubleSpinBox;
		m_holoHeight->setObjectName("holoHeight");
		m_holoHeight->setDecimals(1);
		m_holoHeight->setSpecialValueText("Halfway up");
		m_holoHeight->setToolTip("Floating holograms: how high the hologram's middle is over its pad. Under a room of the type \"Open to Deck "
								 "Below\" it can go up into the decks above: put the pad on the lowest deck, where the floor is. The build keeps "
								 "it under the ceiling.");
		form->addRow("Height", m_holoHeight);
	}
	m_holoRow->setVisible(false);
	layout->addWidget(m_holoRow);

	QGroupBox* autoBox = new QGroupBox("Put in the rest automatically");
	QVBoxLayout* autoLayout = new QVBoxLayout(autoBox);
	m_autoStations = new QCheckBox("Stations");
	m_autoStations->setToolTip("The stations the kind of ship needs that are not placed by hand, wherever the build "
							   "finds room. Off: only the stations placed by hand.");
	m_autoBerths = new QCheckBox("Berths");
	m_autoBerths->setToolTip("Berths for the rest of the crew and passengers. Off: only the berths placed by hand.");
	m_autoPads = new QCheckBox("Transporter pads");
	m_autoPads->setToolTip("Pads for a transporter room with none placed by hand. Off: only the pads placed by hand.");
	m_autoPaths = new QCheckBox("Walk paths through doors, ladders and stairs");
	m_autoPaths->setToolTip("Off: only the paths drawn by hand (and those up ladders and stairs). Without paths "
							"people in the game cannot find their way round the ship.");
	for(QCheckBox* box : { m_autoStations, m_autoBerths, m_autoPads, m_autoPaths })
	{
		autoLayout->addWidget(box);
		connect(box, &QCheckBox::toggled, this, [this](bool) {
			if(m_updating)
				return;
			OnAboutToChange();
			m_plan.autoStations = m_autoStations->isChecked();
			m_plan.autoBerths = m_autoBerths->isChecked();
			m_plan.autoPads = m_autoPads->isChecked();
			m_plan.autoPaths = m_autoPaths->isChecked();
			OnPlanChanged(false);
		});
	}
	layout->addWidget(autoBox);
	QGroupBox* modules = new QGroupBox("FTL drives and weapon bays");
	modules->setToolTip("What each engineer and fire control station placed by hand runs. Its size is on the Build page, "
						"under the system volumes.");
	m_stationModuleLayout = new QGridLayout(modules);
	m_stationModuleHelp = new QLabel;
	m_stationModuleHelp->setWordWrap(true);
	m_stationModuleLayout->addWidget(m_stationModuleHelp, 0, 0, 1, 2);
	m_stationModuleLayout->setColumnStretch(1, 1);
	layout->addWidget(modules);
	m_crewCounts = new QLabel;
	m_crewCounts->setWordWrap(true);
	layout->addWidget(m_crewCounts);
	m_crewBerthBanner = new QLabel;
	m_crewBerthBanner->setWordWrap(true);
	m_crewBerthBanner->setStyleSheet("QLabel { background: #fff1c2; color: #5a3d00; border: 1px solid #d9a400; "
			"border-radius: 4px; padding: 6px; }");
	m_crewBerthBanner->setVisible(false);
	layout->addWidget(m_crewBerthBanner);
	layout->addStretch(1);

	connect(m_crewTool, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) { ApplyDrawMode(); });
	for(QComboBox* box : { m_stationType, m_stationSeat, m_stationModule, m_stationDrive, m_berthKind })
		connect(box, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) { ApplyCrewChoice(); });
	for(QComboBox* box : { m_holoKind, m_holoPlace })
		connect(box, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) { ApplyCrewChoice(); });
	connect(m_holoSize, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, [this](double v) {
		if(m_updating)
			return;
		m_holoFeet = v / Shown(1);
		ApplyCrewChoice();
	});
	connect(m_holoHeight, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, [this](double v) {
		if(m_updating)
			return;
		m_holoHeightFeet = v / Shown(1);
		ApplyCrewChoice();
	});
	ApplyCrewChoice();
	return page;
}

void DesignerWindow::ApplyCrewChoice()
{
	const QString type = m_stationType->currentData().toString();
	m_stationModule->setEnabled(type == "firecontrol");
	m_stationDrive->setEnabled(type == "engineer");
	m_view->SetStationChoice(type, m_stationSeat->currentData().toString(),
			type == "engineer" ? m_stationDrive->currentData().toInt() : m_stationModule->currentData().toInt());
	m_view->SetBerthKind(m_berthKind->currentData().toString());
	m_view->SetHoloChoice(m_holoKind->currentData().toString(), m_holoPlace->currentData().toString(), m_holoFeet, m_holoHeightFeet);
	m_holoHeight->setEnabled(m_holoPlace->currentData().toString() == "floating");
}

void DesignerWindow::RefreshCrew()
{
	RefreshDisplays();		// (The units may have changed.)
	if(!m_crewCounts)
		return;
	const bool was = m_updating;
	m_updating = true;
	m_autoStations->setChecked(m_plan.autoStations);
	m_autoBerths->setChecked(m_plan.autoBerths);
	m_autoPads->setChecked(m_plan.autoPads);
	m_autoPaths->setChecked(m_plan.autoPaths);
	m_holoSize->setSuffix(m_metric ? " m" : " ft");
	m_holoSize->setSingleStep(m_metric ? .1 : .5);
	m_holoSize->setRange(Shown(TriPlan::kHoloLeastFeet), Shown(30));
	m_holoSize->setValue(Shown(m_holoFeet));
	m_holoHeight->setSuffix(m_metric ? " m" : " ft");
	m_holoHeight->setSingleStep(m_metric ? .1 : .5);
	m_holoHeight->setRange(0, Shown(95));
	m_holoHeight->setValue(Shown(m_holoHeightFeet));
	m_updating = was;
	m_crewCounts->setText(QString("Placed by hand: %1 stations, %2 berths, %3 transporter pads, %4 hologram tables and pads, %5 walk paths.")
			.arg(m_plan.stations.size()).arg(m_plan.berths.size()).arg(m_plan.pads.size()).arg(m_plan.holos.size()).arg(m_plan.paths.size()));
	RefreshStationModules();
	RefreshBerthBanners();
}

// A row for each FTL drive and weapon bay of a station placed by hand, with
// its type to change, made again when the stations change.
void DesignerWindow::RefreshStationModules()
{
	QStringList labels;
	QList<int> indices;
	int engineer = 0;
	for(int i = 0; i < m_plan.stations.size(); ++i)
	{
		const PlanStation& st = m_plan.stations.at(i);
		if(st.type == "firecontrol")
			labels << QString("Weapon bay %1 (deck %2)").arg(st.bay).arg(st.deck + 1);
		else if(st.type == "engineer" && !m_plan.IsBuilding())
			labels << QString("FTL drive %1 (deck %2)").arg(++engineer).arg(st.deck + 1);
		else
			continue;
		indices << i;
	}
	// The turrets, as -1, -2, ... for the pieces 0, 1, ...
	int turret = 0;
	if(!m_plan.IsBuilding())
		for(int i = 0; i < m_plan.pieces.size(); ++i)
			if(m_plan.pieces.at(i).kind == "turret")
			{
				labels << QString("Turret %1 (deck %2)").arg(++turret).arg(m_plan.pieces.at(i).deck + 1);
				indices << -1 - i;
			}
	QString rows = labels.join('|') + "#";
	for(int i : indices)
		rows += QString::number(i) + ",";
	if(rows != m_stationModuleRows)
	{
		m_stationModuleRows = rows;
		qDeleteAll(m_stationModuleWidgets);
		m_stationModuleWidgets.clear();
		m_stationModuleBoxes.clear();
		m_stationModuleIndex = indices;
		for(int r = 0; r < indices.size(); ++r)
		{
			QLabel* label = new QLabel(labels.at(r));
			QComboBox* box = new QComboBox;
			box->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);	// Not wider than the page.
			box->setMinimumContentsLength(12);
			if(indices.at(r) < 0)
			{
				box->addItem("Shape only", QString());
				box->addItem("Energy weapon", QString("energy"));
				box->addItem("Ballistic weapon", QString("ballistic"));
				box->addItem("Launcher", QString("launcher"));
				box->setToolTip("Experimental: with a weapon it is the game's own turret, turned and fired by a gunner inside. A Gunner "
								"station is put in for it, and the build adds a troop berth.");
			}
			else
				box->addItem(m_plan.IsBuilding() ? "The building's" : "The ship's (Ship page)", 0);
			if(indices.at(r) < 0)
				;
			else if(m_plan.stations.at(indices.at(r)).type == "firecontrol")
				for(const QPair<int, QString>& choice : FireControlModules())
					box->addItem(choice.second, choice.first);
			else
				for(const auto& choice : FtlDriveChoices())
					if(FtlDriveModule(choice.first) != CID_Invalid)
						box->addItem(choice.second, int(FtlDriveModule(choice.first)));
			m_stationModuleLayout->addWidget(label, r + 1, 0);
			m_stationModuleLayout->addWidget(box, r + 1, 1);
			m_stationModuleWidgets << label << box;
			m_stationModuleBoxes << box;
			connect(box, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this, r, box](int) {
				const int i = m_stationModuleIndex.value(r, -1);
				const int module = box->currentData().toInt();
				const int piece = -1 - i;
				if(!m_updating && r < m_stationModuleIndex.size() && i < 0 && piece < m_plan.pieces.size())
				{
					const QString weapon = box->currentData().toString();
					if(m_plan.pieces.at(piece).weapon == weapon)
						return;
					OnAboutToChange();
					SetTurretWeapon(m_plan, piece, weapon);
					OnPlanChanged(false);
					return;
				}
				if(m_updating || i < 0 || i >= m_plan.stations.size() || m_plan.stations.at(i).module == module)
					return;
				OnAboutToChange();
				m_plan.stations[i].module = module;
				OnPlanChanged(false);
			});
		}
	}
	const bool was = m_updating;
	m_updating = true;
	for(int r = 0; r < m_stationModuleBoxes.size(); ++r)
	{
		const int i = m_stationModuleIndex.at(r);
		m_stationModuleBoxes[r]->setCurrentIndex(qMax(0, m_stationModuleBoxes[r]->findData(i < 0
				? QVariant(m_plan.pieces.at(-1 - i).weapon) : QVariant(m_plan.stations.at(i).module))));
	}
	m_updating = was;
	m_stationModuleHelp->setText(indices.isEmpty()
			? "Those the build puts in follow the Ship page. To give one a type of its own, place its engineer or fire "
			  "control station by hand; it is listed here then."
			: "Each one placed by hand. Those the build puts in follow the Ship page.");
}

// Before a build: with the automatic berths off, only the berths placed by
// hand are built, so they are counted against the stations placed by hand
// (the game counts every console but the transporter as a crew station).
QStringList DesignerWindow::HandBerthCheck() const
{
	return HandBerthWarnings(m_plan);
}

void DesignerWindow::RefreshBerthBanners()
{
	QStringList lines = HandBerthCheck();
	if(!m_builtBerthWarnings.isEmpty())
	{
		if(!lines.isEmpty())
			lines << "";
		lines << "At the last build:";
		lines << m_builtBerthWarnings;
	}
	const QString text = lines.isEmpty() ? QString() :
			"<b>Berths may be short for the stations.</b> You can still build and save; the ship may not work "
			"as intended in the game.<br>" + lines.join("<br>").toHtmlEscaped().replace("&lt;br&gt;", "<br>");
	for(QLabel* banner : { m_berthBanner, m_crewBerthBanner })
		if(banner)
		{
			banner->setText(text);
			banner->setVisible(!lines.isEmpty());
		}
}

// Into the built blueprint at once, so that what is saved is what the stats
// show.
void DesignerWindow::ApplyVolumesToBlueprint()
{
	if(!m_designIsBlueprint)
		return;
	AuScDesign* sc = dynamic_cast<AuScDesign*>(m_design);
	if(!sc)
		return;
	QStringList warnings;
	ApplyHandVolumes(*sc, m_plan.handModules, warnings, HandPartVolumes());
	if(!warnings.isEmpty())
		m_status->setText(warnings.first());
}

QHash<quint16, quint32> DesignerWindow::HandPartVolumes() const
{
	QHash<quint16, quint32> out;
	const AuScDesign* sc = m_designIsBlueprint ? dynamic_cast<const AuScDesign*>(m_design) : 0;
	if(!sc)
		return out;
	for(auto it = m_report.stationParts.constBegin(); it != m_report.stationParts.constEnd(); ++it)
	{
		if(it.key() < 0 || it.key() >= m_plan.stations.size())
			continue;
		const PlanStation& st = m_plan.stations.at(it.key());
		const AuScPart* part = sc->Parts().value(it.value());
		if(!st.volume || !part)
			continue;
		// Only where the part is still that station's (the plan may have
		// changed since the build).
		const bool bay = st.type == "firecontrol" && part->ModuleSystem() == SYS_Weapon;
		const bool ftl = st.type == "engineer" && part->ModuleSystem() == SYS_FTLDrive && part->Module() != CID_Invalid;
		if(bay || ftl)
			out.insert(it.value(), st.volume);
	}
	return out;
}

// A row for each fire control station placed by hand (its weapon bay) and
// each engineer station placed by hand (its FTL drive), made again when the
// stations change.
void DesignerWindow::RefreshStationVolumes(const AuScDesign* sc)
{
	if(!m_stationVolumeMade)
		return;
	const bool ftl = !m_plan.station && m_plan.ftlDrive != "none";
	QList<int> indices;
	QStringList labels;
	int engineers = 0;
	auto drives = [&](const PlanStation& st) { return st.type == "engineer" && (ftl || st.module > 0); };
	for(int i = 0; i < m_plan.stations.size(); ++i)
		if(drives(m_plan.stations.at(i)))
			++engineers;
	int engineer = 0;
	for(int i = 0; i < m_plan.stations.size(); ++i)
	{
		const PlanStation& st = m_plan.stations.at(i);
		if(st.type == "firecontrol" && !m_plan.leaveOut.contains("firecontrol"))
			labels << QString("Weapon bay %1 (deck %2)").arg(st.bay).arg(st.deck + 1);
		else if(drives(st))
			labels << (engineers > 1 ? QString("FTL drive %1 (deck %2)").arg(++engineer).arg(st.deck + 1)
					: QString("FTL drive (deck %1)").arg(st.deck + 1));
		else
			continue;
		indices << i;
	}
	QString rows = labels.join('|') + "#";
	for(int i : indices)
		rows += QString::number(i) + ",";
	if(rows != m_stationVolumeRows)
	{
		m_stationVolumeRows = rows;
		qDeleteAll(m_stationVolumeWidgets);
		m_stationVolumeWidgets.clear();
		m_stationVolumeSpins.clear();
		m_stationVolumeNow.clear();
		m_stationVolumeIndex = indices;
		QGridLayout* grid = m_volumeLayout;
		for(int r = 0; r < indices.size() && r < 200; ++r)
		{
			QSpinBox* spin = new QSpinBox;
			spin->setRange(0, 10000000);
			spin->setSpecialValueText("as each");
			spin->setSuffix(QString::fromUtf8(" m\u00b3"));
			spin->setKeyboardTracking(false);
			spin->setGroupSeparatorShown(true);
			spin->setToolTip("Cubic meters for this station's module alone, or \"as each\" for the row above "
					"(or the build's share when that is auto too).");
			QLabel* now = new QLabel;
			QLabel* label = new QLabel(labels.at(r));
			grid->addWidget(label, m_stationVolumeRow + r, 0);
			grid->addWidget(spin, m_stationVolumeRow + r, 1);
			grid->addWidget(now, m_stationVolumeRow + r, 2);
			m_stationVolumeWidgets << label << spin << now;
			m_stationVolumeSpins << spin;
			m_stationVolumeNow << now;
			connect(spin, QOverload<int>::of(&QSpinBox::valueChanged), this, [this, r](int value) {
				if(m_updating || r >= m_stationVolumeIndex.size())
					return;
				const int i = m_stationVolumeIndex.at(r);
				if(i >= m_plan.stations.size() || m_plan.stations.at(i).volume == quint32(value))
					return;
				OnAboutToChange();
				m_plan.stations[i].volume = quint32(value);
				m_dirty = true;
				RefreshTitle();
				ApplyVolumesToBlueprint();
				RefreshStats();
			});
		}
	}
	for(int r = 0; r < m_stationVolumeSpins.size(); ++r)
	{
		const int i = m_stationVolumeIndex.at(r);
		m_stationVolumeSpins[r]->setValue(int(m_plan.stations.at(i).volume));
		QString text;
		const quint16 id = m_report.stationParts.value(i, 0);
		const AuScPart* part = sc && id ? sc->Parts().value(id) : 0;
		if(part && part->ModuleSystem() == SYS_Weapon)
			text = QString("now %L1").arg(sc->BayVolume(id));
		else if(part && part->ModuleSystem() == SYS_FTLDrive && part->Module() != CID_Invalid)
			text = QString("now %L1").arg(sc->FTLDriveVolume(id));
		m_stationVolumeNow[r]->setText(text);
		m_stationVolumeNow[r]->setToolTip("Cubic meters in the built blueprint.");
	}
}

// The longest side of the shaped hull, feet.
static double HullLongestFeet(const PlanHull& hull)
{
	if(hull.tris.isEmpty())
		return 0;
	AuPoint mn, mx;
	MeshExtents(hull.tris, mn, mx);
	return qMax(mx.x - mn.x, qMax(mx.y - mn.y, mx.z - mn.z));
}

// The hull volume against the game's limit on a ship (plain under 85%, amber
// to the limit, red over it); hidden for none, and for a building, which has
// a limit of its own.
static void ShowHullLimit(QLabel* label, quint32 volume, const PlanHull& hull, bool metric, bool building)
{
	if(!label)
		return;
	if(volume == 0 || building)
	{
		label->hide();
		return;
	}
	const HullLimitState state = HullLimitStateOf(volume);
	AuPoint mn, mx;
	if(!hull.tris.isEmpty())
		MeshExtents(hull.tris, mn, mx);
	const QString freeze = PreviewFreezeText(HullBoxM3(mn, mx), volume);
	label->setStyleSheet(state == HullLimitState::Over ? "QLabel { color: #b00020; }"
			: state == HullLimitState::Close || !freeze.isEmpty() ? "QLabel { color: #8a4b00; }" : QString());
	label->setText(HullLimitText(volume, HullLongestFeet(hull), metric, false) + (freeze.isEmpty() ? QString() : "\n" + freeze));
	label->show();
}

void DesignerWindow::RefreshVolumeBox()
{
	if(!m_volumeBox)
		return;
	const bool was = m_updating;
	m_updating = true;
	m_statsQ->setValue(m_plan.statsQuality);
	m_volumeBox->setVisible(!m_plan.IsBuilding());
	const AuScDesign* sc = m_designIsBlueprint ? dynamic_cast<const AuScDesign*>(m_design) : 0;
	const QList<HandModuleKey>& keys = HandModuleKeys();
	quint64 sum = 0;
	for(int i = 0; i < keys.size() && i < m_volumeSpins.size(); ++i)
	{
		m_volumeSpins[i]->setValue(int(m_plan.handModules.*keys.at(i).field));
		quint32 now = 0;
		if(sc)
		{
			const QString key = keys.at(i).key;
			now = key == "powerPlant" ? sc->PowerPlantVolume() : key == "maneuverDrive" ? sc->ManeuverDriveVolume()
				: key == "capacitor" ? sc->CapacitorVolume() : key == "fuel" ? sc->FuelVolume()
				: key == "lifeSupport" ? sc->LifeSupportVolume() : key == "sensors" ? sc->SensorVolume()
				: key == "shields" ? sc->ShieldVolume() : key == "armor" ? sc->ArmorVolume()
				: key == "hold" ? sc->HoldVolume() : sc->SkeletonVolume();
			// Each FTL drive or weapon bay: the smallest and biggest of them.
			if(key == "ftlDrive" || key == "weaponBay")
			{
				quint32 least = 0, most = 0;
				int count = 0;
				now = 0;
				for(AuScParts::const_iterator it = sc->Parts().constBegin(); it != sc->Parts().constEnd(); ++it)
				{
					const AuScPart* p = it.value();
					if(!p)
						continue;
					const bool ftl = p->ModuleSystem() == SYS_FTLDrive && p->Module() != CID_Invalid;
					if(key == "ftlDrive" ? !ftl : p->ModuleSystem() != SYS_Weapon)
						continue;
					const quint32 v = ftl ? sc->FTLDriveVolume(it.key()) : sc->BayVolume(it.key());
					least = count ? qMin(least, v) : v;
					most = qMax(most, v);
					now += v;
					++count;
				}
				sum += now;
				m_volumeNow[i]->setText(count == 0 ? QString("none built") : least == most
						? QString("now %L1%2").arg(most).arg(count > 1 ? QString(" (%1 of them)").arg(count) : QString())
						: QString("now %L1 to %L2 (%3 of them)").arg(least).arg(most).arg(count));
				m_volumeNow[i]->setToolTip("Cubic meters in the built blueprint.");
				continue;
			}
			sum += now;
		}
		m_volumeNow[i]->setText(sc ? QString("now %L1").arg(now) : QString());
		m_volumeNow[i]->setToolTip("Cubic meters in the built blueprint.");
	}
	RefreshStationVolumes(sc);
	QStringList lines;
	if(sc)
		lines << QString::fromUtf8("Built blueprint: hull %L1 m\u00b3; these systems %L2 m\u00b3.").arg(sc->HullVolume()).arg(sum);
	else
		lines << "Build the blueprint to see the volumes it has.";
	// The shaped hull's volume follows each change of the hull (counted with
	// the shaping, on its thread), and with it what the build gives the
	// systems that go by the hull volume alone.
	if(m_hullVolume)
	{
		quint64 byHand = 0;
		for(const HandModuleKey& k : keys)
			if(QString(k.key) != "ftlDrive" && QString(k.key) != "weaponBay")
				byHand += m_plan.handModules.*k.field;
		QString line = QString::fromUtf8("Hull as shaped now: %L1 m\u00b3%2. Left on auto, each FTL drive gets %L3 m\u00b3 "
				"and each weapon bay %L4 m\u00b3.").arg(m_hullVolume).arg(m_shapeStale ? " (before the latest changes)" : "")
				.arg(m_plan.handModules.ftlDrive ? m_plan.handModules.ftlDrive : AutoFtlDriveVolume(m_hullVolume))
				.arg(m_plan.handModules.weaponBay ? m_plan.handModules.weaponBay : AutoWeaponBayVolume(m_hullVolume));
		if(byHand)
			line += QString::fromUtf8(" Set by hand: %L1 m\u00b3 (%2% of the hull)%3.").arg(byHand)
					.arg(100.0 * byHand / m_hullVolume, 0, 'f', 1)
					.arg(byHand > m_hullVolume ? ", more than the hull holds" : "");
		lines << line;
	}
	m_volumeTotal->setText(lines.join("\n"));
	ShowHullLimit(m_volumeLimit, m_hullShaped ? m_hullVolume : 0, m_hull, m_metric, m_plan.IsBuilding());
	m_volumeTotal->setToolTip(QString("The shaped hull's volume is the game's own count (AuScParts::HullVolume) of the "
			"hull alone, counted again after each change in %1 s. The build cuts the doors and windows and puts the "
			"rooms in, which can change it a little; the built blueprint's figure is the one that counts.")
			.arg(m_hullVolumeSeconds, 0, 'f', 2));
	m_updating = was;
}

void DesignerWindow::RefreshStats()
{
	RefreshVolumeBox();
	if(!m_statsText)
		return;
	if(!m_design || !m_designIsBlueprint)
	{
		m_statsText->setHtml("<p>Build the blueprint (above) to see what it is expected to do.</p>");
		return;
	}
	QApplication::setOverrideCursor(Qt::WaitCursor);
	const DesignStats stats = WorkOutStats(*m_design, m_plan.statsQuality);
	QApplication::restoreOverrideCursor();
	QString html;
	const QStringList berth = BerthWarnings(stats);
	if(!berth.isEmpty())
	{
		html += "<p style=\"color:#b06000;\"><b>Berths may be short:</b><br>";
		for(const QString& w : berth)
			html += w.toHtmlEscaped() + "<br>";
		html += "</p>";
	}
	if(!stats.ftlShort.isEmpty())
	{
		html += "<p style=\"color:#b06000;\"><b>The FTL drive falls short:</b><br>";
		for(const QString& w : stats.ftlShort)
			html += w.toHtmlEscaped() + "<br>";
		html += "</p>";
	}
	for(const QString& f : stats.ftlFine)
		html += "<p>" + f.toHtmlEscaped() + "</p>";
	html += QString("<p><b>MATERIALS</b> (used up, at Q%1 or better)<br>").arg(stats.quality);
	for(const QPair<QString, int>& m : stats.materials)
		html += QString("%L1 &times; %2<br>").arg(m.second).arg(m.first.toHtmlEscaped());
	if(!stats.tools.isEmpty())
		html += QString("<i>Tools, not used up:</i> %1").arg(stats.tools.join(", ").toHtmlEscaped());
	html += "</p><hr>";
	html += stats.html;
	m_statsText->setHtml(html);
}

void DesignerWindow::RefreshBuildList()
{
	if(!m_buildList)
		return;
	const bool was = m_updating;
	m_updating = true;
	// Keep which kinds are open.
	QSet<QString> open;
	for(int i = 0; i < m_buildList->topLevelItemCount(); ++i)
		if(m_buildList->topLevelItem(i)->isExpanded())
			open << m_buildList->topLevelItem(i)->data(0, Qt::UserRole).toString();
	m_buildList->clear();
	// Stations, berths, pads and paths are there when placed by hand or put
	// in by the build; the rest only when the plan has some.
	const QSet<QString> always = { "stations", "berths", "pads", "systems", "paths", "liveries", "ramps" };
	for(const QPair<QString, QString>& kind : TriPlan::BuildKinds())
	{
		QList<QTreeWidgetItem*> children;
		QString line;
		int deck;
		for(int i = 0; BuildItemSkip(m_plan, kind.first, i, &deck, &line); ++i)
		{
			QTreeWidgetItem* child = new QTreeWidgetItem(QStringList() << line);
			child->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsUserCheckable);
			child->setData(0, Qt::UserRole, kind.first);
			child->setData(0, Qt::UserRole + 1, i);
			child->setCheckState(0, *BuildItemSkip(m_plan, kind.first, i, 0, 0) ? Qt::Unchecked : Qt::Checked);
			children << child;
		}
		bool any = !children.isEmpty() || always.contains(kind.first);
		if(kind.first == "doorButtons")
			for(const PlanDoor& d : m_plan.doors)
				any = any || !d.buttons.isEmpty();
		if(kind.first == "liveries")
		{
			any = false;
			for(const PlanPaint& p : m_plan.palette)
				any = any || p.livery;
		}
		if(!any)
		{
			qDeleteAll(children);
			continue;
		}
		QString label = kind.second;
		if(!children.isEmpty())
			label += QString(" (%1)").arg(children.size());
		const bool automatic = kind.first == "stations" ? m_plan.autoStations : kind.first == "berths" ? m_plan.autoBerths
				: kind.first == "pads" ? m_plan.autoPads : kind.first == "paths" ? m_plan.autoPaths : false;
		if(kind.first == "stations" || kind.first == "berths" || kind.first == "pads" || kind.first == "paths")
			label += children.isEmpty() ? (automatic ? QString(" - automatic") : QString(" - none (automatic is off, Crew page)"))
					: automatic ? QString(" - by hand, and the rest automatic") : QString(" - by hand only");
		QTreeWidgetItem* top = new QTreeWidgetItem(QStringList() << label);
		top->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsUserCheckable);
		top->setData(0, Qt::UserRole, kind.first);
		top->setData(0, Qt::UserRole + 1, -1);
		top->setCheckState(0, m_plan.buildLeaveOut.contains(kind.first) ? Qt::Unchecked : Qt::Checked);
		top->addChildren(children);
		m_buildList->addTopLevelItem(top);
		top->setExpanded(open.contains(kind.first));
	}
	m_updating = was;
}

QWidget* DesignerWindow::MakePaintPage()
{
	QWidget* page = new QWidget;
	QVBoxLayout* layout = new QVBoxLayout(page);
	layout->addWidget(Help("Pick a colour and paint the hull triangles; the paint covers the hull over them on "
						   "that deck, sides included. The first colour is the base coat. An empire colour is "
						   "the owner's own colour in the game."));
	m_palette = new QListWidget;
	m_palette->setMinimumHeight(160);
	m_palette->setToolTip("Pick a colour to paint with. Double-click a plain colour to change it.");
	layout->addWidget(m_palette);
	QHBoxLayout* buttons = new QHBoxLayout;
	QPushButton* add = new QPushButton("Add a colour...");
	add->setToolTip("A plain colour, picked from the colour chooser.");
	QPushButton* empire = new QPushButton("Add an empire colour");
	empire->setToolTip("One of the owner's empire colours (up to three): the ship takes the colours of whoever "
					   "builds it.");
	QPushButton* remove = new QPushButton("Remove it");
	remove->setToolTip("Takes away the colour picked; what was painted with it goes back to the base coat. The "
					   "base coat itself stays.");
	buttons->addWidget(add);
	buttons->addWidget(empire);
	buttons->addWidget(remove);
	layout->addLayout(buttons);
	QPushButton* fillDeck = new QPushButton("Paint the whole deck with it");
	fillDeck->setToolTip("Paints every hull triangle of the deck shown with the colour picked, sides included. "
						 "Paint brushed in the 3D view stays on top of it.");
	layout->addWidget(fillDeck);
	connect(fillDeck, &QPushButton::clicked, this, [this]() {
		const int row = m_palette->currentRow();
		const int deck = m_view->Deck();
		if(row < 0 || row >= m_plan.palette.size() || deck < 0 || deck >= m_plan.Decks())
			return;
		bool any = false;
		for(int cy = 0; cy < m_plan.Depth() && !any; ++cy)
			for(int cx = 0; cx < m_plan.Width() && !any; ++cx)
				for(int k = 0; k < 4 && !any; ++k)
				{
					const TriRef t(deck, cx, cy, k);
					any = m_plan.Hull(t) && m_plan.Paint(t) != row;
				}
		if(!any)
			return;
		OnAboutToChange();
		for(int cy = 0; cy < m_plan.Depth(); ++cy)
			for(int cx = 0; cx < m_plan.Width(); ++cx)
				for(int k = 0; k < 4; ++k)
				{
					const TriRef t(deck, cx, cy, k);
					if(m_plan.Hull(t))
						m_plan.SetPaint(t, row);
				}
		OnPlanChanged(true);
		m_view->update();
	});
	QPushButton* copyPaint = new QPushButton("Copy this deck's paint to other decks...");
	copyPaint->setToolTip("Paints other decks as the deck shown is painted, all but its base coat: each painted "
						  "triangle paints the same triangle of the other decks where that is hull, and is left out "
						  "where it is not. Write the decks as 6-12, or 6-11, 14-21.");
	layout->addWidget(copyPaint);
	connect(copyPaint, &QPushButton::clicked, this, [this]() {
		const int deck = m_view->Deck();
		if(deck < 0 || deck >= m_plan.Decks())
			return;
		QString text = m_copyPaintDecks;
		for(;;)
		{
			bool ok = false;
			text = QInputDialog::getText(this, "Copy the paint", QString("Copy the paint of deck %1 (all but the base "
					"coat) to decks:\n(a range as 6-12, or several as 6-11, 14-21; the plan has decks 1 to %2)")
					.arg(deck + 1).arg(m_plan.Decks()), QLineEdit::Normal, text, &ok).trimmed();
			if(!ok || text.isEmpty())
				return;
			QList<int> to;
			QString error;
			if(!TriPlan::ParseDeckRanges(text, m_plan.Decks(), to, error))
			{
				QMessageBox::warning(this, "Copy the paint", error);
				continue;
			}
			to.removeAll(deck);
			if(to.isEmpty())
			{
				QMessageBox::warning(this, "Copy the paint", QString("Those are only deck %1 itself.").arg(deck + 1));
				continue;
			}
			m_copyPaintDecks = text;
			TriPlan before = m_plan;
			if(before.CopyPaint(deck, to) == 0)
			{
				QMessageBox::information(this, "Copy the paint", "Nothing changed: those decks are already painted "
						"so where deck " + QString::number(deck + 1) + " has more than its base coat, or have no "
						"hull there.");
				return;
			}
			OnAboutToChange();
			const int changed = m_plan.CopyPaint(deck, to);
			OnPlanChanged(true);
			m_view->update();
			statusBar()->showMessage(QString("Copied the paint of deck %1 to %2 deck(s): %3 triangle(s) took a new "
					"colour.").arg(deck + 1).arg(to.size()).arg(changed), 8000);
			return;
		}
	});
	QPushButton* style = new QPushButton("Apply a style...");
	style->setToolTip("Adds the palette of a style (cozy neon, brutalist, art deco and more) to this one: the base "
					  "coat and the colours to paint bands, trim, windows and neon with, most of them textures made "
					  "for the design. It can also lay them on the design for you: windows on decks with rooms, bands, "
					  "corners, roof and neon, all of the design or only what still has the base coat.");
	layout->addWidget(style);
	connect(style, &QPushButton::clicked, this, [this]() {
		QDialog dialog(this);
		dialog.setWindowTitle("Apply a style");
		QVBoxLayout* box = new QVBoxLayout(&dialog);
		box->addWidget(new QLabel("Style:"));
		QComboBox* styles = new QComboBox;
		styles->addItems(StyleGuideStyles());
		box->addWidget(styles);
		box->addWidget(new QLabel("What to paint:"));
		QRadioButton* keep = new QRadioButton("Paint only what still has the base coat (keeps your own paint)");
		keep->setToolTip("The style's bands, windows, accent, roof and neon go on only where the hull still has the "
						 "base coat. Anything painted with another paint, by hand or from an earlier style, stays.");
		QRadioButton* all = new QRadioButton("Repaint the whole design");
		all->setToolTip("Every hull triangle gets the style's paint, over whatever it had.");
		QRadioButton* palette = new QRadioButton("Only add the palette");
		palette->setToolTip("Adds the style's paints to the palette and makes the first one the base coat. "
							"Nothing is painted with the others.");
		keep->setChecked(true);
		box->addWidget(keep);
		box->addWidget(all);
		box->addWidget(palette);
		QLabel* note = new QLabel("The style is laid on by reading the design: windows on decks with rooms, bands on the "
								  "ground, the setbacks and every few floors (a stripe on a ship), accent on corners (or "
								  "the bridge and pods), the roof, thin neon on the roofline. One undo takes it back.");
		note->setWordWrap(true);
		box->addWidget(note);
		QDialogButtonBox* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
		connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
		connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
		box->addWidget(buttons);
		if(dialog.exec() != QDialog::Accepted)
			return;
		const QString key = styles->currentText();
		const StylePaintMode mode = all->isChecked() ? STYLEPAINT_ALL : palette->isChecked() ? STYLEPAINT_PALETTE
																							   : STYLEPAINT_UNPAINTED;
		TriPlan plan = m_plan;
		const StylePaintResult res = PaintPlanWithStyle(plan, key, mode);
		if(!res.ok)
		{
			QMessageBox::warning(this, "Apply a style", res.error);
			return;
		}
		ApplyAiChange(plan, false, false, -1, QString("Applied the style %1.").arg(key));
		QString text = res.Summary();
		if(mode == STYLEPAINT_PALETTE)
			text += "\n\nPaint the rest on with the paint tools:\n\n" + res.layOn;
		QMessageBox::information(this, "Apply a style", text);
	});
	m_livery = new QCheckBox("Livery: keep this colour's edges sharp");
	m_livery->setToolTip("For a painted pattern, stripe or insignia that has to stay clear. On a hull shaped from a "
						 "model, or an angular hull, the hull is cut along the outline drawn in this colour, so the "
						 "edge is where you drew it instead of stepping along the hull's own triangles. It costs "
						 "faces. (A hull made from the drawn triangles alone keeps every colour edge already.) "
						 "Livery colours are marked with an L in the list.");
	layout->addWidget(m_livery);
	connect(m_livery, &QCheckBox::toggled, this, [this](bool on) {
		const int row = m_palette->currentRow();
		if(m_updating || row < 0 || row >= m_plan.palette.size() || m_plan.palette[row].livery == on)
			return;
		OnAboutToChange();
		m_plan.palette[row].livery = on;
		RefreshPalette();
		OnPlanChanged(true);
	});

	// The brush: paint straight on the hull in the 3D view.
	QGroupBox* brush = new QGroupBox("Brush in the 3D view");
	QFormLayout* brushForm = new QFormLayout(brush);
	m_brushOn = new QPushButton("Paint in the 3D view");
	m_brushOn->setCheckable(true);
	m_brushOn->setToolTip("Paint straight on the hull in the 3D view with the colour (or texture) picked above: drag "
			"with the left button to paint, the right button turns the view, the wheel zooms. Only the first face "
			"in view under the brush is painted, never what is behind it. The brushed paint stays where it was "
			"brushed when the hull is shaped again.");
	brushForm->addRow(m_brushOn);
	m_brushShape = new QComboBox;
	m_brushShape->addItem("Round", false);
	m_brushShape->addItem("Square", true);
	brushForm->addRow("Shape:", m_brushShape);
	m_brushSize = new QDoubleSpinBox;
	m_brushSize->setRange(0.25, 200);
	m_brushSize->setDecimals(2);
	m_brushSize->setSingleStep(0.5);
	m_brushSize->setSuffix(" ft");
	m_brushSize->setValue(Shown(QSettings().value("designer/brushFeet", 4.0).toDouble()));
	m_brushSize->setToolTip("Across the brush, where it meets the hull. Every face the brush touches is painted "
			"whole, so the hull's own faces set how fine it can paint.");
	brushForm->addRow("Size:", m_brushSize);
	m_brushRubOut = new QCheckBox("Rub out (back to the paint drawn on the plan)");
	brushForm->addRow(m_brushRubOut);
	QPushButton* clearBrushed = new QPushButton("Remove all brushed paint");
	brushForm->addRow(clearBrushed);
	m_brushInfo = new QLabel;
	m_brushInfo->setWordWrap(true);
	brushForm->addRow(m_brushInfo);
	layout->addWidget(brush);
	m_brushTimer = new QTimer(this);
	m_brushTimer->setSingleShot(true);
	m_brushTimer->setInterval(60);
	connect(m_brushTimer, &QTimer::timeout, this, &DesignerWindow::RefreshBrushedHull);
	connect(m_brushOn, &QPushButton::toggled, this, &DesignerWindow::SetBrushOn);
	auto brushChanged = [this]() {
		if(m_updating)
			return;
		QSettings().setValue("designer/brushFeet", Feet(m_brushSize->value()));
		if(m_brushOn->isChecked())
			m_preview->SetBrush(true, Feet(m_brushSize->value()), m_brushShape->currentData().toBool());
	};
	connect(m_brushShape, QOverload<int>::of(&QComboBox::currentIndexChanged), this, brushChanged);
	connect(m_brushSize, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, brushChanged);
	connect(clearBrushed, &QPushButton::clicked, this, [this]() {
		if(m_plan.strokes.isEmpty())
			return;
		OnAboutToChange();
		m_plan.strokes.clear();
		OnPlanChanged(false);
		RefreshBrushedHull();
		RefreshBrushInfo();
	});
	connect(m_preview, &DesignPreview::BrushBegan, this, [this]() {
		const int row = m_palette->currentRow();
		if(row < 0 || row >= m_plan.palette.size())
			return;
		OnAboutToChange();
		PlanStroke stroke;
		stroke.paint = m_brushRubOut->isChecked() ? -1 : row;
		stroke.square = m_brushShape->currentData().toBool();
		stroke.size = Feet(m_brushSize->value());
		m_plan.strokes << stroke;
		m_stroking = true;
	});
	connect(m_preview, &DesignPreview::BrushStamp, this,
			[this](const QVector3D& at, const QVector3D& eye, const QVector3D& up) {
		if(!m_stroking || m_plan.strokes.isEmpty())
			return;
		// From the game's axes (the 3D view) back to plan space: the turn is
		// a rotation, so its inverse is its transpose.
		const AuMatrix4x4 turn = QuarterTurnToFore();
		auto axis = [&turn](double x, double y, double z) {
			const AuPoint p = turn.Project(AuPoint(x, y, z));
			return QVector3D(float(p.x), float(p.y), float(p.z));
		};
		const QVector3D ex = axis(1, 0, 0), ey = axis(0, 1, 0), ez = axis(0, 0, 1);
		auto back = [&](const QVector3D& v) {
			return QVector3D(QVector3D::dotProduct(ex, v), QVector3D::dotProduct(ey, v), QVector3D::dotProduct(ez, v));
		};
		PlanStroke& stroke = m_plan.strokes.last();
		PlanStamp st;
		st.at = back(at);
		st.eye = back(eye);
		st.up = back(up);
		// A stamp about every third of the brush along the drag.
		if(!stroke.stamps.isEmpty() && (stroke.stamps.last().at - st.at).length() < stroke.size * 0.3)
			return;
		stroke.stamps << st;
		if(!m_brushTimer->isActive())
			m_brushTimer->start();
	});
	connect(m_preview, &DesignPreview::BrushEnded, this, [this]() {
		if(!m_stroking)
			return;
		m_stroking = false;
		if(!m_plan.strokes.isEmpty() && m_plan.strokes.last().stamps.isEmpty())
			m_plan.strokes.removeLast();
		m_brushTimer->stop();
		RefreshBrushedHull();
		OnPlanChanged(false);
		RefreshBrushInfo();
	});

	// The finish: what the game's own designer calls Transparency, Self
	// Illumination, Polish, Glow and the surface effects, for every face
	// painted in this colour.
	QGroupBox* finish = new QGroupBox("Finish of this colour");
	QFormLayout* form = new QFormLayout(finish);
	m_finishPreset = new QComboBox;
	m_finishPreset->addItems(QStringList() << "Choose a ready finish..." << "Matte (plain paint)" << "Satin metal"
							 << "Polished metal" << "Tinted glass" << "Light (self-lit)" << "Energy field");
	m_finishPreset->setToolTip("Sets all the values below at once; change any of them afterwards. The colour "
							   "itself stays.");
	form->addRow("Ready finish:", m_finishPreset);
	auto percent = [](const QString& tip) {
		QSpinBox* box = new QSpinBox;
		box->setRange(0, 100);
		box->setSuffix(" %");
		box->setKeyboardTracking(false);
		box->setToolTip(tip);
		return box;
	};
	m_transparency = percent("How much you see through it: 0 % is solid, 100 % invisible. The game's windows "
							 "are 75 %. On the hull, a see-through colour shows the rooms and the inside of the "
							 "ship from outside, so keep it for glass, lights and energy fields.");
	form->addRow("Transparency:", m_transparency);
	m_selfLit = percent("How much it lights itself: 0 % is lit only by the sun and lamps, 100 % looks the same "
						"in the dark. For lights, screens and glowing parts.");
	form->addRow("Self-lit:", m_selfLit);
	m_shine = new QDoubleSpinBox;
	m_shine->setRange(0, 5000);
	m_shine->setDecimals(0);
	m_shine->setSingleStep(10);
	m_shine->setKeyboardTracking(false);
	m_shine->setToolTip("Polish, part one: how small and sharp the highlight is. Low numbers give a wide soft "
						"sheen, high numbers (up to 1000 or more) a small bright spot, like chrome or glass.");
	form->addRow("Shininess:", m_shine);
	m_reflect = percent("Polish, part two: how bright the highlight is. 0 % is dull paint, 100 % a mirror "
						"finish.");
	form->addRow("Reflectivity:", m_reflect);
	m_glow = new QPushButton;
	m_glow->setToolTip("A colour of light added on top of everything else, as the game's Glow. The brighter the "
					   "colour, the stronger the glow. Black is no glow.");
	form->addRow("Glow:", m_glow);
	m_effect = new QComboBox;
	for(int e = 0; e < EFF_Count; ++e)
		m_effect->addItem(SurfaceEffectName(SURFACE_EFFECT(e)));
	m_effect->setToolTip("One of the game's animated surfaces. They move when the system they are named after "
						 "works (the shield effect when the shields are up, for instance).");
	form->addRow("Effect:", m_effect);
	m_effectDensity = percent("Effect density, as in the game's designer: how much of the effect shows, from 0 % "
							  "to all of it at 100 %.");
	form->addRow("Effect density:", m_effectDensity);
	m_finishNote = new QLabel;
	m_finishNote->setWordWrap(true);
	m_finishNote->setStyleSheet("color: #c08000;");
	form->addRow(m_finishNote);
	layout->addWidget(finish);

	// A texture instead of plain paint: one of the game's or an image of one's
	// own, and how it is wrapped round the hull.
	QGroupBox* texture = new QGroupBox("Texture of this colour");
	QFormLayout* texForm = new QFormLayout(texture);
	m_texKind = new QComboBox;
	m_texKind->addItem("None (plain paint)", "none");
	m_texKind->addItem("A texture of the game's", "game");
	m_texKind->addItem("An image of my own", "file");
	m_texKind->addItem("Made for the design (procedural)", "proc");
	m_texKind->setToolTip("Paint the hull in this colour with a texture instead: one from the game's library, or an "
			"image file of your own (the game holds at most 256 pixels a side; bigger ones are made smaller). Each "
			"texture takes one of the 15 places in the ship's palette of textures, shared with rooms, doors and "
			"decals.");
	texForm->addRow("Texture:", m_texKind);
	m_texLib = new QComboBox;
	m_texLib->setIconSize(QSize(32, 32));
	for(const QPair<int, QString>& t : GameLibraryTextures())
		m_texLib->addItem(GameTextureIcon(t.first), QString("%1 (%2)").arg(t.second).arg(t.first), t.first);
	m_texLib->setToolTip("A texture from the game's own library (the pictures show when the designer finds the "
			"game: View, The game's texture pictures).");
	m_textureBoxes << m_texLib;
	texForm->addRow("Game texture:", m_texLib);
	m_texFile = new QPushButton("Choose an image...");
	m_texFile->setToolTip("An image file of your own (PNG, JPG, ...). It repeats over the hull, so one that tiles "
			"without seams looks best.");
	texForm->addRow("Image:", m_texFile);
	// A procedural texture: made from a kind, colours, wear and a seed.
	m_procKind = new QComboBox;
	for(const QString& k : ProcTexKinds())
		m_procKind->addItem(k, k);
	m_procKind->setToolTip("What the texture shows. windows, strip_windows and neon_strip are one storey each: lay "
			"them on with the Facade wrap, so each deck gets one row.");
	texForm->addRow("Made of:", m_procKind);
	QHBoxLayout* procColours = new QHBoxLayout;
	for(int i = 0; i < 3; ++i)
	{
		m_procColour[i] = new QPushButton;
		m_procColour[i]->setToolTip(i == 0 ? "The main colour (the bricks, the concrete, the wall between windows)."
				: i == 1 ? "The second colour (mortar, seams, window frames, the wall behind a neon strip)."
				: "The third colour (the glass of windows).");
		procColours->addWidget(m_procColour[i]);
	}
	texForm->addRow("Its colours:", procColours);
	m_procWear = new QDoubleSpinBox;
	m_procWear->setRange(0, 1);
	m_procWear->setSingleStep(.1);
	m_procWear->setToolTip("0 clean to 1 grimy: stains and rain streaks.");
	texForm->addRow("Wear:", m_procWear);
	m_procLit = new QDoubleSpinBox;
	m_procLit->setRange(0, 1);
	m_procLit->setSingleStep(.1);
	m_procLit->setToolTip("Windows: the share lit from inside.");
	texForm->addRow("Lit windows:", m_procLit);
	m_procSeed = new QSpinBox;
	m_procSeed->setRange(1, 9999);
	m_procSeed->setToolTip("Another number gives another pattern of the same kind.");
	texForm->addRow("Seed:", m_procSeed);
	m_procPreview = new QLabel;
	m_procPreview->setFixedSize(96, 96);
	texForm->addRow("Looks like:", m_procPreview);
	m_texWrap = new QComboBox;
	m_texWrap->addItem("Per face (no stretching)", "face");
	m_texWrap->addItem("Flat, from above", "top");
	m_texWrap->addItem("Facade: one repeat a deck, from the floors", "facade");
	m_texWrap->addItem("Flat, from the side", "side");
	m_texWrap->addItem("Flat, from the front", "front");
	m_texWrap->addItem("Round the length (cylinder)", "cylinder");
	m_texWrap->addItem("Round a ball (sphere)", "sphere");
	m_texWrap->setToolTip("How the texture is wrapped round the hull.\n"
			"Per face: each face gets the texture laid flat on it, all the same size; no stretching, but it does "
			"not run on across edges.\n"
			"Flat from above, the side or the front: projected straight through the hull from that way, like a "
			"slide projector; even on faces square to it, stretched on faces that slant away.\n"
			"Round the length: wrapped round the hull's long axis, for a round fuselage or a tower.\n"
			"Round a ball: for round hulls.");
	texForm->addRow("Wrapping:", m_texWrap);
	m_texFeet = new QDoubleSpinBox;
	m_texFeet->setRange(0.25, 1000);
	m_texFeet->setDecimals(2);
	m_texFeet->setSuffix(" ft");
	m_texFeet->setKeyboardTracking(false);
	m_texFeet->setToolTip("How far one repeat of the texture reaches: smaller makes the pattern smaller.");
	texForm->addRow("Size of one repeat:", m_texFeet);
	m_texHeight = new QDoubleSpinBox;
	m_texHeight->setRange(0, 10000);
	m_texHeight->setDecimals(2);
	m_texHeight->setSuffix(" ft");
	m_texHeight->setSpecialValueText("Same");
	m_texHeight->setKeyboardTracking(false);
	m_texHeight->setToolTip("How far one repeat reaches up the texture, when not the same as across it. \"Same\": "
			"square (with the facade wrapping, one deck high).");
	texForm->addRow("Height of one repeat:", m_texHeight);
	m_texOnce = new QCheckBox("Once up the hull (all faces in this colour)");
	m_texOnce->setToolTip("One repeat up all the faces in this colour, from the lowest (the whole hull if it is "
			"all this colour): a line in the texture, such as the "
			"procedural neon strip, then runs once along the ship instead of every repeat. Move it up or down with "
			"the offset. A neon strip's line keeps its thickness.\nNot for the per face and ball wrappings.");
	texForm->addRow("", m_texOnce);
	auto offsetBox = [](const char* tip) {
		QDoubleSpinBox* box = new QDoubleSpinBox;
		box->setRange(-10000, 10000);
		box->setDecimals(2);
		box->setSuffix(" ft");
		box->setKeyboardTracking(false);
		box->setToolTip(tip);
		return box;
	};
	m_texOffsetX = offsetBox("Moves the texture along.");
	m_texOffsetY = offsetBox("Moves the texture up (or down, below 0): with \"Once\", where the line runs.");
	QWidget* offsets = new QWidget;
	QHBoxLayout* offsetRow = new QHBoxLayout(offsets);
	offsetRow->setContentsMargins(0, 0, 0, 0);
	offsetRow->addWidget(m_texOffsetX);
	offsetRow->addWidget(m_texOffsetY);
	texForm->addRow("Move along, up:", offsets);
	m_texRotate = new QDoubleSpinBox;
	m_texRotate->setRange(-180, 180);
	m_texRotate->setDecimals(1);
	m_texRotate->setSuffix(" °");
	m_texRotate->setKeyboardTracking(false);
	m_texRotate->setToolTip("Turns the texture on the hull.");
	texForm->addRow("Turn:", m_texRotate);
	m_texTint = percent("How much of the colour itself is laid over the texture: 0 % shows the texture as it is, "
			"100 % only the colour. The game mixes them this way.");
	texForm->addRow("Colour over it:", m_texTint);
	m_texCompress = new QPushButton;
	m_texCompress->setToolTip("How this image is stored in the blueprint: fewer bits a pixel leave more room under "
			"the game's size limit. Opens a preview of the image as it would be stored.");
	texForm->addRow("Size, colours:", m_texCompress);
	m_planCompress = new QPushButton;
	m_planCompress->setToolTip("How the design's own texture images are stored, unless a colour picks its own: "
			"the door and console pictures, decals and the images of colours left 'As the plan'.");
	texForm->addRow("All images:", m_planCompress);
	layout->addWidget(texture);
	// A change to the procedural texture: made again from its recipe.
	auto editProc = [this](const std::function<void(ProcTex&)>& change) {
		const int row = m_palette->currentRow();
		if(m_updating || row < 0 || row >= m_plan.palette.size())
			return;
		ProcTex tex;
		QString unused;
		if(!ParseProcTex(m_plan.palette.at(row).texFile, tex, unused))
			DefaultProcTex(m_procKind->currentData().toString(), tex);
		change(tex);
		const QString spec = ProcTexSpec(tex);
		const bool storey = tex.kind == "windows" || tex.kind == "strip_windows" || tex.kind == "neon_strip";
		EditTexture([spec, storey](PlanPaint& p) {
			const bool wasProc = IsProcTexSpec(p.texFile);
			p.texLib = -1;
			p.texFile = spec;
			if(!wasProc)
			{
				p.tint = 0;			// The colours are in the texture.
				if(storey)
					p.wrap = "facade";
			}
		});
	};
	connect(m_procKind, QOverload<int>::of(&QComboBox::activated), this, [this, editProc]() {
		const QString kind = m_procKind->currentData().toString();
		editProc([kind](ProcTex& t) {
			ProcTex fresh;
			DefaultProcTex(kind, fresh);
			fresh.wear = t.wear;
			fresh.seed = t.seed;
			fresh.lit = t.lit;
			t = fresh;
		});
	});
	for(int i = 0; i < 3; ++i)
		connect(m_procColour[i], &QPushButton::clicked, this, [this, i, editProc]() {
			ProcTex tex;
			QString unused;
			const int row = m_palette->currentRow();
			if(row < 0 || row >= m_plan.palette.size() || !ParseProcTex(m_plan.palette.at(row).texFile, tex, unused))
				return;
			const QColor now = i == 0 ? tex.colour : i == 1 ? tex.colour2 : tex.colour3;
			const QColor c = QColorDialog::getColor(now, this, "A colour of the texture");
			if(c.isValid())
				editProc([i, c](ProcTex& t) { (i == 0 ? t.colour : i == 1 ? t.colour2 : t.colour3) = c; });
		});
	connect(m_procWear, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, [editProc](double v) {
		editProc([v](ProcTex& t) { t.wear = v; });
	});
	connect(m_procLit, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, [editProc](double v) {
		editProc([v](ProcTex& t) { t.lit = v; });
	});
	connect(m_procSeed, QOverload<int>::of(&QSpinBox::valueChanged), this, [editProc](int v) {
		editProc([v](ProcTex& t) { t.seed = v; });
	});
	connect(m_texKind, QOverload<int>::of(&QComboBox::activated), this, [this, editProc]() {
		const QString kind = m_texKind->currentData().toString();
		if(kind == "proc")
		{
			const int row = m_palette->currentRow();
			const QColor main = row >= 0 && row < m_plan.palette.size() ? m_plan.palette.at(row).colour : QColor();
			const QString k = m_procKind->currentData().toString();
			editProc([k, main](ProcTex& t) {
				DefaultProcTex(k, t);
				if(main.isValid() && main != Qt::white && main != Qt::black)
					t.colour = main;
			});
			return;
		}
		if(kind == "file")
		{
			const QString file = QFileDialog::getOpenFileName(this, "An image for the texture", StartFolder(Folder_Image),
					"Images (*.png *.jpg *.jpeg *.bmp *.gif *.tga *.webp);;All files (*)");
			if(file.isEmpty())
			{
				RefreshTexture();
				return;
			}
			RememberFolder(Folder_Image, file);
			EditTexture([file](PlanPaint& p) { p.texLib = -1; p.texFile = file; });
			return;
		}
		const int lib = m_texLib->currentData().toInt();
		EditTexture([kind, lib](PlanPaint& p) {
			p.texFile.clear();
			p.texLib = kind == "game" ? qMax(0, lib) : -1;
		});
	});
	connect(m_texLib, QOverload<int>::of(&QComboBox::activated), this, [this]() {
		const int lib = m_texLib->currentData().toInt();
		EditTexture([lib](PlanPaint& p) { p.texFile.clear(); p.texLib = lib; });
	});
	connect(m_texFile, &QPushButton::clicked, this, [this]() {
		const QString file = QFileDialog::getOpenFileName(this, "An image for the texture", StartFolder(Folder_Image),
				"Images (*.png *.jpg *.jpeg *.bmp *.gif *.tga *.webp);;All files (*)");
		if(file.isEmpty())
			return;
		RememberFolder(Folder_Image, file);
		EditTexture([file](PlanPaint& p) { p.texLib = -1; p.texFile = file; });
	});
	connect(m_texWrap, QOverload<int>::of(&QComboBox::activated), this, [this]() {
		const QString wrap = m_texWrap->currentData().toString();
		EditTexture([wrap](PlanPaint& p) { p.wrap = wrap; });
	});
	connect(m_texFeet, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, [this](double v) {
		const double feet = Feet(v);
		EditTexture([feet](PlanPaint& p) { p.texFeet = feet; });
	});
	connect(m_texRotate, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, [this](double v) {
		EditTexture([v](PlanPaint& p) { p.texRotate = v; });
	});
	connect(m_texHeight, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, [this](double v) {
		const double feet = v > 0 ? qMax(0.25, Feet(v)) : 0.0;
		EditTexture([feet](PlanPaint& p) { p.texHeightFeet = feet; });
	});
	connect(m_texOffsetX, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, [this](double v) {
		const double feet = Feet(v);
		EditTexture([feet](PlanPaint& p) { p.texOffsetX = feet; });
	});
	connect(m_texOffsetY, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, [this](double v) {
		const double feet = Feet(v);
		EditTexture([feet](PlanPaint& p) { p.texOffsetY = feet; });
	});
	connect(m_texOnce, &QCheckBox::toggled, this, [this](bool on) {
		EditTexture([on](PlanPaint& p) { p.texOnce = on; });
	});
	connect(m_texTint, QOverload<int>::of(&QSpinBox::valueChanged), this, [this](int v) {
		EditTexture([v](PlanPaint& p) { p.tint = float(v) / 100.f; });
	});
	connect(m_texCompress, &QPushButton::clicked, this, [this]() {
		const int row = m_palette->currentRow();
		if(row < 0 || row >= m_plan.palette.size())
			return;
		const PlanPaint& p = m_plan.palette.at(row);
		const QImage image = PaintPreviewImage(p);
		if(image.isNull())
			return;
		QString key = p.texCompression;
		int side = p.texMaxSide;
		if(!PickTextureCompression(this, image, QString("Size and compression of '%1'").arg(p.name.isEmpty()
				? p.colour.name() : p.name), key, side, true, m_plan.textureCompression, m_plan.textureMaxSide, false))
			return;
		EditTexture([key, side](PlanPaint& q) { q.texCompression = key; q.texMaxSide = side; });
	});
	connect(m_planCompress, &QPushButton::clicked, this, [this]() {
		// The selected colour's image as the sample, else the first one with
		// an image, else a procedural panel texture.
		QImage image;
		const int row = m_palette->currentRow();
		if(row >= 0 && row < m_plan.palette.size())
			image = PaintPreviewImage(m_plan.palette.at(row));
		for(int i = 0; image.isNull() && i < m_plan.palette.size(); ++i)
			image = PaintPreviewImage(m_plan.palette.at(i));
		if(image.isNull())
		{
			ProcTex tex;
			DefaultProcTex("panels", tex);
			image = MakeProcTex(tex);
		}
		QString key = m_plan.textureCompression;
		int side = m_plan.textureMaxSide;
		if(!PickTextureCompression(this, image, "Size and compression of all texture images", key, side, false, QString(),
				256, true))
			return;
		if(key == m_plan.textureCompression && side == m_plan.textureMaxSide)
			return;
		OnAboutToChange();
		m_plan.textureCompression = key;
		m_plan.textureMaxSide = TextureSideLimit(side);
		OnColourSelected(m_palette->currentRow());
		OnPlanChanged(true);
	});

	connect(m_finishPreset, QOverload<int>::of(&QComboBox::activated), this, [this](int which) {
		if(which <= 0)
			return;
		m_finishPreset->setCurrentIndex(0);
		EditFinish([which](PlanPaint& p) {
			const QColor colour = p.colour;
			PlanPaint plain;
			p.opacity = plain.opacity;
			p.selfLit = plain.selfLit;
			p.shine = plain.shine;
			p.reflect = plain.reflect;
			p.glow = QColor();
			p.effect = 0;
			switch(which)
			{
				case 2:	p.shine = 20; p.reflect = .3f; break;							// Satin metal.
				case 3:	p.shine = 100; p.reflect = 1.f; break;							// Polished metal.
				case 4:	p.opacity = .4f; p.shine = 200; p.reflect = .8f; break;			// Tinted glass.
				case 5:	p.selfLit = 1.f; break;											// Light.
				case 6:	p.opacity = .5f; p.selfLit = 1.f; p.glow = colour; p.effect = EFF_Shield; break;
				default: break;															// Matte.
			}
		});
	});
	connect(m_transparency, QOverload<int>::of(&QSpinBox::valueChanged), this, [this](int v) {
		EditFinish([v](PlanPaint& p) { p.opacity = float(100 - v) / 100.f; });
	});
	connect(m_selfLit, QOverload<int>::of(&QSpinBox::valueChanged), this, [this](int v) {
		EditFinish([v](PlanPaint& p) { p.selfLit = float(v) / 100.f; });
	});
	connect(m_shine, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, [this](double v) {
		EditFinish([v](PlanPaint& p) { p.shine = float(v); });
	});
	connect(m_reflect, QOverload<int>::of(&QSpinBox::valueChanged), this, [this](int v) {
		EditFinish([v](PlanPaint& p) { p.reflect = float(v) / 100.f; });
	});
	connect(m_effect, QOverload<int>::of(&QComboBox::activated), this, [this](int v) {
		EditFinish([v](PlanPaint& p) { p.effect = v; });
	});
	connect(m_effectDensity, QOverload<int>::of(&QSpinBox::valueChanged), this, [this](int v) {
		EditFinish([v](PlanPaint& p) { p.effectDensity = float(v) / 100.f; });
	});
	connect(m_glow, &QPushButton::clicked, this, [this]() {
		const int row = m_palette->currentRow();
		if(row < 0 || row >= m_plan.palette.size())
			return;
		const PlanPaint& p = m_plan.palette.at(row);
		const QColor c = QColorDialog::getColor(p.HasGlow() ? p.glow : QColor(Qt::black), this,
												"The glow (black for none)");
		if(!c.isValid())
			return;
		EditFinish([c](PlanPaint& p) { p.glow = (c.red() || c.green() || c.blue()) ? c : QColor(); });
	});
	layout->addStretch(1);
	connect(m_palette, &QListWidget::currentRowChanged, this, &DesignerWindow::OnColourSelected);
	connect(m_palette, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem*) {
		const int row = m_palette->currentRow();
		if(row < 0 || row >= m_plan.palette.size() || m_plan.palette[row].theme >= 0)
			return;
		const QColor c = QColorDialog::getColor(m_plan.palette[row].colour, this, "The colour");
		if(!c.isValid())
			return;
		OnAboutToChange();
		m_plan.palette[row].colour = c;
		RefreshPalette();
		OnPlanChanged(true);
	});
	connect(add, &QPushButton::clicked, this, &DesignerWindow::OnAddColour);
	connect(empire, &QPushButton::clicked, this, &DesignerWindow::OnAddEmpireColour);
	connect(remove, &QPushButton::clicked, this, &DesignerWindow::OnRemoveColour);
	return page;
}

QWidget* DesignerWindow::MakeBuildPage()
{
	QWidget* page = new QWidget;
	QVBoxLayout* layout = new QVBoxLayout(page);
	layout->addWidget(Help("Turn the plan into a blueprint. The rooms get their voids, the doors their doorways, "
						   "and the stations, berths and systems are put in for the kind of ship chosen on the "
						   "first page. The engine's own report says whether the game will take it."));
	layout->addWidget(new QLabel("What gets built (kept in the plan either way):"));
	m_buildList = new QTreeWidget;
	m_buildList->setHeaderHidden(true);
	m_buildList->setMinimumHeight(220);
	m_buildList->setToolTip("Untick a kind to leave all of it out of the blueprint, or open it and untick single "
							"items. Nothing is deleted: the plan keeps them, and ticking them again builds them. "
							"Clicking an item shows its deck. Saved with the plan.");
	layout->addWidget(m_buildList);
	connect(m_buildList, &QTreeWidget::itemChanged, this, [this](QTreeWidgetItem* item, int) {
		if(m_updating)
			return;
		const QString key = item->data(0, Qt::UserRole).toString();
		const int index = item->data(0, Qt::UserRole + 1).toInt();
		const bool on = item->checkState(0) == Qt::Checked;
		OnAboutToChange();
		if(index < 0)
		{
			m_plan.buildLeaveOut.removeAll(key);
			if(!on)
				m_plan.buildLeaveOut << key;
		}
		else if(bool* skip = BuildItemSkip(m_plan, key, index, 0, 0))
			*skip = !on;
		m_dirty = true;
		RefreshTitle();
		m_view->update();
	});
	connect(m_buildList, &QTreeWidget::itemClicked, this, [this](QTreeWidgetItem* item, int) {
		int deck = -1;
		if(item->data(0, Qt::UserRole + 1).toInt() >= 0
				&& BuildItemSkip(m_plan, item->data(0, Qt::UserRole).toString(), item->data(0, Qt::UserRole + 1).toInt(), &deck, 0)
				&& deck >= 0 && deck != m_view->Deck())
			SetDeck(deck);
	});
	QHBoxLayout* bridgeRow = new QHBoxLayout;
	bridgeRow->addWidget(new QLabel("Bridge style"));
	m_bridgeStyle = new QComboBox;
	for(const QPair<QString, QString>& style : BridgeStyles())
		m_bridgeStyle->addItem(style.second, style.first);
	m_bridgeStyle->setToolTip("How the stations look. Follow the interior style: the consoles that go with it (the game's swivel chairs with none). Hazeron default: the game's swivel chairs. The others are "
			"integrated desks in curved rows with the captain behind them, the game's own screen built into each: "
			"plain desks, or a console style with its own desk shape, colours and controls round the screen. "
			"Try them in the game first.");
	bridgeRow->addWidget(m_bridgeStyle, 1);
	layout->addLayout(bridgeRow);
	connect(m_bridgeStyle, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &DesignerWindow::OnSettingsChanged);
	QHBoxLayout* deskRow = new QHBoxLayout;
	deskRow->addWidget(new QLabel("Desks"));
	m_deskPosture = new QComboBox;
	m_deskPosture->addItem("Sitting", false);
	m_deskPosture->addItem("Standing", true);
	m_deskPosture->setToolTip("Whether the operator of an integrated desk sits on a stool or stands. For the whole ship.");
	deskRow->addWidget(m_deskPosture, 1);
	deskRow->addWidget(new QLabel("Height"));
	m_deskHeight = new QDoubleSpinBox;
	m_deskHeight->setToolTip("How high the top edge of the desks is above the floor, for the whole ship. "
			"Lower suits short characters. Up to 4.5 ft sitting; from 2.8 ft standing.");
	deskRow->addWidget(m_deskHeight);
	layout->addLayout(deskRow);
	connect(m_deskPosture, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &DesignerWindow::OnSettingsChanged);
	connect(m_deskHeight, &QDoubleSpinBox::editingFinished, this, &DesignerWindow::OnSettingsChanged);
	m_consoleHolo = new QCheckBox("Holographic panels");
	m_consoleHolo->setToolTip("The desks as thin, see-through, glowing panels in the console style's colours and "
			"controls, over an emitter pad on the floor, the game's screen floating in them. Experimental.");
	layout->addWidget(m_consoleHolo);
	connect(m_consoleHolo, &QCheckBox::toggled, this, &DesignerWindow::OnSettingsChanged);
	m_statusDisplays = new QCheckBox("Status displays on the bridge");
	m_statusDisplays->setToolTip("The game's alert, mission, world map and life support displays, framed on the "
			"bridge walls above the desks, where there is free wall.");
	layout->addWidget(m_statusDisplays);
	connect(m_statusDisplays, &QCheckBox::toggled, this, &DesignerWindow::OnSettingsChanged);
	m_directionSigns = new QCheckBox("Direction signs by lifts, ladders and stairs");
	m_directionSigns->setToolTip("The deck number and arrows along the shortest walk to the bridge, engineering, sick "
			"bay, transporter, hangar, galley, quarters, lifts, ladders and stairs on that deck, in the console style. "
			"All signs share one picture in a free texture slot.");
	layout->addWidget(m_directionSigns);
	connect(m_directionSigns, &QCheckBox::toggled, this, &DesignerWindow::OnSettingsChanged);
	m_deckPlans = new QCheckBox("Deck plans (\"you are here\") by lifts, ladders and stairs");
	m_deckPlans->setToolTip("A plan of the deck on the wall, turned so the way the reader faces is up, with a "
			"glowing marker where they stand. Decks drawn alike share one picture.");
	layout->addWidget(m_deckPlans);
	connect(m_deckPlans, &QCheckBox::toggled, this, &DesignerWindow::OnSettingsChanged);
	{
		QHBoxLayout* row = new QHBoxLayout;
		row->addWidget(new QLabel("Holographic displays on the bridge:"));
		m_holoDisplays = new QComboBox;
		m_holoDisplays->addItem("None", "none");
		m_holoDisplays->addItem("Few (two)", "few");
		m_holoDisplays->addItem("Many (six)", "many");
		m_holoDisplays->setToolTip("See-through, glowing planes high on the bridge walls over an emitter bar, the fore "
				"wall first, with static pictures in the console style: a star chart, the ship's outline, a tactical "
				"plot, dials, graphs. Kept clear of the status displays and anything else on the walls.");
		row->addWidget(m_holoDisplays);
		row->addStretch(1);
		layout->addLayout(row);
		connect(m_holoDisplays, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &DesignerWindow::OnSettingsChanged);
	}
	{
		QHBoxLayout* row = new QHBoxLayout;
		row->addWidget(new QLabel("Hologram pads on the bridge:"));
		m_holoMap = new QComboBox;
		m_holoMap->addItem("None", "none");
		m_holoMap->addItem("Navigator's star map", "nav");
		m_holoMap->addItem("Sensor console", "sensors");
		m_holoMap->addItem("Both", "both");
		m_holoMap->setToolTip("A flat, glowing pad on free floor of the bridge. A client with the live displays hook can "
				"show a hologram above it; without the hook it is only a pad. You can walk over it.");
		row->addWidget(m_holoMap);
		row->addStretch(1);
		layout->addLayout(row);
		connect(m_holoMap, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &DesignerWindow::OnSettingsChanged);
		QHBoxLayout* places = new QHBoxLayout;
		for(QComboBox** box : { &m_holoNavPlace, &m_holoSensorPlace })
		{
			places->addWidget(new QLabel(box == &m_holoNavPlace ? "Star map:" : "Sensors:"));
			*box = new QComboBox;
			(*box)->addItem("On the floor", "floor");
			(*box)->addItem("On a table", "table");
			(*box)->addItem("Floating halfway up", "floating");
			(*box)->setToolTip("On the floor: the hologram stands on its pad. On a table: the pad is a table's top, clear of "
					"the crew's walk paths. Floating: the pad is on the floor and the hologram halfway up to the ceiling.");
			places->addWidget(*box);
			connect(*box, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &DesignerWindow::OnSettingsChanged);
		}
		places->addStretch(1);
		layout->addLayout(places);
	}
	m_volumeGrid = new QCheckBox("Fit the ship to the game's volume grid");
	m_volumeGrid->setToolTip("Ships: the game counts a hull's volume as whole-meter grid points inside it, so where "
			"the hull sits on that grid changes it, often by a few percent. This moves the design up to half a meter "
			"fore and aft and up and down (never sideways) to where the count is highest. Decals stay where they "
			"were put.");
	layout->addWidget(m_volumeGrid);
	connect(m_volumeGrid, &QCheckBox::toggled, this, &DesignerWindow::OnSettingsChanged);
	{
		QHBoxLayout* row = new QHBoxLayout;
		row->addWidget(new QLabel("Panel lines on the hull:"));
		m_panelLines = new QComboBox;
		m_panelLines->addItem("None", "none");
		m_panelLines->addItem("At the deck lines", "decks");
		m_panelLines->addItem("Deck lines and across every 20 ft", "grid");
		m_panelLines->setToolTip("Ships: thin strips a shade darker than the hull, just off its skin. They cost faces "
				"but no image memory, add no volume and stop no one. Doors and windows break them.");
		row->addWidget(m_panelLines);
		row->addStretch(1);
		layout->addLayout(row);
		connect(m_panelLines, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &DesignerWindow::OnSettingsChanged);
	}
	{
		QHBoxLayout* row = new QHBoxLayout;
		row->addWidget(new QLabel("Ceiling lights:"));
		m_ceilingLights = new QComboBox;
		m_ceilingLights->addItem("None", "none");
		m_ceilingLights->addItem("Round lamps", "bulbs");
		m_ceilingLights->addItem("Light strips", "strips");
		m_ceilingLights->setToolTip("Light fittings on the rooms' ceilings, every other cell, kept clear of what already "
				"reaches up there; a few of them in each room carry the game's own lights. The fittings glow in the "
				"light's colour and cost no texture. A room can have its own colour (Rooms page).");
		row->addWidget(m_ceilingLights);
		m_lightColour = new QPushButton;
		m_lightColour->setToolTip("The ceiling lights' colour, for every room without one of its own.");
		row->addWidget(m_lightColour);
		row->addWidget(new QLabel("Strength"));
		m_lightStrength = new QDoubleSpinBox;
		m_lightStrength->setRange(.05, 1);
		m_lightStrength->setSingleStep(.05);
		m_lightStrength->setDecimals(2);
		m_lightStrength->setValue(.10);
		m_lightStrength->setToolTip("How strongly the ceiling lights light: the game's lights and the fittings' glow get "
				"their colour turned down this far. At 1 a few of them wash a room out white.");
		row->addWidget(m_lightStrength);
		row->addStretch(1);
		layout->addLayout(row);
		m_lightRoomsDim = new QCheckBox("Rooms with ceiling lights start with their own light dimmed");
		m_lightRoomsDim->setToolTip("The game's room light (On, Dim, Off) starts at Dim in the rooms that have fittings, "
				"so that the fittings do the lighting. The rooms stay sunlit.");
		layout->addWidget(m_lightRoomsDim);
		connect(m_lightStrength, &QDoubleSpinBox::editingFinished, this, &DesignerWindow::OnSettingsChanged);
		connect(m_lightRoomsDim, &QCheckBox::toggled, this, &DesignerWindow::OnSettingsChanged);
		connect(m_ceilingLights, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &DesignerWindow::OnSettingsChanged);
		connect(m_lightColour, &QPushButton::clicked, this, [this]() {
			const QColor c = QColorDialog::getColor(m_lightColourNow, this, "The ceiling lights' colour");
			if(!c.isValid())
				return;
			m_lightColourNow = c;
			m_lightColour->setText(c.name());
			m_lightColour->setStyleSheet(QString("background-color: %1; color: %2").arg(c.name(), c.lightness() > 128 ? "black" : "white"));
			OnSettingsChanged();
		});
	}
	layout->addWidget(MakeDecalBox());
	layout->addWidget(MakeDisplayBox());
	QHBoxLayout* buttons = new QHBoxLayout;
	QPushButton* build = new QPushButton("Build the blueprint");
	build->setToolTip("Makes the blueprint and asks the game's own engine whether it would take it. The report "
					  "appears below, and the 3D view shows the result.");
	QPushButton* save = new QPushButton("Save it as .SoH...");
	save->setToolTip("Saves the blueprint as a .SoH file, which the game's design studio can open (File, "
					 "Export blueprint does the same).");
	buttons->addWidget(build);
	buttons->addWidget(save);
	layout->addLayout(buttons);
	m_reportText = new QPlainTextEdit;
	m_reportText->setReadOnly(true);
	m_reportText->setToolTip("What was built, and the engine's own errors and warnings. Errors have to be put "
							 "right before the game takes the blueprint.");
	m_reportText->setMinimumHeight(300);

	m_berthBanner = new QLabel;
	m_berthBanner->setWordWrap(true);
	m_berthBanner->setStyleSheet("QLabel { background: #fff1c2; color: #5a3d00; border: 1px solid #d9a400; "
			"border-radius: 4px; padding: 6px; }");
	m_berthBanner->setVisible(false);
	layout->addWidget(m_berthBanner);

	m_buildTabs = new QTabWidget;
	m_buildTabs->addTab(m_reportText, "Report");
	m_buildTabs->addTab(MakeStatsTab(), "Expected stats");
	m_buildTabs->setTabToolTip(1, "What the blueprint is expected to do with modules and materials of a quality you "
			"choose, and what it is made of, as the game's own report code works it out. Only a guide: check it in "
			"the game.");
	layout->addWidget(m_buildTabs, 1);
	connect(build, &QPushButton::clicked, this, &DesignerWindow::OnBuild);
	connect(save, &QPushButton::clicked, this, &DesignerWindow::OnExport);
	return page;
}

QWidget* DesignerWindow::MakeStatsTab()
{
	QWidget* page = new QWidget;
	QVBoxLayout* layout = new QVBoxLayout(page);
	QLabel* caveat = new QLabel(QString("<b>Only a guide.</b> ") + QString(kStatsCaveat).toHtmlEscaped());
	caveat->setWordWrap(true);
	caveat->setStyleSheet("QLabel { background: #fff1c2; color: #5a3d00; border: 1px solid #d9a400; "
			"border-radius: 4px; padding: 6px; }");
	layout->addWidget(caveat);

	QHBoxLayout* qRow = new QHBoxLayout;
	qRow->addWidget(new QLabel("Quality (Q) of the modules and materials"));
	m_statsQ = new QSpinBox;
	m_statsQ->setRange(1, 255);
	m_statsQ->setKeyboardTracking(false);
	m_statsQ->setToolTip("The stats are worked out as if every module and material were of this quality. In the "
			"game the quality comes from what you build with. Q87 is the game's baseline: drives, capacitors and "
			"sensors do what their size says; lower is weaker, higher stronger. Only for the stats: it is not put "
			"in the blueprint. Saved with the plan.");
	qRow->addWidget(m_statsQ);
	qRow->addStretch(1);
	layout->addLayout(qRow);
	connect(m_statsQ, QOverload<int>::of(&QSpinBox::valueChanged), this, [this](int q) {
		if(m_updating || q == m_plan.statsQuality)
			return;
		m_plan.statsQuality = q;
		m_dirty = true;
		RefreshTitle();
		RefreshStats();
	});

	m_volumeBox = new QGroupBox("System volumes (ships)");
	m_volumeBox->setObjectName("systemVolumes");
	QGridLayout* grid = new QGridLayout(m_volumeBox);
	m_volumeHelp = new QLabel("Auto: the build's share. A number is used as it is; the structure makes up the "
			"difference.");
	m_volumeHelp->setWordWrap(true);
	m_volumeHelp->setMinimumHeight(m_volumeHelp->fontMetrics().lineSpacing() * 2 + 4);
	m_volumeBox->setToolTip("Left on auto, the build shares the hull out the way the kind of ship has it. A number "
			"is put in as it is, and the structure (the framework) grows or shrinks to make up the difference. "
			"Changes show in the stats at once and go into the blueprint when you save it; going back to auto "
			"takes effect at the next build. Each FTL drive and weapon bay can be set too: the rows for each "
			"are for all of them, and a fire control or engineer station placed by hand has a row of its own.");
	grid->addWidget(m_volumeHelp, 0, 0, 1, 3);
	int row = 1;
	for(const HandModuleKey& k : HandModuleKeys())
	{
		QSpinBox* spin = new QSpinBox;
		spin->setRange(0, 10000000);
		spin->setSpecialValueText("auto");
		spin->setSuffix(QString::fromUtf8(" m\u00b3"));
		spin->setKeyboardTracking(false);
		spin->setGroupSeparatorShown(true);
		spin->setToolTip(QString("Cubic meters of %1, or auto for the build's share.").arg(QString(k.label).toLower()));
		QLabel* now = new QLabel;
		grid->addWidget(new QLabel(k.label), row, 0);
		grid->addWidget(spin, row, 1);
		grid->addWidget(now, row, 2);
		m_volumeSpins << spin;
		m_volumeNow << now;
		const int index = row - 1;
		connect(spin, QOverload<int>::of(&QSpinBox::valueChanged), this, [this, index](int value) {
			if(m_updating)
				return;
			const HandModuleKey& k = HandModuleKeys().at(index);
			if(m_plan.handModules.*k.field == quint32(value))
				return;
			OnAboutToChange();
			m_plan.handModules.*k.field = quint32(value);
			m_dirty = true;
			RefreshTitle();
			ApplyVolumesToBlueprint();
			RefreshStats();
		});
		++row;
	}
	// The rows of the stations placed by hand come next (RefreshStationVolumes);
	// rows left empty take no room.
	m_volumeLayout = grid;
	m_stationVolumeRow = row;
	m_stationVolumeMade = true;
	row += 200;
	m_volumeTotal = new QLabel;
	m_volumeTotal->setWordWrap(true);
	grid->addWidget(m_volumeTotal, row, 0, 1, 3);
	m_volumeLimit = new QLabel;
	m_volumeLimit->setWordWrap(true);
	m_volumeLimit->hide();
	grid->addWidget(m_volumeLimit, row + 1, 0, 1, 3);
	grid->setColumnStretch(2, 1);
	layout->addWidget(m_volumeBox);

	m_statsText = new QTextBrowser;
	m_statsText->setMinimumHeight(300);
	m_statsText->setOpenLinks(false);
	layout->addWidget(m_statsText, 1);
	return page;
}

// The directions a decal can be projected from, as in DecalFromDirection.
static const struct { const char* label; double x, y, z; } kDecalSides[] = {
	{ "Starboard (+x)", 1, 0, 0 }, { "Port (-x)", -1, 0, 0 }, { "Top", 0, 0, 1 }, { "Bottom", 0, 0, -1 },
	{ "Bow (+y)", 0, 1, 0 }, { "Stern (-y)", 0, -1, 0 } };
static const int kDecalSideCount = 6;	// The last entry of the combo box is "Square to the surface".

// The holographic displays placed by hand: picked off the built blueprint's walls
// as a decal is, shown at once, in the blueprint from the next build on.
QWidget* DesignerWindow::MakeDisplayBox()
{
	QGroupBox* box = new QGroupBox("Holographic displays on any wall, floor or ceiling");
	QVBoxLayout* layout = new QVBoxLayout(box);
	QLabel* help = new QLabel("See-through displays like those on the bridge, in any room. Build first, fly inside (F6), press "
			"Add and click where one should go. It shows there at once; build again to put it in the blueprint. In the game "
			"it is a still picture, and shows the ship's real state with the OpenShores Linux hook.\n"
			"A viewscreen makes the wall you click a window: with the hook it shows what is outside behind it, as if the hull "
			"were not there. Without a width it takes the whole wall, also over the decks above and below that are open to it.");
	help->setWordWrap(true);
	layout->addWidget(help);
	m_displayList = new QListWidget;
	m_displayList->setMaximumHeight(80);
	m_displayList->setToolTip("The displays placed by hand. Pick one to change or move it.");
	layout->addWidget(m_displayList);
	QHBoxLayout* row = new QHBoxLayout;
	m_displayKind = new QComboBox;
	for(const QString& kind : PlacedDisplayKinds())
		m_displayKind->addItem(DisplayTitle(kind), kind);
	m_displayKind->setToolTip("What it shows.");
	row->addWidget(m_displayKind, 1);
	m_displayWidth = new QDoubleSpinBox;
	m_displayWidth->setDecimals(1);
	m_displayWidth->setSingleStep(.5);
	m_displayWidth->setToolTip("How wide it is; it is two thirds as high.");
	row->addWidget(m_displayWidth);
	layout->addLayout(row);
	QHBoxLayout* buttons = new QHBoxLayout;
	QPushButton* add = new QPushButton("Add: click the 3D view");
	add->setToolTip("The next click on a wall, floor or ceiling of a room puts a new display there. On a floor or ceiling its top is to the fore.");
	m_displayPlace = new QPushButton("Move");
	m_displayPlace->setCheckable(true);
	m_displayPlace->setToolTip("While this is down, a click in the 3D view puts the display picked in the list there. Dragging still turns the view.");
	QPushButton* remove = new QPushButton("Remove");
	buttons->addWidget(add);
	buttons->addWidget(m_displayPlace);
	buttons->addWidget(remove);
	layout->addLayout(buttons);
	m_displayStatus = new QLabel;
	m_displayStatus->setWordWrap(true);
	layout->addWidget(m_displayStatus);

	connect(m_displayList, &QListWidget::currentRowChanged, this, [this](int) {
		if(!m_updating)
			RefreshDisplays();
	});
	connect(add, &QPushButton::clicked, this, [this]() {
		// No row picked: the click makes a new one.
		m_displayList->setCurrentRow(-1);
		m_displayPlace->setChecked(true);
	});
	connect(m_displayPlace, &QPushButton::toggled, this, [this](bool on) {
		if(on && !m_designIsBlueprint)
		{
			m_displayPlace->setChecked(false);
			m_displayStatus->setText("Build the blueprint first: a display is placed on the built rooms' walls.");
			return;
		}
		if(on && m_decalPlace)
			m_decalPlace->setChecked(false);
		m_preview->SetPicking(on);
		m_preview->SetPickRooms(on);
		m_preview->SetPickMeshes(on);
		if(on)
			m_displayStatus->setText(m_preview->FreeFly() ? QString("Click a wall, floor or ceiling.")
					: QString("Press F6 to fly into the ship, then click a wall, floor or ceiling."));
	});
	connect(remove, &QPushButton::clicked, this, [this]() {
		const int i = m_displayList->currentRow();
		if(i < 0 || i >= m_plan.displays.size())
			return;
		OnAboutToChange();
		m_plan.displays.removeAt(i);
		DisplaysChanged();
	});
	auto changed = [this]() {
		const int i = m_displayList->currentRow();
		if(m_updating)
			return;
		const bool view = m_displayKind->currentData().toString() == LiveViewKind;
		if(view != (m_displayWidth->minimum() <= 0))
		{
			// Between a display and a viewscreen: that one's usual width.
			m_updating = true;
			m_displayWidth->setRange(view ? 0 : Shown(1), Shown(40));
			m_displayWidth->setValue(view ? 0 : Shown(4));
			m_displayWidth->setSpecialValueText(view ? "Whole wall" : "");
			m_updating = false;
		}
		m_displayFeet = Feet(m_displayWidth->value());
		if(i < 0 || i >= m_plan.displays.size())
			return;
		OnAboutToChange();
		m_plan.displays[i].kind = m_displayKind->currentData().toString();
		m_plan.displays[i].width = m_displayFeet;
		DisplaysChanged();
	};
	connect(m_displayKind, QOverload<int>::of(&QComboBox::currentIndexChanged), this, changed);
	connect(m_displayWidth, &QDoubleSpinBox::editingFinished, this, changed);
	connect(m_preview, &DesignPreview::HullPicked, this, [this](const QVector3D& point, const QVector3D& normal, const QVector3D&) {
		OnDisplayPicked(point, normal);
	});
	RefreshDisplays();
	return box;
}

void DesignerWindow::RefreshDisplays()
{
	if(!m_displayList)
		return;
	const bool was = m_updating;
	m_updating = true;
	const int row = qMin(m_displayList->currentRow(), m_plan.displays.size() - 1);
	m_displayList->clear();
	for(const PlanDisplay& d : m_plan.displays)
	{
		auto feet = [this](double v) { return QString::number(Shown(v), 'f', 1) + (m_metric ? " m" : " ft"); };
		const DisplayPlane plane = m_plan.PlaneOf(d);
		const QString decks = plane.decks > 1 ? QString("decks %1 to %2").arg(plane.deck + 1).arg(plane.deck + plane.decks) : QString("deck %1").arg(plane.deck + 1);
		m_displayList->addItem(plane.whole ? QString("Viewscreen, whole wall, %1 x %2, %3").arg(feet(plane.width), feet(plane.height), decks)
				: QString("%1, %2 wide, %3").arg(DisplayTitle(d.kind), feet(plane.width), decks));
	}
	m_displayList->setCurrentRow(row);
	const double width = row >= 0 ? m_plan.displays.at(row).width : m_displayFeet;
	m_displayWidth->setSuffix(m_metric ? " m" : " ft");
	if(row >= 0)
		m_displayKind->setCurrentIndex(qMax(0, m_displayKind->findData(m_plan.displays.at(row).kind)));
	const bool view = m_displayKind->currentData().toString() == LiveViewKind;
	m_displayWidth->setSpecialValueText(view ? "Whole wall" : "");
	m_displayWidth->setRange(view ? 0 : Shown(1), Shown(40));
	m_displayWidth->setValue(Shown(width));
	m_displayStatus->clear();
	m_updating = was;
}

void DesignerWindow::DisplaysChanged()
{
	m_dirty = true;
	RefreshTitle();
	RefreshDisplays();
	RefreshBuildList();
	ShowPropsIn3D();
	if(m_designIsBlueprint)
		m_displayStatus->setText("Shown in the 3D view. Build the blueprint again to put this in it.");
}

void DesignerWindow::OnDisplayPicked(const QVector3D& point, const QVector3D& normal)
{
	if(!m_displayPlace || !m_displayPlace->isChecked() || !m_designIsBlueprint)
		return;
	if(!m_preview->LastPickInside())
	{
		m_displayStatus->setText("That is the outside of the hull: displays go inside. Press F6 to fly into the ship.");
		return;
	}
	// Back from the blueprint to the plan.
	AuMatrix4x4 turn;
	turn.LoadIdentity();
	if(!m_plan.IsBuilding())
		turn = QuarterTurnToFore();
	const AuPoint p = turn.UnProject(AuPoint(point.x(), point.y(), point.z()) - m_report.moved);
	AuPoint n = turn.UnProjectVector(AuPoint(normal.x(), normal.y(), normal.z()));
	// Upright on a wall and level on a floor, whatever the mesh's last digits say.
	if(std::fabs(n.z) < .02)
		n.z = 0;
	if(std::fabs(n.z) > .999)
		n = AuPoint(0, 0, n.z > 0 ? 1 : -1);
	n = n * (1 / std::sqrt(n.Dot(n)));
	PlanDisplay d;
	const int row = m_displayList->currentRow();
	if(row >= 0 && row < m_plan.displays.size())
		d = m_plan.displays.at(row);
	else
	{
		d.kind = m_displayKind->currentData().toString();
		d.width = m_displayFeet;
	}
	const double floor = m_plan.floorFeet / 2;
	d.deck = qBound(0, int(std::floor((p.z - floor + .3) / m_plan.deckFeet)), m_plan.Decks() - 1);
	const QPointF cell = (QPointF(p.x, p.y) - m_plan.CellPointToWorld(0, 0)) / m_plan.cellFeet;
	d.x = cell.x();
	d.y = cell.y();
	d.z = p.z - m_plan.DeckFloor(d.deck) - floor;
	d.nx = n.x;
	d.ny = n.y;
	d.nz = n.z;
	if(m_plan.DisplayRoom(d) < 0)
	{
		m_displayStatus->setText("There is no room of the plan there: click another spot.");
		return;
	}
	OnAboutToChange();
	if(row >= 0 && row < m_plan.displays.size())
		m_plan.displays[row] = d;
	else
	{
		m_plan.displays << d;
		RefreshDisplays();
		const bool was = m_updating;
		m_updating = true;
		m_displayList->setCurrentRow(m_plan.displays.size() - 1);
		m_updating = was;
	}
	DisplaysChanged();
}

QWidget* DesignerWindow::MakeDecalBox()
{
	QGroupBox* box = new QGroupBox("Decals: images and markings on the hull");
	m_decalBox = box;
	box->setAcceptDrops(true);
	box->installEventFilter(this);
	box->setToolTip("Drop an image file here to add it as a decal.");
	QVBoxLayout* layout = new QVBoxLayout(box);
	QLabel* help = new QLabel("An image laid over the hull, at most 256 pixels (bigger ones are made smaller). "
			"A transparent background leaves only the picture. Or a marking the game draws itself: the owner's "
			"empire flag, the empire's name, the ship's name or the captain's name. Add one, then click the 3D "
			"view of the built blueprint where it should go.");
	help->setWordWrap(true);
	layout->addWidget(help);
	QHBoxLayout* row = new QHBoxLayout;
	m_decalList = new QListWidget;
	m_decalList->setMaximumHeight(80);
	m_decalList->setToolTip("The decals of this plan. Pick one to change it. The Build list above can leave one out.");
	row->addWidget(m_decalList, 1);
	QVBoxLayout* listButtons = new QVBoxLayout;
	QPushButton* add = new QPushButton("Add image...");
	add->setToolTip("Pick an image file (PNG keeps a transparent background) for a new decal.");
	QPushButton* addMarking = new QPushButton("Add marking");
	addMarking->setToolTip("A marking the game draws with the owner's own flag or name. It is one flat panel "
			"(a flag 2/3 as high as it is wide, a name 1/4), so it lies square to the hull where it is placed "
			"and cannot wrap round it.");
	{
		QMenu* menu = new QMenu(addMarking);
		for(int k = 1; k <= 4; ++k)
		{
			DecalOptions d;
			d.marking = k;
			menu->addAction(DecalLabel(d), this, [this, k]() {
				DecalOptions d;
				d.marking = k;
				d.projection = DecalProjection::Flat;
				d.width = k == 1 ? 10.0 : 30.0;
				AddDecalEntry(d);
			});
		}
		addMarking->setMenu(menu);
	}
	QPushButton* remove = new QPushButton("Remove");
	remove->setToolTip("Takes the decal picked in the list away.");
	listButtons->addWidget(add);
	listButtons->addWidget(addMarking);
	listButtons->addWidget(remove);
	listButtons->addStretch();
	row->addLayout(listButtons);
	layout->addLayout(row);

	m_decalForm = new QWidget;
	QFormLayout* form = new QFormLayout(m_decalForm);
	form->setContentsMargins(0, 0, 0, 0);
	m_decalPlace = new QPushButton("Place: click the 3D view");
	m_decalPlace->setCheckable(true);
	m_decalPlace->setToolTip("While this is down, a click on the hull in the 3D view puts the decal's centre "
			"there. Dragging still turns the view. Inside the design (View, Fly through the 3D view), a click on a "
			"wall, floor or ceiling puts the decal on it, projected flat.");
	form->addRow(m_decalPlace);
	m_decalProjection = new QComboBox;
	m_decalProjection->addItem("Wrap round the hull", "wrap");
	m_decalProjection->addItem("Flat, like a projector", "flat");
	m_decalProjection->setToolTip("Wrap: round the hull's long axis, so the image keeps its width round a curved "
			"hull (good for ships). Flat: straight along one direction (good for flat sides and buildings); it "
			"stretches on steep slopes.");
	form->addRow("Projection", m_decalProjection);
	m_decalFrom = new QComboBox;
	for(int i = 0; i < kDecalSideCount; ++i)
		m_decalFrom->addItem(kDecalSides[i].label);
	m_decalFrom->addItem("Square to the surface");
	m_decalFrom->setToolTip("Which way the image is projected onto the hull. A click on the 3D view picks the "
			"side nearest to the way the hull faces there; pick Square to the surface to follow it exactly.");
	form->addRow("From", m_decalFrom);
	m_decalWidth = new QDoubleSpinBox;
	m_decalWidth->setRange(0.5, 2000);
	m_decalWidth->setDecimals(1);
	m_decalWidth->setSuffix(" ft");
	m_decalWidth->setToolTip("How wide the image is; its height follows from its shape.");
	form->addRow("Width", m_decalWidth);
	m_decalRotate = new QDoubleSpinBox;
	m_decalRotate->setRange(-360, 360);
	m_decalRotate->setDecimals(0);
	m_decalRotate->setSuffix(" deg");
	m_decalRotate->setToolTip("Turns the image anticlockwise, as seen looking at it.");
	form->addRow("Rotate", m_decalRotate);
	m_decalMirror = new QCheckBox("Mirror the image");
	m_decalMirror->setToolTip("Not for markings: the game writes names and draws flags the right way round.");
	form->addRow(m_decalMirror);
	m_decalSides = new QComboBox;
	m_decalSides->addItem("One side", "one");
	m_decalSides->addItem("Both sides, reading the right way", "both");
	m_decalSides->addItem("Both sides, mirror image", "both-mirrored");
	m_decalSides->setToolTip("A copy on the other side (port and starboard). Reading the right way suits text and "
			"logos; a mirror image suits arrows and stripes that should point the same way on both sides. A "
			"marking reads the right way on both either way; a mirror image only turns its copy the other way.");
	form->addRow("Sides", m_decalSides);
	m_decalSelfLit = new QDoubleSpinBox;
	m_decalSelfLit->setRange(0, 1);
	m_decalSelfLit->setSingleStep(.05);
	m_decalSelfLit->setToolTip("How much the decal lights itself, from 0 (only lit by the sun) to 1.");
	form->addRow("Self-lit", m_decalSelfLit);
	m_decalOpacity = new QDoubleSpinBox;
	m_decalOpacity->setRange(.05, 1);
	m_decalOpacity->setSingleStep(.05);
	m_decalOpacity->setToolTip("Below 1 the hull shows through the decal. An image with soft edges is blended "
			"either way.");
	form->addRow("Opacity", m_decalOpacity);
	layout->addWidget(m_decalForm);
	m_decalStatus = new QLabel;
	m_decalStatus->setWordWrap(true);
	layout->addWidget(m_decalStatus);

	connect(m_decalList, &QListWidget::currentRowChanged, this, [this](int) {
		if(!m_updating)
			RefreshDecals();
	});
	connect(add, &QPushButton::clicked, this, [this]() {
		const QString file = QFileDialog::getOpenFileName(this, "A decal image", StartFolder(Folder_Image),
				"Images (*.png *.jpg *.jpeg *.bmp *.gif *.webp)");
		if(file.isEmpty())
			return;
		RememberFolder(Folder_Image, file);
		AddDecalImage(file);
	});
	connect(remove, &QPushButton::clicked, this, [this]() {
		const int i = m_decalList->currentRow();
		if(i < 0 || i >= m_plan.decals.size())
			return;
		OnAboutToChange();
		m_plan.decals.removeAt(i);
		m_dirty = true;
		RefreshTitle();
		RefreshDecals();
		RefreshBuildList();
		ReapplyDecals(false);
	});
	connect(m_decalPlace, &QPushButton::toggled, this, [this](bool on) {
		if(on && !m_designIsBlueprint)
		{
			m_decalPlace->setChecked(false);
			m_decalStatus->setText("Build the blueprint first: the decal is placed on the built hull.");
			return;
		}
		if(on && m_displayPlace)
			m_displayPlace->setChecked(false);
		m_preview->SetPicking(on);
		// Inside the design (flying through it), a click meets the rooms'
		// walls before the hull: the decal goes on the wall clicked.
		m_preview->SetPickRooms(on);
	});
	connect(m_preview, &DesignPreview::HullPicked, this, &DesignerWindow::OnDecalPicked);
	auto changed = [this]() {
		if(m_updating)
			return;
		DecalFormToPlan();
	};
	connect(m_decalProjection, QOverload<int>::of(&QComboBox::currentIndexChanged), this, changed);
	connect(m_decalFrom, QOverload<int>::of(&QComboBox::currentIndexChanged), this, changed);
	connect(m_decalSides, QOverload<int>::of(&QComboBox::currentIndexChanged), this, changed);
	connect(m_decalMirror, &QCheckBox::toggled, this, changed);
	for(QDoubleSpinBox* spin : { m_decalWidth, m_decalRotate, m_decalSelfLit, m_decalOpacity })
		connect(spin, &QDoubleSpinBox::editingFinished, this, changed);
	RefreshDecals();
	return box;
}

void DesignerWindow::AddDecalImage(const QString& file)
{
	DecalOptions d;
	d.image = QFileInfo(file).absoluteFilePath();
	d.projection = m_plan.IsBuilding() ? DecalProjection::Flat : DecalProjection::Wrap;
	AddDecalEntry(d);
}

void DesignerWindow::AddDecalEntry(const DecalOptions& d)
{
	OnAboutToChange();
	m_plan.decals << d;
	m_dirty = true;
	RefreshTitle();
	RefreshDecals();
	m_decalList->setCurrentRow(m_plan.decals.size() - 1);
	if(!ReapplyDecals(true))
		return;
	RefreshBuildList();
	if(m_designIsBlueprint)
		m_decalPlace->setChecked(true);
}

static const QStringList kDecalImageSuffixes = { "png", "jpg", "jpeg", "bmp", "gif", "webp" };
static const QStringList kPlanSuffixes = { "json", "soh" };

QString DesignerWindow::DroppedFile(const QMimeData* data, const QStringList& suffixes)
{
	if(!data || !data->hasUrls())
		return QString();
	for(const QUrl& url : data->urls())
	{
		if(!url.isLocalFile())
			continue;
		const QString file = url.toLocalFile();
		if(suffixes.contains(QFileInfo(file).suffix().toLower()) && QFileInfo(file).isFile())
			return file;
	}
	return QString();
}

void DesignerWindow::dragEnterEvent(QDragEnterEvent* event)
{
	if(!DroppedFile(event->mimeData(), kPlanSuffixes).isEmpty())
		event->acceptProposedAction();
}

void DesignerWindow::dragMoveEvent(QDragMoveEvent* event)
{
	if(!DroppedFile(event->mimeData(), kPlanSuffixes).isEmpty())
		event->acceptProposedAction();
}

void DesignerWindow::dropEvent(QDropEvent* event)
{
	const QString file = DroppedFile(event->mimeData(), kPlanSuffixes);
	if(file.isEmpty())
		return;
	event->acceptProposedAction();
	// Out of the drop first: the file manager waits until the drop returns.
	QTimer::singleShot(0, this, [this, file]() { OpenDropped(file); });
}

bool DesignerWindow::eventFilter(QObject* watched, QEvent* event)
{
	if(watched == m_decalBox && m_decalBox)
	{
		if(event->type() == QEvent::DragEnter || event->type() == QEvent::DragMove)
		{
			QDragMoveEvent* drag = static_cast<QDragMoveEvent*>(event);
			if(!DroppedFile(drag->mimeData(), kDecalImageSuffixes).isEmpty())
			{
				drag->acceptProposedAction();
				return true;
			}
			// Not an image: let the window take it (a plan dropped on the box).
			return false;
		}
		if(event->type() == QEvent::Drop)
		{
			QDropEvent* drop = static_cast<QDropEvent*>(event);
			const QString file = DroppedFile(drop->mimeData(), kDecalImageSuffixes);
			if(!file.isEmpty())
			{
				drop->acceptProposedAction();
				QTimer::singleShot(0, this, [this, file]() { AddDecalImage(file); });
				return true;
			}
			return false;
		}
	}
	return QMainWindow::eventFilter(watched, event);
}

void DesignerWindow::OpenDropped(const QString& fileName)
{
	const bool blueprint = fileName.endsWith(".soh", Qt::CaseInsensitive);
	QString text = blueprint
			? QString("Open the blueprint %1 as a new plan?").arg(QFileInfo(fileName).fileName())
			: QString("Open the plan %1?").arg(QFileInfo(fileName).fileName());
	if(m_dirty)
		text += "\n\nThe changes to the plan open now are not saved and will be lost.";
	if(QMessageBox::question(this, "Shipgen designer", text, QMessageBox::Open | QMessageBox::Cancel,
			QMessageBox::Open) != QMessageBox::Open)
		return;
	if(blueprint)
		OpenBlueprint(fileName);
	else
		OpenPlan(fileName);
}

void DesignerWindow::RefreshDecals()
{
	if(!m_decalList)
		return;
	const bool was = m_updating;
	m_updating = true;
	int row = m_decalList->currentRow();
	m_decalList->clear();
	for(const DecalOptions& d : m_plan.decals)
		m_decalList->addItem(QString("%1  (%2 ft%3%4)").arg(DecalLabel(d)).arg(d.width, 0, 'f', 0)
				.arg(d.marking ? QString() : ", " + DecalProjectionName(d.projection))
				.arg(d.haveAim ? QString() : QString(", not placed yet")));
	if(row >= m_plan.decals.size())
		row = m_plan.decals.size() - 1;
	if(row < 0 && !m_plan.decals.isEmpty())
		row = 0;
	m_decalList->setCurrentRow(row);
	m_decalForm->setEnabled(row >= 0);
	if(row >= 0)
	{
		const DecalOptions& d = m_plan.decals.at(row);
		m_decalProjection->setCurrentIndex(d.projection == DecalProjection::Wrap ? 0 : 1);
		int from = kDecalSideCount;
		for(int i = 0; i < kDecalSideCount; ++i)
			if(qAbs(d.fromX - kDecalSides[i].x) < 1e-6 && qAbs(d.fromY - kDecalSides[i].y) < 1e-6
					&& qAbs(d.fromZ - kDecalSides[i].z) < 1e-6)
				from = i;
		m_decalFrom->setCurrentIndex(from);
		m_decalSides->setCurrentIndex(m_decalSides->findData(DecalSidesName(d.sides)));
		m_decalWidth->setValue(Shown(d.width));
		m_decalRotate->setValue(d.rotate);
		m_decalMirror->setChecked(d.mirror);
		m_decalSelfLit->setValue(d.selfLit);
		m_decalOpacity->setValue(d.opacity);
		// A marking is one flat panel the game draws the right way round.
		m_decalProjection->setEnabled(!d.marking);
		m_decalMirror->setEnabled(!d.marking);
	}
	else
		m_decalPlace->setChecked(false);
	m_updating = was;
}

void DesignerWindow::DecalFormToPlan()
{
	const int row = m_decalList->currentRow();
	if(row < 0 || row >= m_plan.decals.size())
		return;
	OnAboutToChange();
	DecalOptions& d = m_plan.decals[row];
	DecalProjectionFromName(m_decalProjection->currentData().toString(), d.projection);
	const int from = m_decalFrom->currentIndex();
	if(from >= 0 && from < kDecalSideCount)
	{
		d.fromX = kDecalSides[from].x;
		d.fromY = kDecalSides[from].y;
		d.fromZ = kDecalSides[from].z;
	}
	DecalSidesFromName(m_decalSides->currentData().toString(), d.sides);
	d.width = Feet(m_decalWidth->value());
	d.rotate = m_decalRotate->value();
	d.mirror = m_decalMirror->isChecked();
	d.selfLit = m_decalSelfLit->value();
	d.opacity = m_decalOpacity->value();
	m_dirty = true;
	RefreshTitle();
	RefreshDecals();
	RefreshBuildList();
	ReapplyDecals(true);
}

void DesignerWindow::OnDecalPicked(const QVector3D& point, const QVector3D& normal, const QVector3D& toward)
{
	Q_UNUSED(toward);
	const int row = m_decalList ? m_decalList->currentRow() : -1;
	if(!m_decalPlace || !m_decalPlace->isChecked() || row < 0 || row >= m_plan.decals.size())
		return;
	OnAboutToChange();
	DecalOptions& d = m_plan.decals[row];
	// Kept as if the volume grid fit had not moved the design (the build adds it).
	d.haveAim = true;
	d.aimX = point.x() - m_report.volumeShiftX;
	d.aimY = point.y() - m_report.volumeShiftY;
	d.aimZ = point.z() - m_report.volumeShiftZ;
	// On a room's wall, floor or ceiling (inside), or on the hull. Inside, the
	// image is projected flat onto the surface clicked.
	d.inside = m_preview->LastPickInside();
	if(d.inside && d.projection == DecalProjection::Wrap)
		d.projection = DecalProjection::Flat;
	if(m_decalFrom->currentIndex() == kDecalSideCount)
	{
		// Square to the surface.
		d.fromX = normal.x();
		d.fromY = normal.y();
		d.fromZ = normal.z();
	}
	else
	{
		// The side nearest to the way the hull faces there.
		int best = 0;
		double bestDot = -2;
		for(int i = 0; i < kDecalSideCount; ++i)
		{
			const double dot = normal.x() * kDecalSides[i].x + normal.y() * kDecalSides[i].y + normal.z() * kDecalSides[i].z;
			if(dot > bestDot)
			{
				bestDot = dot;
				best = i;
			}
		}
		d.fromX = kDecalSides[best].x;
		d.fromY = kDecalSides[best].y;
		d.fromZ = kDecalSides[best].z;
	}
	// With "Mirror port and starboard" on, a decal or marking placed off the
	// centre line gets its copy on the other side (the user, 2026-12-01): a
	// marking reading the right way, an image as a mirror image, as the rest
	// of the plan is mirrored. On the centre line it stays one.
	if(m_mirror && m_mirror->isChecked() && m_design)
	{
		if(DecalOnCentreLine(*m_design, d))
			d.sides = DecalSides::One;
		else if(d.sides == DecalSides::One)
			d.sides = d.marking ? DecalSides::Both : DecalSides::BothMirrored;
	}
	m_dirty = true;
	RefreshTitle();
	RefreshDecals();
	ReapplyDecals(true);
}

bool DesignerWindow::ReapplyDecals(bool ask)
{
	if(!m_design || !m_designIsBlueprint)
	{
		if(m_decalStatus)
			m_decalStatus->setText(m_plan.decals.isEmpty() ? QString()
					: QString("Build the blueprint to see the decals and place them."));
		return true;
	}
	const int facesBefore = DesignFaceCount(*m_design);
	RemoveDecals(*m_design);
	DecalsApplied applied;
	if(!m_plan.buildLeaveOut.contains("decals"))
		applied = ApplyDecals(*m_design, DecalsMoved(m_plan.decals, m_report.volumeShiftX, m_report.volumeShiftY,
				m_report.volumeShiftZ));
	const int faces = DesignFaceCount(*m_design);
	const double size = DesignSizePercent(*m_design);
	const bool overFaces = applied.faces > 0 && m_plan.maxFaces > 0 && m_report.hullFaces + applied.faces > m_plan.maxFaces;
	if(ask && faces > facesBefore && (overFaces || size > 100))
	{
		const QString why = size > 100
				? QString("The blueprint would be at %1 % of the game's size limit.").arg(size, 0, 'f', 0)
				: QString("The decals add %1 faces; with the hull's %2 that is over the face budget of %3.")
						.arg(applied.faces).arg(m_report.hullFaces).arg(m_plan.maxFaces);
		if(QMessageBox::question(this, "Shipgen designer", why + "\n\nKeep the change anyway?",
				QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel) != QMessageBox::Yes)
		{
			// Back to the plan before the change, keeping the built blueprint.
			if(!m_undo.isEmpty())
				m_plan = m_undo.takeLast();
			RefreshDecals();
			RefreshBuildList();
			ReapplyDecals(false);
			return false;
		}
	}
	QStringList lines;
	if(applied.parts)
		lines << QString("Decals: %1 faces. The blueprint has %2 faces and is at %3 % of the game's size limit.")
				.arg(applied.faces).arg(faces).arg(size, 0, 'f', 1);
	lines << applied.warnings;
	m_decalStatus->setText(lines.join("\n"));
	m_preview->SetDesign(m_design, false);
	return true;
}

// The user's default textures (Rooms step, "Save as my defaults") on a new
// or generated plan: for walls, floors, ceilings and doors, -1 (the usual
// look) where none is saved.
void DesignerWindow::ApplyMyTextures(TriPlan& plan) const
{
	QSettings settings;
	plan.wallTex = settings.value("designer/defaultWallTex", plan.wallTex).toInt();
	plan.floorTex = settings.value("designer/defaultFloorTex", plan.floorTex).toInt();
	plan.ceilingTex = settings.value("designer/defaultCeilingTex", plan.ceilingTex).toInt();
	plan.doorTex = settings.value("designer/defaultDoorTex", plan.doorTex).toInt();
}

void DesignerWindow::SetPlan(const TriPlan& plan)
{
	m_plan = plan;
	m_undo.clear();
	m_redo.clear();
	m_view->SetPlan(&m_plan);
	m_hullShaped = false;
	RefreshAll();
	ShapeNow();		// Always, whether redrawing while drawing or not.
	m_preview->FrameAll();
}

bool DesignerWindow::OpenPlan(const QString& fileName)
{
	TriPlan plan;
	QString error;
	if(!plan.Load(fileName, error))
	{
		QMessageBox::warning(this, "Shipgen designer", error);
		return false;
	}
	SetPlan(plan);
	m_planFile = fileName;
	RememberFolder(Folder_Plan, fileName);
	m_dirty = false;
	RefreshTitle();
	return true;
}

void DesignerWindow::RefreshTitle()
{
	const QString file = m_planFile.isEmpty() ? QString("unsaved") : QFileInfo(m_planFile).fileName();
	setWindowTitle(QString("Shipgen designer %1 - %2 (%3)%4%5").arg(SHIPGEN_VERSION, m_plan.name, file, m_dirty ? " *" : "",
			m_plan.IsFighter() ? "  [fighter mode - experimental]" : m_plan.IsBuilding() ? "  [building]" : ""));
}

void DesignerWindow::RefreshAll()
{
	RefreshBrushInfo();
	m_updating = true;
	m_name->setText(m_plan.name);
	m_template->setCurrentIndex(qMax(0, m_template->findData(m_plan.templateKey)));
	m_ftl->setCurrentIndex(qMax(0, m_ftl->findData(m_plan.ftlDrive)));
	m_maneuver->setCurrentIndex(qMax(0, m_maneuver->findData(m_plan.maneuverDrive)));
	m_hullType->setCurrentIndex(qMax(0, m_hullType->findData(m_plan.streamline)));
	m_station->setChecked(m_plan.station);
	m_noShields->setChecked(m_plan.leaveOut.contains("shield"));
	m_noWeapons->setChecked(m_plan.leaveOut.contains("firecontrol"));
	m_fireControl->setCurrentIndex(qMax(0, m_fireControl->findData(m_plan.fireControlModule)));
	m_fireControl->setEnabled(m_plan.IsBuilding() || !m_noWeapons->isChecked());
	m_noTransporter->setChecked(m_plan.leaveOut.contains("transporter"));
	ApplyUnits();
	m_cellFeet->setValue(Shown(m_plan.cellFeet));
	m_deckFeet->setValue(Shown(m_plan.deckFeet));
	m_floorFeet->setValue(Shown(m_plan.floorFeet));
	m_width->setValue(m_plan.Width());
	m_depth->setValue(m_plan.Depth());
	m_skin->setValue(Shown(m_plan.skinFeet));
	m_smoothing->setValue(m_plan.smoothing);
	m_maxFaces->setValue(m_plan.maxFaces);
	m_panels->setValue(m_plan.panels);
	m_modelHull->setChecked(m_plan.model.asHull);
	m_modelHull->setVisible(m_plan.model.IsSet());
	m_modelHullShape->setCurrentIndex(m_plan.model.sharp ? 0 : 1);
	m_modelHullShape->setVisible(m_plan.model.IsSet());
	m_modelHullShapeLabel->setVisible(m_plan.model.IsSet());
	m_modelHullShape->setEnabled(m_plan.model.asHull);
	m_modelHullFrom->setCurrentIndex(qMax(0, m_modelHullFrom->findData(m_plan.model.hullFrom)));
	m_modelHullFrom->setVisible(m_plan.model.IsSet());
	m_modelHullFromLabel->setVisible(m_plan.model.IsSet());
	m_modelHullFrom->setEnabled(m_plan.model.asHull && m_plan.model.sharp);
	m_modelFillHollow->setChecked(m_plan.model.fillHollow);
	m_modelFillHollow->setVisible(m_plan.model.IsSet());
	m_modelFillHollow->setEnabled(m_plan.model.asHull && m_plan.model.sharp);
	if(m_plan.model.IsSet())
		m_modelHull->setText(QString("Use the 3D model as the hull (%1)").arg(QFileInfo(m_plan.model.file).fileName()));
	m_slopedDecks->setChecked(m_plan.slopedDecks);
	m_roofsWalkable->setChecked(m_plan.roofsWalkable);
	m_hullStyle->setCurrentIndex(qMax(0, m_hullStyle->findData(m_plan.hullStyle)));
	m_hullDoorExit->setCurrentIndex(qMax(0, m_hullDoorExit->findData(m_plan.hullDoorExit)));
	m_windowSill->setValue(Shown(m_plan.windowSillFeet));
	m_windowTop->setValue(Shown(m_plan.windowTopFeet));
	m_joinWindows->setChecked(m_plan.joinWindows);
	m_shipWallTex->setCurrentIndex(qMax(0, m_shipWallTex->findData(m_plan.wallTex)));
	m_shipFloorTex->setCurrentIndex(qMax(0, m_shipFloorTex->findData(m_plan.floorTex)));
	m_shipCeilingTex->setCurrentIndex(qMax(0, m_shipCeilingTex->findData(m_plan.ceilingTex)));
	m_shipDoorTex->setCurrentIndex(qMax(0, m_shipDoorTex->findData(m_plan.doorTex)));
	m_shipInteriorStyle->setCurrentIndex(qMax(0, m_shipInteriorStyle->findData(m_plan.interiorStyle)));
	m_shipShapes->setChecked(m_plan.interiorShapes);
	m_flatWindows->setChecked(m_plan.flatWindows);
	m_hullWindows->setChecked(m_plan.windowStyle == "hull");
	m_hullWindowGlass->setCurrentIndex(qMax(0, m_hullWindowGlass->findData(m_plan.hullWindowGlass)));
	m_windowLining->setChecked(m_plan.windowLining);
	UpdateWindowHelp();
	m_shieldColourNow = m_plan.shieldColour;
	m_shieldColour->setText(m_shieldColourNow.name());
	m_shieldColour->setStyleSheet(QString("background-color: %1; color: %2").arg(m_shieldColourNow.name(),
			m_shieldColourNow.lightness() > 128 ? "black" : "white"));
	m_shieldOpacity->setValue(m_plan.shieldOpacity * 100.0);
	m_bridgeStyle->setCurrentIndex(qMax(0, m_bridgeStyle->findData(m_plan.bridgeStyle)));
	m_deskPosture->setCurrentIndex(m_plan.deskStanding ? 1 : 0);
	m_consoleHolo->setChecked(m_plan.consoleHolo || m_plan.StationStyle() == "holographic");
	m_statusDisplays->setChecked(m_plan.statusDisplays);
	m_directionSigns->setChecked(m_plan.directionSigns);
	m_volumeGrid->setChecked(m_plan.volumeGrid);
	m_panelLines->setCurrentIndex(qMax(0, m_panelLines->findData(m_plan.panelLines)));
	m_ceilingLights->setCurrentIndex(qMax(0, m_ceilingLights->findData(m_plan.ceilingLights)));
	m_lightColourNow = m_plan.lightColour;
	m_lightStrength->setValue(m_plan.lightStrength);
	m_lightRoomsDim->setChecked(m_plan.lightRoomsDim);
	m_lightColour->setText(m_lightColourNow.name());
	m_lightColour->setStyleSheet(QString("background-color: %1; color: %2").arg(m_lightColourNow.name(),
			m_lightColourNow.lightness() > 128 ? "black" : "white"));
	m_deckPlans->setChecked(m_plan.deckPlans);
	m_holoDisplays->setCurrentIndex(qMax(0, m_holoDisplays->findData(m_plan.holoDisplays)));
	m_holoMap->setCurrentIndex(qMax(0, m_holoMap->findData(m_plan.holoMap)));
	m_holoNavPlace->setCurrentIndex(qMax(0, m_holoNavPlace->findData(m_plan.holoNavPlace)));
	m_holoSensorPlace->setCurrentIndex(qMax(0, m_holoSensorPlace->findData(m_plan.holoSensorPlace)));
	m_holoNavPlace->setEnabled(m_plan.holoMap == "nav" || m_plan.holoMap == "both");
	m_holoSensorPlace->setEnabled(m_plan.holoMap == "sensors" || m_plan.holoMap == "both");
	m_deskHeight->setValue(Shown(m_plan.DeskTopFeet()));
	m_canopyInside->setCurrentIndex(m_plan.canopyOpen ? 1 : 0);
	m_pilotEye->setValue(Shown(m_plan.PilotEye()));
	m_deskPosture->setEnabled(IsDeskBridgeStyle(m_plan.StationStyle()));
	m_deskHeight->setEnabled(IsDeskBridgeStyle(m_plan.StationStyle()));
	m_consoleHolo->setEnabled(IsDeskBridgeStyle(m_plan.StationStyle()) && m_plan.StationStyle() != "holographic");
	m_fighter->setChecked(m_plan.IsFighter());
	m_planKind->setCurrentIndex(qMax(0, m_planKind->findData(m_plan.IsBuilding() ? "building" : m_plan.IsFighter()
			? "fighter" : m_plan.station ? "station" : "ship")));
	m_fighterBanner->setVisible(m_plan.IsFighter());
	// A fighter's ceiling glass starts as a canopy, as the build makes it.
	if(m_plan.IsFighter() && m_skylightShape->currentData().toString().isEmpty())
	{
		m_skylightShape->setCurrentIndex(m_skylightShape->findData("canopy"));
		m_skylightShape->setProperty("forFighter", true);
	}
	else if(!m_plan.IsFighter() && m_skylightShape->property("forFighter").toBool())
	{
		m_skylightShape->setCurrentIndex(m_skylightShape->findData(""));
		m_skylightShape->setProperty("forFighter", false);
	}
	m_updating = false;
	RefreshBuilding();
	RefillRoomTypes();
	RefreshDecks();
	RefreshRooms();
	RefreshPalette();
	RefreshCrew();
	RefreshBuildList();
	RefreshVolumeBox();
	RefreshDisplays();
	ShowPropsIn3D();
	RefreshDecals();
	ApplyDrawMode();
	RefreshTitle();
}

void DesignerWindow::RefreshDecks()
{
	m_updating = true;
	m_deck->setMaximum(m_plan.Decks());
	m_deck->setValue(m_view->Deck() + 1);
	m_deckLabel->setText(QString("of %1").arg(m_plan.Decks()));
	m_updating = false;
}

void DesignerWindow::UpdateStairStyle()
{
	if(!m_stairKind)
		return;
	const QString kind = m_stairKind->currentData().toString(), slope = m_stairSlope->currentData().toString();
	m_view->SetStairStyle(kind, m_stairWidth->value(), slope);
	const int n = m_plan.StairCells(kind, slope);
	const double run = n * m_plan.cellFeet;
	const double degrees = atan2(m_plan.deckFeet, run) * 180.0 / M_PI;
	const QString info = QString("%1 cells long (%2 ft) and %3 wide, about %4 degrees, and a landing cell.")
			.arg(n).arg(run, 0, 'f', 0).arg(m_stairWidth->value()).arg(degrees, 0, 'f', 0);
	m_stairInfo->setText(m_metric ? MetricText(info) : info);
}

void DesignerWindow::RefreshRooms()
{
	UpdateStairStyle();
	m_updating = true;
	const int row = m_rooms->currentRow();
	m_rooms->clear();
	for(const PlanRoom& r : m_plan.rooms)
		m_rooms->addItem(new QListWidgetItem(Swatch(r.colour), QString("%1  (%2)").arg(r.label, r.type)));
	if(!m_plan.rooms.isEmpty())
		m_rooms->setCurrentRow(qBound(0, row, m_plan.rooms.size() - 1));
	m_updating = false;
	OnRoomSelected(m_rooms->currentRow());
	RefillWeaponStations();
}

void DesignerWindow::RefreshPalette()
{
	m_updating = true;
	const int row = m_palette->currentRow();
	m_palette->clear();
	for(int i = 0; i < m_plan.palette.size(); ++i)
	{
		const PlanPaint& p = m_plan.palette.at(i);
		QString text = p.name.isEmpty() ? p.colour.name() : p.name;
		if(p.theme >= 0)
			text += QString("  (empire colour %1)").arg(p.theme + 1);
		if(i == 0)
			text += "  - base coat";
		if(p.livery)
			text += "  (L: livery)";
		if(p.HasFinish())
			text += "  (F: finish)";
		if(p.HasTexture())
		{
			QString what = QFileInfo(p.texFile).fileName();
			ProcTex tex;
			QString unused;
			if(IsProcTexSpec(p.texFile) && ParseProcTex(p.texFile, tex, unused))
				what = "procedural " + tex.kind;
			if(p.texLib >= 0)
			{
				const int at = m_texLib ? m_texLib->findData(p.texLib) : -1;
				what = at >= 0 ? m_texLib->itemText(at) : QString("texture %1").arg(p.texLib);
			}
			text += "  (T: " + what + ")";
		}
		QIcon icon = Swatch(p.colour);
		if(p.texLib >= 0 && !GameTextureIcon(p.texLib).isNull())
			icon = GameTextureIcon(p.texLib);
		else if(!p.texFile.isEmpty())
		{
			QImage image;
			QString unused;
			if(IsProcTexSpec(p.texFile))
				LoadPaintImage(p.texFile, image, unused);
			else
				image.load(p.texFile);
			if(!image.isNull())
				icon = QIcon(QPixmap::fromImage(image.scaled(32, 32, Qt::IgnoreAspectRatio, Qt::SmoothTransformation)));
		}
		QListWidgetItem* item = new QListWidgetItem(icon, text);
		if(p.HasFinish())
			item->setToolTip("Finish: " + FinishSummary(p));
		m_palette->addItem(item);
	}
	m_palette->setCurrentRow(qBound(0, row, m_plan.palette.size() - 1));
	m_updating = false;
	OnColourSelected(m_palette->currentRow());
}

void DesignerWindow::ApplyDrawMode()
{
	switch(m_steps->currentIndex())
	{
	case StepShip:
		m_view->SetMode(PlanView::HullMode);
		break;
	case StepHull:
		m_view->SetMode(m_hullTool->currentData().toString() == "lines" ? PlanView::LineMode : PlanView::HullMode);
		break;
	case StepRooms:
	{
		const QString tool = m_roomTool->currentData().toString();
		static const QHash<QString, PlanView::Mode> modes = {
			{ "doors", PlanView::DoorMode }, { "innerWindows", PlanView::DoorMode }, { "balconies", PlanView::DoorMode },
			{ "openings", PlanView::DoorMode }, { "shields", PlanView::DoorMode }, { "shieldDoors", PlanView::DoorMode },
			{ "ladders", PlanView::LadderMode }, { "windows", PlanView::WindowMode },
			{ "groundParking", PlanView::GroundParkingMode }, { "spaceParking", PlanView::SpaceParkingMode },
			{ "stairs", PlanView::StairMode }, { "contrails", PlanView::ContrailMode }, { "weapons", PlanView::WeaponMode },
			{ "skylights", PlanView::SkylightMode }, { "spacecraftParking", PlanView::SpacecraftParkingMode },
			{ "rocketParking", PlanView::RocketParkingMode },
			{ "waterParking", PlanView::WaterParkingMode }, { "areas", PlanView::AreaMode }, { "props", PlanView::PropMode },
			{ "pieces", PlanView::PieceMode },
			{ "vehicleParking", PlanView::VehicleParkingMode },
			{ "launchers", PlanView::LauncherMode }, { "recoveries", PlanView::RecoveryMode },
			{ "ceilingHatches", PlanView::HatchMode }, { "floorHatches", PlanView::HatchMode } };
		m_view->SetHatchFloor(tool == "floorHatches");
		// The door tool puts in doors, windows between rooms or balconies.
		m_view->SetDoorKind(tool == "innerWindows" ? "window" : tool == "balconies" ? "balcony" : tool == "openings" ? "open"
				: tool == "shields" ? "shield" : tool == "shieldDoors" ? "shieldDoor" : "");
		m_view->SetMode(modes.value(tool, PlanView::RoomMode));
		m_emitterRow->setVisible(tool == "contrails");
		m_weaponRow->setVisible(tool == "weapons");
		if(tool == "weapons")
			RefillWeaponStations();
		m_skylightRow->setVisible(tool == "skylights");
		m_wallWindowRow->setVisible(tool == "windows");
		m_toolInfo->setText(WallToolText(tool));
		m_toolInfo->setVisible(!m_toolInfo->text().isEmpty());
		UpdateWindowHelp();
		m_areaRow->setVisible(tool == "areas");
		m_propRow->setVisible(tool == "props");
		m_pieceRow->setVisible(tool == "pieces");
		m_vehicleRow->setVisible(tool == "vehicleParking");
	}
		break;
	case StepCrew:
	{
		const QString tool = m_crewTool->currentData().toString();
		m_view->SetMode(tool == "berths" ? PlanView::BerthMode : tool == "pads" ? PlanView::PadMode
				: tool == "holograms" ? PlanView::HoloMode
				: tool == "paths" ? PlanView::PathMode : PlanView::StationMode);
		m_stationRow->setVisible(tool == "stations");
		m_berthRow->setVisible(tool == "berths");
		m_holoRow->setVisible(tool == "holograms");
	}
		break;
	case StepPaint:
		m_view->SetMode(PlanView::PaintMode);
		break;
	default:
		m_view->SetMode(PlanView::RoomMode);
		break;
	}
}

void DesignerWindow::ShowStep(int step)
{
	m_steps->setCurrentIndex(qBound(0, step, m_steps->count() - 1));
}

void DesignerWindow::FrameView()
{
	m_view->FitToWindow();
	m_preview->FrameAll();
}

void DesignerWindow::SetDeck(int deck)
{
	m_view->SetDeck(deck);
	RefreshDecks();
}

void DesignerWindow::OnStepChanged(int step)
{
	ApplyDrawMode();
	if(step != StepPaint && m_brushOn && m_brushOn->isChecked())
		m_brushOn->setChecked(false);
	if(step == StepPaint)
		RefreshBrushInfo();
	if(step == StepCrew)
		RefreshCrew();
	if(step == StepBuild)
	{
		RefreshBuildList();
		RefreshBerthBanners();
		RefreshStats();
		if(m_design)
		{
			m_preview->SetHullOpacity(0.25f);
			m_preview->SetDesign(m_design, false);
		}
		return;
	}
	m_preview->SetHullOpacity(step == StepRooms || step == StepCrew ? 0.35f : 0.9f);
	// The hull does not depend on the step: shaped again only when the view
	// shows the blueprint (from the build step) or nothing, or is out of date.
	if(!m_design || m_designIsBlueprint || (m_shapeStale && m_autoRedraw))
		ShapeSoon();
	else if(m_shapeStale)
		m_status->setText("The 3D view is out of date: press F5 to redraw it.");
}

void DesignerWindow::OnDeckChanged(int deck)
{
	if(m_updating)
		return;
	m_view->SetDeck(deck - 1);
}

void DesignerWindow::OnAboutToChange()
{
	m_undo << m_plan;
	if(m_undo.size() > 100)
		m_undo.removeFirst();
	m_redo.clear();
}

void DesignerWindow::RefillWeaponStations()
{
	if(!m_weaponBay)
		return;
	const int keep = m_weaponBay->currentData().toInt();
	const bool blocked = m_weaponBay->blockSignals(true);
	m_weaponBay->clear();
	int pick = -1, firstFree = -1;
	for(const PlanStation& st : m_plan.stations)
	{
		if(st.type != "firecontrol" || st.bay <= 0)
			continue;
		QString bayType = "the ship's bay type";
		for(const QPair<int, QString>& choice : FireControlModules())
			if(choice.first == st.module)
				bayType = choice.second;
		const int emitter = m_plan.EmitterOfBay(st.bay);
		m_weaponBay->addItem(QString("Bay %1: %2, deck %3%4").arg(st.bay).arg(bayType).arg(st.deck + 1)
				.arg(emitter >= 0 ? QString(" (has its emitter)") : QString()), st.bay);
		if(st.bay == keep)
			pick = m_weaponBay->count() - 1;
		if(emitter < 0 && firstFree < 0)
			firstFree = m_weaponBay->count() - 1;
	}
	if(m_weaponBay->count() == 0)
		m_weaponBay->addItem("None yet: place one on the Crew page", 0);
	// After an emitter is placed, on to the next station without one.
	if(pick >= 0 && m_plan.EmitterOfBay(keep) >= 0 && firstFree >= 0)
		pick = firstFree;
	m_weaponBay->setCurrentIndex(pick >= 0 ? pick : firstFree >= 0 ? firstFree : 0);
	m_weaponBay->blockSignals(blocked);
	m_view->SetWeaponBay(m_weaponBay->currentData().toInt());
}

void DesignerWindow::OnPlanChanged(bool hullChanged)
{
	m_dirty = true;
	RefreshTitle();
	RefillWeaponStations();
	if(m_steps->currentIndex() == StepCrew)
		RefreshCrew();
	// A click that did nothing has said why; the lift report does not hide that.
	if(m_steps->currentIndex() == StepRooms && !m_view->HasNotice())
	{
		const QStringList lifts = m_plan.LiftProblems();
		if(!lifts.isEmpty())
			m_status->setText(lifts.first() + (lifts.size() > 1 ? QString(" (and %1 more)").arg(lifts.size() - 1) : QString()));
	}
	if(hullChanged || m_steps->currentIndex() == StepRooms)		// The smoothing gives way to rooms.
		PlanEdited();
}

// SHIPGEN_DEBUG: the time from an edit until the 3D view shows it.
static QElapsedTimer g_editClock;

void DesignerWindow::PlanEdited()
{
	g_editClock.start();
	if(m_autoRedraw)
	{
		m_shapeTimer->start();
		return;
	}
	m_shapeStale = true;
	m_hullInfo->setText("The 3D view is out of date: press F5 (View, Redraw the 3D view) to redraw it, "
						"or turn on redrawing while drawing.");
}

void DesignerWindow::OnAutoRedraw(bool on)
{
	if(on == m_autoRedraw)
		return;
	m_autoRedraw = on;
	QSettings().setValue("designer/autoRedraw", on);
	if(on && m_shapeStale)
		ShapeSoon();
}

void DesignerWindow::OnUndo()
{
	if(m_undo.isEmpty())
		return;
	m_redo << m_plan;
	m_plan = m_undo.takeLast();
	m_view->SetDeck(qMin(m_view->Deck(), m_plan.Decks() - 1));
	RefreshAll();
	m_view->update();
	PlanEdited();
}

void DesignerWindow::OnRedo()
{
	if(m_redo.isEmpty())
		return;
	m_undo << m_plan;
	m_plan = m_redo.takeLast();
	m_view->SetDeck(qMin(m_view->Deck(), m_plan.Decks() - 1));
	RefreshAll();
	m_view->update();
	PlanEdited();
}

void DesignerWindow::OnNew()
{
	TriPlan plan;
	plan.name = "New ship";
	// The grid's size: a cell size and cells each way, with what that comes
	// to shown beside them (at most kMaxCells each way).
	QDialog dialog(this);
	dialog.setWindowTitle("New ship");
	QFormLayout* form = new QFormLayout(&dialog);
	form->addRow(Help(QString("How big the grid is. It can be changed later (Ship step), and the hull is drawn "
							  "on it. At most %1 cells each way; bigger cells make a bigger ship fit.")
			.arg(int(TriPlan::kMaxCells))));
	QDoubleSpinBox* cellSize = new QDoubleSpinBox;
	cellSize->setRange(Shown(2), Shown(TriPlan::kBiggestCellFeet));
	cellSize->setSingleStep(Shown(0.5));
	cellSize->setDecimals(m_metric ? 2 : 1);
	cellSize->setSuffix(m_metric ? " m" : " ft");
	cellSize->setValue(Shown(plan.cellFeet));
	cellSize->setToolTip("The side of one cell. A door is as wide as a cell, so 5 feet or more is best.");
	form->addRow("Cell size", cellSize);
	QSpinBox* length = new QSpinBox;
	length->setRange(4, TriPlan::kMaxCells);
	length->setValue(plan.Width());
	length->setToolTip("Cells from aft to fore.");
	form->addRow("Length (cells)", length);
	QSpinBox* beam = new QSpinBox;
	beam->setRange(4, TriPlan::kMaxCells);
	beam->setValue(plan.Depth());
	beam->setToolTip("Cells from starboard to port.");
	form->addRow("Beam (cells)", beam);
	QLabel* size = new QLabel;
	form->addRow("Grid", size);
	auto showSize = [this, cellSize, length, beam, size]() {
		const double cell = Feet(cellSize->value());
		auto one = [this](double feet) {
			return m_metric ? QString("%1 m").arg(feet * 0.3048, 0, 'f', 0) : QString("%1 ft").arg(qRound(feet));
		};
		size->setText(QString("%1 long, %2 across").arg(one(length->value() * cell), one(beam->value() * cell)));
	};
	connect(cellSize, QOverload<double>::of(&QDoubleSpinBox::valueChanged), size, showSize);
	connect(length, QOverload<int>::of(&QSpinBox::valueChanged), size, showSize);
	connect(beam, QOverload<int>::of(&QSpinBox::valueChanged), size, showSize);
	showSize();
	QDialogButtonBox* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
	connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
	connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
	form->addRow(buttons);
	if(dialog.exec() != QDialog::Accepted)
		return;
	plan.cellFeet = Feet(cellSize->value());
	plan.Resize(length->value(), beam->value());
	ApplyMyTextures(plan);
	SetPlan(plan);
	m_planFile.clear();
	m_dirty = false;
	ShowStep(StepHull);
	RefreshTitle();
}

void DesignerWindow::OnNewFighter()
{
	TriPlan plan;
	plan.name = "New fighter";
	plan.MakeFighter(true);
	// About 60 by 30 ft, three decks of 4.5 ft: room for a fighter's hull.
	plan.Resize(24, 12);
	while(plan.Decks() < 3)
		plan.AddDeck();
	ApplyMyTextures(plan);
	SetPlan(plan);
	m_planFile.clear();
	m_dirty = false;
	ShowStep(StepHull);
	RefreshTitle();
	m_status->setText("A new fighter (experimental): draw the hull, then the cockpit (Rooms), its door and canopy.");
}

// A whole plan from a style, a purpose and a seed (plangen.h), in place of
// the one open; undo brings that back.
void DesignerWindow::OnGenerate()
{
	QDialog dialog(this);
	dialog.setWindowTitle("Generate a building or ship");
	QVBoxLayout* outer = new QVBoxLayout(&dialog);
	QHBoxLayout* sides = new QHBoxLayout;
	QFormLayout* form = new QFormLayout;
	QLabel* intro = new QLabel("Makes a whole plan: the hull, corridors, rooms with doors, windows, stairs or ladders "
			"and paint. It replaces the plan that is open (Edit > Undo brings that back) and can be changed like "
			"any plan afterwards. The same seed and settings always give the same plan.");
	intro->setWordWrap(true);
	outer->addWidget(intro);
	outer->addLayout(sides, 1);
	sides->addLayout(form);
	QComboBox* kind = new QComboBox;
	kind->addItem("A building", "building");
	kind->addItem("A ship", "ship");
	QComboBox* style = new QComboBox;
	QLabel* about = new QLabel;
	about->setWordWrap(true);
	QComboBox* purpose = new QComboBox;
	QComboBox* look = new QComboBox;
	QComboBox* console = new QComboBox;
	console->addItem("The style's, or the paint's", QString());
	for(const QPair<QString, QString>& b : BridgeStyles())
		console->addItem(b.second, b.first);
	console->setToolTip("How a ship's stations look: the game's swivel chairs or integrated desks. Left as it is, "
			"the consoles that suit the paint chosen, else the style's own.");
	QComboBox* screens = new QComboBox;
	screens->setObjectName("generateScreens");
	screens->addItem("The style's own", QString());
	screens->addItem("None", "none");
	screens->addItem("A few", "few");
	screens->addItem("Many", "many");
	screens->setToolTip("Buildings: screens on the outside walls, on a roof and in the entrance hall. In the game they are dark; with "
			"the OpenShores Linux hook they show your own pictures and videos. The skyscraper, the retail block and the small "
			"business have a few of their own. Each can be moved or taken out afterwards, like any building piece.");
	QComboBox* bays = new QComboBox;
	bays->addItem("The style's own", QString());
	bays->addItem("None", "none");
	bays->addItem("Ground vehicles (a bay with a ramp)", "ground");
	bays->addItem("Fighters (bays with a door into space)", "fighters");
	bays->addItem("Both", "both");
	bays->setToolTip("Ships: vehicle bays. Ground vehicles (bikes, SUVs, APCs) get a bay on the lowest deck with a "
			"ramp; fighters a bay with a bay door out into space, a pair where they fit. The style's own: the "
			"carrier's hangars, the dropship's bay.");
	QCheckBox* launchers = new QCheckBox("Fighters launched: a launcher and a recovery runway");
	launchers->setToolTip("Each fighter bay gets a space vehicle launcher beside the vehicle spot and a recovery "
			"runway out of its bay door, instead of only the door.");
	// What the ship has: the same as the Ship page's "No ..." boxes, which
	// the generated plan sets (the user wanted them here, 2026-12-01).
	QCheckBox* hasTransporter = new QCheckBox("Transporter room");
	QCheckBox* hasSickBay = new QCheckBox("Sick bay");
	QCheckBox* hasShields = new QCheckBox("Shields");
	QCheckBox* hasTurrets = new QCheckBox("Working turrets");
	hasTurrets->setObjectName("generateTurrets");
	hasTurrets->setToolTip("A few turrets that turn and fire in the game, by the ship's size, on top and (where the ship does not land on them) "
			"underneath, each with a gunner's station and a berth. Off: turrets are only shapes on the hull.");
	hasTurrets->setChecked(QSettings().value("designer/generateTurrets", true).toBool());
	hasTransporter->setToolTip("A transporter room with its console and pads.");
	hasSickBay->setToolTip("A sick bay with its medic station.");
	hasShields->setToolTip("Shields and their station.");
	hasTransporter->setChecked(!m_noTransporter->isChecked());
	hasSickBay->setChecked(true);
	hasShields->setChecked(!m_noShields->isChecked());
	QWidget* has = new QWidget;
	{
		QGridLayout* grid = new QGridLayout(has);
		grid->setContentsMargins(0, 0, 0, 0);
		grid->addWidget(hasTransporter, 0, 0);
		grid->addWidget(hasSickBay, 0, 1);
		grid->addWidget(hasShields, 1, 0);
		grid->addWidget(hasTurrets, 1, 1);
	}
	// How many weapon bays and FTL drives (the user, 2026-12-27).
	QSpinBox* weaponBays = new QSpinBox;
	weaponBays->setRange(-1, 10);
	weaponBays->setSpecialValueText("As the ship's purpose has");
	weaponBays->setValue(m_noWeapons->isChecked() ? 0 : -1);
	weaponBays->setToolTip("Each weapon bay gets a fire control station and an emitter of its own. The emitters go where the "
			"hull hides the least of the sky from them, spread over the ship so that together they cover it. The game "
			"takes 10 at most.");
	QComboBox* hangar = new QComboBox;
	hangar->addItem("On big ships", -1);
	hangar->addItem("None", 0);
	hangar->addItem("Wherever one fits", 1);
	hangar->setObjectName("generateHangar");
	hangar->setToolTip("A vehicle bay several decks high with a door to match, for whole ships that can be built on a planet. "
			"The hull's side is made straight for it.");
	QComboBox* ftlDrives = new QComboBox;
	ftlDrives->addItem("None", 0);
	ftlDrives->addItem("One", 1);
	ftlDrives->addItem("Two: a wormhole and a warp drive", 2);
	ftlDrives->setCurrentIndex(1);
	ftlDrives->setToolTip("Each FTL drive has an engineer of its own and takes its share of the hull. The game takes one "
			"wormhole drive and one warp drive, not two of a kind; which ones can be changed afterwards on the Ship and "
			"Crew pages.");
	QComboBox* bridge = new QComboBox;
	bridge->setObjectName("generateBridge");
	for(const auto& c : BridgeLayoutChoices())
		bridge->addItem(c.second, c.first);
	bridge->setToolTip("How the bridge is laid out, and the structure round its stations. A bridge too small for it gets rows. "
			"It can be changed afterwards on the Rooms page.");
	QCheckBox* bridgeTall = new QCheckBox("Tall even without a view ahead");
	bridgeTall->setObjectName("generateBridgeTall");
	bridgeTall->setToolTip("Some layouts are two or three decks high. Off: only where the bridge keeps its windows ahead. On: "
			"wherever the hull has room for it, deeper in the ship if need be, with screens of stars instead of windows.");
	auto tallCounts = [bridge, bridgeTall]() { bridgeTall->setEnabled(bridge->isEnabled() && BridgeLayoutDecks(bridge->currentData().toString()) > 1); };
	connect(bridge, QOverload<int>::of(&QComboBox::currentIndexChanged), bridgeTall, tallCounts);
	tallCounts();
	QSpinBox* seed = new QSpinBox;
	seed->setRange(0, 999999);
	seed->setValue(int(QDateTime::currentMSecsSinceEpoch() % 1000));
	// Lengths in the units the designer shows (View > Metric units); the
	// generator takes feet.
	const bool metric = m_metric;
	auto feet = [metric](const QString& none) {
		QDoubleSpinBox* b = new QDoubleSpinBox;
		// Up to 2.4 km: a ship too long for the grid at 5 ft cells gets bigger
		// cells (the user, 2026-12-14).
		b->setRange(0, metric ? 2400 : 8000);
		b->setDecimals(0);
		b->setSingleStep(metric ? 5 : 10);
		b->setSuffix(metric ? " m" : " ft");
		b->setSpecialValueText(none);
		return b;
	};
	QDoubleSpinBox* length = feet("The style's");
	QDoubleSpinBox* width = feet("The style's");
	QSpinBox* decks = new QSpinBox;
	decks->setRange(0, TriPlan::kMostDecksBeforeGrowing);
	decks->setSpecialValueText("The style's");
	QSpinBox* tries = new QSpinBox;
	tries->setRange(1, 30);
	tries->setValue(6);
	QSpinBox* builds = new QSpinBox;
	builds->setRange(0, 6);
	builds->setValue(3);
	builds->setToolTip("The best tries are built and checked with the game's report (10 to 20 seconds each). With "
			"more than one, they are shown from three sides to choose from; the one with the fewest problems first.");
	// The sizes players go through (the user, 2026-12-27).
	QComboBox* size = new QComboBox;
	size->setObjectName("generateSize");
	size->addItem("The style's own, or as set below", 0);
	size->addItem("Can be built on a planet", 1);
	size->addItem(metric ? "About 200 m" : "About 650 ft", 2);
	size->addItem("As big as the game takes", 3);
	size->setToolTip("Ships. On a planet: every side within the game's limit for building on the ground (about 36 m from the "
			"middle). As big as the game takes: up to 1.6 km long, less for a style with a lot of hull.");
	auto fill = [=]() {
		const QString k = kind->currentData().toString();
		style->clear();
		for(const PlanGenStyle& st : PlanGenStyles(k))
			style->addItem(st.label, st.key);
		screens->setEnabled(k == "building");
		console->setEnabled(k == "ship");
		bays->setEnabled(k == "ship");
		has->setEnabled(k == "ship");
		launchers->setEnabled(k == "ship");
		weaponBays->setEnabled(k == "ship");
		ftlDrives->setEnabled(k == "ship");
		bridge->setEnabled(k == "ship");
		tallCounts();
		hangar->setEnabled(k == "ship");
		size->setEnabled(k == "ship");
		purpose->clear();
		purpose->addItem("The style's own", QString());
		if(k == "building")
			for(const BuildingTemplate& t : AllBuildingTemplates())
				purpose->addItem(t.label, t.key);
		else
			for(const ShipTemplate& t : AllTemplates())
				purpose->addItem(t.label, t.key);
	};
	auto describe = [=]() {
		for(const PlanGenStyle& st : PlanGenStyles(kind->currentData().toString()))
			if(st.key == style->currentData().toString())
				about->setText(st.description);
	};
	look->setToolTip("A look from the style guide: a building's paint and shape (setbacks, corners, what stands on "
			"the roofs), a ship's paint and consoles.");
	look->addItem("The style's own", QString());
	for(const QString& l : StyleGuideStyles())
		look->addItem(QString(l).replace('_', ' '), l);
	weaponBays->setObjectName("generateWeaponBays");
	ftlDrives->setObjectName("generateFtlDrives");
	kind->setObjectName("generateKind");		// ScriptGenerate().
	style->setObjectName("generateStyle");
	seed->setObjectName("generateSeed");
	connect(kind, static_cast<void (QComboBox::*)(int)>(&QComboBox::currentIndexChanged), &dialog, [=]() { fill(); describe(); });
	connect(style, static_cast<void (QComboBox::*)(int)>(&QComboBox::currentIndexChanged), &dialog, [=]() { describe(); });
	if(m_plan.IsBuilding())
		kind->setCurrentIndex(0);
	else
		kind->setCurrentIndex(1);
	fill();
	describe();
	form->addRow("Make", kind);
	form->addRow("Style", style);
	form->addRow("", about);
	form->addRow("For", purpose);
	form->addRow("Look", look);
	form->addRow("Media screens", screens);
	form->addRow("Consoles", console);
	form->addRow("The ship has", has);
	form->addRow("Bridge", bridge);
	form->addRow("", bridgeTall);
	form->addRow("Weapon bays", weaponBays);
	form->addRow("Hangar for ships", hangar);
	form->addRow("FTL drives", ftlDrives);
	form->addRow("Vehicle bays", bays);
	form->addRow("", launchers);
	QCheckBox* signs = new QCheckBox("Direction signs and deck plans");
	signs->setChecked(true);
	signs->setToolTip("By every lift door, ladder and stair a sign with arrows to the main rooms (on this deck and "
			"the others) and a \"you are here\" plan of the deck, and signs where the halls branch, in the console style.");
	form->addRow("", signs);
	form->addRow("Seed", seed);
	form->addRow("Size", size);
	form->addRow("Length", length);
	form->addRow("Width", width);
	form->addRow("Floors or decks", decks);
	QCheckBox* scaleParts = new QCheckBox("Keep the style's proportions");
	scaleParts->setChecked(true);
	scaleParts->setToolTip("Each style has an ideal length, width and number of decks. While this is ticked, changing "
			"one of them changes the others to keep that ratio, and the style's pods, hangars, towers and decks grow "
			"or shrink with the size; the halls and ladders keep theirs.");
	QLabel* scaleWarning = new QLabel("Off: length, width and decks are set apart, and the hull is stretched to "
			"them while the style's parts keep their size. This can give odd results.");
	scaleWarning->setWordWrap(true);
	scaleWarning->setStyleSheet("color: #b8860b;");
	scaleWarning->setVisible(false);
	connect(scaleParts, &QCheckBox::toggled, scaleWarning, [scaleWarning](bool on) { scaleWarning->setVisible(!on); });
	// The ratio kept: from the style's own size for the seed. One change at
	// a time: the others are set without starting their own.
	std::shared_ptr<bool> linking = std::make_shared<bool>(false);
	// The one that was set by hand (0 length, 1 width, 2 decks); the others
	// follow it.
	std::shared_ptr<int> leads = std::make_shared<int>(0);
	auto keepRatio = [=](int from) {
		if(!scaleParts->isChecked() || *linking)
			return;
		*leads = from;
		const double unit = metric ? 0.3048 : 1.0;	// Feet in the unit shown.
		double l = length->value() / unit, w = width->value() / unit;
		int n = decks->value();
		*linking = true;
		if((from == 0 ? l : from == 1 ? w : double(n)) <= 0)
		{
			length->setValue(0);
			width->setValue(0);
			decks->setValue(0);
		}
		else if(PlanGenProportions(kind->currentData().toString(), style->currentData().toString(), quint32(seed->value()),
				from, l, w, n))
		{
			if(from != 0)
				length->setValue(l * unit);
			if(from != 1)
				width->setValue(w * unit);
			if(from != 2)
				decks->setValue(qBound(1, n, decks->maximum()));
		}
		*linking = false;
	};
	auto setSize = [=]() {
		const int which = size->currentData().toInt();
		if(which == 0 || *linking || kind->currentData().toString() != "ship")
			return;
		const QString st = style->currentData().toString();
		double feetLong = 650;
		if(which == 1)
			feetLong = PlanGenGroundLength(st, quint32(seed->value()));
		else if(which == 3)
		{
			PlanGenSettings big;
			big.style = st;
			big.seed = quint32(seed->value());
			big.bays = bays->currentData().toString();
			feetLong = PlanGenBiggestLength(big);
		}
		else if(metric)
			feetLong = 200 / .3048;
		*linking = true;
		length->setValue(std::floor(metric ? feetLong * .3048 : feetLong));
		*linking = false;
		keepRatio(0);
	};
	connect(size, QOverload<int>::of(&QComboBox::currentIndexChanged), &dialog, [=]() {
		if(size->currentData().toInt() == 0 && !*linking)
			length->setValue(0);
		setSize();
	});
	// Set by hand: no longer one of those sizes.
	auto ownSize = [=]() {
		if(*linking || size->currentIndex() == 0)
			return;
		*linking = true;
		size->setCurrentIndex(0);
		*linking = false;
	};
	connect(length, QOverload<double>::of(&QDoubleSpinBox::valueChanged), &dialog, ownSize);
	connect(width, QOverload<double>::of(&QDoubleSpinBox::valueChanged), &dialog, ownSize);
	connect(decks, QOverload<int>::of(&QSpinBox::valueChanged), &dialog, ownSize);
	connect(length, QOverload<double>::of(&QDoubleSpinBox::valueChanged), &dialog, [=]() { keepRatio(0); });
	connect(width, QOverload<double>::of(&QDoubleSpinBox::valueChanged), &dialog, [=]() { keepRatio(1); });
	connect(decks, QOverload<int>::of(&QSpinBox::valueChanged), &dialog, [=]() { keepRatio(2); });
	connect(style, static_cast<void (QComboBox::*)(int)>(&QComboBox::currentIndexChanged), &dialog, [=]() {
		if(style->currentIndex() < 0)
			return;
		keepRatio(*leads);
		setSize();
	});
	connect(seed, QOverload<int>::of(&QSpinBox::valueChanged), &dialog, [=]() {
		keepRatio(*leads);
		setSize();
	});
	connect(scaleParts, &QCheckBox::toggled, &dialog, [=](bool on) { if(on) keepRatio(0); });
	form->addRow("", scaleParts);
	form->addRow("", scaleWarning);
	form->addRow("Seeds to try", tries);
	form->addRow("Of those, build and check", builds);
	// What the window is set to.
	auto chosen = [=]() {
		PlanGenSettings settings;
		settings.kind = kind->currentData().toString();
		settings.style = style->currentData().toString();
		settings.purpose = purpose->currentData().toString();
		settings.look = look->currentData().toString();
		settings.console = console->currentData().toString();
		settings.bays = bays->currentData().toString();
		settings.launchers = launchers->isChecked();
		settings.transporter = hasTransporter->isChecked();
		settings.sickBay = hasSickBay->isChecked();
		settings.turrets = hasTurrets->isChecked();
		QSettings().setValue("designer/generateTurrets", settings.turrets);
		settings.weapons = weaponBays->value() != 0;
		settings.weaponBays = weaponBays->value();
		settings.bridge = settings.kind == "ship" ? bridge->currentData().toString() : QString();
		settings.bridgeTall = bridgeTall->isEnabled() && bridgeTall->isChecked();
		settings.ftlDrives = ftlDrives->currentData().toInt();
		settings.hangar = hangar->currentData().toInt();
		settings.shields = hasShields->isChecked();
		settings.signs = signs->isChecked();
		settings.screens = screens->currentData().toString();
		settings.seed = quint32(seed->value());
		settings.lengthFeet = metric ? length->value() / 0.3048 : length->value();
		settings.widthFeet = metric ? width->value() / 0.3048 : width->value();
		settings.decks = decks->value();
		settings.scaleParts = scaleParts->isChecked();
		if(settings.scaleParts && settings.kind == "ship")
		{
			// Only what was set: the generator works out the rest the same way.
			if(*leads != 2)
				settings.decks = 0;
			if(*leads != 1)
				settings.widthFeet = 0;
			else
				settings.lengthFeet = 0;
		}
		settings.tries = tries->value();
		settings.builds = builds->value();
		return settings;
	};
	// What the seed gives, simplified, beside the settings (the user, 2026-12-27).
	QVBoxLayout* right = new QVBoxLayout;
	sides->addLayout(right, 1);
	SketchView* sketch = new SketchView(metric);
	right->addWidget(sketch, 1);
	QLabel* which = new QLabel;
	which->setWordWrap(true);
	right->addWidget(which);
	auto preview = [=]() {
		sketch->Show(chosen());
		const int n = tries->value();
		which->setText(QString("The shape and colours of seed %1. Windows, textures, sloped sides and fine detail come with "
				"the build.").arg(seed->value()) + (n > 1 ? QString(" Generate tries seeds %1 to %2, so it may offer other "
				"designs than this one.").arg(seed->value()).arg(seed->value() + n - 1) : QString()));
	};
	QHBoxLayout* seeds = new QHBoxLayout;
	QPushButton* before = new QPushButton("Previous seed");
	QPushButton* after = new QPushButton("Next seed");
	QPushButton* thisOne = new QPushButton("Generate this one");
	thisOne->setToolTip("Only the seed shown: no other seeds are tried. It is built and checked, unless that is set to 0.");
	for(QPushButton* b : { before, after, thisOne })
	{
		b->setAutoDefault(false);
		seeds->addWidget(b);
	}
	right->addLayout(seeds);
	connect(before, &QPushButton::clicked, seed, &QSpinBox::stepDown);
	connect(after, &QPushButton::clicked, seed, &QSpinBox::stepUp);
	connect(thisOne, &QPushButton::clicked, &dialog, [&dialog, tries, builds]() {
		tries->setValue(1);
		builds->setValue(qMin(1, builds->value()));
		dialog.accept();
	});
	for(QComboBox* b : { kind, style, purpose, look, bays })
		connect(b, QOverload<int>::of(&QComboBox::currentIndexChanged), &dialog, [=]() { preview(); });
	for(QSpinBox* b : { seed, decks, tries })
		connect(b, QOverload<int>::of(&QSpinBox::valueChanged), &dialog, [=]() { preview(); });
	for(QDoubleSpinBox* b : { length, width })
		connect(b, QOverload<double>::of(&QDoubleSpinBox::valueChanged), &dialog, [=]() { preview(); });
	for(QCheckBox* b : { launchers, scaleParts })
		connect(b, &QCheckBox::toggled, &dialog, [=]() { preview(); });
	preview();
	QDialogButtonBox* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
	buttons->button(QDialogButtonBox::Ok)->setText("Generate");
	connect(buttons, SIGNAL(accepted()), &dialog, SLOT(accept()));
	connect(buttons, SIGNAL(rejected()), &dialog, SLOT(reject()));
	form->addRow(buttons);
	dialog.resize(dialog.sizeHint().expandedTo(QSize(1160, 0)));
	const bool make = dialog.exec() == QDialog::Accepted;
	sketch->Finish();		// The generator runs once at a time.
	if(!make)
		return;

	PlanGenSettings settings = chosen();
	settings.keepDesigns = true;
	QProgressDialog progress("Generating...", "Stop", 0, settings.tries + settings.builds, this);
	progress.setWindowModality(Qt::WindowModal);
	progress.setMinimumDuration(0);
	const PlanGenResult res = GeneratePlan(settings, [&](int step, int steps, const QString& what) {
		progress.setMaximum(steps);
		progress.setValue(step);
		progress.setLabelText(what + "...");
		QApplication::processEvents();
		return !progress.wasCanceled();
	});
	progress.close();
	if(!res.ok)
	{
		QMessageBox::warning(this, "Generate", res.error);
		return;
	}
	PlanGenResult picked = res;
	if(res.options.size() > 1)
	{
		const int i = ChooseGenerated(res);
		if(i < 0)
			return;
		const PlanGenResult::Option& o = res.options.at(i);
		picked.plan = o.plan;
		picked.seed = o.seed;
		picked.warnings = o.warnings;
		if(i > 0)
			picked.notes.prepend(QString("Chosen by hand: seed %1 (%2).").arg(o.seed).arg(o.summary));
	}
	ApplyGenerated(picked);
}

// The plans the generator built, each from three sides, and a 3D view of
// the one picked: the user chooses one. Its index in res.options, or -1.
int DesignerWindow::ChooseGenerated(const PlanGenResult& res)
{
	QDialog dialog(this);
	dialog.setWindowTitle("Choose a design");
	QHBoxLayout* row = new QHBoxLayout(&dialog);
	QVBoxLayout* left = new QVBoxLayout;
	QLabel* intro = new QLabel("The designs that were built and checked, the best first. Pick one to look at it in the "
			"view on the right (drag to turn it), then press Use.");
	intro->setWordWrap(true);
	left->addWidget(intro);
	QListWidget* list = new QListWidget;
	list->setIconSize(QSize(540, 150));
	list->setMinimumWidth(580);
	left->addWidget(list, 1);
	QDialogButtonBox* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
	buttons->button(QDialogButtonBox::Ok)->setText("Use");
	connect(buttons, SIGNAL(accepted()), &dialog, SLOT(accept()));
	connect(buttons, SIGNAL(rejected()), &dialog, SLOT(reject()));
	left->addWidget(buttons);
	row->addLayout(left);
	DesignPreview* view = new DesignPreview;
	view->setMinimumSize(560, 420);
	view->SetHullOpacity(1.f);
	row->addWidget(view, 1);
	for(const PlanGenResult::Option& o : res.options)
	{
		QListWidgetItem* item = new QListWidgetItem(QString("Seed %1: %2\n%3 error(s), %4 warning(s)")
				.arg(o.seed).arg(o.summary).arg(o.errors).arg(o.warnings.size() - o.errors));
		list->addItem(item);
	}
	dialog.resize(1280, 720);
	dialog.show();
	QApplication::processEvents();
	// Three pictures of each: from fore and above to port, from aft and
	// above to starboard, and from straight above.
	const float angles[3][2] = { { 35.f, 25.f }, { 215.f, 25.f }, { 0.f, 89.f } };
	for(int i = 0; i < res.options.size(); ++i)
	{
		const AuDesign* design = res.options.at(i).design.data();
		if(!design)
			continue;
		view->SetDesign(design, true);
		QImage strip(540, 150, QImage::Format_RGB32);
		strip.fill(Qt::black);
		QPainter painter(&strip);
		for(int k = 0; k < 3; ++k)
		{
			view->FrameAll();
			view->SetViewAngles(angles[k][0], angles[k][1]);
			const QImage shot = view->grabFramebuffer().scaled(178, 150, Qt::KeepAspectRatio, Qt::SmoothTransformation);
			painter.drawImage(k * 181 + (178 - shot.width()) / 2, (150 - shot.height()) / 2, shot);
		}
		painter.end();
		list->item(i)->setIcon(QIcon(QPixmap::fromImage(strip)));
		QApplication::processEvents();
	}
	connect(list, &QListWidget::currentRowChanged, &dialog, [&res, view](int i) {
		if(i >= 0 && i < res.options.size() && res.options.at(i).design)
		{
			view->SetDesign(res.options.at(i).design.data(), true);
			view->SetViewAngles(35.f, 25.f);
		}
	});
	list->setCurrentRow(0);
	if(dialog.exec() != QDialog::Accepted)
		return -1;
	return qMax(0, list->currentRow());
}

void DesignerWindow::ApplyGenerated(const PlanGenResult& res)
{
	OnAboutToChange();
	m_plan = res.plan;
	ApplyMyTextures(m_plan);
	m_planFile.clear();
	m_hullShaped = false;
	m_view->SetDeck(0);
	RefreshAll();
	m_dirty = true;
	RefreshTitle();
	m_view->FitToWindow();
	m_frameAfterShape = true;
	PlanEdited();
	const QString report = "How the plan was generated:\n" + res.notes.join("\n")
			+ (res.warnings.isEmpty() ? QString() : "\n\nThe build check of the chosen plan:\n" + res.warnings.join("\n"));
	m_status->setText(QString("Generated from seed %1: %2").arg(res.seed).arg(res.notes.value(0)));
	m_reportText->setPlainText(m_metric ? MetricText(report) : report);
}

void DesignerWindow::OnNewBuilding()
{
	QStringList labels;
	QStringList keys;
	for(const BuildingTemplate& t : AllBuildingTemplates())
	{
		labels << QString("%1 - %2").arg(t.label, t.description);
		keys << t.key;
	}
	bool ok = false;
	const QString picked = QInputDialog::getItem(this, "New building", "What kind of building? (It can be changed "
			"later, on the first page.)", labels, qMax(0, keys.indexOf("office_block")), false, &ok);
	if(!ok)
		return;
	const BuildingTemplate* t = FindBuildingTemplate(keys.value(labels.indexOf(picked)));
	TriPlan plan;
	plan.MakeBuilding(t ? t->key : QString("office_block"), true);
	plan.name = t ? t->label : QString("New building");
	// The template's footprint and floors, and a cell of room round it.
	const double fx = t ? t->footprintX : 140, fy = t ? t->footprintY : 100;
	plan.Resize(qBound(8, int(ceil(fx / plan.cellFeet)) + 2, int(TriPlan::kMaxCells)), qBound(8, int(ceil(fy / plan.cellFeet)) + 2, int(TriPlan::kMaxCells)));
	while(plan.Decks() < qBound(1, t ? t->floors : 1, 20))
		plan.AddDeck();
	ApplyMyTextures(plan);
	SetPlan(plan);
	m_planFile.clear();
	m_dirty = false;
	ShowStep(StepHull);
	RefreshTitle();
	m_status->setText("A new building: draw its outside on deck 1 and up, then the rooms and a hull door on deck 1.");
}

// The structures a building can be.
static const QList<QPair<QString, QString> >& StructureChoices()
{
	static const QList<QPair<QString, QString> > list = {
		{ "building", "Building" }, { "biodome", "Biodome" }, { "groundplatform", "Ground platform" },
		{ "seaplatform", "Sea platform" }, { "aerialplatform", "Aerial platform" }, { "statue", "Statue" },
		{ "streetlight", "Street light" } };
	return list;
}

// The counts of the building box: key, label, tip, maximum.
struct BuildingCount { const char* key; const char* label; const char* tip; int max; };
static const BuildingCount kBuildingCounts[] = {
	{ "offices", "Offices", "Cubic meters of office.", 100000 },
	{ "shops", "Workshop", "Cubic meters of workshop (factories, mines, churches).", 100000 },
	{ "store", "Store", "Cubic meters of retail store (a shop that sells). For storage use Hold.", 100000 },
	{ "lounge", "Lounge", "Cubic meters of lounge.", 100000 },
	{ "homesLarge", "Large homes", "Cubic meters of large homes.", 100000 },
	{ "homesMedium", "Medium homes", "Cubic meters of medium homes (a house has 4, about 480).", 100000 },
	{ "homesSmall", "Small homes", "Cubic meters of small homes.", 100000 },
	{ "powerPlant", "Power plant", "Cubic meters of generator.", 100000 },
	{ "lifeSupport", "Life support", "Cubic meters of life support (harsh and airless worlds).", 100000 },
	{ "capacitor", "Battery", "Cubic meters of battery (power plants want one).", 100000 },
	{ "sensors", "Sensors", "Cubic meters of sensors (a sensor console is put in).", 100000 },
	{ "shields", "Shields", "Cubic meters of shields (a shield station is put in; a shield base needs them).", 100000 },
	{ "weaponBays", "Weapon bays", "Weapon bays, each run by a fire control station of its own (a weapons base needs "
			"one). What they are is the Fire control choice above; each weapon emitter drawn makes one too.", 20 },
	{ "weaponBayVolume", "Each weapon bay", "Cubic meters for each weapon bay; 0 gives each 2 % of the building.", 100000 },
	{ "hold", "Hold", "Cubic meters of hold: storage for commodities.", 100000 },
	{ "auditorium", "Auditorium", "Cubic meters of auditorium.", 100000 },
	{ "arena", "Arena", "Cubic meters of arena.", 100000 },
	{ "field", "Fields", "Fields of cracked earth, 4,000 square meters each.", 50 },
	{ "groundParking", "Ground parking", "Parking spots for ground vehicles, in front of the building.", 50 },
	{ "spaceParking", "Space pads", "Landing pads for space vehicles, in front of the building.", 50 },
	{ "spacecraftParking", "Spacecraft berths", "Landing berths for whole spacecraft (238 ft square), beside it.", 10 },
	{ "rocketParking", "Rocket pads", "Space rocket parking spots (the aircraft factory wants one).", 10 },
	{ "citizenPosts", "Citizen posts", "Posts for citizens who keep a store or a workshop.", 50 },
	{ "guardPosts", "Guard posts", "Posts for guards.", 50 },
};

static int* BuildingCountField(BuildingBrief& b, const QString& key)
{
	BuildingVolumes& v = b.volumes;
	static int scratch;
	if(key == "groundParking") return &b.groundParking;
	if(key == "spaceParking") return &b.spaceParking;
	if(key == "spacecraftParking") return &b.spacecraftParking;
	if(key == "rocketParking") return &b.rocketParking;
	if(key == "citizenPosts") return &b.citizenPosts;
	if(key == "guardPosts") return &b.guardPosts;
	if(key == "field") return &v.field;
	if(key == "weaponBays") return &v.weaponBays;
	if(key == "weaponBayVolume") return reinterpret_cast<int*>(&v.weaponBayVolume);
	quint32* u = key == "offices" ? &v.offices : key == "shops" ? &v.shops : key == "store" ? &v.store
			: key == "lounge" ? &v.lounge : key == "homesLarge" ? &v.homesLarge : key == "homesMedium" ? &v.homesMedium
			: key == "homesSmall" ? &v.homesSmall : key == "powerPlant" ? &v.powerPlant : key == "lifeSupport" ? &v.lifeSupport
			: key == "capacitor" ? &v.capacitor : key == "sensors" ? &v.sensors : key == "shields" ? &v.shields
			: key == "hold" ? &v.hold : key == "auditorium" ? &v.auditorium : key == "arena" ? &v.arena : 0;
	if(u)
		return reinterpret_cast<int*>(u);		// Both 32 bits; the boxes keep them in range.
	return &scratch;
}

QGroupBox* DesignerWindow::MakeBuildingBox()
{
	m_buildingBox = new QGroupBox("Building");
	QVBoxLayout* outer = new QVBoxLayout(m_buildingBox);
	QFormLayout* form = new QFormLayout;
	outer->addLayout(form);
	m_bTemplate = new QComboBox;
	m_bTemplate->addItem("(keep as it is)", QString());
	for(const BuildingTemplate& t : AllBuildingTemplates())
		m_bTemplate->addItem(t.label, t.key);
	m_bTemplate->setToolTip("Fill in the industry, volumes and parking of a kind of building. The drawing stays.");
	form->addRow("Start from", m_bTemplate);
	connect(m_bTemplate, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) {
		const QString key = m_bTemplate->currentData().toString();
		if(m_updating || key.isEmpty())
			return;
		OnAboutToChange();
		const QString description = m_plan.building.description;
		m_plan.building = BuildingBrief();
		ApplyBuildingTemplate(m_plan.building, key);
		m_plan.building.rooms.clear();
		if(m_plan.building.description.isEmpty())
			m_plan.building.description = description;
		RefreshBuilding();
		PlanEdited();
		m_status->setText(QString("The building now has what a %1 has.").arg(m_bTemplate->currentText()));
	});
	m_bIndustry = new QComboBox;
	m_bIndustry->addItem("(the first that can use it)", QString("auto"));
	QStringList industries = KnownIndustryNames();
	industries.sort(Qt::CaseInsensitive);
	for(const QString& n : industries)
		m_bIndustry->addItem(n, n.toLower());
	m_bIndustry->setToolTip("What the building is for. The game checks that it has what this industry needs.");
	form->addRow("Industry", m_bIndustry);
	m_bStructure = new QComboBox;
	for(const auto& c : StructureChoices())
		m_bStructure->addItem(c.second, c.first);
	m_bStructure->setToolTip("The kind of structure. Platforms and biodomes follow from their industry too; sea "
							 "and aerial platforms have no site.");
	form->addRow("Structure", m_bStructure);
	m_bDescription = new QLineEdit;
	m_bDescription->setToolTip("The description the game shows for the blueprint.");
	form->addRow("Description", m_bDescription);
	QGridLayout* grid = new QGridLayout;
	int i = 0;
	for(const BuildingCount& c : kBuildingCounts)
	{
		QSpinBox* box = new QSpinBox;
		box->setRange(0, c.max);
		box->setToolTip(c.tip);
		if(c.max >= 1000)
		{
			box->setSuffix(" m³");
			box->setSingleStep(50);
		}
		m_bCounts.insert(c.key, box);
		grid->addWidget(new QLabel(c.label), i / 2, (i % 2) * 2);
		grid->addWidget(box, i / 2, (i % 2) * 2 + 1);
		connect(box, QOverload<int>::of(&QSpinBox::valueChanged), this, [this](int) { OnBuildingChanged(); });
		++i;
	}
	outer->addLayout(grid);
	QFormLayout* more = new QFormLayout;
	m_bStackFields = new QCheckBox("Stack the fields");
	m_bStackFields->setToolTip("Lay the fields on top of each other: the game adds up the area of every field, so "
							   "four fields take the ground of one.");
	more->addRow(m_bStackFields);
	m_bBuildZone = new QCheckBox("Build zone over the deck (platforms)");
	m_bBuildZone->setToolTip("Platforms: the top of the deck is a build zone, for other buildings on it.");
	more->addRow(m_bBuildZone);
	m_bLightRange = new QDoubleSpinBox;
	m_bLightRange->setRange(0, 2000);
	m_bLightRange->setSuffix(" ft");
	m_bLightRange->setSpecialValueText("the game's own (45 ft for a street light)");
	m_bLightRange->setToolTip("How far the building's lamps light: a street lamp, not a whole block.");
	more->addRow("Lamps reach", m_bLightRange);
	outer->addLayout(more);
	m_bWarnings = new QLabel;
	m_bWarnings->setWordWrap(true);
	m_bWarnings->setStyleSheet("QLabel { color: #8a4b00; }");
	outer->addWidget(m_bWarnings);
	connect(m_bIndustry, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) { OnBuildingChanged(); });
	connect(m_bStructure, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) { OnBuildingChanged(); });
	connect(m_bDescription, &QLineEdit::editingFinished, this, [this]() { OnBuildingChanged(); });
	connect(m_bStackFields, &QCheckBox::toggled, this, [this](bool) { OnBuildingChanged(); });
	connect(m_bBuildZone, &QCheckBox::toggled, this, [this](bool) { OnBuildingChanged(); });
	connect(m_bLightRange, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, [this](double) { OnBuildingChanged(); });
	m_buildingBox->setVisible(false);
	return m_buildingBox;
}

void DesignerWindow::RefreshBuilding()
{
	const bool building = m_plan.IsBuilding();
	m_steps->setTabText(StepShip, building ? "1 Building" : "1 Ship");
	m_buildingBox->setVisible(building);
	m_buildingBanner->setVisible(building);
	for(QWidget* w : m_shipOnly)
	{
		w->setVisible(!building);
		if(QWidget* label = m_shipForm->labelForField(w))
			label->setVisible(!building);
	}
	if(QStandardItemModel* model = qobject_cast<QStandardItemModel*>(m_roomTool->model()))
		for(int i = 0; i < m_roomTool->count(); ++i)
		{
			const QString key = m_roomTool->itemData(i).toString();
			// Areas: ships get the walkway kinds only (below).
			const bool buildingOnly = key == "rocketParking" || key == "waterParking" || key == "props";
			// Weapon emitters: a military weapons base has weapon bays too.
			const bool shipOnly = key == "contrails" || key == "markings";
			if(QStandardItem* item = model->item(i))
			{
				const bool on = building ? !shipOnly : !buildingOnly;
				item->setFlags(on ? item->flags() | Qt::ItemIsEnabled | Qt::ItemIsSelectable
						: item->flags() & ~(Qt::ItemIsEnabled | Qt::ItemIsSelectable));
			}
		}
	if(QStandardItemModel* model = qobject_cast<QStandardItemModel*>(m_areaKind->model()))
	{
		for(int i = 0; i < m_areaKind->count(); ++i)
		{
			const bool walkway = m_areaKind->itemData(i).toString().startsWith("walkway");
			if(QStandardItem* item = model->item(i))
				item->setFlags(building || walkway ? item->flags() | Qt::ItemIsEnabled | Qt::ItemIsSelectable
						: item->flags() & ~(Qt::ItemIsEnabled | Qt::ItemIsSelectable));
		}
		if(!building && !m_areaKind->currentData().toString().startsWith("walkway"))
			m_areaKind->setCurrentIndex(m_areaKind->findData("walkway"));
	}
	if(!building)
		return;
	const bool was = m_updating;
	m_updating = true;
	BuildingBrief& b = m_plan.building;
	m_bTemplate->setCurrentIndex(0);
	int ind = m_bIndustry->findData(b.industry.toLower());
	m_bIndustry->setCurrentIndex(qMax(0, ind));
	m_bStructure->setCurrentIndex(qMax(0, m_bStructure->findData(b.structure.toLower())));
	m_bDescription->setText(b.description);
	for(auto it = m_bCounts.begin(); it != m_bCounts.end(); ++it)
		it.value()->setValue(*BuildingCountField(b, it.key()));
	m_bStackFields->setChecked(b.stackFields);
	m_bBuildZone->setChecked(b.buildZone);
	m_bLightRange->setValue(Shown(b.lightRange));
	const QStringList warnings = BuildingRuleWarnings(b);
	m_bWarnings->setText(warnings.isEmpty() ? QString() : "⚠ " + warnings.join("\n⚠ "));
	m_bWarnings->setVisible(!warnings.isEmpty());
	m_updating = was;
}

void DesignerWindow::OnBuildingChanged()
{
	if(m_updating || !m_plan.IsBuilding())
		return;
	OnAboutToChange();
	BuildingBrief& b = m_plan.building;
	b.industry = m_bIndustry->currentData().toString();
	b.structure = m_bStructure->currentData().toString();
	b.description = m_bDescription->text().trimmed();
	for(auto it = m_bCounts.constBegin(); it != m_bCounts.constEnd(); ++it)
		*BuildingCountField(b, it.key()) = it.value()->value();
	b.stackFields = m_bStackFields->isChecked();
	b.buildZone = m_bBuildZone->isChecked();
	b.lightRange = Feet(m_bLightRange->value());
	const QStringList warnings = BuildingRuleWarnings(b);
	m_bWarnings->setText(warnings.isEmpty() ? QString() : "⚠ " + warnings.join("\n⚠ "));
	m_bWarnings->setVisible(!warnings.isEmpty());
	PlanEdited();
}

// The room type box follows the mode: a building's rooms or a ship's.
void DesignerWindow::RefillRoomTypes()
{
	if(!m_roomType || m_roomTypesForBuilding == m_plan.IsBuilding())
		return;
	m_roomTypesForBuilding = m_plan.IsBuilding();
	const bool was = m_updating;
	m_updating = true;
	m_roomType->clear();
	FillShipRoomTypes(m_roomType, m_roomTypesForBuilding);
	m_updating = was;
	RefreshRooms();
}

void DesignerWindow::OnNewFighterFromModel()
{
	NewFromModel(true);
}

void DesignerWindow::OnMetric(bool metric)
{
	m_metric = metric;
	QSettings().setValue("designer/metric", metric);
	m_updating = true;
	RefreshAll();
	m_updating = false;
	ApplyTextUnits();
}

// The tooltips and labels in the unit chosen. Each keeps the text it was
// given in feet, taken again whenever the widget was given a new one.
void DesignerWindow::ApplyTextUnits()
{
	auto convert = [this](QObject* o, const char* key, const QString& now) -> QString {
		const QByteArray shown = QByteArray(key) + "Shown", orig = QByteArray(key) + "Feet";
		if(now != o->property(shown.constData()).toString())
			o->setProperty(orig.constData(), now);
		const QString base = o->property(orig.constData()).toString();
		const QString text = m_metric ? MetricText(base) : base;
		o->setProperty(shown.constData(), text);
		return text;
	};
	for(QWidget* w : findChildren<QWidget*>())
	{
		if(!w->toolTip().isEmpty())
			w->setToolTip(convert(w, "tip", w->toolTip()));
		if(QLabel* label = qobject_cast<QLabel*>(w))
			if(label != m_status && label != m_stairInfo && !label->text().isEmpty())
				label->setText(convert(label, "text", label->text()));
		if(QComboBox* combo = qobject_cast<QComboBox*>(w))
			for(int i = 0; i < combo->count(); ++i)
			{
				const QString tip = combo->itemData(i, Qt::ToolTipRole).toString();
				if(tip.isEmpty())
					continue;
				const QByteArray key = "item" + QByteArray::number(i);
				combo->setItemData(i, convert(combo, key.constData(), tip), Qt::ToolTipRole);
			}
	}
}

// The suffixes, ranges and steps of the length boxes, in feet or meters.
void DesignerWindow::ApplyUnits()
{
	struct Box { QDoubleSpinBox* box; double lo, hi, step; };
	const Box boxes[] = {
		{ m_cellFeet, 2, TriPlan::kBiggestCellFeet, .5 }, { m_deckFeet, m_plan.IsFighter() ? 4.0 : 8.0, 40, .5 }, { m_floorFeet, .5, 4, .5 }, { m_skin, .5, 10, .5 },
		{ m_windowSill, 0, 6, .5 }, { m_deskHeight, 2.2, 5.5, .1 }, { m_pilotEye, .8, 10, .1 }, { m_windowTop, 3, 20, .5 }, { m_emitterSize, 1, 200, .5 },
	};
	const bool wasUpdating = m_updating;
	m_updating = true;
	// The emitter width is the view's own setting, not the plan's: kept in feet across the change.
	const double emitterFeet = m_emitterSize->suffix() == " m" ? m_emitterSize->value() / 0.3048 : m_emitterSize->value();
	const double brushFeet = m_brushSize->suffix() == " m" ? m_brushSize->value() / 0.3048 : m_brushSize->value();
	// Kept in the plan, so set again from it after this; only their unit here.
	const Box more[] = { { m_brushSize, .25, 200, .5 }, { m_texFeet, .25, 1000, .5 }, { m_decalWidth, .5, 2000, 1 },
						 { m_bLightRange, 0, 2000, 5 }, { m_texHeight, 0, 10000, .5 }, { m_texOffsetX, -10000, 10000, .5 },
						 { m_texOffsetY, -10000, 10000, .5 } };
	for(const Box& b : more)
	{
		b.box->setDecimals(2);
		b.box->setRange(Shown(b.lo), Shown(b.hi));
		b.box->setSingleStep(m_metric ? .1 : b.step);
		b.box->setSuffix(m_metric ? " m" : " ft");
	}
	m_bLightRange->setSpecialValueText(m_metric ? "the game's own (14 m for a street light)" : "the game's own (45 ft for a street light)");
	for(const Box& b : boxes)
	{
		b.box->setDecimals(m_metric ? 2 : 1);
		b.box->setRange(Shown(b.lo), Shown(b.hi));
		b.box->setSingleStep(m_metric ? .1 : b.step);
		b.box->setSuffix(m_metric ? " m" : " ft");
	}
	m_emitterSize->setValue(Shown(emitterFeet));
	m_brushSize->setValue(Shown(brushFeet));
	m_updating = wasUpdating;
	if(m_rooms && m_rooms->currentRow() >= 0)
		OnRoomSelected(m_rooms->currentRow());		// The car height, in the new unit.
}

void DesignerWindow::OnNewFromModel()
{
	NewFromModel(false);
}

void DesignerWindow::NewFromModel(bool fighter)
{
	const QString modelFile = QFileDialog::getOpenFileName(this, fighter ? "A fighter from a 3D model" : "Fill the hull from a 3D model",
			StartFolder(Folder_Model), ModelFileFilter() + ";;All files (*)");
	if(modelFile.isEmpty())
		return;
	RememberFolder(Folder_Model, modelFile);
	QDialog dialog(this);
	dialog.setWindowTitle(fighter ? "New fighter from a 3D model (experimental)" : "New spaceship from a 3D model");
	QFormLayout* form = new QFormLayout(&dialog);
	if(fighter)
	{
		QLabel* warn = new QLabel("<b>Fighter mode is experimental.</b> The model itself is the hull, at its real "
								  "length; the plan gets 2.5 ft cells and 4.5 ft decks for the cockpit. Try every "
								  "fighter in the game before relying on it.");
		warn->setWordWrap(true);
		warn->setStyleSheet("QLabel { background: #fff3c4; color: #5a4300; border: 1px solid #d8b13a; padding: 6px; }");
		form->addRow(warn);
	}
	form->addRow(Help(fighter ? "Give the craft's real length (an F-35 is 15.7 m, a Gripen 14.1 m). Thin parts such "
							  "as wings stay on the hull but have no cells for rooms; draw the cockpit where the "
							  "body is thick enough."
							: "The model is cut into slices, one per deck, and the hull triangles of each deck are filled "
							  "in where the model is. Parts thinner than about half a cell are lost, and slopes come out "
							  "in steps of a deck, which the shaping smooths. Touch the grid up by hand afterwards."));
	PlanFromModelOptions options;
	// The cell size, the length and the cells along it go together: a length
	// gives its cells, cells give their length, and a new cell size keeps the
	// length and changes the cells.
	QDoubleSpinBox* cellSize = new QDoubleSpinBox;
	cellSize->setRange(Shown(2), Shown(TriPlan::kBiggestCellFeet));
	cellSize->setSingleStep(Shown(0.5));
	cellSize->setDecimals(m_metric ? 2 : 1);
	cellSize->setSuffix(m_metric ? " m" : " ft");
	cellSize->setValue(Shown(m_plan.cellFeet));
	cellSize->setToolTip("The side of one cell in the new plan. A door is as wide as a cell, so 5 feet or more is "
						 "best; bigger cells make a longer ship fit the grid (a ship too long for it gets them by itself).");
	if(!fighter)
		form->addRow("Cell size", cellSize);
	QDoubleSpinBox* length = new QDoubleSpinBox;
	length->setRange(Shown(fighter ? 5 : 10), Shown(TriPlan::kMaxCells * TriPlan::kBiggestCellFeet));
	length->setSuffix(m_metric ? " m" : " ft");
	length->setValue(Shown(fighter ? 50.0 : options.lengthFeet));
	form->addRow("Length", length);
	QSpinBox* cells = new QSpinBox;
	cells->setRange(4, TriPlan::kMaxCells);
	cells->setToolTip(QString("Cells from aft to fore, two of them a margin round the model. At most %1.")
			.arg(int(TriPlan::kMaxCells)));
	form->addRow("Length (cells)", cells);
	// Past the grid's most cells the ends of the model are cut off.
	QLabel* tooLong = new QLabel;
	tooLong->setWordWrap(true);
	tooLong->setStyleSheet("QLabel { color: #8a4b00; }");
	form->addRow(tooLong);
	// The hull volume at that length, against the game's limit on a ship.
	QLabel* volumeNote = new QLabel;
	volumeNote->setWordWrap(true);
	volumeNote->setToolTip("The game's own count of the hull (1 m cubes inside the model's silhouettes from all three "
						   "sides), done on the model scaled to this length. The ship built from it differs a little "
						   "(grid rounding, smoothing, doors), so this is an estimate. A ship over the limit is refused "
						   "by the game: \"Hull too big.\"");
	form->addRow(volumeNote);
	QPushButton* fitButton = new QPushButton;
	fitButton->hide();
	form->addRow(fitButton);
	auto cellFeet = [this, cellSize, fighter]() {
		return fighter ? TriPlan::kFighterCellFeet : (m_metric ? cellSize->value() / 0.3048 : cellSize->value());
	};
	auto syncing = std::make_shared<bool>(false);
	auto checkLength = [this, length, cells, tooLong, cellFeet, syncing]() {
		const double feet = m_metric ? length->value() / 0.3048 : length->value();
		const double cell = cellFeet();
		const int need = int(ceil(feet / cell)) + 2;
		*syncing = true;
		cells->setValue(qMin(need, int(TriPlan::kMaxCells)));
		*syncing = false;
		cells->setEnabled(length->isEnabled());
		// A ship too long for the grid at this cell size gets bigger cells
		// by itself (the user, 2026-12-14); only past the biggest cells are
		// the ends cut off.
		const double grown = TriPlan::CellFeetToFit(feet, cell);
		const double most = (TriPlan::kMaxCells - 2) * grown;
		tooLong->setVisible(length->isEnabled() && need > TriPlan::kMaxCells);
		const auto size = [this](double v) { return m_metric ? QString("%1 m").arg(v * 0.3048, 0, 'f', 1) : QString("%1 ft").arg(v); };
		if(grown > cell && int(ceil(feet / grown)) + 2 <= int(TriPlan::kMaxCells))
			tooLong->setText(QString("Longer than the grid holds at %1 cells: the cells will be made %2 so that the whole "
									 "ship fits (and the decks bigger if it would need more than %3). Change them later "
									 "on the Ship page.").arg(size(cell), size(grown)).arg(int(TriPlan::kMostDecksBeforeGrowing)));
		else
			tooLong->setText(QString("Longer than the grid holds: at most %1 cells, %2 at %3 cells. The ends will be cut "
									 "off.").arg(int(TriPlan::kMaxCells))
					.arg(m_metric ? QString("%1 m").arg(qRound(most * 0.3048)) : QString("%1 ft").arg(qRound(most)))
					.arg(size(grown)));
	};
	connect(length, QOverload<double>::of(&QDoubleSpinBox::valueChanged), tooLong, checkLength);
	connect(cellSize, QOverload<double>::of(&QDoubleSpinBox::valueChanged), tooLong, checkLength);
	connect(cells, QOverload<int>::of(&QSpinBox::valueChanged), length, [this, length, cellFeet, syncing](int n) {
		if(!*syncing)
			length->setValue(Shown((n - 2) * cellFeet()));
	});
	checkLength();
	QSpinBox* decks = new QSpinBox;
	decks->setRange(0, 60);
	decks->setSpecialValueText("From the length");
	decks->setToolTip("How many decks (slices) the model is cut into. The decks stay their height, so more decks "
					  "make a longer ship, which keeps more of a detailed model. The import recommends a length "
					  "when much of the model is lost.");
	form->addRow("Decks", decks);
	connect(decks, QOverload<int>::of(&QSpinBox::valueChanged), length, [length, checkLength](int n) {
		length->setEnabled(n == 0);
		checkLength();
	});
	QSpinBox* perDeck = new QSpinBox;
	perDeck->setRange(0, 9);
	perDeck->setSpecialValueText(QString("Recommended (%1)").arg(RecommendedSlicesPerDeck(m_plan.deckFeet)));
	perDeck->setToolTip("How many heights in each deck a triangle is judged at. More follow the model's shape "
						"within a deck more evenly; the deck itself stays one step of the hull.");
	form->addRow("Slices per deck", perDeck);
	QComboBox* method = new QComboBox;
	method->addItem("Slices (works on open models)");
	method->addItem("Closed pieces only (the old way)");
	method->setToolTip("Slices: each slice of the model is flooded from outside, so models made of open panels "
					   "(most models from the internet) keep all their parts, and big models need no thinning. "
					   "Closed pieces: only the parts of the model that are closed solids count.");
	form->addRow("Inside found by", method);	QDoubleSpinBox* threshold = new QDoubleSpinBox;
	threshold->setRange(.05, 1);
	threshold->setSingleStep(.05);
	threshold->setValue(options.threshold);
	threshold->setToolTip("How much of a triangle has to be inside the model for it to be hull: lower for a fuller "
						  "hull, higher for a slimmer one.");
	form->addRow("Inside at least", threshold);
	QCheckBox* flip = new QCheckBox("The model's other end is fore");
	form->addRow(flip);
	QCheckBox* yUp = new QCheckBox("The model was made with y up");
	form->addRow(yUp);
	// The model read once in the background, and its hull counted again (also in
	// the background, a moment after the length stops changing); between the
	// counts the last one is scaled by the cube of the length.
	struct VolumeProbe
	{
		AuScTriList		tris;
		AuPoint			mn, mx;
		bool			loaded = false, failed = false, counting = false;
		double			countedScale = 0;		// The scale of the last count (0: none yet).
		double			countedVolume = 0;
		double			wantedScale = 0;
	};
	auto probe = std::make_shared<VolumeProbe>();
	// The background threads may finish after the dialog is gone.
	auto alive = std::make_shared<bool>(true);
	struct AliveOff { std::shared_ptr<bool> flag; ~AliveOff() { *flag = false; } } aliveOff{alive};
	auto probeLock = std::make_shared<QMutex>();
	const bool metric = m_metric;
	const double deckFeet = fighter ? double(TriPlan::kFighterDeckFeet) : m_plan.deckFeet;
	// The length the import will make the ship, in feet, and what the model gives for it.
	auto wantedScale = [=]() {
		QMutexLocker locked(probeLock.get());
		if(!probe->loaded)
			return 0.0;
		const double ex = probe->mx.x - probe->mn.x, ey = probe->mx.y - probe->mn.y, ez = probe->mx.z - probe->mn.z;
		const double along = yUp->isChecked() ? qMax(ex, ez) : qMax(ex, ey), height = yUp->isChecked() ? ey : ez;
		if(along <= 0)
			return 0.0;
		double feet = metric ? length->value() / 0.3048 : length->value();
		if(!fighter && decks->value() > 0 && height > 1e-9)
			feet = qMin(20000.0, decks->value() * deckFeet * along / height);
		return feet / along;
	};
	auto showVolume = std::make_shared<std::function<void()> >();
	auto startCount = std::make_shared<std::function<void()> >();
	*showVolume = [=]() {
		double scale = wantedScale(), counted, volume;
		bool failed, loaded;
		{
			QMutexLocker locked(probeLock.get());
			failed = probe->failed;
			loaded = probe->loaded;
			counted = probe->countedScale;
			volume = probe->countedVolume;
		}
		if(failed || !loaded || counted <= 0 || scale <= 0)
		{
			volumeNote->setStyleSheet(QString());
			volumeNote->setText(failed ? QString() : QString("Counting the hull volume against the game's limit..."));
			fitButton->hide();
			return;
		}
		const double estimate = volume * std::pow(scale / counted, 3);
		const double feet = metric ? length->value() / 0.3048 : length->value();
		const double decksFeet = !fighter && decks->value() > 0 ? 0 : feet;		// Decks give their own length.
		double lengthNow = decksFeet;
		if(lengthNow <= 0)
		{
			QMutexLocker locked(probeLock.get());
			const double ex = probe->mx.x - probe->mn.x, ey = probe->mx.y - probe->mn.y, ez = probe->mx.z - probe->mn.z;
			lengthNow = scale * (yUp->isChecked() ? qMax(ex, ez) : qMax(ex, ey));
		}
		const HullLimitState state = HullLimitStateOf(estimate);
		double box = 0;
		{
			QMutexLocker locked(probeLock.get());
			box = HullBoxM3(probe->mn, probe->mx) * std::pow(scale, 3);
		}
		const QString freeze = PreviewFreezeText(box, estimate);
		volumeNote->setStyleSheet(state == HullLimitState::Over ? "QLabel { color: #b00020; }"
				: state == HullLimitState::Close || !freeze.isEmpty() ? "QLabel { color: #8a4b00; }" : QString());
		volumeNote->setText(HullLimitText(estimate, lengthNow, metric, true)
				+ (freeze.isEmpty() ? QString() : "\n" + freeze));
		const double fits = LongestLengthThatFits(estimate, lengthNow);
		if(state == HullLimitState::Over && fits >= 10 && decks->value() == 0)
		{
			fitButton->setText(QString("Make it %1 long").arg(metric ? QString("%1 m").arg(int(fits * 0.3048))
					: QString("%1 ft").arg(int(fits))));
			fitButton->setProperty("fitFeet", int(fits));
			fitButton->show();
		}
		else
			fitButton->hide();
	};
	*startCount = [=]() {
		const double scale = wantedScale();
		if(scale <= 0)
			return;
		{
			QMutexLocker locked(probeLock.get());
			probe->wantedScale = scale;
			if(probe->counting)
				return;		// It looks again when this count is done.
			if(probe->countedScale > 0 && qAbs(scale / probe->countedScale - 1) < 0.004)
				return;
			probe->counting = true;
		}
		std::thread([=]() {
			double done = 0, volume = 0;
			AuScTriList tris;
			{
				QMutexLocker locked(probeLock.get());
				done = probe->wantedScale;
				tris = probe->tris;
			}
			try { volume = ModelHullVolume(tris, done); } catch(...) { volume = 0; }
			{
				QMutexLocker locked(probeLock.get());
				probe->counting = false;
				if(volume > 0)
				{
					probe->countedScale = done;
					probe->countedVolume = volume;
				}
			}
			QMetaObject::invokeMethod(qApp, [=]() {
				if(!*alive)
					return;
				(*showVolume)();
				(*startCount)();		// The length may have changed meanwhile.
			}, Qt::QueuedConnection);
		}).detach();
	};
	QTimer* volumeTimer = new QTimer(&dialog);
	volumeTimer->setSingleShot(true);
	volumeTimer->setInterval(400);
	connect(volumeTimer, &QTimer::timeout, &dialog, [=]() { (*startCount)(); });
	auto changed = [=]() {
		(*showVolume)();
		volumeTimer->start();
	};
	connect(length, QOverload<double>::of(&QDoubleSpinBox::valueChanged), &dialog, changed);
	connect(decks, QOverload<int>::of(&QSpinBox::valueChanged), &dialog, changed);
	connect(yUp, &QCheckBox::toggled, &dialog, changed);
	connect(fitButton, &QPushButton::clicked, &dialog, [=]() {
		decks->setValue(0);
		length->setValue(Shown(fitButton->property("fitFeet").toInt()));
	});
	{
		const QString file = modelFile;
		const bool blueprintFile = file.endsWith(".soh", Qt::CaseInsensitive);
		if(blueprintFile)
			volumeNote->hide();
		else
			std::thread([=]() {
				AuScTriList tris;
				QString error;
				bool ok = false;
				try { ok = LoadModelForVolume(file, tris, error) && !tris.isEmpty(); } catch(...) { ok = false; }
				AuPoint mn, mx;
				if(ok)
					MeshExtents(tris, mn, mx);
				{
					QMutexLocker locked(probeLock.get());
					probe->failed = !ok;
					if(ok)
					{
						probe->tris = tris;
						probe->mn = mn;
						probe->mx = mx;
						probe->loaded = true;
					}
				}
				QMetaObject::invokeMethod(qApp, [=]() {
					if(!*alive)
						return;
					(*showVolume)();
					(*startCount)();
				}, Qt::QueuedConnection);
			}).detach();
	}
	changed();
	// What the hull is made of: the model's own surface (the plan keeps the
	// model), the drawn cells fitted to the model with straight lines
	// (experimental), or the drawn cells alone (the model let go).
	QComboBox* hullFrom = new QComboBox;
	hullFrom->addItem("The model's own surface");
	hullFrom->addItem("Fitted to the grid (few faces, editable)");
	hullFrom->addItem("Drawn cells only");
	hullFrom->setToolTip("The model's own surface: the plan keeps the model, and its surface can be the hull.\n"
						 "Fitted to the grid: the plan is drawn cells whose outline on each deck is straightened into "
						 "lines between grid corners that follow the model (Hull page, \"Draw straight edges and "
						 "slopes\"); the hull is angular, with few faces, and stays editable like any drawn plan.\n"
						 "Drawn cells only: the model is only sliced into decks and then let go; the hull is shaped from "
						 "the drawn triangles alone, and the plan no longer needs the model file.");
	form->addRow("Hull", hullFrom);
	QDoubleSpinBox* fitWithin = new QDoubleSpinBox;
	fitWithin->setRange(.1, 1.0);
	fitWithin->setSingleStep(.05);
	fitWithin->setValue(options.fitTolerance);
	fitWithin->setSuffix(" cells");
	fitWithin->setToolTip("Fitted to the grid: how far the straightened outline of a deck may be from the model's "
						  "section. Lower follows the model more closely with more lines; higher gives fewer.");
	fitWithin->setEnabled(false);
	form->addRow("Fit within", fitWithin);
	connect(hullFrom, QOverload<int>::of(&QComboBox::currentIndexChanged), fitWithin, [fitWithin](int i) {
		fitWithin->setEnabled(i == 1);
	});
	QDialogButtonBox* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
	connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
	connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
	form->addRow(buttons);
	if(dialog.exec() != QDialog::Accepted)
		return;
	options.lengthFeet = Feet(length->value());
	options.cellFeet = fighter ? TriPlan::kFighterCellFeet : Feet(cellSize->value());
	options.decks = decks->value();
	options.slicesPerDeck = perDeck->value();
	options.method = method->currentIndex() == 0 ? ModelInside::Slices : ModelInside::Solid;
	options.threshold = threshold->value();
	options.flip = flip->isChecked();
	options.yUp = yUp->isChecked();
	options.gridFit = hullFrom->currentIndex() == 1;
	options.fitTolerance = fitWithin->value();
	if(ImportModel(modelFile, options, true, fighter) && hullFrom->currentIndex() == 2)
	{
		LetGoOfModel();
		m_status->setText("Sliced the model into decks; the plan's hull is now made from the drawn triangles alone.");
	}
}

// Slices only: the plan keeps the drawn triangles and lets go of the model.
void DesignerWindow::LetGoOfModel()
{
	m_plan.model = PlanModel();
	m_hullShaped = false;
	RefreshAll();
	PlanEdited();
}

// The AI's import_model: as the menu's, with no questions asked; 'notes'
// gets what the import says about the model (closed or not, a better length).
bool DesignerWindow::AiImportModel(const QString& modelFile, const PlanFromModelOptions& options, bool fighter,
								   bool keepModel, QString& notes, QString& error, const QString& building)
{
	m_importBuilding = fighter ? QString() : building;
	const bool made = ImportModel(modelFile, options, false, fighter);
	m_importBuilding.clear();		// Also when it failed: the next import is a ship again.
	if(!made)
	{
		error = m_status->text();
		return false;
	}
	notes = m_status->text();
	if(!keepModel)
		LetGoOfModel();
	return true;
}

bool DesignerWindow::ImportModel(const QString& modelFile, PlanFromModelOptions options, bool tell, bool fighter)
{
	// 0 for the cell size of the plan open now (the dialog gives its own).
	if(fighter)
		options.cellFeet = TriPlan::kFighterCellFeet;
	else if(options.cellFeet <= 0)
		options.cellFeet = m_plan.cellFeet;
	options.deckFeet = fighter ? TriPlan::kFighterDeckFeet : m_plan.deckFeet;
	if(fighter)
		options.decks = 0;		// A fighter keeps its real length.

	// A big model takes a while (half a million faces: about a minute and a
	// half), so it is read in the background, with the step it is on shown
	// and a way to stop. The window looked frozen to the user before.
	TriPlan plan;
	QStringList notes;
	QString error;
	bool made = false;
	PlanFromModelReport report;
	if(m_shapeWorker)		// The model caches are shared with the shaping.
	{
		m_shapeWorker->wait();
		ShapingDone();
	}
	options.progress = [this](const QString& what, int done, int total) {
		SetTask(what, done, total);
		return !m_taskStopAsked.load();
	};
	// A blueprint (.SoH): its hull as it is, with its rooms and doors.
	const bool blueprint = modelFile.endsWith(".soh", Qt::CaseInsensitive);
	QThread* worker = QThread::create([&]() {
		// An exception here would end the program (std::terminate).
		try
		{
			made = blueprint ? PlanFromBlueprint(modelFile, options, plan, notes, error)
					: PlanFromModel(modelFile, options, plan, notes, error, &report);
		}
		catch(const std::bad_alloc&)
		{
			made = false;
			error = "Not enough memory to read it.";
		}
		catch(const std::exception& e)
		{
			made = false;
			error = QString("Reading it failed: %1").arg(e.what());
		}
		catch(...)
		{
			made = false;
			error = "Reading it failed.";
		}
	});
	// The progress shows in the task bar at the bottom of the window, which
	// cannot be used meanwhile.
	BeginTask(QString("Reading %1").arg(QFileInfo(modelFile).fileName()), true);
	centralWidget()->setEnabled(false);
	menuBar()->setEnabled(false);
	m_autoRedrawBox->setEnabled(false);
	QEventLoop wait;
	connect(worker, &QThread::finished, &wait, &QEventLoop::quit);
	worker->start();
	wait.exec();
	worker->wait();
	delete worker;
	const bool stopped = m_taskStopAsked.load();
	const qint64 ms = m_taskClock.elapsed();
	EndTask();
	centralWidget()->setEnabled(true);
	menuBar()->setEnabled(true);
	m_autoRedrawBox->setEnabled(true);
	if(!made && stopped)
	{
		m_status->setText("Stopped reading the model.");
		return false;
	}
	if(!made)
	{
		const QString why = QString("The plan could not be made from %1.\n\n%2").arg(QFileInfo(modelFile).fileName(),
				(notes + QStringList(error)).join("\n\n"));
		m_status->setText(why.simplified());
		if(tell)
			QMessageBox::warning(this, "New plan from a 3D model", why);
		return false;
	}
	if(blueprint)
	{
		// Its size is the blueprint's: no longer ship is offered.
		notes = notes.filter(QRegularExpression("^(?!Recommended|Only a little)"));
		report.suggestedLength = 0;
	}
	if(fighter)
	{
		plan.MakeFighter(true);
		// The real length is what it is: no longer ship is offered.
		notes = notes.filter(QRegularExpression("^(?!Recommended)"));
		report.suggestedLength = 0;
		notes << "Fighter mode (experimental): draw the cockpit room where the body is thick enough, a hull door on "
				 "its side, and a canopy of windows or ceiling windows that follow the hull; place the seat in the "
				 "Crew step.";
	}
	if(m_importBuilding.isEmpty() ? false : true)
	{
		// A building has a limit of its own, not the ship's.
		notes = notes.filter(QRegularExpression("^(?!Hull volume|The game's Preview)"));
		plan.MakeBuilding(m_importBuilding, false);
		if(!options.gridFit)		// Fitted to the grid, its lines need the angular hull.
			plan.hullStyle = "smooth";
		notes << "Building mode: deck 1 stands on the ground. Draw the rooms where the model is thick enough, a hull "
				 "door on deck 1, and set what the building is for in the Building box (first page).";
	}
	m_importBuilding.clear();
	m_undo << m_plan;
	ApplyMyTextures(plan);
	SetPlan(plan);
	m_planFile.clear();
	m_dirty = true;
	ShowStep(StepHull);
	RefreshTitle();
	m_status->setText(QString("Read %1 in %2 s. ").arg(QFileInfo(modelFile).fileName()).arg(ms / 1000.0, 0, 'f', 1)
			+ notes.join(" "));
	// What went less than well is worth more than a line in the status bar.
	// And a longer ship, when that would keep much more of the model, at the
	// press of a button.
	const QStringList worries = notes.filter(QRegularExpression("not closed|not quite closed|separate pieces|little of|Recommended|A very long ship|Too big for the grid|over the game's limit|close to the game's limit|The game's Preview"));
	if(tell && !worries.isEmpty())
	{
		QMessageBox box(QMessageBox::Information, "New plan from a 3D model",
				QString("The plan was made from %1, but look it over:\n\n%2").arg(QFileInfo(modelFile).fileName(),
						notes.join("\n\n")), QMessageBox::Ok, this);
		QPushButton* again = 0;
		if(report.suggestedLength > 0)
			again = box.addButton(QString("Make it %1 long").arg(m_metric
					? QString("%1 m").arg(Shown(report.suggestedLength), 0, 'f', 0)
					: QString("%1 ft").arg(qRound(report.suggestedLength)))
					+ (report.suggestedDecks > 0 ? QString(" (%1 decks)").arg(report.suggestedDecks) : QString()),
					QMessageBox::AcceptRole);
		box.exec();
		if(again && box.clickedButton() == again)
		{
			options.lengthFeet = report.suggestedLength;
			options.decks = 0;
			return ImportModel(modelFile, options, tell, fighter);
		}
	}
	return true;
}

void DesignerWindow::OnOpen()
{
	const QString fileName = QFileDialog::getOpenFileName(this, "Open a plan", StartFolder(Folder_Plan),
			"Triangle plans and blueprints (*.json *.SoH *.soh);;Triangle plans (*.json);;Blueprints (*.SoH *.soh)");
	if(fileName.isEmpty())
		return;
	if(fileName.endsWith(".soh", Qt::CaseInsensitive))
		OpenBlueprint(fileName);
	else
		OpenPlan(fileName);
}

void DesignerWindow::OnOpenBlueprint()
{
	const QString fileName = QFileDialog::getOpenFileName(this, "Open a blueprint", StartFolder(Folder_Blueprint),
			"Blueprints (*.SoH *.soh)");
	if(!fileName.isEmpty())
		OpenBlueprint(fileName);
}

// A blueprint becomes a new plan: its hull as it is, its rooms and doors;
// the template furnishes it again when it is built.
void DesignerWindow::OpenBlueprint(const QString& fileName)
{
	RememberFolder(Folder_Blueprint, fileName);
	m_importBuilding.clear();
	PlanFromModelOptions blueprintOptions;
	blueprintOptions.cellFeet = 0;		// The open plan's.
	ImportModel(fileName, blueprintOptions, true, false);
}

void DesignerWindow::OnSave()
{
	if(m_planFile.isEmpty())
	{
		OnSaveAs();
		return;
	}
	QString error;
	if(!m_plan.Save(m_planFile, error))
	{
		QMessageBox::warning(this, "Shipgen designer", error);
		return;
	}
	RememberFolder(Folder_Plan, m_planFile);
	m_dirty = false;
	RefreshTitle();
	m_status->setText("Saved " + m_planFile);
}

bool DesignerWindow::SaveIfChanged()
{
	if(!m_dirty)
		return true;
	const QMessageBox::StandardButton answer = QMessageBox::question(this, "Shipgen designer",
			"The plan has changes that are not saved. Save them first?",
			QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel, QMessageBox::Save);
	if(answer == QMessageBox::Cancel)
		return false;
	if(answer == QMessageBox::Save)
	{
		OnSave();
		return !m_dirty;
	}
	return true;
}

void DesignerWindow::CheckForUpdatesAtStart()
{
	if(m_updater && Updater::CheckAtStart())
		m_updater->Check(true);
}

void DesignerWindow::OnSaveAs()
{
	// A plan saved before starts next to itself; a new one in the plan library.
	QString folder = m_planFile.isEmpty() ? LibraryFolder(Folder_Plan) : QFileInfo(m_planFile).absolutePath();
	if(folder.isEmpty())
		folder = StartFolder(Folder_Plan);
	QString fileName = QFileDialog::getSaveFileName(this, "Save the plan",
			QDir(folder).filePath(SanitiseName(m_plan.name) + ".json"), "Triangle plans (*.json)");
	if(fileName.isEmpty())
		return;
	if(!fileName.endsWith(".json", Qt::CaseInsensitive))
		fileName += ".json";
	m_planFile = fileName;
	OnSave();
}

void DesignerWindow::OnExport()
{
	QString fileName = QFileDialog::getSaveFileName(this, "Save the blueprint",
			QDir(StartFolder(Folder_Blueprint)).filePath(SanitiseName(m_plan.name) + ".SoH"), "Blueprints (*.SoH)");
	if(fileName.isEmpty())
		return;
	if(!fileName.endsWith(".SoH", Qt::CaseInsensitive))
		fileName += ".SoH";
	if(SaveBlueprint(fileName))
		RememberFolder(Folder_Blueprint, fileName);
}

bool DesignerWindow::SaveBlueprint(const QString& fileName, bool ask)
{
	if(!BuildNow() && ask)
	{
		if(QMessageBox::question(this, "Shipgen designer",
				"The engine's report has errors, so the game may not take this blueprint. Save it anyway?")
				!= QMessageBox::Yes)
			return false;
	}
	if(!SaveDesign(*m_design, fileName, QList<OpaquePart>(),
			m_designIsBlueprint ? m_report.vehicleSpots : QList<VehicleSpotSave>()))
	{
		QMessageBox::warning(this, "Shipgen designer", "Could not write " + fileName);
		return false;
	}
	m_status->setText("Saved " + fileName);
	return true;
}

void DesignerWindow::OnAddDeckAbove()
{
	OnAboutToChange();
	m_plan.AddDeck(false);
	m_view->SetDeck(m_plan.Decks() - 1);
	RefreshDecks();
	OnPlanChanged(true);
}

void DesignerWindow::OnAddDeckBelow()
{
	OnAboutToChange();
	m_plan.AddDeck(true);
	m_view->SetDeck(0);
	RefreshDecks();
	OnPlanChanged(true);
}

// Puts the game's texture pictures in the texture boxes (after the game's
// texture library has been picked).
void DesignerWindow::ApplyTextureIcons()
{
	for(QComboBox* box : m_textureBoxes)
		for(int i = 0; i < box->count(); ++i)
			box->setItemIcon(i, GameTextureIcon(box->itemData(i).toInt()));
}

void DesignerWindow::OnCopyDeck(bool withRooms)
{
	const int deck = m_view->Deck();
	bool ok = false;
	const int times = QInputDialog::getInt(this, withRooms ? "Copy this deck" : "Copy the floor",
			QString(withRooms ? "How many copies of deck %1 go on top of it (with its rooms and all on it)?"
					: "How many copies of deck %1's hull and paint go on top of it (no rooms)?").arg(deck + 1),
			1, 1, 50, 1, &ok);
	if(!ok)
		return;
	OnAboutToChange();
	const int rooms = m_plan.CopyDeck(deck, times, withRooms);
	m_view->SetDeck(deck + times);
	RefreshDecks();
	RefreshRooms();
	OnPlanChanged(true);
	m_status->setText(withRooms ? QString("Deck %1 copied %2 time(s) on top of it, with %3 new room(s).")
			.arg(deck + 1).arg(times).arg(rooms)
			: QString("Deck %1's floor copied %2 time(s) on top of it.").arg(deck + 1).arg(times));
}

void DesignerWindow::OnRemoveDeck()
{
	if(m_plan.Decks() <= 1)
		return;
	OnAboutToChange();
	m_plan.RemoveDeck(m_view->Deck());
	m_view->SetDeck(qMin(m_view->Deck(), m_plan.Decks() - 1));
	RefreshDecks();
	OnPlanChanged(true);
}

void DesignerWindow::Flip(bool foreAft, bool portStarboard, bool upsideDown, bool deckOnly)
{
	OnAboutToChange();
	const int deck = m_view->Deck();
	const int lost = m_plan.Flip(foreAft, portStarboard, upsideDown, deckOnly ? deck : -1);
	if(upsideDown && !deckOnly)
		m_view->SetDeck(m_plan.Decks() - 1 - deck);
	RefreshDecks();
	RefreshRooms();
	m_view->update();
	QString what = foreAft && portStarboard ? "Turned around" : foreAft ? "Fore and aft swapped"
			: portStarboard ? "Mirrored" : "Turned upside down";
	QString text = deckOnly ? QString("%1: deck %2.").arg(what).arg(deck + 1) : what + ".";
	if(lost > 0)
		text += QString(" %1 ladder(s), stairs or parking spot(s) no longer fitted and were taken away (Undo brings "
						"them back).").arg(lost);
	if(deckOnly && m_plan.model.asHull)
		text += " The hull is the 3D model itself, which does not change with one deck.";
	m_status->setText(text);
	OnPlanChanged(true);
}

void DesignerWindow::Rotate(bool clockwise, bool deckOnly)
{
	OnAboutToChange();
	const int deck = m_view->Deck();
	bool grew = false;
	const int lost = m_plan.Rotate(clockwise, deckOnly ? deck : -1, &grew);
	RefreshAll();
	if(!deckOnly || grew)
		m_view->FitToWindow();
	m_view->update();
	const QString what = clockwise ? "Turned 90° clockwise" : "Turned 90° anticlockwise";
	QString text = deckOnly ? QString("%1: deck %2.").arg(what).arg(deck + 1) : what + ".";
	if(grew)
		text += QString(" The grid was made %1 by %2 cells so the turned deck fits.").arg(m_plan.Width()).arg(m_plan.Depth());
	if(lost > 0)
		text += QString(" %1 ladder(s), stairs or parking spot(s) no longer fitted and were taken away (Undo brings "
						"them back).").arg(lost);
	if(deckOnly && m_plan.model.asHull)
		text += " The hull is the 3D model itself, which does not change with one deck.";
	m_status->setText(text);
	OnPlanChanged(true);
}

void DesignerWindow::OnResize()
{
	OnAboutToChange();
	m_plan.Resize(m_width->value(), m_depth->value());
	m_view->FitToWindow();
	OnPlanChanged(true);
}

// The words and the cut-through pictures under the window choices: the Glass
// of the window tool, the ceiling windows' glass and the Hull page's glass.
// They say what the build does with the plan as it is now, so "as the ship"
// shows what the Hull page makes of it.
void DesignerWindow::ScriptGenerate(const QString& kind, const QString& style, int seed, const QString& file, const QStringList& more)
{
	QTimer::singleShot(300, this, [=]() {
		QWidget* dialog = QApplication::activeModalWidget();
		if(!dialog)
			return;
		auto pick = [dialog](const char* name, const QString& key) {
			if(QComboBox* box = dialog->findChild<QComboBox*>(name))
				box->setCurrentIndex(qMax(0, box->findData(key)));
		};
		pick("generateKind", kind);
		pick("generateStyle", style);
		if(QSpinBox* box = dialog->findChild<QSpinBox*>("generateSeed"))
			box->setValue(seed);
		// And, after a comma each: the size's number and the weapon bays.
		if(more.size() > 0)
			if(QComboBox* box = dialog->findChild<QComboBox*>("generateSize"))
				box->setCurrentIndex(more.at(0).toInt());
		if(more.size() > 1)
			if(QSpinBox* box = dialog->findChild<QSpinBox*>("generateWeaponBays"))
				box->setValue(more.at(1).toInt());
		for(SketchView* v : dialog->findChildren<SketchView*>())
			v->ShowNow();
		dialog->grab().save(file);
		static_cast<QDialog*>(dialog)->reject();
	});
	OnGenerate();
}

void DesignerWindow::ScriptRoomTool(const QString& tool, const QString& glass, const QPoint& hover)
{
	// The piece tool takes the kind of piece in place of the glass.
	if(tool == "pieces")
		if(QComboBox* kind = findChild<QComboBox*>("pieceKind"))
		{
			kind->setCurrentIndex(qMax(0, kind->findData(glass)));
			for(QWidget* w = kind; w; w = w->parentWidget())
				if(QScrollArea* area = qobject_cast<QScrollArea*>(w))
					QTimer::singleShot(200, this, [this, area]() {
						area->ensureWidgetVisible(m_pieceRow, 0, 10);
						area->horizontalScrollBar()->setValue(0);
					});
		}
	m_roomTool->setCurrentIndex(qMax(0, m_roomTool->findData(tool)));
	const int g = m_wallWindowStyle->findData(glass);
	if(g >= 0)
		m_wallWindowStyle->setCurrentIndex(g);
	const int sg = m_skylightShape->findData(glass);
	if(sg >= 0)
		m_skylightShape->setCurrentIndex(sg);
	if(hover.x() >= 0)
	{
		QTimer::singleShot(1000, this, [this, hover]() {
			QMouseEvent move(QEvent::MouseMove, QPointF(hover), Qt::NoButton, Qt::NoButton, Qt::NoModifier);
			QApplication::sendEvent(m_view, &move);
		});
	}
}

void DesignerWindow::UpdateWindowHelp()
{
	if(!m_windowInfo || !m_skylightInfo || !m_hullWindowInfo)
		return;
	const QString chosen = m_wallWindowStyle->currentData().toString();
	m_windowInfo->setText(WindowStyleText(m_plan, chosen));
	m_windowDiagram->SetKey(WindowStyleKey(m_plan, chosen));
	const QString shape = m_skylightShape->currentData().toString();
	m_skylightInfo->setText(WindowStyleText(m_plan, shape, true));
	m_skylightDiagram->SetKey(SkylightStyleKey(m_plan, shape));
	const QString glass = m_hullWindowGlass->currentData().toString();
	m_hullWindowInfo->setText((m_hullWindows->isChecked() ? QString()
			: QString("<i>Only for windows that follow the hull: the box above is off, so they are cut with a frame "
					  "unless the Rooms page's window tool says otherwise.</i><br>"))
			+ WindowStyleText(m_plan, glass));
	// A word-wrapped label in a nested layout is given too little height; ask for what its text needs.
	for(QLabel* label : { m_windowInfo, m_skylightInfo, m_hullWindowInfo, m_toolInfo })
		label->setMinimumHeight(label->heightForWidth(label->maximumWidth()) + 4);
}

void DesignerWindow::OnSettingsChanged()
{
	if(m_updating)
		return;
	OnAboutToChange();
	m_plan.name = m_name->text().trimmed().isEmpty() ? m_plan.name : m_name->text().trimmed();
	m_plan.templateKey = m_template->currentData().toString();
	m_plan.ftlDrive = m_ftl->currentData().toString();
	m_plan.maneuverDrive = m_maneuver->currentData().toString();
	m_plan.streamline = m_hullType->currentData().toString();
	m_plan.station = m_station->isChecked();
	m_plan.leaveOut.clear();
	if(m_noShields->isChecked())
		m_plan.leaveOut << "shield";
	if(m_noWeapons->isChecked())
		m_plan.leaveOut << "firecontrol";
	m_plan.fireControlModule = m_fireControl->currentData().toInt();
	m_fireControl->setEnabled(m_plan.IsBuilding() || !m_noWeapons->isChecked());
	if(m_noTransporter->isChecked())
		m_plan.leaveOut << "transporter";
	// Only what was changed: a length shown in meters and read back would
	// otherwise creep by the rounding.
	auto read = [this](QDoubleSpinBox* box, double& feet) {
		if(fabs(box->value() - Shown(feet)) > 1e-9)
			feet = Feet(box->value());
	};
	read(m_cellFeet, m_plan.cellFeet);
	read(m_deckFeet, m_plan.deckFeet);
	read(m_floorFeet, m_plan.floorFeet);
	read(m_skin, m_plan.skinFeet);
	m_plan.smoothing = m_smoothing->value();
	m_plan.maxFaces = m_maxFaces->value();
	m_plan.panels = m_panels->value();
	m_plan.model.asHull = m_plan.model.IsSet() && m_modelHull->isChecked();
	m_plan.model.sharp = m_modelHullShape->currentData().toBool();
	m_modelHullShape->setEnabled(m_plan.model.asHull);
	m_plan.model.hullFrom = m_modelHullFrom->currentData().toString();
	m_modelHullFrom->setEnabled(m_plan.model.asHull && m_plan.model.sharp);
	m_plan.model.fillHollow = m_modelFillHollow->isChecked();
	m_modelFillHollow->setEnabled(m_plan.model.asHull && m_plan.model.sharp);
	m_plan.slopedDecks = m_slopedDecks->isChecked();
	m_plan.roofsWalkable = m_roofsWalkable->isChecked();
	m_plan.hullStyle = m_hullStyle->currentData().toString();
	m_plan.hullDoorExit = m_hullDoorExit->currentData().toString();
	read(m_windowSill, m_plan.windowSillFeet);
	read(m_windowTop, m_plan.windowTopFeet);
	m_plan.joinWindows = m_joinWindows->isChecked();
	m_plan.wallTex = m_shipWallTex->currentData().toInt();
	m_plan.floorTex = m_shipFloorTex->currentData().toInt();
	m_plan.ceilingTex = m_shipCeilingTex->currentData().toInt();
	m_plan.doorTex = m_shipDoorTex->currentData().toInt();
	m_plan.interiorStyle = m_shipInteriorStyle->currentData().toString();
	m_plan.interiorShapes = m_shipShapes->isChecked();
	m_plan.flatWindows = m_flatWindows->isChecked();
	m_plan.windowStyle = m_hullWindows->isChecked() ? QString("hull") : QString();
	m_plan.hullWindowGlass = m_hullWindowGlass->currentData().toString();
	m_plan.windowLining = m_windowLining->isChecked();
	m_plan.canopyOpen = m_canopyInside->currentData().toBool();
	UpdateWindowHelp();
	m_plan.shieldColour = m_shieldColourNow;
	m_plan.shieldOpacity = m_shieldOpacity->value() / 100.0;
	m_plan.bridgeStyle = m_bridgeStyle->currentData().toString();
	// A height is the plan's own only once it is changed: until then it follows
	// the usual height for sitting or standing.
	if(fabs(m_deskHeight->value() - Shown(m_plan.DeskTopFeet())) > 1e-9)
		m_plan.deskHeightFeet = Feet(m_deskHeight->value());
	m_plan.deskStanding = m_deskPosture->currentData().toBool();
	if(fabs(m_pilotEye->value() - Shown(m_plan.PilotEye())) > .006)
		m_plan.pilotEyeFeet = Feet(m_pilotEye->value());
	m_plan.consoleHolo = m_consoleHolo->isChecked() && m_plan.StationStyle() != "holographic";
	m_plan.statusDisplays = m_statusDisplays->isChecked();
	m_plan.directionSigns = m_directionSigns->isChecked();
	m_plan.volumeGrid = m_volumeGrid->isChecked();
	m_plan.panelLines = m_panelLines->currentData().toString();
	m_plan.ceilingLights = m_ceilingLights->currentData().toString();
	m_plan.lightColour = m_lightColourNow;
	m_plan.lightStrength = m_lightStrength->value();
	m_plan.lightRoomsDim = m_lightRoomsDim->isChecked();
	m_plan.deckPlans = m_deckPlans->isChecked();
	m_plan.holoDisplays = m_holoDisplays->currentData().toString();
	m_plan.holoMap = m_holoMap->currentData().toString();
	m_plan.holoNavPlace = m_holoNavPlace->currentData().toString();
	m_plan.holoSensorPlace = m_holoSensorPlace->currentData().toString();
	m_holoNavPlace->setEnabled(m_plan.holoMap == "nav" || m_plan.holoMap == "both");
	m_holoSensorPlace->setEnabled(m_plan.holoMap == "sensors" || m_plan.holoMap == "both");
	m_deskHeight->setValue(Shown(m_plan.DeskTopFeet()));
	m_deskPosture->setEnabled(IsDeskBridgeStyle(m_plan.StationStyle()));
	m_deskHeight->setEnabled(IsDeskBridgeStyle(m_plan.StationStyle()));
	m_consoleHolo->setEnabled(IsDeskBridgeStyle(m_plan.StationStyle()) && m_plan.StationStyle() != "holographic");
	if(m_plan.deckFeet - m_plan.floorFeet < 7.0)
		m_status->setText(m_metric ? "A room needs 2.1 m of headroom: the deck height less the floor is less than that."
				: "A room needs 7 feet of headroom: the deck height less the floor is less than that.");
	m_view->update();
	OnPlanChanged(true);
}

void DesignerWindow::OnAddRoom()
{
	// A dialog of its own, so that choosing the new room's type does not
	// change the room picked in the list (the type box there edits it).
	QStringList labels;
	for(const PlanRoom& r : m_plan.rooms)
		labels << r.label;
	auto freeName = [&labels](const QString& type) {
		int n = 1;
		while(labels.contains(QString("%1 %2").arg(type).arg(n)))
			++n;
		return QString("%1 %2").arg(type).arg(n);
	};
	QDialog dialog(this);
	dialog.setWindowTitle("Add a room");
	QFormLayout* form = new QFormLayout(&dialog);
	QComboBox* typeBox = new QComboBox;
	FillShipRoomTypes(typeBox, m_plan.IsBuilding());
	typeBox->setToolTip("The engine's own room types. The stations of the ship go into rooms of the right type: "
						"the helm on the bridge, the engineer in engineering, and so on.");
	static QString lastType;
	if(!lastType.isEmpty())
		PickRoomType(typeBox, lastType);
	else
		PickRoomType(typeBox, "Hall");
	form->addRow("Type", typeBox);
	QLineEdit* nameEdit = new QLineEdit(freeName(typeBox->currentData().toString()));
	nameEdit->setToolTip("The room's name in the blueprint. Every room needs its own.");
	form->addRow("Name", nameEdit);
	// The name follows the type until it is typed in.
	bool typed = false;
	connect(nameEdit, &QLineEdit::textEdited, &dialog, [&typed]() { typed = true; });
	connect(typeBox, QOverload<int>::of(&QComboBox::currentIndexChanged), &dialog, [&](int) {
		if(!typed)
			nameEdit->setText(freeName(typeBox->currentData().toString()));
	});
	QDialogButtonBox* box = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
	box->button(QDialogButtonBox::Ok)->setText("Add");
	form->addRow(box);
	connect(box, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
	connect(box, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
	QString label;
	while(true)
	{
		if(dialog.exec() != QDialog::Accepted)
			return;
		label = nameEdit->text().trimmed();
		if(!label.isEmpty() && !labels.contains(label))
			break;
		QMessageBox::information(this, "Add a room", label.isEmpty() ? "The room needs a name."
				: "Another room already has that name; every room needs its own.");
	}
	const QString type = typeBox->currentData().toString();
	lastType = type;
	OnAboutToChange();
	PlanRoom room;
	room.type = type;
	room.label = label;
	room.colour = RoomColour(m_plan.rooms.size());
	m_plan.rooms << room;
	RefreshRooms();
	m_rooms->setCurrentRow(m_plan.rooms.size() - 1);
	m_roomTool->setCurrentIndex(0);
	OnPlanChanged(false);
}

void DesignerWindow::OnRemoveRoom()
{
	const int row = m_rooms->currentRow();
	if(row < 0 || row >= m_plan.rooms.size())
		return;
	OnAboutToChange();
	// Take the room off its triangles and move the higher room numbers down.
	for(int d = 0; d < m_plan.Decks(); ++d)
		for(int cy = 0; cy < m_plan.Depth(); ++cy)
			for(int cx = 0; cx < m_plan.Width(); ++cx)
				for(int k = 0; k < 4; ++k)
				{
					const TriRef t(d, cx, cy, k);
					const int r = m_plan.Room(t);
					if(r == row)
						m_plan.SetRoom(t, -1);
					else if(r > row)
						m_plan.SetRoom(t, r - 1);
				}
	m_plan.rooms.removeAt(row);
	m_plan.Tidy();
	RefreshRooms();
	m_view->update();
	OnPlanChanged(false);
}

void DesignerWindow::OnRoomSelected(int row)
{
	if(row < 0 || row >= m_plan.rooms.size())
		return;
	const bool was = m_updating;
	m_updating = true;
	// Every field from this room, with the list entry for a value the list
	// does not have added rather than another one shown.
	auto pickTexture = [](QComboBox* box, int tex) {
		int i = box->findData(tex);
		if(i < 0)
		{
			box->addItem(QString("Texture %1").arg(tex), tex);
			i = box->count() - 1;
		}
		box->setCurrentIndex(i);
	};
	PickRoomType(m_roomType, m_plan.rooms.at(row).type);
	m_roomLabel->setText(m_plan.rooms.at(row).label);
	pickTexture(m_roomWallTex, m_plan.rooms.at(row).wallTex);
	pickTexture(m_roomFloorTex, m_plan.rooms.at(row).floorTex);
	pickTexture(m_roomCeilingTex, m_plan.rooms.at(row).ceilingTex);
	m_roomInteriorStyle->setCurrentIndex(qMax(0, m_roomInteriorStyle->findData(m_plan.rooms.at(row).interiorStyle)));
	m_roomShapes->setCurrentIndex(qMax(0, m_roomShapes->findData(m_plan.rooms.at(row).shapes)));
	m_bridgeLayout->setCurrentIndex(qMax(0, m_bridgeLayout->findData(m_plan.rooms.at(row).bridgeLayout)));
	m_bridgeLayout->setVisible(m_plan.rooms.at(row).type == "Bridge");
	m_bridgeLayoutLabel->setVisible(m_plan.rooms.at(row).type == "Bridge");
	const bool lift = IsLiftRoomType(m_plan.rooms.at(row).type);
	m_carHeight->setVisible(lift);
	m_carHeightLabel->setVisible(lift);
	m_carHeight->setSuffix(m_metric ? " m" : " ft");
	m_carHeight->setMaximum(Shown(60));
	m_carHeight->setValue(Shown(m_plan.rooms.at(row).carFeet));
	for(int i = 0; i < 4; ++i)
		m_access[i]->setChecked(m_plan.rooms.at(row).access & (1 << i));
	ShowRoomLight(row);
	m_updating = was;
	m_view->SetRoom(row);
}

void DesignerWindow::ShowRoomLight(int row)
{
	const QColor c = row >= 0 && row < m_plan.rooms.size() ? m_plan.rooms.at(row).lightColour : QColor();
	m_roomLight->setText(c.isValid() ? c.name() : QString("The plan's"));
	m_roomLight->setStyleSheet(c.isValid() ? QString("background-color: %1; color: %2").arg(c.name(),
			c.lightness() > 128 ? "black" : "white") : QString());
}

void DesignerWindow::OnRoomEdited()
{
	if(m_updating)
		return;
	const int row = m_rooms->currentRow();
	if(row < 0 || row >= m_plan.rooms.size())
		return;
	// Only the field that was changed is taken into the room: the others may
	// still show what they showed before (a name being typed, say), and must
	// not overwrite this room's own.
	QObject* from = sender();
	auto changed = [from](QObject* field) { return !from || from == field; };
	bool accessChanged = !from;
	for(int i = 0; i < 4; ++i)
		accessChanged = accessChanged || from == m_access[i];
	const QString label = m_roomLabel->text().trimmed();
	if(changed(m_roomLabel))
	{
		if(label == m_plan.rooms.at(row).label)
		{
			if(from)
				return;
		}
		else
			for(int i = 0; i < m_plan.rooms.size(); ++i)
				if(i != row && m_plan.rooms.at(i).label == label)
				{
					m_status->setText("Another room already has that name; every room needs its own.");
					return;
				}
	}
	OnAboutToChange();
	PlanRoom& room = m_plan.rooms[row];
	if(changed(m_roomType))
		room.type = m_roomType->currentData().toString();
	if(changed(m_roomWallTex))
		room.wallTex = m_roomWallTex->currentData().toInt();
	if(changed(m_roomFloorTex))
		room.floorTex = m_roomFloorTex->currentData().toInt();
	if(changed(m_roomCeilingTex))
		room.ceilingTex = m_roomCeilingTex->currentData().toInt();
	if(changed(m_roomInteriorStyle))
		room.interiorStyle = m_roomInteriorStyle->currentData().toString();
	if(changed(m_roomShapes))
		room.shapes = m_roomShapes->currentData().toString();
	if(changed(m_carHeight))
		room.carFeet = m_metric ? m_carHeight->value() / 0.3048 : m_carHeight->value();
	if(accessChanged)
	{
		int access = 0;
		for(int i = 0; i < 4; ++i)
			if(m_access[i]->isChecked())
				access |= 1 << i;
		if(!access)
		{
			m_status->setText("A room has to let someone in; it is open to everyone again.");
			access = 15;
		}
		room.access = access;
	}
	if(changed(m_roomLabel) && !label.isEmpty())
		room.label = label;
	RefreshRooms();
	OnRoomSelected(row);		// A lift shows its car height.
	m_view->update();
	OnPlanChanged(false);
}

void DesignerWindow::OnAddColour()
{
	const QColor c = QColorDialog::getColor(QColor(170, 40, 40), this, "A colour for the hull");
	if(!c.isValid())
		return;
	OnAboutToChange();
	PlanPaint p;
	p.colour = c;
	p.name = c.name();
	m_plan.palette << p;
	RefreshPalette();
	m_palette->setCurrentRow(m_plan.palette.size() - 1);
	OnPlanChanged(false);
}

void DesignerWindow::OnAddEmpireColour()
{
	bool ok = false;
	const int which = QInputDialog::getInt(this, "An empire colour", "Which of the owner's colours (1 to 3)?", 1, 1, 3, 1, &ok);
	if(!ok)
		return;
	OnAboutToChange();
	PlanPaint p;
	p.theme = which - 1;
	static const QColor shown[3] = { QColor(60, 90, 160), QColor(200, 200, 210), QColor(160, 60, 60) };
	p.colour = shown[which - 1];
	p.name = QString("Empire colour %1").arg(which);
	m_plan.palette << p;
	RefreshPalette();
	m_palette->setCurrentRow(m_plan.palette.size() - 1);
	OnPlanChanged(false);
}

void DesignerWindow::OnRemoveColour()
{
	const int row = m_palette->currentRow();
	if(row <= 0 || row >= m_plan.palette.size())
		return;			// The base coat stays.
	OnAboutToChange();
	for(int d = 0; d < m_plan.Decks(); ++d)
		for(int cy = 0; cy < m_plan.Depth(); ++cy)
			for(int cx = 0; cx < m_plan.Width(); ++cx)
				for(int k = 0; k < 4; ++k)
				{
					const TriRef t(d, cx, cy, k);
					const int p = m_plan.Paint(t);
					if(p == row)
						m_plan.SetPaint(t, 0);
					else if(p > row)
						m_plan.SetPaint(t, p - 1);
				}
	for(PlanStroke& s : m_plan.strokes)
		if(s.paint == row)
			s.paint = 0;
		else if(s.paint > row)
			--s.paint;
	m_plan.palette.removeAt(row);
	RefreshPalette();
	OnPlanChanged(true);
}

void DesignerWindow::OnColourSelected(int row)
{
	if(row >= 0)
		m_view->SetPaintIndex(row);
	if(m_livery)
	{
		const bool was = m_updating;
		m_updating = true;
		m_livery->setChecked(row >= 0 && row < m_plan.palette.size() && m_plan.palette.at(row).livery);
		m_updating = was;
	}
	RefreshFinish();
	RefreshTexture();
}

// Puts the finish of the colour picked in the controls.
void DesignerWindow::RefreshFinish()
{
	if(!m_transparency)
		return;
	const int row = m_palette->currentRow();
	const bool valid = row >= 0 && row < m_plan.palette.size();
	const PlanPaint p = valid ? m_plan.palette.at(row) : PlanPaint();
	const bool was = m_updating;
	m_updating = true;
	// A named list: a range-for over 'QList<QWidget*>() << ...' would loop
	// over a temporary that is already gone (operator<< returns a reference).
	QList<QWidget*> controls;
	controls << m_finishPreset << m_transparency << m_selfLit << m_shine << m_reflect << m_glow << m_effect;
	for(QWidget* w : controls)
		w->setEnabled(valid);
	m_effectDensity->setEnabled(valid && p.effect > 0);
	m_effectDensity->setValue(qRound(p.effectDensity * 100.f));
	m_transparency->setValue(qRound((1.f - p.opacity) * 100.f));
	m_selfLit->setValue(qRound(p.selfLit * 100.f));
	m_shine->setValue(p.shine);
	m_reflect->setValue(qRound(p.reflect * 100.f));
	m_effect->setCurrentIndex(qBound(0, p.effect, m_effect->count() - 1));
	if(p.HasGlow())
	{
		m_glow->setIcon(Swatch(p.glow));
		m_glow->setText(p.glow.name());
	}
	else
	{
		m_glow->setIcon(QIcon());
		m_glow->setText("None - choose...");
	}
	QString note;
	if(valid && p.opacity < 1.f)
		note = row == 0 ? "The base coat is see-through: from outside, the whole ship shows its rooms and "
						  "insides. Usually only glass, lights and fields should be."
						: "See-through: from outside, the rooms behind it show through.";
	m_finishNote->setText(note);
	m_finishNote->setVisible(!note.isEmpty());
	m_updating = was;
}

// Changes the finish of the colour picked, as one step to undo.
// Puts the texture of the colour picked in the controls.
void DesignerWindow::RefreshTexture()
{
	if(!m_texKind)
		return;
	const int row = m_palette->currentRow();
	const bool valid = row >= 0 && row < m_plan.palette.size();
	const PlanPaint p = valid ? m_plan.palette.at(row) : PlanPaint();
	const bool was = m_updating;
	m_updating = true;
	const bool proc = IsProcTexSpec(p.texFile);
	const QString kind = p.texLib >= 0 ? "game" : proc ? "proc" : (!p.texFile.isEmpty() ? "file" : "none");
	ProcTex tex;
	QString unused;
	if(!proc || !ParseProcTex(p.texFile, tex, unused))
		DefaultProcTex(m_procKind->currentData().toString(), tex);
	for(QWidget* w : std::initializer_list<QWidget*>{ m_procKind, m_procColour[0], m_procColour[1], m_procColour[2],
			m_procWear, m_procLit, m_procSeed })
		w->setEnabled(valid && proc);
	m_procKind->setCurrentIndex(qMax(0, m_procKind->findData(tex.kind)));
	const QColor colours[3] = { tex.colour, tex.colour2, tex.colour3 };
	for(int i = 0; i < 3; ++i)
	{
		m_procColour[i]->setIcon(Swatch(colours[i]));
		m_procColour[i]->setText(colours[i].name());
	}
	m_procWear->setValue(tex.wear);
	m_procLit->setValue(tex.lit);
	m_procSeed->setValue(tex.seed);
	m_procPreview->setPixmap(proc ? QPixmap::fromImage(MakeProcTex(tex, 96)) : QPixmap());
	m_texKind->setEnabled(valid);
	m_texKind->setCurrentIndex(qMax(0, m_texKind->findData(kind)));
	m_texLib->setEnabled(valid && kind == "game");
	if(p.texLib >= 0)
		m_texLib->setCurrentIndex(qMax(0, m_texLib->findData(p.texLib)));
	m_texFile->setEnabled(valid && kind != "game" && kind != "proc");
	m_texFile->setText(kind == "file" ? QFileInfo(p.texFile).fileName() : QString("Choose an image..."));
	m_texFile->setToolTip(kind == "file" ? p.texFile : QString("An image file of your own (PNG, JPG, ...). It "
			"repeats over the hull, so one that tiles without seams looks best."));
	const bool textured = valid && kind != "none";
	m_texWrap->setEnabled(textured);
	m_texWrap->setCurrentIndex(qMax(0, m_texWrap->findData(p.wrap)));
	m_texFeet->setEnabled(textured && p.wrap != "sphere");
	m_texFeet->setValue(Shown(p.texFeet));
	m_texRotate->setEnabled(textured);
	m_texRotate->setValue(p.texRotate);
	m_texHeight->setEnabled(textured && p.wrap != "sphere" && !p.texOnce);
	m_texHeight->setValue(p.texHeightFeet > 0 ? Shown(p.texHeightFeet) : 0.0);
	m_texOnce->setEnabled(textured && p.wrap != "face" && p.wrap != "sphere");
	m_texOnce->setChecked(p.texOnce);
	m_texOffsetX->setEnabled(textured && p.wrap != "sphere");
	m_texOffsetX->setValue(Shown(p.texOffsetX));
	m_texOffsetY->setEnabled(textured && p.wrap != "sphere");
	m_texOffsetY->setValue(Shown(p.texOffsetY));
	m_texTint->setEnabled(textured);
	m_texTint->setValue(qRound(p.tint * 100.f));
	const bool ownImage = valid && (kind == "file" || kind == "proc");
	m_texCompress->setEnabled(ownImage);
	const int side = p.texMaxSide > 0 ? p.texMaxSide : m_plan.textureMaxSide;
	m_texCompress->setText(!ownImage ? QString("(game textures are not in the blueprint)")
			: QString("%1, %2 px%3...").arg(TexCompressionLabel(p.texCompression.isEmpty() ? m_plan.textureCompression
			: p.texCompression)).arg(side).arg(p.texCompression.isEmpty() && p.texMaxSide <= 0 ? " (as the plan)" : ""));
	m_planCompress->setText(QString("%1, %2 px...").arg(TexCompressionLabel(m_plan.textureCompression))
			.arg(m_plan.textureMaxSide));
	m_updating = was;
}

// The colour's own texture image at its own size (at most 2048 pixels a
// side), before it is made smaller and compressed; null for none or a game
// texture.
QImage DesignerWindow::PaintPreviewImage(const PlanPaint& p) const
{
	if(p.texLib >= 0 || p.texFile.isEmpty())
		return QImage();
	QImage image;
	QString unused;
	if(!LoadPaintImage(p.texFile, image, unused, kMostImageSide) || image.isNull())
		return QImage();
	return image;
}

void DesignerWindow::EditTexture(const std::function<void(PlanPaint&)>& change)
{
	const int row = m_palette->currentRow();
	if(m_updating || row < 0 || row >= m_plan.palette.size())
		return;
	PlanPaint p = m_plan.palette.at(row);
	change(p);
	const PlanPaint& old = m_plan.palette.at(row);
	if(p.texLib == old.texLib && p.texFile == old.texFile && p.wrap == old.wrap && p.texFeet == old.texFeet &&
			p.texRotate == old.texRotate && p.tint == old.tint && p.texHeightFeet == old.texHeightFeet &&
			p.texOffsetX == old.texOffsetX && p.texOffsetY == old.texOffsetY && p.texOnce == old.texOnce &&
			p.texCompression == old.texCompression && p.texMaxSide == old.texMaxSide)
		return;
	OnAboutToChange();
	m_plan.palette[row] = p;
	RefreshPalette();
	OnPlanChanged(true);
}

void DesignerWindow::EditFinish(const std::function<void(PlanPaint&)>& change)
{
	const int row = m_palette->currentRow();
	if(m_updating || row < 0 || row >= m_plan.palette.size())
		return;
	PlanPaint p = m_plan.palette.at(row);
	change(p);
	const PlanPaint& old = m_plan.palette.at(row);
	if(p.opacity == old.opacity && p.selfLit == old.selfLit && p.shine == old.shine && p.reflect == old.reflect &&
			p.glow == old.glow && p.effect == old.effect && p.effectDensity == old.effectDensity)
		return;
	OnAboutToChange();
	m_plan.palette[row] = p;
	RefreshPalette();
	OnPlanChanged(true);
}

void DesignerWindow::RunShapeJob(ShapeJob& job, const PlanProgress& progress)
{
	// An exception on the worker thread ended the program (std::terminate:
	// the lighthouse_v3 crashes, 4 Dec 2026); it is caught and said instead.
	auto fail = [&job](const QString& why) {
		ShapeJob empty;
		empty.plan = job.plan;
		empty.makeDesign = job.makeDesign;
		delete job.design;
		job = empty;
		job.error = why;
	};
	try
	{
		RunShapeJobSteps(job, progress);
	}
	catch(const std::bad_alloc&)
	{
		fail("Not enough memory to shape this hull. Make the hull smaller, use fewer decks or a bigger cell size, "
				"or choose a smoother hull style than angular.");
	}
	catch(const std::exception& e)
	{
		fail(QString("Shaping the hull failed: %1").arg(e.what()));
	}
	catch(...)
	{
		fail("Shaping the hull failed.");
	}
}

void DesignerWindow::RunShapeJobSteps(ShapeJob& job, const PlanProgress& progress)
{
	// SHIPGEN_DEBUG: how long each stage takes after an edit (for paint,
	// the hull and the rooms' fit are kept: BuildPlanHull).
	QElapsedTimer timer;
	timer.start();
	const bool debug = !qgetenv("SHIPGEN_DEBUG").isEmpty();
	job.hull = BuildPlanHull(job.plan, progress);
	if(debug)
		fprintf(stderr, "shape job: hull %lld ms (%s)\n", timer.elapsed(), HullCacheReused() ? "kept" : "shaped");
	if(!job.hull.tris.isEmpty())
	{
		if(progress)
			progress("Finding where rooms fit inside the hull", 0, 0);
		job.roomable = RoomableTriangles(job.plan, job.hull);
		if(debug)
			fprintf(stderr, "shape job: roomable at %lld ms\n", timer.elapsed());
		if(progress)
			progress("Counting the hull volume", 0, 0);
		QElapsedTimer clock;
		clock.start();
		job.hullVolume = PlanHullVolume(job.plan, job.hull);
		job.volumeSeconds = clock.nsecsElapsed() / 1e9;
	}
	if(job.makeDesign)
	{
		if(progress)
			progress(QString("Making the 3D view of %1 faces").arg(job.hull.tris.size()), 0, 0);
		// The brushed paint on a copy: the hull itself stays as shaped, so
		// that brushing again needs no shaping (RefreshBrushedHull).
		PlanHull painted = job.hull;
		ApplyPaintStrokes(job.plan, painted);
		job.design = BuildPlanHullDesign(job.plan, painted);
		if(debug)
			fprintf(stderr, "shape job: 3D view made at %lld ms\n", timer.elapsed());
	}
}

void DesignerWindow::SetBrushOn(bool on)
{
	if(on && m_preview->Picking())
		m_preview->SetPicking(false);
	if(on && m_preview->FreeFly())
		m_preview->SetFreeFly(false);
	m_preview->SetBrush(on, Feet(m_brushSize->value()), m_brushShape->currentData().toBool());
	if(on)
	{
		if(!m_hullShaped)
			ShapeSoon();
		else if(m_designIsBlueprint || !m_design)
			RefreshBrushedHull();
		m_status->setText("Brush: drag with the left button on the hull to paint; the right button turns the view.");
	}
	RefreshBrushInfo();
}

// The shaped hull with the brushed paint on it, in the 3D view, without
// shaping it again.
void DesignerWindow::RefreshBrushedHull()
{
	if(!m_hullShaped || m_steps->currentIndex() == StepBuild)
		return;
	PlanHull painted = m_hull;
	ApplyPaintStrokes(m_plan, painted);
	AuScDesign* design = BuildPlanHullDesign(m_plan, painted);
	m_preview->SetDesign(design, false);
	delete m_design;
	m_design = design;
	m_designIsBlueprint = false;
}

void DesignerWindow::RefreshBrushInfo()
{
	if(!m_brushInfo)
		return;
	int stamps = 0;
	for(const PlanStroke& s : m_plan.strokes)
		stamps += s.stamps.size();
	m_brushInfo->setText(m_plan.strokes.isEmpty() ? QString("Nothing brushed yet.")
			: QString("%1 stroke(s) brushed (%2 dabs). Undo takes back the last.").arg(m_plan.strokes.size()).arg(stamps));
}

// The parked vehicles and example holograms, while flying through the 3D view.
void DesignerWindow::ShowPropsIn3D()
{
	m_preview->SetProps(DisplayProps(m_plan, m_design, m_designIsBlueprint, m_report.moved)
			+ (m_showProps && m_showProps->isChecked() && m_preview->FreeFly()
			? FlightProps(m_plan, m_design, m_designIsBlueprint, m_report.moved, m_hull.tris) : QList<PreviewProp>()));
}

QStringList DesignerWindow::FlightPropList()
{
	QStringList lines;
	for(const PreviewProp& p : FlightProps(m_plan, m_design, m_designIsBlueprint, m_report.moved, m_hull.tris)
			+ DisplayProps(m_plan, m_design, m_designIsBlueprint, m_report.moved))
	{
		QVector3D mn(1e9f, 1e9f, 1e9f), mx = -mn;
		for(const QVector3D& v : p.at)
			for(int k = 0; k < 3; ++k)
			{
				mn[k] = qMin(mn[k], v[k]);
				mx[k] = qMax(mx[k], v[k]);
			}
		lines << QString("%1: %2 triangles, x %3..%4 y %5..%6 z %7..%8%9").arg(p.name).arg(p.at.size() / 3).arg(mn.x(), 0, 'f', 1)
				.arg(mx.x(), 0, 'f', 1).arg(mn.y(), 0, 'f', 1).arg(mx.y(), 0, 'f', 1).arg(mn.z(), 0, 'f', 1).arg(mx.z(), 0, 'f', 1)
				.arg(p.picture.isNull() ? "" : ", pictured");
	}
	return lines;
}

void DesignerWindow::ScriptEye(const QStringList& eye)
{
	if(eye.size() >= 5)
		m_preview->SetEye(QVector3D(eye[0].toFloat(), eye[1].toFloat(), eye[2].toFloat()), eye[3].toFloat(), eye[4].toFloat(),
				eye.size() > 5 ? eye[5].toFloat() : 60.f);
	ShowPropsIn3D();
}

void DesignerWindow::ScriptDisplay(const QString& kind, double width, const QPoint& pixel)
{
	m_displayList->setCurrentRow(-1);
	m_displayKind->setCurrentIndex(qMax(0, m_displayKind->findData(kind)));
	m_displayFeet = width;		// (Of a viewscreen 0: the whole wall.)
	m_displayPlace->setChecked(true);
	m_preview->ClickAt(pixel.isNull() ? m_preview->rect().center() : pixel);
	m_displayPlace->setChecked(false);
}

bool DesignerWindow::ScriptSavePlan(const QString& file) const
{
	QFile f(file);
	return f.open(QIODevice::WriteOnly) && f.write(QJsonDocument(m_plan.ToJson()).toJson()) > 0;
}

QImage DesignerWindow::ViewPicture()
{
	return m_preview->grabFramebuffer();
}

// The ways the turrets cannot fire, as red patches of a ball round each in
// the 3D view.
void DesignerWindow::ShowFieldsIn3D()
{
	AuScTriList tris;
	if(m_showFields->isChecked() && !m_plan.IsBuilding() && m_design)
	{
		const AuMatrix4x4 turn = QuarterTurnToFore();
		AuPoint shift(0, 0, 0);
		const QList<TurretField>& fields = m_designIsBlueprint ? m_report.turretFields : m_view->Fields();
		// The blueprint is moved after it is turned: by how much, the first tells.
		if(m_designIsBlueprint && !fields.isEmpty() && !m_report.turretParts.isEmpty())
			if(const AuScTurret* t = dynamic_cast<const AuScTurret*>(m_design->Parts().value(m_report.turretParts.first())))
				shift = t->GunPivot() - turn.Project(fields.first().at);
		for(const TurretField& f : fields)
		{
			const double R = qMax(14.0, f.size * 3.5);
			auto at = [&](double high, double round) {
				const double up = (high * 10 - 90) * M_PI / 180, a = round * 10 * M_PI / 180;
				return turn.Project(f.at + AuPoint(std::cos(up) * std::cos(a), std::cos(up) * std::sin(a), std::sin(up)) * R) + shift;
			};
			for(int h = 0; h < TurretField::High; ++h)
				for(int r = 0; r < TurretField::Round; ++r)
				{
					if(f.Open(h, r))
						continue;
					const double lo = qMax(0.0, h - .5), hi = qMin(TurretField::High - 1.0, h + .5);
					const AuPoint q[4] = { at(lo, r - .5), at(lo, r + .5), at(hi, r + .5), at(hi, r - .5) };
					AuPoint n = (q[2] - q[0]).Cross(q[3] - q[1]);
					n = n / qMax(1e-9, double(n.Length()));
					const AuScPoint v[4] = { AuScPoint(q[0], 0.f, 0.f, n), AuScPoint(q[1], 0.f, 0.f, n), AuScPoint(q[2], 0.f, 0.f, n), AuScPoint(q[3], 0.f, 0.f, n) };
					tris.append(AuScTri(v[0], v[1], v[2]));
					tris.append(AuScTri(v[0], v[2], v[3]));
				}
		}
	}
	if(!tris.isEmpty() || m_fieldsIn3D)
		m_preview->SetOverlay(tris, QColor(255, 60, 50, 90));
	m_fieldsIn3D = !tris.isEmpty();
}

void DesignerWindow::ApplyShapeJob(ShapeJob& job)
{
	if(!job.error.isEmpty())
	{
		delete job.design;
		job.design = 0;
		m_shapeStale = false;
		m_hullInfo->setText(job.error);
		m_status->setText(job.error);
		return;
	}
	m_hull = job.hull;
	m_hullShaped = !m_hull.tris.isEmpty();
	m_hullVolume = m_hullShaped ? job.hullVolume : 0;
	m_hullVolumeSeconds = job.volumeSeconds;
	// The roomable triangles fit the plan they were found for; after a
	// resize while shaping they wait for the next round.
	m_view->SetHullTris(m_hull.tris);
	if(m_hullShaped && job.plan.Width() == m_plan.Width() && job.plan.Depth() == m_plan.Depth() &&
			job.plan.Decks() == m_plan.Decks())
		m_view->SetRoomable(job.roomable);
	else if(!m_hullShaped)
		m_view->ClearRoomable();

	if(job.design)
	{
		if(m_steps->currentIndex() != StepBuild)
		{
			m_preview->SetDesign(job.design, false);
			delete m_design;
			m_design = job.design;
			m_designIsBlueprint = false;
		}
		else
			delete job.design;		// The blueprint is shown on the build step.
		job.design = 0;
		ShowFieldsIn3D();
		ShowPropsIn3D();
	}
	m_shapeStale = false;
	if(!qgetenv("SHIPGEN_DEBUG").isEmpty() && g_editClock.isValid())
		fprintf(stderr, "3D view updated %lld ms after the edit\n", g_editClock.elapsed());

	QString info = m_hullShaped ? QString("%1 faces (%2 before the flat areas were merged), %3")
			.arg(m_hull.tris.size()).arg(m_hull.rawTriangles).arg(m_hull.closed ? "closed" : "NOT closed")
			: QString("No hull yet.");
	if(m_hullVolume)
		info += QString::fromUtf8("\nHull volume: %L1 m\u00b3, the game's own count of the shaped hull (the built "
				"blueprint can differ a little where doors and windows are cut).").arg(m_hullVolume);
	if(!m_hull.notes.isEmpty())
		info += "\n" + m_hull.notes.join("\n");
	m_hullInfo->setText(info);
	ShowHullLimit(m_hullLimit, m_hullShaped ? m_hullVolume : 0, m_hull, m_metric, m_plan.IsBuilding());
	RefreshVolumeBox();
	if(m_frameAfterShape)
	{
		m_frameAfterShape = false;
		m_preview->FrameAll();
	}
}

void DesignerWindow::ShapeSoon()
{
	m_shapeTimer->stop();
	if(m_shapeWorker)
	{
		m_shapeAgain = true;		// After the one under way.
		return;
	}
	m_shapeAgain = false;
	m_shapeJob = std::make_shared<ShapeJob>();
	m_shapeJob->plan = m_plan;
	m_shapeJob->makeDesign = m_steps->currentIndex() != StepBuild;
	BeginTask("Shaping the hull", false);
	std::shared_ptr<ShapeJob> job = m_shapeJob;
	m_shapeWorker = QThread::create([this, job]() {
		RunShapeJob(*job, [this](const QString& step, int done, int total) {
			SetTask(step, done, total);
			return true;
		});
	});
	const int generation = ++m_shapeGeneration;
	connect(m_shapeWorker, &QThread::finished, this, [this, generation]() {
		if(generation == m_shapeGeneration)
			ShapingDone();
	}, Qt::QueuedConnection);
	m_shapeWorker->start();
}

void DesignerWindow::ShapingDone()
{
	if(!m_shapeWorker)
		return;
	++m_shapeGeneration;		// A finished signal still on its way is for this one.
	m_shapeWorker->wait();
	delete m_shapeWorker;
	m_shapeWorker = 0;
	std::shared_ptr<ShapeJob> job = m_shapeJob;
	m_shapeJob.reset();
	const qint64 ms = m_taskClock.elapsed();
	const bool failed = !job->error.isEmpty();
	ApplyShapeJob(*job);
	EndTask(!failed && ms > 1500 ? QString("Shaped the hull in %1 s.").arg(ms / 1000.0, 0, 'f', 1) : QString());
	if(m_shapeAgain)
	{
		if(m_autoRedraw)
			ShapeSoon();
		else
			PlanEdited();
	}
}

void DesignerWindow::ShapeNow()
{
	// Before the window is up (scripts, the first plan) there is nothing to
	// keep responsive: done here and now.
	if(!isVisible() && !m_shapeWorker)
	{
		m_shapeTimer->stop();
		ShapeJob job;
		job.plan = m_plan;
		job.makeDesign = m_steps->currentIndex() != StepBuild;
		RunShapeJob(job, PlanProgress());
		ApplyShapeJob(job);
		return;
	}
	ShapeSoon();
	// Waits, keeping the window drawn and the task bar moving; edits made
	// meanwhile shape it again after.
	QEventLoop wait;
	while(m_shapeWorker)
	{
		QTimer::singleShot(50, &wait, &QEventLoop::quit);
		wait.exec();
	}
}

void DesignerWindow::OnShape()
{
	m_frameAfterShape = true;
	ShapeSoon();
}

void DesignerWindow::BeginTask(const QString& title, bool canStop)
{
	{
		QMutexLocker locked(&m_taskLock);
		m_taskStep.clear();
		m_taskDone = m_taskTotal = 0;
		m_taskSteps = 0;
	}
	m_taskTitle = title;
	m_taskStopAsked = false;
	m_taskStop->setVisible(canStop);
	m_taskStop->setEnabled(true);
	m_taskClock.start();
	m_taskBox->show();
	RefreshTask();
	m_taskTimer->start();
}

void DesignerWindow::SetTask(const QString& step, int done, int total)
{
	QMutexLocker locked(&m_taskLock);
	if(step != m_taskStep && !(total > 0 && m_taskTotal > 0 && done > 0))
		++m_taskSteps;
	m_taskStep = step;
	m_taskDone = done;
	m_taskTotal = total;
}

void DesignerWindow::RefreshTask()
{
	QString step;
	int done, total, steps;
	{
		QMutexLocker locked(&m_taskLock);
		step = m_taskStep;
		done = m_taskDone;
		total = m_taskTotal;
		steps = m_taskSteps;
	}
	if(total > 0)
	{
		m_taskBar->setRange(0, 1000);
		m_taskBar->setValue(int(1000.0 * qBound(0, done, total) / total));
		m_taskBar->setFormat(QString("%1%").arg(100.0 * qBound(0, done, total) / total, 0, 'f', 0));
	}
	else
	{
		m_taskBar->setRange(0, 0);		// Busy, no count.
		m_taskBar->setFormat(QString());
	}
	QString text = m_taskTitle;
	if(!step.isEmpty())
		text += QString(" \u2013 step %1: %2").arg(qMax(1, steps)).arg(step);
	text += QString("  (%1 s)").arg(m_taskClock.elapsed() / 1000);
	if(m_taskStopAsked)
		text += "  Stopping after this step...";
	m_taskLabel->setText(text);
}

void DesignerWindow::EndTask(const QString& finalText)
{
	m_taskTimer->stop();
	m_taskBox->hide();
	if(!finalText.isEmpty())
		m_status->setText(finalText);
}

bool DesignerWindow::BuildNow()
{
	// The model caches are shared with the shaping.
	if(m_shapeWorker)
	{
		m_shapeWorker->wait();
		ShapingDone();
	}
	QApplication::setOverrideCursor(Qt::WaitCursor);
	BeginTask("Building the blueprint", false);
	QApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
	PlanBuildOptions options;
	// What is left out is in the plan (buildLeaveOut, skip); furnishing is
	// off only when every kind it puts in is.
	const QStringList& out = m_plan.buildLeaveOut;
	options.furnish = !(out.contains("stations") && out.contains("berths") && out.contains("pads") && out.contains("systems"));
	options.walkPaths = true;
	AuDesign* design = BuildPlanDesign(m_plan, options, m_report);
	m_preview->SetDesign(0);
	delete m_design;
	m_design = design;
	m_designIsBlueprint = true;
	if(m_decalStatus)
		m_decalStatus->setText(m_report.decals ? QString("Decals: %1 faces. The blueprint is at %2 % of the game's size limit.")
				.arg(m_report.decalFaces).arg(DesignSizePercent(*m_design), 0, 'f', 1) : QString());
	if(m_steps->currentIndex() == StepBuild)
	{
		m_preview->SetHullOpacity(0.25f);
		m_preview->SetDesign(m_design, false);
	}
	ShowFieldsIn3D();
	ShowPropsIn3D();
	RefreshDisplays();
	EndTask(QString("Built the blueprint in %1 s.").arg(m_taskClock.elapsed() / 1000.0, 0, 'f', 1));
	QApplication::restoreOverrideCursor();

	QStringList lines;
	lines << QString("Hull: %1 faces, about %2 cubic meters").arg(m_report.hullFaces).arg(qRound(m_report.hullVolumeM3));
	lines << QString("Rooms: %1   Doors: %2   Windows: %3   Ladders: %4   Parking: %5   Ramps: %6   Stairs: %7").arg(m_report.rooms).arg(m_report.doors)
			.arg(m_report.windows).arg(m_report.ladders).arg(m_report.parking).arg(m_report.ramps).arg(m_report.stairs);
	lines << QString("Zero-G joins: %1   Open to the deck below: %2").arg(m_report.zeroGJoins).arg(m_report.openJoins);
	lines << QString("Stations: %1   Berths: %2   Contrail emitters: %3   Weapon emitters: %4   Flags and names: %5").arg(m_report.stations)
			.arg(m_report.berths).arg(m_report.contrails).arg(m_report.weaponEmitters).arg(m_report.markings);
	if(m_report.decals)
		lines << QString("Decals: %1 (%2 faces)").arg(m_report.decals).arg(m_report.decalFaces);
	lines << "";
	for(const QString& w : m_report.warnings)
		lines << "Warning: " + w;
	for(const QString& n : m_report.notes)
		lines << "Note: " + n;
	lines << "";
	lines << QString("The engine's report: %1 errors, %2 warnings").arg(m_report.errors.size()).arg(m_report.engineWarnings.size());
	for(const QString& e : m_report.errors)
		lines << "  Error: " + e;
	for(const QString& w : m_report.engineWarnings)
		lines << "  Warning: " + w;
	// The berths against the stations, as the game counts them (it says
	// nothing when there are none at all), at the top where they are seen.
	m_builtBerthWarnings.clear();
	if(m_design && !m_plan.IsBuilding())
		m_builtBerthWarnings = BerthWarnings(WorkOutStats(*m_design, m_plan.statsQuality));
	if(!m_builtBerthWarnings.isEmpty())
	{
		QStringList top;
		top << "BERTHS MAY BE SHORT FOR THE STATIONS (you can still save; the ship may not work as intended):";
		for(const QString& w : m_builtBerthWarnings)
			top << "  " + w;
		top << "";
		lines = top + lines;
	}
	m_reportText->setPlainText(m_metric ? MetricText(lines.join("\n")) : lines.join("\n"));
	RefreshBerthBanners();
	RefreshStats();
	if(m_metric)
		ApplyTextUnits();		// The stats and banners, written in feet.
	return m_report.ok;
}

void DesignerWindow::ShowStatsTab()
{
	m_steps->setCurrentIndex(StepBuild);
	m_buildTabs->setCurrentIndex(1);
}

void DesignerWindow::OnBuild()
{
	BuildNow();
	m_preview->FrameAll();
}

//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|
// For an AI assistant (mcpserver.h).

void DesignerWindow::ApplyAiChange(const TriPlan& plan, bool hullChanged, bool newPlan, int deck, const QString& what)
{
	Q_UNUSED(hullChanged);		// Rooms reshape the hull too (the smoothing gives way to them).
	OnAboutToChange();
	m_plan = plan;
	if(newPlan)
		m_hullShaped = false;
	m_view->SetDeck(qBound(0, deck >= 0 ? deck : m_view->Deck(), m_plan.Decks() - 1));
	RefreshAll();
	m_view->update();
	m_dirty = true;
	RefreshTitle();
	m_status->setText("AI assistant: " + what);
	if(newPlan)
	{
		m_view->FitToWindow();
		m_frameAfterShape = true;
	}
	PlanEdited();
}

bool DesignerWindow::AiBuild(QString& report)
{
	const bool ok = BuildNow();
	report = m_reportText->toPlainText();
	if(m_design)
		report += QString("\nBlueprint triangles: %1 (faces: %2)\n")
			.arg(DesignTriangleCount(*m_design)).arg(DesignFaceCount(*m_design));
	return ok;
}

QString DesignerWindow::AiStats(int quality)
{
	BuildNow();
	if(!m_design)
		return "The blueprint could not be built, so there are no stats.";
	return StatsText(WorkOutStats(*m_design, qBound(1, quality, 255)));
}

bool DesignerWindow::AiSavePlan(const QString& fileName, QString& error)
{
	if(!m_plan.Save(fileName, error))
		return false;
	m_planFile = fileName;
	m_dirty = false;
	RefreshTitle();
	m_status->setText("AI assistant: saved " + fileName);
	return true;
}

bool DesignerWindow::AiOpenPlan(const QString& fileName, QString& error)
{
	TriPlan plan;
	if(!plan.Load(fileName, error))
		return false;
	ApplyAiChange(plan, true, true, 0, "opened " + fileName);
	m_planFile = fileName;
	m_dirty = false;
	RefreshTitle();
	return true;
}

bool DesignerWindow::AiSaveBlueprint(const QString& fileName, QString& report, QString& error)
{
	AiBuild(report);
	if(!m_design)
	{
		error = "The blueprint could not be built.";
		return false;
	}
	if(!SaveDesign(*m_design, fileName, QList<OpaquePart>(),
			m_designIsBlueprint ? m_report.vehicleSpots : QList<VehicleSpotSave>()))
	{
		error = "Could not write " + fileName;
		return false;
	}
	m_status->setText("AI assistant: saved the blueprint " + fileName);
	return true;
}

QImage DesignerWindow::AiPicture(bool threeD, int deck, float yaw, float pitch, bool blueprint)
{
	if(!threeD)
	{
		// The rooms, doors and the rest are drawn on the Rooms and Crew steps.
		if(m_steps->currentIndex() != StepRooms && m_steps->currentIndex() != StepCrew)
			ShowStep(StepRooms);
		SetDeck(qBound(0, deck, m_plan.Decks() - 1));
		// The plan view gets the whole window while the picture is taken.
		const QList<int> sizes = m_split->sizes();
		const bool sideShown = m_side->isVisible(), previewShown = m_preview->isVisible();
		m_side->hide();
		m_preview->hide();
		centralWidget()->layout()->activate();
		m_view->FitToWindow();
		const QImage image = m_view->grab().toImage();
		m_side->setVisible(sideShown);
		m_preview->setVisible(previewShown);
		centralWidget()->layout()->activate();
		m_split->setSizes(sizes);
		m_view->FitToWindow();
		return image;
	}
	if(blueprint)
	{
		BuildNow();
		ShowStep(StepBuild);
	}
	else
	{
		if(m_steps->currentIndex() == StepBuild)
			ShowStep(StepRooms);
		if(m_shapeStale || m_shapeTimer->isActive() || m_designIsBlueprint || !m_hullShaped)
			ShapeNow();
	}
	// Wide enough to see a long ship: the 3D view gets the whole window
	// while the picture is taken, then the panels come back as they were.
	const QList<int> sizes = m_split->sizes();
	const bool sideShown = m_side->isVisible(), viewShown = m_view->isVisible();
	m_side->hide();
	m_view->hide();
	// Lay out now, not on the next pass of the event loop.
	centralWidget()->layout()->activate();
	m_preview->FrameAll();
	m_preview->SetViewAngles(yaw, pitch);
	const QImage image = m_preview->grabFramebuffer();
	m_side->setVisible(sideShown);
	m_view->setVisible(viewShown);
	centralWidget()->layout()->activate();
	m_split->setSizes(sizes);
	return image;
}

bool DesignerWindow::AiUndo()
{
	if(m_undo.isEmpty())
		return false;
	OnUndo();
	m_status->setText("AI assistant: undid the last change");
	return true;
}

void DesignerWindow::SetAiStatus(const QString& text)
{
	m_aiStatus->setText(text);
	m_aiStatus->setVisible(!text.isEmpty());
}
