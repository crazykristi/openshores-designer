//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|
// shipgen designer - draw a ship with triangles and turn it into a blueprint.
//
// The window has the plan on the left (planview.h), the 3D view on the
// right, and the settings down the side. The work goes in steps, which are
// the tabs of the side panel: draw the hull, shape it, draw the rooms and
// doors, paint it, and build the blueprint. Any step can be gone back to.
//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|

#ifndef SHIPGEN_DESIGNERWINDOW_H
#define SHIPGEN_DESIGNERWINDOW_H

#include <QElapsedTimer>
#include <QList>
#include <QMainWindow>
#include <QMap>
#include <QMutex>
#include <atomic>
#include <functional>
#include <memory>

#include "planbuild.h"
#include "triplan.h"

class AuScDesign;
class DesignPreview;
class PlanView;
class QCheckBox;
class QComboBox;
class QGridLayout;
class QDragEnterEvent;
class QDragMoveEvent;
class QDropEvent;
class QMimeData;
class QFormLayout;
class QImage;
class QGroupBox;
class QDoubleSpinBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QPlainTextEdit;
class QPushButton;
class QProgressBar;
class QThread;
class QTreeWidget;
class QSpinBox;
class QTextBrowser;
class QToolButton;
class QSlider;
class QSpinBox;
class QTabWidget;
class QTimer;
class QVector3D;

class DesignerWindow : public QMainWindow
{
	Q_OBJECT

public:
	explicit DesignerWindow(QWidget* parent = 0);
	~DesignerWindow();

	bool	OpenPlan(const QString& fileName);
	// For pictures (command line): pick a room tool, its glass, and put the mouse on the plan.
	void	ScriptRoomTool(const QString& tool, const QString& glass, const QPoint& hover);
	// For a picture of the Generate window: opened, set to a kind, style and
	// seed, saved to the file and closed.
	void	ScriptGenerate(const QString& kind, const QString& style, int seed, const QString& file, const QStringList& more = QStringList());
	void	SetPlan(const TriPlan& plan);
	// Shapes the hull now rather than after the pause, and waits for it.
	void	ShapeNow();
	// Shapes the hull in the background; the 3D view follows when it is done.
	void	ShapeSoon();
	// Builds the blueprint and shows it. Returns whether the engine accepted it.
	bool	BuildNow();
	// For scripts: the view from a point in the ship ("x,y,z,yaw,pitch,fov"), its
	// picture, and what stands in the design while flying.
	void		ScriptEye(const QStringList& eye);
	QImage		ViewPicture();
	void		ScriptDisplay(const QString& kind, double width, const QPoint& pixel);
	bool		ScriptSavePlan(const QString& file) const;
	QStringList	FlightPropList();
	void	ShowStatsTab();		// The Expected stats tab of the Build page.
	// With 'ask', a blueprint the engine does not accept is only saved if the user says so.
	bool	SaveBlueprint(const QString& fileName, bool ask = true);
	void	ShowStep(int step);
	void	SetDeck(int deck);
	// Fits the plan and the 3D view to their windows.
	void	FrameView();
	// Starts a new plan from a 3D model, in the background with a progress
	// window; 'tell' shows what went wrong or needs looking at in a message
	// box (off for scripts). Returns whether a plan was made.
	// 'fighter': a plan in fighter mode (experimental, TriPlan::MakeFighter),
	// at the model's real length with small cells and low decks.
	void	OpenBlueprint(const QString& fileName);
	// Asks to save changes that are not saved yet: false if the user cancels.
	bool	SaveIfChanged();
	// Looks for a new version on GitHub (Updater), quietly and at most once a
	// day, unless that is turned off in the Help menu.
	void	CheckForUpdatesAtStart();
	bool	ImportModel(const QString& modelFile, PlanFromModelOptions options, bool tell = true, bool fighter = false);

	// For an AI assistant through the MCP server (mcpserver.h). None of these
	// opens a dialog: the AI is told what went wrong instead.
	const TriPlan&	Plan() const { return m_plan; }
	// Puts in a plan the AI changed, as one step the user can undo, and shows
	// 'deck' (from 0; -1 leaves the deck shown as it is).
	void	ApplyAiChange(const TriPlan& plan, bool hullChanged, bool newPlan, int deck, const QString& what);
	// Builds the blueprint: the report as the Build page shows it; returns
	// whether the engine accepted it.
	bool	AiBuild(QString& report);
	// Builds, then the expected stats at 'quality' (stats.h) as text.
	QString	AiStats(int quality);
	bool	AiSavePlan(const QString& fileName, QString& error);
	bool	AiOpenPlan(const QString& fileName, QString& error);
	bool	AiImportModel(const QString& modelFile, const PlanFromModelOptions& options, bool fighter, bool keepModel,
						  QString& notes, QString& error,
			const QString& building = QString());
	// Builds and saves the blueprint, even when the engine has errors (they
	// are in 'report').
	bool	AiSaveBlueprint(const QString& fileName, QString& report, QString& error);
	// A picture of the plan (a deck) or of the 3D view, from 'yaw' and 'pitch'
	// in degrees; with 'blueprint' the 3D view shows the built blueprint.
	QImage	AiPicture(bool threeD, int deck, float yaw, float pitch, bool blueprint);
	bool	AiUndo();
	// The words in the status bar that say an AI is connected.
	void	SetAiStatus(const QString& text);

private slots:
	void	OnNew();
	void	OnNewFromModel();
	void	OnNewFighter();
	void	OnNewBuilding();
	void	OnGenerate();
	int		ChooseGenerated(const struct PlanGenResult& res);
	void	ApplyGenerated(const struct PlanGenResult& res);
	void	ApplyMyTextures(TriPlan& plan) const;
	void	OnNewFighterFromModel();
	void	OnMetric(bool metric);
	void	ApplyTextUnits();
	void	LetGoOfModel();
	void	OnOpen();
	void	OnOpenBlueprint();
	void	OnSave();
	void	OnSaveAs();
	void	OnExport();
	void	OnUndo();
	void	OnRedo();
	void	OnAboutToChange();
	void	RefillWeaponStations();	// The weapon tool's list of fire control stations.
	void	OnPlanChanged(bool hullChanged);
	void	ShowRoomLight(int row);		// The room editor's light colour button.
	void	OnStepChanged(int step);
	void	OnDeckChanged(int deck);
	void	OnAddDeckAbove();
	void	OnAddDeckBelow();
	void	OnRemoveDeck();
	void	OnCopyDeck(bool withRooms);		// The whole deck, or only its hull and paint.
	void	ApplyTextureIcons();
	void	OnResize();
	void	OnSettingsChanged();
	void	OnAddRoom();
	void	OnRemoveRoom();
	void	OnRoomSelected(int row);
	void	OnRoomEdited();
	void	OnAddColour();
	void	OnAddEmpireColour();
	void	OnRemoveColour();
	void	OnColourSelected(int row);
	void	OnShape();
	void	OnBuild();

protected:
	// A .SoH or .json plan dropped on the window is opened (after asking);
	// an image dropped on the Decals box becomes a new decal (eventFilter).
	void	dragEnterEvent(QDragEnterEvent* event) override;
	void	dragMoveEvent(QDragMoveEvent* event) override;
	void	dropEvent(QDropEvent* event) override;
	bool	eventFilter(QObject* watched, QEvent* event) override;

private:
	// The first local file in a drag whose suffix is one of 'suffixes' (lower case), or empty.
	static QString	DroppedFile(const QMimeData* data, const QStringList& suffixes);
	// Asks, then opens a dropped plan or blueprint.
	void	OpenDropped(const QString& fileName);
	QWidget*	MakeShipPage();
	QWidget*	MakeHullPage();
	QGroupBox*	MakeDeckBox();
	QWidget*	MakeRoomPage();
	QWidget*	MakeCrewPage();
	void		ApplyCrewChoice();
	QWidget*	MakePaintPage();
	QWidget*	MakeBuildPage();
	QWidget*	MakeStatsTab();
	void		RefreshAll();
	void		RefreshRooms();
	void		RefreshPalette();
	void		RefreshFinish();
	void		EditFinish(const std::function<void(PlanPaint&)>& change);
	void		RefreshTexture();
	// The paint brush in the 3D view (TriPlan::strokes).
	void		SetBrushOn(bool on);
	void		RefreshBrushedHull();
	void		RefreshBrushInfo();
	void		EditTexture(const std::function<void(PlanPaint&)>& change);
	QImage		PaintPreviewImage(const PlanPaint& p) const;
	void		RefreshDecks();
	void		RefreshTitle();
	void		ApplyDrawMode();
	void		UpdateWindowHelp();		// The words and pictures under the window choices.
	// Flips the plan (TriPlan::Flip), or with 'deckOnly' the deck shown.
	void		Flip(bool foreAft, bool portStarboard, bool upsideDown, bool deckOnly);
	void		Rotate(bool clockwise, bool deckOnly);	// A quarter turn (TriPlan::Rotate).

	// The hull is shaped on a worker thread (a big model takes long), from a
	// copy of the plan; edits made meanwhile shape it again after.
	struct ShapeJob
	{
		TriPlan					plan;
		bool					makeDesign = true;
		PlanHull				hull;
		QVector<QVector<bool> >	roomable;
		AuScDesign*				design = 0;
		QString					error;		// It failed (out of memory): what to say.
		// The game's hull volume of the shaped hull (PlanHullVolume), counted
		// here too, so that it follows each change without a build.
		quint32					hullVolume = 0;
		double					volumeSeconds = 0;
	};
	static void	RunShapeJob(ShapeJob& job, const PlanProgress& progress);
	static void	RunShapeJobSteps(ShapeJob& job, const PlanProgress& progress);
	void		ApplyShapeJob(ShapeJob& job);
	void		ShapingDone();
	// The plan changed: shape it after the pause, or mark the 3D view out of
	// date when redrawing while drawing is off.
	void		PlanEdited();
	void		OnAutoRedraw(bool on);

	// The task bar at the bottom of the window: what is being done, how far
	// along, how long it has taken, and a Stop button where it can stop.
	// SetTask may be called from any thread.
	void		BeginTask(const QString& title, bool canStop);
	void		SetTask(const QString& step, int done, int total);
	void		EndTask(const QString& finalText = QString());
	void		RefreshTask();

	TriPlan			m_plan;
	QString			m_planFile;
	bool			m_dirty = false;
	class Updater*	m_updater = 0;
	QList<TriPlan>	m_undo;
	QList<TriPlan>	m_redo;
	bool			m_updating = false;		// Filling the controls; their signals are not edits.

	PlanHull		m_hull;
	bool			m_hullShaped = false;
	quint32			m_hullVolume = 0;		// Of m_hull, by the game's count (0: none yet).
	double			m_hullVolumeSeconds = 0;
	AuDesign*		m_design = 0;
	PlanBuildReport	m_report;

	PlanView*		m_view = 0;
	DesignPreview*	m_preview = 0;
	QTabWidget*		m_steps = 0;
	QTimer*			m_shapeTimer = 0;
	QLabel*			m_status = 0;
	QLabel*			m_aiStatus = 0;			// Shown while an AI assistant is connected (--mcp).
	bool			m_autoRedraw = true;
	bool			m_shapeStale = false;		// The 3D view does not show the plan as it is.
	QThread*		m_shapeWorker = 0;
	std::shared_ptr<ShapeJob>	m_shapeJob;
	bool			m_shapeAgain = false;		// Edited while shaping.
	bool			m_frameAfterShape = false;
	bool			m_designIsBlueprint = false;	// m_design is the built blueprint, not the hull.
	int				m_shapeGeneration = 0;

	QWidget*		m_taskBox = 0;
	QLabel*			m_taskLabel = 0;
	QProgressBar*	m_taskBar = 0;
	QToolButton*	m_taskStop = 0;
	QTimer*			m_taskTimer = 0;
	QElapsedTimer	m_taskClock;
	QString			m_taskTitle;
	QMutex			m_taskLock;
	QString			m_taskStep;
	int				m_taskDone = 0;
	int				m_taskTotal = 0;
	int				m_taskSteps = 0;			// Steps seen so far.
	std::atomic<bool>	m_taskStopAsked{false};
	QCheckBox*		m_autoRedrawBox = 0;

	// The ship page.
	QLineEdit*		m_name = 0;
	QComboBox*		m_template = 0;
	QComboBox*		m_ftl = 0;
	class QSplitter*	m_split = 0;			// The plan view and the 3D view.
	QWidget*		m_side = 0;				// The side panel: the drawing tools and the steps.
	QComboBox*		m_maneuver = 0;			// TriPlan::maneuverDrive.
	// Lengths are kept in feet; with 'm_metric' they are shown in meters.
	bool			m_metric = false;
	double			Shown(double feet) const { return m_metric ? feet * 0.3048 : feet; }
	double			Feet(double shown) const { return m_metric ? shown / 0.3048 : shown; }
	void			ApplyUnits();
	QDoubleSpinBox*	m_cellFeet = 0;
	QDoubleSpinBox*	m_deckFeet = 0;
	QDoubleSpinBox*	m_floorFeet = 0;
	QSpinBox*		m_width = 0;
	QSpinBox*		m_depth = 0;

	// Shared drawing controls.
	QSpinBox*		m_deck = 0;
	QLabel*			m_deckLabel = 0;
	QComboBox*		m_brush = 0;
	QCheckBox*		m_mirror = 0;
	QCheckBox*		m_showBelow = 0;		// The deck below, see-through over this one.
	QCheckBox*		m_showAbove = 0;		// The deck above.
	QCheckBox*		m_showFields = 0;		// Where the turrets can fire.
	bool			m_fieldsIn3D = false;	// The 3D view has patches for it.
	void			ShowFieldsIn3D();
	void			ShowPropsIn3D();
	class QAction*	m_showProps = 0;

	// The hull page.
	QDoubleSpinBox*	m_skin = 0;
	QSlider*		m_smoothing = 0;
	QSpinBox*		m_maxFaces = 0;
	QSpinBox*		m_panels = 0;
	QCheckBox*		m_modelHull = 0;
	QComboBox*		m_modelHullShape = 0;
	QLabel*			m_modelHullShapeLabel = 0;
	QComboBox*		m_modelHullFrom = 0;		// What a sharp model hull is built from (PlanModel::hullFrom).
	QLabel*			m_modelHullFromLabel = 0;
	QCheckBox*		m_modelFillHollow = 0;		// PlanModel::fillHollow.
	QDoubleSpinBox*	m_windowSill = 0;
	QDoubleSpinBox*	m_windowTop = 0;
	QCheckBox*		m_joinWindows = 0;
	QComboBox*		m_shipWallTex = 0;
	QComboBox*		m_shipFloorTex = 0;
	QComboBox*		m_shipCeilingTex = 0;
	QComboBox*		m_shipDoorTex = 0;
	QComboBox*		m_shipInteriorStyle = 0;	// #25: the rooms' look.
	QCheckBox*		m_shipShapes = 0;			// #25 step 2: the style's room shapes.
	QCheckBox*		m_flatWindows = 0;
	QCheckBox*		m_hullWindows = 0;		// PlanTri::windowStyle "hull".
	QComboBox*		m_hullWindowGlass = 0;	// TriPlan::hullWindowGlass.
	QCheckBox*		m_windowLining = 0;		// TriPlan::windowLining.
	QPushButton*	m_shieldColour = 0;		// TriPlan::shieldColour.
	QColor			m_shieldColourNow = QColor(70, 160, 255);
	QDoubleSpinBox*	m_shieldOpacity = 0;	// TriPlan::shieldOpacity, in per cent.
	QComboBox*		m_roomWallTex = 0;
	QComboBox*		m_roomFloorTex = 0;
	QComboBox*		m_roomCeilingTex = 0;
	QComboBox*		m_roomInteriorStyle = 0;
	QComboBox*		m_roomShapes = 0;
	QComboBox*		m_bridgeLayout = 0;
	QLabel*			m_bridgeLayoutLabel = 0;
	QDoubleSpinBox*	m_carHeight = 0;		// A turbolift's car; shown for lifts only.
	QWidget*		m_carHeightLabel = 0;
	QCheckBox*		m_access[4] = {};		// Who may be in the room: officers, crew, passengers, troops.
	QPushButton*	m_roomLight = nullptr;		// The room's light colour; the plan's when not set.
	QComboBox*		m_doorTex = 0;
	QComboBox*		m_doorExit = 0;
	QDoubleSpinBox*	m_doorRampRun = 0;
	QComboBox*		m_doorOpen = 0;		// Doors placed start open or closed (PlanDoor::open, PlanHatch::open).
	QComboBox*		m_stairKind = 0;	// Stairs or a ramp, for those placed or right clicked.
	QSpinBox*		m_stairWidth = 0;	// Cells across.
	QComboBox*		m_stairSlope = 0;	// Steep, normal or gentle.
	QLabel*			m_stairInfo = 0;	// How long and steep that makes it.
	void			UpdateStairStyle();
	QCheckBox*		m_slopedDecks = 0;
	QCheckBox*		m_roofsWalkable = 0;	// TriPlan::roofsWalkable (#19).
	QComboBox*		m_hullStyle = 0;
	QComboBox*		m_hullTool = 0;		// Hull page: draw the hull, or straight edges and slopes.
	QComboBox*		m_hullDoorExit = 0;
	QCheckBox*		m_noShields = 0;
	QCheckBox*		m_station = 0;
	QCheckBox*		m_noWeapons = 0;
	QComboBox*		m_fireControl = 0;
	QCheckBox*		m_noTransporter = 0;
	QLabel*			m_hullInfo = 0;
	QLabel*			m_hullLimit = 0;		// The hull volume against the game's limit (amber or red when close or over).
	QLabel*			m_volumeLimit = 0;		// The same, in the volumes box.

	// The room page.
	QListWidget*	m_rooms = 0;
	QComboBox*		m_roomType = 0;
	QLineEdit*		m_roomLabel = 0;
	QComboBox*		m_roomTool = 0;
	QWidget*		m_emitterRow = 0;		// Shown with the contrail tool.
	QDoubleSpinBox*	m_emitterSize = 0;
	QWidget*		m_weaponRow = 0;		// Shown with the weapon emitter tool.
	QComboBox*		m_hullType = 0;			// Ship page: unstreamlined, atmospheric, ...
	// Crew page: a row for each FTL drive and weapon bay of a station placed
	// by hand, with its type.
	void			RefreshStationModules();
	QGridLayout*	m_stationModuleLayout = 0;
	QLabel*			m_stationModuleHelp = 0;
	QList<QWidget*>	m_stationModuleWidgets;
	QList<QComboBox*>	m_stationModuleBoxes;
	QList<int>		m_stationModuleIndex;	// Index in m_plan.stations.
	QString			m_stationModuleRows;	// What the rows are, to make them again when that changes.
	QComboBox*		m_weaponBay = 0;		// The fire control station (its bay) emitters fire for.
	QWidget*		m_wallWindowRow = 0;	// Shown with the window tool.
	QComboBox*		m_wallWindowStyle = 0;	// PlanDoor::style of windows put in.
	class WindowDiagram*	m_windowDiagram = 0;	// A cut through wall and hull, for that choice.
	QLabel*			m_windowInfo = 0;		// What that choice does, in words.
	class WindowDiagram*	m_skylightDiagram = 0;
	QLabel*			m_skylightInfo = 0;
	QLabel*			m_hullWindowInfo = 0;	// What the Hull page's glass choice does.
	QLabel*			m_toolInfo = 0;			// What the tool picked does (doors, windows between rooms, ...).
	QWidget*		m_skylightRow = 0;		// Shown with the ceiling window tool.
	QComboBox*		m_skylightShape = 0;
	QComboBox*		m_canopyInside = 0;
	QDoubleSpinBox*	m_pilotEye = 0;
	QCheckBox*		m_livery = 0;			// The colour picked is a livery colour.
	// The finish of the colour picked (PlanPaint opacity, selfLit, shine,
	// reflect, glow, effect).
	QComboBox*		m_finishPreset = 0;
	QSpinBox*		m_transparency = 0;		// Percent; 100 - opacity.
	QSpinBox*		m_selfLit = 0;			// Percent.
	QDoubleSpinBox*	m_shine = 0;
	QSpinBox*		m_reflect = 0;			// Percent.
	QPushButton*	m_glow = 0;
	QComboBox*		m_effect = 0;
	QSpinBox*		m_effectDensity = 0;	// Percent; the effect's density.
	// The texture of the colour picked (PlanPaint::texLib, texFile, wrap, ...).
	QComboBox*		m_texKind = 0;		// Plain paint, a game texture, an image of one's own.
	QComboBox*		m_texLib = 0;
	QPushButton*	m_texFile = 0;
	QComboBox*		m_procKind = 0;
	QPushButton*	m_procColour[3] = { 0, 0, 0 };
	QDoubleSpinBox*	m_procWear = 0;
	QDoubleSpinBox*	m_procLit = 0;
	QSpinBox*		m_procSeed = 0;
	QLabel*			m_procPreview = 0;
	QComboBox*		m_texWrap = 0;
	QDoubleSpinBox*	m_texFeet = 0;
	QDoubleSpinBox*	m_texRotate = 0;
	QDoubleSpinBox*	m_texHeight = 0;		// PlanPaint::texHeightFeet; 0 shows "Same".
	QDoubleSpinBox*	m_texOffsetX = 0;
	QDoubleSpinBox*	m_texOffsetY = 0;
	QCheckBox*		m_texOnce = 0;
	QSpinBox*		m_texTint = 0;
	QPushButton*	m_texCompress = 0;		// PlanPaint::texCompression, with a preview (#26).
	QPushButton*	m_planCompress = 0;		// TriPlan::textureCompression.
	QPushButton*	m_brushOn = 0;
	QComboBox*		m_brushShape = 0;
	QDoubleSpinBox*	m_brushSize = 0;
	QCheckBox*		m_brushRubOut = 0;
	QLabel*			m_brushInfo = 0;
	class QTimer*	m_brushTimer = 0;
	bool			m_stroking = false;
	QLabel*			m_finishNote = 0;

	// The paint page.
	QListWidget*	m_palette = 0;

	// The build page.
	QPlainTextEdit*	m_reportText = 0;
	// Expected stats (stats.h): the quality they are for, the ship's system
	// volumes set by hand, the game's report and the materials.
	QTabWidget*		m_buildTabs = 0;
	QSpinBox*		m_statsQ = 0;
	QGroupBox*		m_volumeBox = 0;
	QLabel*			m_volumeHelp = 0;
	QList<QSpinBox*>	m_volumeSpins;		// In the order of HandModuleKeys().
	QList<QLabel*>	m_volumeNow;
	QLabel*			m_volumeTotal = 0;
	// A row for each weapon bay and FTL drive of a station placed by hand.
	QGridLayout*	m_volumeLayout = 0;
	int				m_stationVolumeRow = 0;		// Their first row in m_volumeLayout.
	QList<QWidget*>	m_stationVolumeWidgets;
	bool			m_stationVolumeMade = false;
	QList<QSpinBox*>	m_stationVolumeSpins;
	QList<QLabel*>	m_stationVolumeNow;
	QList<int>		m_stationVolumeIndex;	// Index in m_plan.stations.
	QString			m_stationVolumeRows;	// What the rows are, to make them again when that changes.
	QHash<quint16, quint32>	HandPartVolumes() const;	// Their volumes, by part of the built blueprint.
	void			ApplyVolumesToBlueprint();
	QTextBrowser*	m_statsText = 0;
	// Berths short for the stations: on the Build page and the Crew page.
	QLabel*			m_berthBanner = 0;
	QLabel*			m_crewBerthBanner = 0;
	QStringList		m_builtBerthWarnings;	// From the last build.
	void			RefreshStats();
	void			RefreshVolumeBox();
	void			RefreshStationVolumes(const AuScDesign* sc);
	void			RefreshBerthBanners();
	QStringList		HandBerthCheck() const;
	void			NewFromModel(bool fighter);
	QCheckBox*		m_fighter = 0;			// TriPlan::mode "fighter".
	QLabel*			m_fighterBanner = 0;	// Says fighter mode is experimental.
	// Building mode (TriPlan::mode "building"): the building box on the
	// first page, and the ship-only rows it hides.
	QLabel*			m_buildingBanner = 0;
	QWidget*		m_areaRow = 0;
	QComboBox*		m_areaKind = 0;		// Ships only get the walkway kinds.
	QComboBox*		m_planKind = 0;			// What the plan is: ship, station, fighter, building.
	BuildingBrief	m_shelvedBrief;			// A building's brief while it is made something else.
	bool			m_hasShelvedBrief = false;
	QString			m_importBuilding;		// A building template while a model is imported as a building.
	QWidget*		m_propRow = 0;
	QWidget*		m_pieceRow = 0;
	QWidget*		m_vehicleRow = 0;	// The vehicle a generic vehicle spot is for.
	QList<QComboBox*>	m_textureBoxes;	// Every box that picks a library texture.
	QGroupBox*		m_buildingBox = 0;
	QComboBox*		m_bTemplate = 0;
	QComboBox*		m_bIndustry = 0;
	QComboBox*		m_bStructure = 0;
	QLineEdit*		m_bDescription = 0;
	QMap<QString, QSpinBox*>	m_bCounts;		// Volumes, parking and posts by key.
	QCheckBox*		m_bStackFields = 0;
	QCheckBox*		m_bBuildZone = 0;
	QDoubleSpinBox*	m_bLightRange = 0;
	QLabel*			m_bWarnings = 0;
	QFormLayout*	m_shipForm = 0;
	QList<QWidget*>	m_shipOnly;
	bool			m_roomTypesForBuilding = false;
	QGroupBox*		MakeBuildingBox();
	void			RefreshBuilding();
	void			OnBuildingChanged();
	void			RefillRoomTypes();
	// The Crew step.
	QComboBox*		m_crewTool = 0;
	QWidget*		m_holoRow = 0;
	QComboBox*		m_holoKind = 0;
	QComboBox*		m_holoPlace = 0;
	QDoubleSpinBox*	m_holoSize = 0;
	QDoubleSpinBox*	m_holoHeight = 0;
	double			m_holoHeightFeet = 0;		// 0: halfway up.
	double			m_holoFeet = 4;				// The size it shows, in feet.
	QWidget*		m_stationRow = 0;
	QComboBox*		m_stationType = 0;
	QComboBox*		m_stationSeat = 0;
	QComboBox*		m_stationModule = 0;
	QComboBox*		m_stationDrive = 0;		// Engineer: the FTL drive it runs (PlanStation::module).
	QWidget*		m_berthRow = 0;
	QComboBox*		m_berthKind = 0;
	QCheckBox*		m_autoStations = 0;
	QCheckBox*		m_autoBerths = 0;
	QCheckBox*		m_autoPads = 0;
	QCheckBox*		m_autoPaths = 0;
	QLabel*			m_crewCounts = 0;
	void			RefreshCrew();
	// The Build step: what gets built (TriPlan::buildLeaveOut, and each item's skip).
	QTreeWidget*	m_buildList = 0;
	void			RefreshBuildList();
	QComboBox*		m_bridgeStyle = 0;
	QComboBox*		m_deskPosture = 0;
	QCheckBox*		m_statusDisplays = 0;
	QCheckBox*	m_directionSigns = nullptr;
	QCheckBox*	m_volumeGrid = nullptr;
	QComboBox*	m_panelLines = nullptr;
	QComboBox*	m_ceilingLights = nullptr;
	QPushButton*	m_lightColour = nullptr;		// The plan's light colour.
	QColor		m_lightColourNow = QColor(255, 244, 228);
	QDoubleSpinBox*	m_lightStrength = nullptr;
	QString			m_copyPaintDecks;		// The decks last written in "Copy this deck's paint".
	QCheckBox*	m_lightRoomsDim = nullptr;
	QCheckBox*	m_deckPlans = nullptr;
	QComboBox*	m_holoDisplays = nullptr;
	QComboBox*	m_holoMap = nullptr;
	QComboBox*	m_holoNavPlace = nullptr;
	QComboBox*	m_holoSensorPlace = nullptr;
	QDoubleSpinBox*	m_deskHeight = 0;
	QCheckBox*		m_consoleHolo = 0;
	// Decals: images laid over the built hull (decal.h, TriPlan::decals).
	QWidget*		MakeDecalBox();
	QWidget*		m_decalBox = 0;
	// A new decal from an image file (the Add button, or an image dropped on the box).
	void			AddDecalImage(const QString& file);
	// Any new decal or marking: into the plan, picked, put on the built blueprint.
	void			AddDecalEntry(const DecalOptions& decal);
	QListWidget*	m_decalList = 0;
	QWidget*		m_decalForm = 0;
	QComboBox*		m_decalProjection = 0;
	QComboBox*		m_decalFrom = 0;
	QComboBox*		m_decalSides = 0;
	QDoubleSpinBox*	m_decalWidth = 0;
	QDoubleSpinBox*	m_decalRotate = 0;
	QDoubleSpinBox*	m_decalSelfLit = 0;
	QDoubleSpinBox*	m_decalOpacity = 0;
	QCheckBox*		m_decalMirror = 0;
	QPushButton*	m_decalPlace = 0;
	QLabel*			m_decalStatus = 0;
	void			RefreshDecals();
	// The holographic displays placed by hand, clicked on in the 3D view.
	QWidget*		MakeDisplayBox();
	void			RefreshDisplays();
	void			DisplaysChanged();
	void			OnDisplayPicked(const QVector3D& point, const QVector3D& normal);
	class QListWidget*	m_displayList = 0;
	QPushButton*	m_displayPlace = 0;
	QComboBox*		m_displayKind = 0;
	QDoubleSpinBox*	m_displayWidth = 0;
	QLabel*			m_displayStatus = 0;
	double			m_displayFeet = 4;		// The width of a new one.
	void			DecalFormToPlan();
	void			OnDecalPicked(const QVector3D& point, const QVector3D& normal, const QVector3D& toward);
	// Puts the plan's decals on the built blueprint again. With 'ask', a
	// result over the face budget or the size limit asks whether to keep it.
	// Returns false when the user chose to undo.
	bool			ReapplyDecals(bool ask);
};

#endif
