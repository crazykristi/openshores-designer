//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|
// shipgen designer - parked vehicles and example holograms while flying.
//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|

#include "standins.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QLibrary>
#include <QPainter>
#include <QtEndian>

#include <cmath>
#include <cstring>

#include "generate.h"
#include "livedisplay.h"
#include "texturepreview.h"
#include "triplan.h"
#include "wayfinding.h"

namespace
{
struct Model
{
	QVector<QVector3D>	at;		// Three a triangle.
	QVector<QVector3D>	normal;
	QVector<QVector2D>	uv;
	QImage				picture;
	QVector3D			mn, mx;
};

bool HaveModels()
{
	return QFile::exists(":/data/mSUV.3dsN");
}

// Loads the game's model library once; its resources stay.
void FindModels()
{
	static bool tried = false;
	if(tried || HaveModels())
		return;
	tried = true;
	QStringList folders;
	const QString textures = GameTextureLibrary();
	if(QFile::exists(textures))
		folders << QFileInfo(textures).absolutePath();
	folders << QDir::homePath() + "/.local/share/OpenShores/lib";
	for(const QString& folder : folders)
		for(const char* name : { "libAuModelRes.so.7", "libAuModelRes.so", "libAuModelRes.dll", "AuModelRes.dll" })
		{
			const QString file = folder + "/" + name;
			if(!QFile::exists(file))
				continue;
			QLibrary* lib = new QLibrary(file);		// Kept loaded for the resources.
			if(lib->load() && HaveModels())
				return;
			delete lib;
		}
}

// The triangles of a 3DS file's meshes; the game's markers ("@...") have none.
// The game's own kind of it, .3dsN, has the normals of its three corners after
// each face: 44 bytes a face instead of 8.
class Reader
{
public:
	Reader(const QByteArray& bytes, Model& model) : m_bytes(bytes), m_model(model) { Chunks(0, bytes.size(), 0); End(); }

private:
	const QByteArray&	m_bytes;
	Model&				m_model;
	QVector<QVector3D>	m_at;
	QVector<QVector2D>	m_uv;
	QVector<quint16>	m_faces;
	QVector<QVector3D>	m_normals;		// As many as m_faces.

	quint16 Word(int p) const { return qFromLittleEndian<quint16>(reinterpret_cast<const uchar*>(m_bytes.constData()) + p); }
	quint32 Long(int p) const { return qFromLittleEndian<quint32>(reinterpret_cast<const uchar*>(m_bytes.constData()) + p); }
	float Real(int p) const
	{
		const quint32 bits = Long(p);
		float f;
		std::memcpy(&f, &bits, sizeof f);
		return std::isfinite(f) ? f : 0.f;
	}
	void End()
	{
		for(int i = 0; i + 2 < m_faces.size(); i += 3)
		{
			if(m_faces.at(i) >= m_at.size() || m_faces.at(i + 1) >= m_at.size() || m_faces.at(i + 2) >= m_at.size())
				continue;
			for(int k = 0; k < 3; ++k)
			{
				m_model.at << m_at.at(m_faces.at(i + k));
				m_model.uv << m_uv.value(m_faces.at(i + k));
				m_model.normal << m_normals.value(i + k);
			}
		}
		m_at.clear();
		m_uv.clear();
		m_faces.clear();
		m_normals.clear();
	}
	void Chunks(int p, int end, int depth)
	{
		while(p + 6 <= end && depth < 8)
		{
			const int id = Word(p);
			const quint32 size = Long(p + 2);
			if(size < 6 || size > quint32(end - p))
				return;
			const int stop = p + int(size);
			int q = p + 6;
			if(id == 0x4D4D || id == 0x3D3D || id == 0x4100)
				Chunks(q, stop, depth + 1);
			else if(id == 0x4000)		// An object: its name, then its mesh.
			{
				End();
				while(q < stop && m_bytes.at(q))
					++q;
				Chunks(q + 1, stop, depth + 1);
			}
			else if((id == 0x4110 || id == 0x4120 || id == 0x4140) && q + 2 <= stop)
			{
				const int n = Word(q), step = id == 0x4110 ? 12 : id == 0x4120 ? 44 : 8;
				q += 2;
				for(int i = 0; i < n && q + step <= stop; ++i, q += step)
					if(id == 0x4110)
						m_at << QVector3D(Real(q), Real(q + 4), Real(q + 8));
					else if(id == 0x4140)
						m_uv << QVector2D(Real(q), Real(q + 4));
					else
					{
						m_faces << Word(q) << Word(q + 2) << Word(q + 4);
						for(int k = 0; k < 3; ++k)
							m_normals << QVector3D(Real(q + 8 + 12 * k), Real(q + 12 + 12 * k), Real(q + 16 + 12 * k));
					}
			}
			p = stop;
		}
	}
};

const Model& GameModel(const QString& name)
{
	static QHash<QString, Model> models;
	if(models.contains(name))
		return models[name];
	FindModels();
	Model model;
	QFile file(":/data/" + name + ".3dsN");
	if(file.open(QIODevice::ReadOnly))
	{
		const QByteArray bytes = file.readAll();
		Reader(bytes, model);
		model.picture = QImage(":/data/" + name + ".png");
		if(model.picture.width() > 1024)
			model.picture = model.picture.scaledToWidth(1024, Qt::SmoothTransformation);
		if(model.picture.hasAlphaChannel())
		{
			// Its windows are see-through: dark glass here.
			QImage solid(model.picture.size(), QImage::Format_RGB32);
			solid.fill(QColor(26, 34, 44));
			QPainter p(&solid);
			p.drawImage(0, 0, model.picture);
			p.end();
			model.picture = solid;
		}
	}
	for(int i = 0; i < model.at.size(); ++i)
		for(int k = 0; k < 3; ++k)
		{
			model.mn[k] = i ? qMin(model.mn[k], model.at.at(i)[k]) : model.at.at(i)[k];
			model.mx[k] = i ? qMax(model.mx[k], model.at.at(i)[k]) : model.at.at(i)[k];
		}
	return models[name] = model;
}

// The game's model of a vehicle; empty: it has none.
QString ModelOf(const QString& vehicle)
{
	static const QHash<QString, QString> names = { { "DirtBike", "mMotorBike" }, { "SUV", "mSUV" }, { "FarmMachinery", "mFarmEquipment" },
		{ "Helicopter", "mHelicopter" }, { "SpaceFighter", "mSpacefighter" }, { "AdvSpaceFighter", "mSpaceFighter2" },
		{ "CommercialShip", "mCommercialShip" } };
	return names.value(vehicle);
}

void Tri(PreviewProp& prop, const QVector3D& a, const QVector3D& b, const QVector3D& c)
{
	prop.at << a << b << c;
}

void Quad(PreviewProp& prop, const QVector3D& a, const QVector3D& b, const QVector3D& c, const QVector3D& d)
{
	Tri(prop, a, b, c);
	Tri(prop, a, c, d);
}

// A block from y0 to y1, its top narrower by 'in' at the front and back.
void Block(PreviewProp& prop, float w, float y0, float y1, float z0, float z1, float in, float front)
{
	const QVector3D b[4] = { { -w, y0, z0 }, { w, y0, z0 }, { w, y1, z0 }, { -w, y1, z0 } };
	const float t = w * .86f;
	const QVector3D u[4] = { { -t, y0 + in, z1 }, { t, y0 + in, z1 }, { t, y1 - front, z1 }, { -t, y1 - front, z1 } };
	Quad(prop, u[0], u[1], u[2], u[3]);
	Quad(prop, b[3], b[2], b[1], b[0]);
	for(int i = 0; i < 4; ++i)
		Quad(prop, b[i], b[(i + 1) % 4], u[(i + 1) % 4], u[i]);
}

// A thin bar, seen from every side.
void Bar(PreviewProp& prop, const QVector3D& a, const QVector3D& b, float thick)
{
	const QVector3D along = (b - a).normalized();
	const QVector3D side = QVector3D::crossProduct(along, std::fabs(along.z()) > .9f ? QVector3D(1, 0, 0) : QVector3D(0, 0, 1)).normalized() * (thick / 2);
	const QVector3D up = QVector3D::crossProduct(side, along).normalized() * (thick / 2);
	Quad(prop, a - side, a + side, b + side, b - side);
	Quad(prop, a - up, a + up, b + up, b - up);
}

void Ring(PreviewProp& prop, const QVector3D& c, const QVector3D& u, const QVector3D& v, float r, float thick)
{
	for(int i = 0; i < 48; ++i)
	{
		const float a = float(i * M_PI / 24), b = float((i + 1) * M_PI / 24);
		Bar(prop, c + (u * std::cos(a) + v * std::sin(a)) * r, c + (u * std::cos(b) + v * std::sin(b)) * r, thick);
	}
}

void Dot(PreviewProp& prop, const QVector3D& c, float r)
{
	const QVector3D x(r, 0, 0), y(0, r, 0), z(0, 0, r);
	for(int i = 0; i < 8; ++i)
		Tri(prop, c + (i & 1 ? x : -x), c + (i & 2 ? y : -y), c + (i & 4 ? z : -z));
}

PreviewProp Light(const QString& name, const QColor& colour)
{
	PreviewProp prop;
	prop.name = name;
	prop.colour = colour;
	prop.glow = true;
	return prop;
}

// An example of what the hook in the game's client shows over a pad: a ball
// as wide as the pad, 'middle' its middle; fore is +y in a ship.
void Hologram(QList<PreviewProp>& props, int kind, const QVector3D& middle, float radius, const AuScTriList& hull, const AuMatrix4x4& turn)
{
	const QString name = QString("hologram %1").arg(LiveHologramKinds().value(kind));
	const QVector3D x(1, 0, 0), y(0, 1, 0), z(0, 0, 1);
	const float thin = qMax(.012f, radius * .006f);
	quint32 seed = 7 + kind;		// The same every time.
	auto random = [&seed]() { seed = seed * 1664525u + 1013904223u; return float((seed >> 8) & 0xffff) / 65535.f; };
	auto inside = [&](float most) {
		const float a = random() * 6.2832f, h = random() * 2 - 1, r = std::cbrt(random()) * most, s = std::sqrt(1 - h * h);
		return middle + QVector3D(s * std::cos(a), s * std::sin(a), h) * r;
	};
	PreviewProp frame = Light(name, QColor(70, 190, 255, 120));
	Ring(frame, middle, x, y, radius, thin);
	if(kind == 0)
	{
		// Stars, the lanes between some of them, and the ship in the middle.
		Ring(frame, middle, x, z, radius, thin);
		Ring(frame, middle, y, z, radius, thin);
		PreviewProp white = Light(name, QColor(255, 250, 235, 240)), blue = Light(name, QColor(140, 200, 255, 240)), red = Light(name, QColor(255, 170, 110, 240));
		PreviewProp lanes = Light(name, QColor(90, 220, 200, 110)), ship = Light(name, QColor(120, 255, 140, 250));
		QVector3D last = middle;
		for(int i = 0; i < 70; ++i)
		{
			const QVector3D at = inside(radius * .94f);
			Dot(i % 3 == 0 ? blue : i % 3 == 1 ? white : red, at, radius * (.012f + .014f * random()));
			if(i % 7 == 0)
			{
				Bar(lanes, last, at, thin * .8f);
				last = at;
			}
		}
		Dot(ship, middle, radius * .04f);
		props << lanes << white << blue << red << ship;
	}
	else if(kind == 1)
	{
		// Contacts over a plane with range rings, each with a line down to it.
		Ring(frame, middle, x, y, radius * .66f, thin);
		Ring(frame, middle, x, y, radius * .33f, thin);
		Bar(frame, middle - x * radius, middle + x * radius, thin);
		Bar(frame, middle - y * radius, middle + y * radius, thin);
		PreviewProp friends = Light(name, QColor(110, 255, 150, 240)), others = Light(name, QColor(255, 120, 90, 240)), lines = Light(name, QColor(150, 200, 220, 110));
		for(int i = 0; i < 14; ++i)
		{
			const QVector3D at = inside(radius * .9f), under(at.x(), at.y(), middle.z());
			Dot(i % 3 ? friends : others, at, radius * .03f);
			Bar(lines, at, under, thin * .8f);
		}
		PreviewProp ship = Light(name, QColor(255, 255, 255, 250));
		const QVector3D nose = middle + y * (radius * .07f), back = middle - y * (radius * .05f);
		Tri(ship, nose, back - x * (radius * .04f), back + x * (radius * .04f));
		props << lines << friends << others << ship;
	}
	else
	{
		// The ship itself, two places on it hit.
		AuPoint mn(1e30, 1e30, 1e30), mx(-1e30, -1e30, -1e30);
		QVector<AuPoint> corners;
		corners.reserve(hull.size() * 3);
		for(const AuScTri& t : hull)
			for(const AuScPoint* v : { &t.V0(), &t.V1(), &t.V2() })
			{
				corners << turn.Project(AuPoint(v->x, v->y, v->z));
				mn = mn.Min(corners.last());
				mx = mx.Max(corners.last());
			}
		PreviewProp ship = Light(name, QColor(90, 200, 255, 70)), hit = Light(name, QColor(255, 70, 50, 190));
		const AuPoint c = (mn + mx) * .5;
		const double k = corners.isEmpty() ? 0 : radius * 1.9 / qMax(1e-6, double((mx - mn).Length()));
		const QVector3D hits[2] = { middle + QVector3D(float((mx.x - mn.x) * .3 * k), float((mx.y - mn.y) * .15 * k), 0),
				middle - QVector3D(float((mx.x - mn.x) * .2 * k), float((mx.y - mn.y) * .3 * k), 0) };
		for(int i = 0; i + 2 < corners.size(); i += 3)
		{
			QVector3D p[3];
			for(int j = 0; j < 3; ++j)
				p[j] = middle + QVector3D(float((corners.at(i + j).x - c.x) * k), float((corners.at(i + j).y - c.y) * k), float((corners.at(i + j).z - c.z) * k));
			const QVector3D m = (p[0] + p[1] + p[2]) / 3;
			Tri((m - hits[0]).length() < radius * .13f || (m - hits[1]).length() < radius * .1f ? hit : ship, p[0], p[1], p[2]);
		}
		props << ship << hit;
	}
	props << frame;
}
}

// A holographic display alight, its corners from the lower left round.
static PreviewProp Lit(const TriPlan& plan, int kind, const QVector3D& ll, const QVector3D& lr, const QVector3D& ur, const QVector3D& ul)
{
	PreviewProp prop;
	prop.name = QString("display %1").arg(LiveDisplayKinds().at(kind));
	prop.glow = true;
	prop.colour = QColor(255, 255, 255, 235);
	prop.picture = LiveDisplayPicture(plan, kind);
	Quad(prop, ll, lr, ur, ul);
	prop.uv << QVector2D(0, 0) << QVector2D(1, 0) << QVector2D(1, 1) << QVector2D(0, 0) << QVector2D(1, 1) << QVector2D(0, 1);
	return prop;
}

QList<PreviewProp> FlightProps(const TriPlan& plan, const AuDesign* design, bool blueprint, const AuPoint& moved, const AuScTriList& hull)
{
	QList<PreviewProp> props;
	// From the plan to what is shown: a ship's fore, +x, is the game's +y.
	AuMatrix4x4 turn;
	turn.LoadIdentity();
	if(!plan.IsBuilding())
		turn = QuarterTurnToFore();
	auto shown = [&](const AuPoint& p) {
		const AuPoint q = turn.Project(p) + (blueprint ? moved : AuPoint(0, 0, 0));
		return QVector3D(float(q.x), float(q.y), float(q.z));
	};
	for(const PlanParking& spot : plan.parking)
	{
		if(spot.skip || spot.recovery || !plan.ParkingFits(spot))
			continue;
		const PlanVehicle* asked = spot.vehicle.isEmpty() ? 0 : FindPlanVehicle(spot.vehicle);
		if(!spot.vehicle.isEmpty() && !asked)
			continue;
		// A spot for any vehicle of a kind shows an example of one.
		const QString vehicle = asked ? QString(asked->key) : spot.spacecraft || spot.rocket ? QString()
				: spot.water ? QString("CommercialShip") : spot.space || spot.launcher ? QString("SpaceFighter") : QString("SUV");
		const QPointF c = plan.Corner(spot.cx, spot.cy), size = plan.ParkingSize(spot);
		const bool outside = plan.IsBuilding() && plan.CellRoom(spot.deck, qBound(0, spot.cx, plan.Width() - 1), qBound(0, spot.cy, plan.Depth() - 1)) < 0;
		QVector3D at = shown(AuPoint(c.x(), c.y(), plan.DeckFloor(spot.deck) + plan.floorFeet / 2));
		if(outside && spot.deck == 0 && blueprint)
			at.setZ(0);			// On the ground.
		const int facing = ParkingFacing(spot);		// 0 fore, 1 port, 2 aft, 3 starboard, in the plan.
		static const QPointF ways[4] = { QPointF(1, 0), QPointF(0, 1), QPointF(-1, 0), QPointF(0, -1) };
		const AuPoint f = turn.ProjectVector(AuPoint(ways[facing].x(), ways[facing].y(), 0));
		const QVector3D fore(float(f.x), float(f.y), 0), right(fore.y(), -fore.x(), 0);
		PreviewProp prop;
		const Model& model = GameModel(vehicle.isEmpty() ? QString() : ModelOf(vehicle));
		const float length = float(qMax(size.x(), size.y())), width = float(qMin(size.x(), size.y()));
		if(!model.at.isEmpty())
		{
			prop.at = model.at;
			prop.uv = model.uv;
			prop.normal = model.normal;
			prop.picture = model.picture;
			prop.colour = model.picture.isNull() ? QColor(170, 176, 186) : QColor(Qt::white);
			prop.name = QString("vehicle %1").arg(vehicle);
			// As the game parks it: its middle on the spot, its lowest point on the floor.
			const QVector3D mid((model.mn.x() + model.mx.x()) / 2, (model.mn.y() + model.mx.y()) / 2, model.mn.z());
			for(QVector3D& p : prop.at)
				p -= mid;
		}
		else
		{
			prop.name = QString("shape %1").arg(asked ? QString(asked->key) : spot.spacecraft ? QString("Spacecraft") : spot.rocket ? QString("SpaceRocket") : vehicle);
			prop.colour = QColor(150, 170, 195);
			if(spot.rocket || (asked && QString(asked->kind) == "rocket"))
			{
				// Upright, with a pointed nose.
				const float r = width * .22f, h = width * 1.1f;
				for(int i = 0; i < 16; ++i)
				{
					const float a = float(i * M_PI / 8), b = float((i + 1) * M_PI / 8);
					const QVector3D p(std::cos(a) * r, std::sin(a) * r, 0), q(std::cos(b) * r, std::sin(b) * r, 0), up(0, 0, h);
					Quad(prop, p, q, q + up, p + up);
					Tri(prop, p + up, q + up, QVector3D(0, 0, h * 1.35f));
				}
			}
			else if(spot.spacecraft)
			{
				Block(prop, 28, -58, 40, 0, 22, 6, 30);
				Block(prop, 12, -40, 10, 22, 32, 4, 12);
			}
			else
			{
				const float w = width * .38f, l = length * .43f, h = qMin(width * .3f, 9.f);
				Block(prop, w, -l, l, 0, h * .6f, l * .06f, l * .3f);
				Block(prop, w * .75f, -l * .7f, l * .35f, h * .6f, h, l * .1f, l * .25f);
			}
		}
		for(QVector3D& p : prop.at)
			p = at + right * p.x() + fore * p.y() + QVector3D(0, 0, p.z());
		for(QVector3D& n : prop.normal)
			n = right * n.x() + fore * n.y() + QVector3D(0, 0, n.z());
		props << prop;
	}

	if(plan.IsBuilding())
		turn.LoadIdentity();
	if(blueprint && design)
	{
		for(const LiveDisplay& d : FindLiveDisplays(*design))
		{
			const int kind = LiveHologramKinds().indexOf(d.kind);
			const int plane = LiveDisplayKinds().indexOf(d.kind);
			if(plane >= 0 && d.problem.isEmpty())
			{
				// A little before its own picture, which is dim here.
				auto before = [&](const AuPoint& p) {
					const AuPoint q = p + d.normal * .04;
					return QVector3D(float(q.x), float(q.y), float(q.z));
				};
				props << Lit(plan, plane, before(d.ll), before(d.lr), before(d.ur), before(d.ul));
				continue;
			}
			if(kind < 0 || !d.problem.isEmpty())
				continue;
			const double radius = qMin(d.width, d.height) / 2;
			const AuPoint c = (d.ll + d.ur) * .5 + AuPoint(0, 0, d.lift > 0 ? d.lift : HoloPadGap + radius);
			Hologram(props, kind, QVector3D(float(c.x), float(c.y), float(c.z)), float(radius), hull, turn);
		}
		return props;
	}
	for(const PlanHolo& h : plan.holos)
	{
		const double size = qMin(h.size, plan.HoloMostFeet(h.deck, h.place, h.x, h.y));
		if(h.skip || size < TriPlan::kHoloLeastFeet)
			continue;
		const QPointF c = plan.CellPointToWorld(h.x, h.y);
		const double lift = h.place == "floating" ? plan.HoloLiftFeet(h, size) : HoloPadGap + size / 2 + (h.place == "table" ? double(TriPlan::kHoloTableFeet) : 0);
		const QVector3D middle = shown(AuPoint(c.x(), c.y(), plan.DeckFloor(h.deck) + plan.floorFeet / 2 + .1 + lift));
		PreviewProp pad;
		pad.name = "pad";
		pad.colour = QColor(40, 90, 110);
		const float r = float(size / 2), low = middle.z() - float(lift);
		Quad(pad, QVector3D(middle.x() - r, middle.y() - r, low), QVector3D(middle.x() + r, middle.y() - r, low),
				QVector3D(middle.x() + r, middle.y() + r, low), QVector3D(middle.x() - r, middle.y() + r, low));
		props << pad;
		Hologram(props, h.Kind(), middle, r, hull, turn);
	}
	return props;
}

QList<PreviewProp> DisplayProps(const TriPlan& plan, const AuDesign* design, bool blueprint, const AuPoint& moved)
{
	QList<PreviewProp> props;
	if(plan.displays.isEmpty())
		return props;
	AuMatrix4x4 turn;
	turn.LoadIdentity();
	if(!plan.IsBuilding())
		turn = QuarterTurnToFore();
	const QList<LiveDisplay> built = blueprint && design ? FindLiveDisplays(*design) : QList<LiveDisplay>();
	for(const PlanDisplay& d : plan.displays)
	{
		const int kind = LiveDisplayKinds().indexOf(d.kind);
		const bool view = d.kind == LiveViewKind;
		if(d.skip || (kind < 0 && !view))
			continue;
		const DisplayPlane plane = plan.PlaneOf(d);
		const QPointF w = plan.CellPointToWorld(plane.x, plane.y);
		const AuPoint n = turn.ProjectVector(AuPoint(d.nx, d.ny, d.nz));
		AuPoint c = turn.Project(AuPoint(w.x(), w.y(), plan.DeckFloor(plane.deck) + plan.floorFeet / 2 + plane.z)) + n * plane.off;
		if(blueprint)
			c = c + moved;
		bool there = false;
		for(const LiveDisplay& b : built)
		{
			const AuPoint away = (b.ll + b.ur) * .5 - c;
			there = there || (b.kind == d.kind && std::fabs(b.width - plane.width) < .05 && away.Dot(away) < .04 && b.normal.Dot(n) > .99);
		}
		if(there)
			continue;
		// Its up as the build has it (wayfinding.cpp).
		const AuPoint z = std::fabs(n.z) > .99 ? AuPoint(0, 1, 0) : AuPoint(0, 0, 1);
		AuPoint up = z - n * z.Dot(n);
		up = up * (1 / std::sqrt(up.Dot(up)));
		const AuPoint right = up.Cross(n);
		const double hw = plane.width / 2, hh = plane.height / 2;
		auto at = [&](double x, double y, double out) {
			const AuPoint p = c + right * x + up * y + n * out;
			return QVector3D(float(p.x), float(p.y), float(p.z));
		};
		if(view)
		{
			PreviewProp prop = Lit(plan, 0, at(-hw, -hh, .05), at(hw, -hh, .05), at(hw, hh, .05), at(-hw, hh, .05));
			prop.name = "display view";
			prop.picture = ViewscreenPicture(hh / hw);
			props << prop;
			continue;
		}
		props << Lit(plan, kind, at(-hw, -hh, 0), at(hw, -hh, 0), at(hw, hh, 0), at(-hw, hh, 0));
		PreviewProp bar;
		bar.name = "emitter";
		bar.colour = QColor(90, 190, 230);
		const double off = -PlanDisplay::OffFeet() + .14;
		Quad(bar, at(-hw * .7, -hh - .32, off), at(hw * .7, -hh - .32, off), at(hw * .7, -hh - .17, off), at(-hw * .7, -hh - .17, off));
		props << bar;
	}
	return props;
}
