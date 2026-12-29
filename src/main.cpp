//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|
// shipgen - headless layout generator for Shores of Hazeron blueprints.
//
// Reads a 3ds or stl model (or an existing design) and a short requirements
// brief, and writes finished .SoH spacecraft or building blueprints with a
// complete internal layout.
//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|

#include "proctex.h"
#include "texcompress.h"
#include "effects.h"
#include "auscroute.h"
#include "auquad.h"
#include <QCommandLineParser>
#include <QCoreApplication>
#include <QDir>
#include <QHash>
#include <QRegularExpression>
#include <QElapsedTimer>

#include <cstdio>
#include <algorithm>
#include <functional>
#include <QFileInfo>
#include <QImage>
#include <QPainter>
#include <QTextStream>

#include "aufilever.h"
#include "auglobal.h"
#include "auscparts.h"
#include "auscdesign.h"
#include "auscreport.h"
#include "audesign.h"
#include "aubddesign.h"
#include "aubdreport.h"
#include "aether.h"
#include "audit.h"
#include "view.h"
#include "building.h"
#include "decal.h"
#include "windowleak.h"
#include "dgdata.h"
#include "generate.h"
#include "interior.h"
#include "livedisplay.h"
#include "logging.h"
#include "mesh.h"
#include "shape.h"
#include "shipgen.h"
#include "sketch.h"
#include "planbuild.h"
#include "plangen.h"
#include "sohfile.h"
#include "version.h"
#include "triplan.h"
#include "stats.h"
#include "plantools.h"
#include <QJsonDocument>
#include <QJsonParseError>

namespace {

QTextStream& out()
{
	static QTextStream s(stdout);
	return s;
}

QTextStream& err()
{
	static QTextStream s(stderr);
	return s;
}

// Loads a design, stepping over part types this engine build does not know,
// and says what was stepped over.
AuDesign* LoadForTool(const QString& fileName)
{
	DesignLoadReport report;
	AuDesign* design = LoadDesign(fileName, &report);
	for(const QString& note : report.notes)
		out() << "Note: " << note << "\n";
	out().flush();
	return design;
}


//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|

// Bounds of all vertices of a part.
static bool PartBounds(const AuScPart* part, AuPoint& mn, AuPoint& mx)
{
	if(!part)
		return false;
	QSet<quint32> ids;
	part->VertexIds(ids);
	if(ids.isEmpty())
		return false;
	mn = AuPoint(1e30, 1e30, 1e30);
	mx = AuPoint(-1e30, -1e30, -1e30);
	for(QSet<quint32>::const_iterator it = ids.constBegin(); it != ids.constEnd(); ++it)
	{
		const AuPoint p = part->VertexLoc(*it);
		mn = mn.Min(p);
		mx = mx.Max(p);
	}
	return true;
}

static bool PointInsideAnyHull(const QList<AuScSilhouette3d>& hulls, const AuScSilhouette3d& all, const AuPoint& p)
{
	if(hulls.isEmpty())
		return all.IsValid() && all.IsInside(p);
	for(const AuScSilhouette3d& s : hulls)
		if(s.IsValid() && s.IsInside(p))
			return true;
	return false;
}

// Every part, one line each: id, type, group, door tie, module, bounds.
int cmdParts(const QStringList& args)
{
	if(args.isEmpty())
	{
		err() << "usage: shipgen parts <design.SoH> [<type name part>]\n";
		return 2;
	}
	AuDesign* design = LoadForTool(args[0]);
	if(!design)
	{
		err() << "could not load: " << args[0] << "\n";
		return 1;
	}
	const bool openEdges = args.contains("--open-edges");
	const QString filter = (args.size() > 1 && args[1] != "--open-edges") ? args[1] : QString();
	if(AuScDesign* sc = dynamic_cast<AuScDesign*>(design))
	{
		out() << "Volumes (cubic meters): hull " << sc->HullVolume()
			  << ", maneuver drive " << sc->ManeuverDriveVolume()
			  << ", capacitor " << sc->CapacitorVolume()
			  << ", power plant " << sc->PowerPlantVolume()
			  << ", fuel " << sc->FuelVolume() << "\n";
		for(AuScParts::const_iterator it = design->Parts().constBegin(); it != design->Parts().constEnd(); ++it)
			if(it.value() && it.value()->ModuleSystem() == SYS_FTLDrive)
				out() << "FTL drive: part " << it.key() << ", " << sc->FTLDriveVolume(it.key()) << " cubic meters\n";
		out() << "\n";
	}
	const AuScParts& parts = design->Parts();
	for(AuScParts::const_iterator it = parts.constBegin(); it != parts.constEnd(); ++it)
	{
		const AuScPart* p = it.value();
		if(!p || (!filter.isEmpty() && !p->TypeName().contains(filter, Qt::CaseInsensitive)))
			continue;
		QString line = QString("%1  %2").arg(it.key(), 5).arg(p->TypeName());
		if(!p->GroupName().isEmpty())
			line += QString("  [%1]").arg(p->GroupName());
		if(p->AssociatedPartId())
			line += QString("  tied to %1 state %2").arg(p->AssociatedPartId()).arg(int(p->AssociatedPartState()));
		if(p->Type() == AuScPart::Part_RoomVoid && p->GravityType() == G_Zero)
			line += "  zero-G";
		if(const AuScRoomVoid* rv = dynamic_cast<const AuScRoomVoid*>(p))
		{
			static const char* const holds[] = { "none", "armory", "bar", "feeder", "fuel coupling", "vehicle bay", "hold",
					"pantry", "pharmacy", "wardrobe" };
			const int h = int(rv->HoldAccess());
			if(h >= 0 && h < int(sizeof(holds) / sizeof(holds[0])))
				line += QString("  hold access: %1").arg(holds[h]);
			const int who = rv->PersonnelAccess() & PERSONNEL_Everyone;
			if(who != PERSONNEL_Everyone)
			{
				QStringList names;
				const char* const kinds[] = { "officers", "crew", "passengers", "troops" };
				for(int i = 0; i < 4; ++i)
					if(who & (1 << i))
						names << kinds[i];
				line += QString("  only %1").arg(names.join(", "));
			}
		}
		if(p->Module() != CID_Invalid)
			line += QString("  module %1").arg(g_Au.CommodityName(p->Module()));
		if(const AuScTurret* tu = dynamic_cast<const AuScTurret*>(p))
		{
			// The game's own turret: its pivots, where it fires from and to, its gunner.
			auto text = [](const AuPoint& q) { return QString("(%1 %2 %3)").arg(q.x, 0, 'f', 2).arg(q.y, 0, 'f', 2).arg(q.z, 0, 'f', 2); };
			const AuPoint seat = tu->OperatorLoc();
			const AuPoint look = tu->OperatorStation(AuPoint(0, 0, 1)).OpM().ProjectVector(AuPoint(0, 1, 0));
			line += QString("  states %1  turns about %2 axis %3  gun about %4 axis %5  fires from %6 toward %7  sight %8  "
							"gunner %9").arg(tu->StateNames().size()).arg(text(tu->BasePivot()), text(tu->BaseAxis()), text(tu->GunPivot()),
							text(tu->GunAxis()), text(tu->GunEmitLoc()), text(tu->GunEmitVec()), text(tu->GunSightLoc()), text(seat));
			line += QString(" position %1 facing %2 in room void %3").arg(int(tu->GunnerPos())).arg(text(look)).arg(design->RoomVoidContainingLoc(seat, .5));
		}
		if(p->Type() == AuScPart::Part_ConsoleFireControl || p->Type() == AuScPart::Part_StationFireControl)
		{
			const AuPoint at = p->WeaponEmitLoc();
			line += QString("  fires from %1 %2 %3").arg(at.x, 0, 'f', 1).arg(at.y, 0, 'f', 1).arg(at.z, 0, 'f', 1);
		}
		{
			AuMatrix4x4 pad;
			AuPoint exit;
			if(p->LaunchPosition(pad, exit))
				line += QString("  launches toward %1 %2 %3").arg(exit.x, 0, 'f', 1).arg(exit.y, 0, 'f', 1).arg(exit.z, 0, 'f', 1);
		}
		{
			// Transporter consoles and stations: their pads and which pad
			// effect (Transporter Pad 1 to 10) the pads are drawn with.
			AuPointArray pads;
			p->PadLocs(pads);
			if(!pads.isEmpty())
			{
				line += QString("  pad effect %1, pads").arg(p->WhichEffect() + 1);
				for(const AuPoint& pad : pads)
					line += QString(" (%1, %2, %3)").arg(pad.x, 0, 'f', 1).arg(pad.y, 0, 'f', 1).arg(pad.z, 0, 'f', 1);
			}
		}
		if(p->IsLight())
		{
			// Light = colour / (1 + kL d + kQ d^2), d in feet.
			const QColor c = p->LightColor();
			line += QString("  light %1 kL %2 kQ %3").arg(c.name()).arg(p->LightkL(), 0, 'g', 4).arg(p->LightkQ(), 0, 'g', 4);
			if(p->LightCosOuterCone() > -1)
				line += QString(" cone %1").arg(p->LightCosOuterCone(), 0, 'f', 2);
		}
		if(p->IsLightLens())
			line += QString("  glow %1").arg(p->LightColor().name());
		if(p->IsDoor())
		{
			// Where the door is opened and closed (the middle of the closed
			// door when the blueprint does not say).
			AuPoint a, b;
			p->DoorOpLocs(a, b);
			line += QString("  switches (%1, %2, %3) (%4, %5, %6)").arg(a.x, 0, 'f', 1).arg(a.y, 0, 'f', 1).arg(a.z, 0, 'f', 1)
					.arg(b.x, 0, 'f', 1).arg(b.y, 0, 'f', 1).arg(b.z, 0, 'f', 1);
		}
		if(p->IsRoomMesh())
		{
			static const char* lights[] = { "dark", "bright", "dim", "?" };
			line += QString("  light %1%2").arg(lights[qBound(0, int(p->InteriorLight()), 3)])
					.arg(p->InteriorIsSunlit() ? ", sunlit" : "");
		}
		if(p->IsOmitted())
			line += "  omitted";
		if(p->IsHidden())
			line += "  hidden";
		{
			// Signed volume: positive when the faces wind outwards.
			AuScFaceList faces;
			p->Faces(faces);
			AuScTriList tris;
			faces.Triangles(tris);
			if(!tris.isEmpty())
			{
				double vol = 0;
				for(const AuScTri& t : tris)
					vol += AuPoint(t.V0()).Dot(AuPoint(t.V1()).Cross(AuPoint(t.V2()))) / 6.0;
				line += QString("  %1 tris, signed volume %2").arg(tris.size()).arg(vol, 0, 'f', 0);
				if(openEdges)
				{
					// Edges used once, as a box around them, grouped by where they are.
					QMap<QString, int> uses;
					auto key = [](const AuPoint& a) { return QString("%1,%2,%3").arg(a.x, 0, 'f', 2).arg(a.y, 0, 'f', 2).arg(a.z, 0, 'f', 2); };
					QMap<QString, QPair<AuPoint, AuPoint> > edges;
					for(const AuScTri& t : tris)
					{
						const AuPoint v[3] = { t.V0(), t.V1(), t.V2() };
						for(int e = 0; e < 3; ++e)
						{
							const QString ka = key(v[e]), kb = key(v[(e + 1) % 3]);
							const QString k = ka < kb ? ka + "|" + kb : kb + "|" + ka;
							uses[k]++;
							edges[k] = qMakePair(v[e], v[(e + 1) % 3]);
						}
					}
					// Folded edges: the same direction twice.
					{
						QMap<QString, int> directed;
						for(const AuScTri& t : tris)
						{
							const AuPoint v[3] = { t.V0(), t.V1(), t.V2() };
							for(int e = 0; e < 3; ++e)
								directed[key(v[e]) + ">" + key(v[(e + 1) % 3])]++;
						}
						AuPoint fmn(1e30, 1e30, 1e30), fmx(-1e30, -1e30, -1e30);
						int folded = 0;
						for(QMap<QString, int>::const_iterator di = directed.constBegin(); di != directed.constEnd(); ++di)
							if(di.value() > 1)
							{
								++folded;
								const QStringList ends = di.key().split(">");
								for(const QString& end : ends)
								{
									const QStringList c = end.split(",");
									const AuPoint p(c[0].toDouble(), c[1].toDouble(), c[2].toDouble());
									fmn = fmn.Min(p);
									fmx = fmx.Max(p);
								}
							}
						if(folded)
							line += QString("  folded %1 in x %2..%3 y %4..%5 z %6..%7").arg(folded)
									.arg(fmn.x, 0, 'f', 1).arg(fmx.x, 0, 'f', 1).arg(fmn.y, 0, 'f', 1)
									.arg(fmx.y, 0, 'f', 1).arg(fmn.z, 0, 'f', 1).arg(fmx.z, 0, 'f', 1);
					}
					AuPoint omn(1e30, 1e30, 1e30), omx(-1e30, -1e30, -1e30);
					int open = 0;
					for(QMap<QString, int>::const_iterator ui = uses.constBegin(); ui != uses.constEnd(); ++ui)
						if(ui.value() == 1)
						{
							++open;
							omn = omn.Min(edges[ui.key()].first).Min(edges[ui.key()].second);
							omx = omx.Max(edges[ui.key()].first).Max(edges[ui.key()].second);
						}
					if(open)
						line += QString("  open edges %1 in x %2..%3 y %4..%5 z %6..%7").arg(open)
								.arg(omn.x, 0, 'f', 1).arg(omx.x, 0, 'f', 1).arg(omn.y, 0, 'f', 1)
								.arg(omx.y, 0, 'f', 1).arg(omn.z, 0, 'f', 1).arg(omx.z, 0, 'f', 1);
				}
			}
		}
		AuPoint mn, mx;
		if(PartBounds(p, mn, mx))
			line += QString("  x %1..%2  y %3..%4  z %5..%6")
					.arg(mn.x, 0, 'f', 1).arg(mx.x, 0, 'f', 1)
					.arg(mn.y, 0, 'f', 1).arg(mx.y, 0, 'f', 1)
					.arg(mn.z, 0, 'f', 1).arg(mx.z, 0, 'f', 1);
		out() << line << "\n";
	}
	delete design;
	return 0;
}

// Cuts a window or door through a hull and a room with the engine's jig cut.
int cmdCut(const QStringList& args)
{
	if(args.size() < 11)
	{
		err() << "usage: shipgen cut <in.SoH> <out.SoH> window|door <hull part> <room part|0> x0 y0 z0 x1 y1 z1 [--flip]\n";
		return 2;
	}
	DesignLoadReport report;
	AuDesign* design = LoadDesign(args[0], &report);
	if(!design || report.truncated)
	{
		err() << "could not load: " << args[0] << "\n";
		return 1;
	}
	const int type = args[2] == "door" ? AuScPart::Part_DoorJig : AuScPart::Part_WindowJig;
	const AuPoint mn(args[5].toDouble(), args[6].toDouble(), args[7].toDouble());
	const AuPoint mx(args[8].toDouble(), args[9].toDouble(), args[10].toDouble());
	AuScFaceList jig = BoxFaces(mn.Min(mx), mn.Max(mx));
	OrientFaces(jig, args.contains("--flip"));
	QList<quint16> added;
	// The axis of the opening: the long horizontal side of the box.
	const int axis = fabs(mx.x - mn.x) >= fabs(mx.y - mn.y) ? 0 : 1;
	const bool ok = JigCut(*design, type, jig, quint16(args[3].toUInt()), quint16(args[4].toUInt()), &added,
			axis, type != AuScPart::Part_DoorJig);
	// A window is lit by the room it belongs to.
	if(const AuScPart* room = design->Parts().value(quint16(args[4].toUInt())))
		for(quint16 id : added)
			if(AuScPart* part = design->Parts().value(id))
				if(part->IsWindow())
					part->SetGroupName(room->GroupName());
	out() << (ok ? "cut" : "the engine did not cut") << "; new parts:";
	for(quint16 id : added)
		out() << " " << id << " (" << design->Parts().value(id)->TypeName() << ")";
	out() << "\n";
	if(!SaveDesign(*design, args[1], report.opaque))
	{
		err() << "could not write: " << args[1] << "\n";
		return 1;
	}
	delete design;
	return ok ? 0 : 1;
}

// How the faces look: texture slot, colour theme, paint, opacity, light,
// effect and glow, counted per part. This is where a blueprint's look lives.
// Walking a straight line, as the game moves people (AuScParts::IsPathBlocked,
// in 0.25 ft steps), with every door open or closed: where it is stopped,
// and by which part.
int cmdWalk(const QStringList& args)
{
	if(args.size() < 7)
	{
		out() << "usage: shipgen walk <design.SoH> x0 y0 z0 x1 y1 z1 [--closed]\n";
		return 2;
	}
	AuDesign* design = LoadDesign(args[0]);
	AuScDesign* ship = dynamic_cast<AuScDesign*>(design);
	if(!ship)
	{
		out() << "not a ship\n";
		delete design;
		return 1;
	}
	const bool closed = args.contains("--closed");
	AuScParts& parts = ship->Parts();
	AuDoorStateHash doors;
	const AuPoint zero;
	for(AuScParts::const_iterator it = parts.constBegin(); it != parts.constEnd(); ++it)
		if(const AuScDoor* door = dynamic_cast<const AuScDoor*>(it.value()))
			doors.insert(it.key(), AuScDoorState(door->IsHullDoor() ? AuScDoorState::DOOR_Hull : AuScDoorState::DOOR_Interior,
					zero, zero, 0, closed ? AuScDoor::Closed : AuScDoor::Open, false, false, false));
	AuLandingGearStateHash gear;
	AuLiftHash lifts;
	const AuPoint a(args[1].toDouble(), args[2].toDouble(), args[3].toDouble());
	const AuPoint b(args[4].toDouble(), args[5].toDouble(), args[6].toDouble());
	const double length = a.Distance(b);
	const int steps = qMax(1, int(ceil(length / .25)));
	AuPoint was = a;
	for(int i = 1; i <= steps; ++i)
	{
		const AuPoint now = a + (b - a) * (double(i) / steps);
		AuPoint hit, normal;
		if(parts.IsPathBlocked(was, now, hit, normal, doors, gear, lifts))
		{
			// Which part: the first that blocks the step by itself.
			QString who = "?";
			for(AuScParts::const_iterator it = parts.constBegin(); it != parts.constEnd(); ++it)
			{
				AuPoint h, n;
				if(it.value() && !it.value()->IsRoomVoid() && !it.value()->IsHullVoid()
						&& it.value()->IsPathBlocked(was, now, h, n))
				{
					who = QString("part %1 %2 [%3]").arg(it.key()).arg(it.value()->PartName(), it.value()->GroupName());
					break;
				}
			}
			out() << QString("stopped after %1 ft at (%2 %3 %4) by %5; %6\n")
					.arg(was.Distance(a), 0, 'f', 2).arg(now.x, 0, 'f', 2).arg(now.y, 0, 'f', 2).arg(now.z, 0, 'f', 2)
					.arg(who).arg(parts.RoomVoidContainingLoc(now, doors, gear, lifts) ? "a room void" : "no room void");
			delete design;
			return 0;
		}
		was = now;
	}
	out() << QString("clear for %1 ft\n").arg(length, 0, 'f', 2);
	delete design;
	return 0;
}

// What is seen along a line of sight, as the game draws it: the first face
// looking back at the eye (a face seen from behind is not drawn).
// What stops someone standing at a point, part by part, as the game asks
// each one (the design's own state: doors as saved).
int cmdProbe(const QStringList& args)
{
	if(args.size() < 4)
	{
		out() << "usage: shipgen probe <design.SoH> x y z\n";
		return 2;
	}
	AuDesign* design = LoadDesign(args[0]);
	AuScDesign* ship = dynamic_cast<AuScDesign*>(design);
	if(!ship)
	{
		out() << "not a ship\n";
		delete design;
		return 1;
	}
	AuScParts& parts = ship->Parts();
	const AuPoint p(args[1].toDouble(), args[2].toDouble(), args[3].toDouble());
	AuPoint hit, normal;
	out() << QString("the ship's test: %1\n").arg(parts.IsPathBlocked(p, p, hit, normal) ? "blocked" : "free");
	for(AuScParts::const_iterator it = parts.constBegin(); it != parts.constEnd(); ++it)
	{
		const AuScPart* part = it.value();
		if(!part || part->IsOmitted())
			continue;
		if(part->IsInsideVoid(p))
			out() << QString("  in void   %1 %2 [%3]\n").arg(it.key()).arg(part->PartName(), part->GroupName());
		else if(!part->IsRoomVoid() && !part->IsHullVoid() && part->IsPathBlocked(p, p, hit, normal))
			out() << QString("  blocked by %1 %2 [%3]\n").arg(it.key()).arg(part->PartName(), part->GroupName());
	}
	delete design;
	return 0;
}

// The game's animated surfaces on a design: which it uses, and when the game
// runs them (src/effects.h).
int cmdEffects(const QStringList& args)
{
	if(args.isEmpty())
	{
		out() << "usage: shipgen effects <design.SoH> [--all]\n";
		return 2;
	}
	AuDesign* design = LoadDesign(args[0]);
	if(!design)
	{
		err() << "could not load: " << args[0] << "\n";
		return 1;
	}
	const bool all = args.contains("--all");
	const DesignEffects fx = AnalyseEffects(*design, all);
	out() << (fx.building ? "Building" : "Spacecraft") << (fx.warp ? ", warp drive" : "") << "\n";
	int used = 0;
	for(int e = 1; e < EFF_Count; ++e)
	{
		if(!fx.faces[e] && !all)
			continue;
		used += fx.faces[e] ? 1 : 0;
		out() << QString("  %1  %2 faces  %3: %4\n").arg(SurfaceEffectName(SURFACE_EFFECT(e)), -20)
				.arg(fx.faces[e], 5).arg(fx.possible[e] ? "runs" : "never").arg(fx.need[e]);
	}
	if(!used && !all)
		out() << "  (no faces with an effect)\n";
	delete design;
	return 0;
}

int cmdSight(const QStringList& args)
{
	if(args.size() < 7)
	{
		out() << "usage: shipgen sight <design.SoH> x y z dx dy dz\n";
		return 2;
	}
	AuDesign* design = LoadDesign(args[0]);
	if(!design)
	{
		out() << "could not read " << args[0] << "\n";
		return 1;
	}
	AuScDesign* ship = dynamic_cast<AuScDesign*>(design);
	if(!ship)
	{
		out() << "not a ship\n";
		delete design;
		return 1;
	}
	const AuPoint eye(args[1].toDouble(), args[2].toDouble(), args[3].toDouble());
	AuPoint dir(args[4].toDouble(), args[5].toDouble(), args[6].toDouble());
	dir.Unit();
	double best = 1e30;
	QString seen = "nothing";
	for(AuScParts::const_iterator it = ship->Parts().constBegin(); it != ship->Parts().constEnd(); ++it)
	{
		const AuScPart* part = it.value();
		if(!part || part->IsRoomVoid() || part->IsHullVoid() || part->IsBarrier())
			continue;		// (A Barrier is walked on, never seen.)
		AuScFaceList faces;
		part->Faces(faces);
		for(const AuScFace* f : faces)
		{
			AuPoint hit;
			if(!f->IntersectRay(eye, dir, hit) || f->FaceNormal().Dot(dir) >= 0)
				continue;
			const double d = eye.Distance(hit);
			if(d < best)
			{
				best = d;
				seen = QString("%1 ft: part %2 %3 [%4]").arg(d, 0, 'f', 2).arg(it.key()).arg(part->PartName(), part->GroupName());
			}
		}
	}
	out() << seen << "\n";
	delete design;
	return 0;
}

// Whether people can get about a ship, by the game's own route finding: every
// room to every other with the doors open, following each route as the game's
// crew do. Also what turns people round: a doorway with natural gravity, and
// what shows an image mirrored: a screen whose lower left is on the operator's right.
// What the ways down from the hull doors do with the doors closed and open,
// asked of the game's own code: can a ladder be taken hold of, can a ramp be
// stood on, and where does someone on the ground go in.
int cmdDoorCheck(const QStringList& args)
{
	if(args.isEmpty())
	{
		out() << "usage: shipgen door-check <design.SoH>\n";
		return 2;
	}
	AuDesign* design = LoadDesign(args[0]);
	AuScDesign* ship = dynamic_cast<AuScDesign*>(design);
	if(!ship)
	{
		out() << "not a ship\n";
		delete design;
		return 1;
	}
	AuScParts& parts = ship->Parts();
	AuLandingGearStateHash gear;
	AuLiftHash lifts;
	const AuPoint zero;
	auto doorStates = [&](quint8 state) {
		AuDoorStateHash doors;
		for(AuScParts::const_iterator it = parts.constBegin(); it != parts.constEnd(); ++it)
			if(const AuScDoor* door = dynamic_cast<const AuScDoor*>(it.value()))
				doors.insert(it.key(), AuScDoorState(door->IsHullDoor() ? AuScDoorState::DOOR_Hull : AuScDoorState::DOOR_Interior,
						zero, zero, 0, state, false, false, false));
		return doors;
	};
	const AuDoorStateHash closed = doorStates(AuScDoor::Closed), open = doorStates(AuScDoor::Open);
	auto tie = [](const AuScPart* part) {
		return part->AssociatedPartId() ? QString("tied to door %1").arg(part->AssociatedPartId()) : QString("always");
	};
	auto text = [](const AuPoint& p) { return QString("(%1 %2 %3)").arg(p.x, 0, 'f', 1).arg(p.y, 0, 'f', 1).arg(p.z, 0, 'f', 1); };

	AuPoint hullMin, hullMax;
	parts.HullExtents(hullMin, hullMax, gear);
	for(AuScParts::const_iterator it = parts.constBegin(); it != parts.constEnd(); ++it)
		if(const AuScDoor* door = dynamic_cast<const AuScDoor*>(it.value()))
			if(door->IsHullDoor())
			{
				// Walked in from 15 ft out to the door's outer switch (just
				// outside the hull, 4 ft up), with the doors open: the game's
				// zone round the hull stopped people 1 to 2 m out (7 November).
				AuPoint op1, op2, mn, mx;
				door->DoorOpLocs(op1, op2);
				door->ModelExtents(mn, mx);
				// Out: from the inside switch to the outside one.
				AuPoint dir(op2.x - op1.x, op2.y - op1.y, 0);
				QString walk = "no way out found";
				// Hull doors face along x or y.
				if(fabs(dir.x) > fabs(dir.y))
					dir = AuPoint(dir.x > 0 ? 1 : -1, 0, 0);
				else if(fabs(dir.y) > .1)
					dir = AuPoint(0, dir.y > 0 ? 1 : -1, 0);
				if(dir.Length() > .1)
				{
					const AuPoint from = op2 + dir * 15.0;
					AuPoint was = from, hit, normal;
					walk = "walk in from 15 ft out clear";
					for(int i = 1; i <= 60; ++i)
					{
						const AuPoint now = from + (op2 - from) * (i / 60.0);
						if(parts.IsPathBlocked(was, now, hit, normal, open, gear, lifts))
						{
							walk = QString("walk in from 15 ft out stopped %1 ft from the door at %2")
									.arg(now.Distance(op2), 0, 'f', 1).arg(text(now));
							break;
						}
						was = now;
					}
				}
				out() << "hull door " << it.key() << ": " << walk << "\n";
			}

	QList<AuPoint> ladderFeet;
	for(AuScParts::const_iterator it = parts.constBegin(); it != parts.constEnd(); ++it)
	{
		const AuScPart* part = it.value();
		if(part->IsLadderPath())
		{
			// Only the ladders that reach down outside the hull.
			const AuScPathSeg seg = part->PathSegment(0);
			const AuPoint bottom = seg.Loc1().z < seg.Loc2().z ? seg.Loc1() : seg.Loc2();
			if(bottom.z > hullMin.z || fabs(seg.Loc1().z - seg.Loc2().z) < .5)
				continue;
			// Along its length: the hull's margin can keep a hand off part of it.
			auto holding = [&](const AuDoorStateHash& doors) {
				int on = 0;
				for(int i = 0; i < 5; ++i)
				{
					const AuPoint at = seg.Loc1() + (seg.Loc2() - seg.Loc1()) * ((i + .5) / 5);
					AuMatrix4x4 m;
					on += parts.FindLadderToGrab(at, m, doors, gear, lifts) ? 1 : 0;
				}
				return on;
			};
			// From the ground, as a player comes to it: standing 1 to 3 ft out
			// from it, or 1.5 ft out and to one side. The game takes hold from
			// the creature's centre (about 3 ft up) if nothing is in the way,
			// then checks that the eye can get from where it was to its place on
			// the ladder (DaCreature::GrabLadderOnCapsule).
			const AuScPathLadder* rungs = dynamic_cast<const AuScPathLadder*>(part);
			const AuPoint away = rungs ? rungs->Facing() * -1.0 : AuPoint();
			const AuPoint side(-away.y, away.x, 0);
			auto fromGround = [&](const AuDoorStateHash& doors) {
				int on = 0;
				const AuPoint spots[5] = { away * 1.0, away * 2.0, away * 3.0, away * 1.5 + side * 1.0, away * 1.5 - side * 1.0 };
				for(const AuPoint& spot : spots)
				{
					const AuPoint at(bottom.x + spot.x, bottom.y + spot.y, hullMin.z + 3.0);
					AuMatrix4x4 m;
					if(!parts.FindLadderToGrab(at, m, doors, gear, lifts))
						continue;
					AuPoint hit, normal;
					const AuPoint eye = at + AuPoint(0, 0, 2.5), eyeOn = m.Project(AuPoint(0, .3, 2.5));
					on += parts.IsPathBlocked(eye, eyeOn, hit, normal, doors, gear, lifts) ? 0 : 1;
				}
				return on;
			};
			// Climbed: the eye on the ladder (as GrabLadder puts it, 0.3 ft off
			// the rungs, 2.5 ft over the hands) from the foot to the top, then
			// on into the doorway over the top; where something stops it.
			const AuPoint top = seg.Loc1().z < seg.Loc2().z ? seg.Loc2() : seg.Loc1();
			auto climbing = [&](const AuDoorStateHash& doors) {
				AuPoint hit, normal;
				const AuPoint off = away * .3 + AuPoint(0, 0, 2.5);
				AuPoint was = bottom + off;
				for(double z = bottom.z + .25; z <= top.z + 1e-6; z += .25)
				{
					const AuPoint now = AuPoint(bottom.x, bottom.y, z) + off;
					if(parts.IsPathBlocked(was, now, hit, normal, doors, gear, lifts))
						return QString("stopped %1 ft up at %2").arg(z - bottom.z, 0, 'f', 1).arg(text(hit));
					was = now;
				}
				// Over the top and in: on up to the doorway's floor, then 3 ft
				// in towards the rungs' side.
				const AuPoint over = AuPoint(top.x, top.y, top.z + .5) + off;
				if(parts.IsPathBlocked(was, over, hit, normal, doors, gear, lifts))
					return QString("stopped over the top at %1").arg(text(hit));
				const AuPoint in = over - away * 3.3;
				if(parts.IsPathBlocked(over, in, hit, normal, doors, gear, lifts))
					return QString("stopped going in at %1").arg(text(hit));
				return QString("clear");
			};
			out() << "ladder " << it.key() << " " << tie(part) << " at " << text(bottom)
				  << ": hold closed " << holding(closed) << " of 5 points, open " << holding(open) << " of 5"
				  << "; from the ground closed " << fromGround(closed) << " of 5, open " << fromGround(open) << " of 5"
				  << "; climb closed " << climbing(closed) << ", open " << climbing(open) << "\n";
			ladderFeet << bottom;
		}
		else if(part->GroupName() == "Hull Door" && (part->IsBarrier()
				|| (part->IsHullVoid() && part->AssociatedPartId() && part->AssociatedPartState() == AuScDoor::Closed)))
		{
			// Stand on it at points along its length, the foot too.
			AuPoint mn, mx;
			part->ModelExtents(mn, mx);
			auto standing = [&](const AuDoorStateHash& doors) {
				int on = 0;
				const bool alongX = mx.x - mn.x > mx.y - mn.y;
				for(int i = 1; i <= 5; ++i)
				{
					const double f = (i - .5) / 5;
					const AuPoint c(alongX ? mn.x + (mx.x - mn.x) * f : (mn.x + mx.x) / 2,
							alongX ? (mn.y + mx.y) / 2 : mn.y + (mx.y - mn.y) * f, 0);
					AuPoint hit, normal;
					for(double z = mx.z + 1; z > mn.z - 1; z -= .1)
						if(parts.IsPathBlocked(AuPoint(c.x, c.y, z), AuPoint(c.x, c.y, z - .1), hit, normal, doors, gear, lifts))
						{
							++on;
							break;
						}
				}
				return on;
			};
			// Walked up from the ground, along its middle: the biggest step up
			// from one quarter foot to the next (a ledge at the foot stopped
			// people and vehicles in the game, 2026-11-06).
			auto biggestStep = [&](const AuDoorStateHash& doors) {
				auto floorAtXY = [&](double x, double y) {
					AuPoint hit, normal;
					for(double z = mx.z + 1; z > hullMin.z; z -= .05)
						if(parts.IsPathBlocked(AuPoint(x, y, z), AuPoint(x, y, z - .05), hit, normal, doors, gear, lifts))
							return z;
					return hullMin.z;
				};
				// The way it slopes: the axis whose ends differ most in height.
				const double cx = (mn.x + mx.x) / 2, cy = (mn.y + mx.y) / 2;
				const bool alongX = fabs(floorAtXY(mn.x + .5, cy) - floorAtXY(mx.x - .5, cy))
						> fabs(floorAtXY(cx, mn.y + .5) - floorAtXY(cx, mx.y - .5));
				// A little off the quarter feet, so as not to look straight down a
				// face's own plane (the end of a part), which counts as a hit.
				auto floorAt = [&](double u) {
					u += .013;
					const AuPoint c(alongX ? u : (mn.x + mx.x) / 2 + .017, alongX ? (mn.y + mx.y) / 2 + .017 : u, 0);
					AuPoint hit, normal;
					for(double z = mx.z + 1; z > hullMin.z; z -= .05)
						if(parts.IsPathBlocked(AuPoint(c.x, c.y, z), AuPoint(c.x, c.y, z - .05), hit, normal, doors, gear, lifts))
							return z;
					return hullMin.z;		// The ground.
				};
				const double lo = alongX ? mn.x : mn.y, hi = alongX ? mx.x : mx.y;
				// From the ground beyond the low end, to the high end.
				const bool lowFirst = floorAt(lo + .25) < floorAt(hi - .25);
				// Against the highest floor of the last foot: the game misses
				// thin bits of a slope here and there (narrow dips), which are
				// not steps back up.
				double step = 0;
				QList<double> last;
				last << floorAt(lowFirst ? lo - 3 : hi + 3);
				for(double t = -3; t <= hi - lo - .5; t += .25)
				{
					const double z = floorAt(lowFirst ? lo + t : hi - t);
					double before = last.first();
					for(double v : last)
						before = qMax(before, v);
					step = qMax(step, z - before);
					last << z;
					if(last.size() > 4)
						last.removeFirst();
				}
				return step;
			};
			out() << "ramp " << it.key() << " " << tie(part) << ", " << QString::number(mx.x - mn.x, 'f', 1) << " x "
				  << QString::number(mx.y - mn.y, 'f', 1) << " ft: stand closed " << standing(closed) << " of 5 points, open "
				  << standing(open) << " of 5; biggest step up from the ground "
				  << QString::number(biggestStep(open), 'f', 2) << " ft\n";
		}
	}
	// Where the game sends someone on the ground to go in.
	auto entrance = [&](const AuPoint& from, const AuDoorStateHash& doors) {
		AuPoint at;
		quint16 doorId = 0, ladderId = 0;
		if(!parts.ClosestEntrance(at, doorId, ladderId, from, LORI_Belly, true, true, doors, gear, lifts))
			return QString("none");
		return QString("%1 door %2 ladder %3").arg(text(at)).arg(doorId).arg(ladderId);
	};
	// The foot of a ramp is a walk that ends on the ground.
	for(AuScParts::const_iterator it = parts.constBegin(); it != parts.constEnd(); ++it)
		if(it.value()->IsPath() && !it.value()->IsLadderPath())
		{
			const AuScPathSeg seg = it.value()->PathSegment(0);
			const AuPoint low = seg.Loc1().z < seg.Loc2().z ? seg.Loc1() : seg.Loc2();
			if(low.z <= hullMin.z + 1.5)
				ladderFeet << low;
		}
	for(const AuPoint& foot : ladderFeet)
		out() << "from the ground at " << text(foot) << ": closed " << entrance(foot, closed) << "; open " << entrance(foot, open) << "\n";
	delete design;
	return 0;
}

int cmdViewCheck(const QStringList& given)
{
	QStringList args = given;
	double eye = 2.4;
	const int at = args.indexOf("--eye");
	if(at >= 0 && at + 1 < args.size())
	{
		eye = args.at(at + 1).toDouble();
		args.removeAt(at + 1);
		args.removeAt(at);
	}
	if(args.isEmpty())
	{
		out() << "usage: shipgen view-check <design.SoH> [--eye <feet above the seat, 2.4>]\n";
		return 2;
	}
	AuDesign* design = LoadForTool(args.first());
	if(!design)
	{
		err() << "could not load: " << args.first() << "\n";
		return 1;
	}
	const QList<StationView> views = CheckStationViews(design->Parts(), eye);
	if(views.isEmpty())
		out() << "No helm or command station.\n";
	else
		out() << QString("The eye is %1 ft over the seat (5.2 ft over the floor standing); --eye changes it.\n\n").arg(eye);
	bool allAhead = true;
	for(const StationView& v : views)
	{
		out() << QString("%1 (part %2)%3, eye at %4 %5 %6, facing %7 %8\n").arg(v.type).arg(v.partId)
				.arg(v.group.isEmpty() ? QString() : QString(" in '%1'").arg(v.group))
				.arg(v.eye.x, 0, 'f', 1).arg(v.eye.y, 0, 'f', 1).arg(v.eye.z, 0, 'f', 1)
				.arg(v.facing.x, 0, 'f', 2).arg(v.facing.y, 0, 'f', 2);
		for(const ViewSector& s : v.sectors)
		{
			out() << QString("  %1 %2 % out (glass %3 %, the hull's undrawn inside %4 %, nothing %5 %)")
					.arg(s.name + ":", -12).arg(s.Percent(s.SeesOut()), 3).arg(s.Percent(s.glass)).arg(s.Percent(s.hull))
					.arg(s.Percent(s.open));
			QList<QPair<int, QString> > worst;
			for(auto it = s.blockers.constBegin(); it != s.blockers.constEnd(); ++it)
				worst << qMakePair(-it.value(), it.key());
			std::sort(worst.begin(), worst.end());
			QStringList named;
			for(int i = 0; i < worst.size() && i < 3; ++i)
				named << QString("%1 % %2").arg(s.Percent(-worst.at(i).first)).arg(worst.at(i).second);
			if(!named.isEmpty())
				out() << "; in the way: " << named.join(", ");
			out() << "\n";
		}
		if(!v.SeesAhead())
		{
			allAhead = false;
			out() << "  Cannot see out ahead.\n";
		}
		else if(const ViewSector* a = v.Sector("ahead"))
			if(a->hull > a->glass)
				out() << "  Ahead is seen mostly through the hull's inside, which the game does not draw, not glass: "
						 "a canopy or windows further forward would put glass there.\n";
	}
	delete design;
	return allAhead ? 0 : 1;
}

// Holes round the windows (windowleak.h).
int cmdWindowCheck(const QStringList& args)
{
	if(args.isEmpty())
	{
		out() << "usage: shipgen window-check <design.SoH>\n";
		return 2;
	}
	AuDesign* design = LoadDesign(args[0]);
	if(!design)
	{
		out() << "cannot read " << args[0] << "\n";
		return 1;
	}
	const WindowLeaks leaks = FindWindowLeaks(*design);
	out() << "Windows      : " << leaks.windows << "\n";
	out() << "Leaky windows: " << leaks.leaky << " (" << leaks.leaks << " of " << leaks.rays << " rays; " << leaks.escapes
			<< " through an open hole, the rest at the hull's inside)\n";
	for(const QString& l : leaks.lines)
		out() << "  " << l << "\n";
	delete design;
	return leaks.leaky ? 1 : 0;
}

int cmdCrewCheck(const QStringList& args)
{
	if(args.isEmpty())
	{
		out() << "usage: shipgen crew-check <design.SoH>\n";
		return 2;
	}
	AuDesign* design = LoadDesign(args[0]);
	AuScDesign* ship = dynamic_cast<AuScDesign*>(design);
	if(!ship)
	{
		out() << "not a ship\n";
		delete design;
		return 1;
	}
	AuScParts& parts = ship->Parts();
	const double standing = 3.0;		// Height of the centre of gravity of someone standing.
	AuDoorStateHash doors;
	AuLandingGearStateHash gear;
	AuLiftHash lifts;
	for(AuScParts::const_iterator it = parts.constBegin(); it != parts.constEnd(); ++it)
		if(dynamic_cast<const AuScDoor*>(it.value()))
		{
			AuScDoorState state;
			state.SetState(AuScDoor::Open);
			doors.insert(it.key(), state);
		}
	AuPoint hit, normal;
	auto floorUnder = [&](const AuPoint& at, double reach, double& z) {
		for(z = at.z + .5; z > at.z - reach; z -= .05)
			if(parts.IsPathBlocked(AuPoint(at.x, at.y, z), AuPoint(at.x, at.y, z - .05), hit, normal, doors, gear, lifts))
				return true;
		return false;
	};
	auto text = [](const AuPoint& p) { return QString("(%1 %2 %3)").arg(p.x, 0, 'f', 1).arg(p.y, 0, 'f', 1).arg(p.z, 0, 'f', 1); };

	// A spot to stand in each room: a walk's end there, off any ladder.
	AuScPathSegList walks, ladders;
	for(AuScParts::const_iterator it = parts.constBegin(); it != parts.constEnd(); ++it)
		if(it.value()->IsPath())
			(it.value()->IsLadderPath() ? ladders : walks).append(it.value()->PathSegment(0));
	QList<AuPoint> spots;
	QStringList names;
	int naturalDoorways = 0;
	for(AuScParts::const_iterator it = parts.constBegin(); it != parts.constEnd(); ++it)
	{
		const AuScPart* part = it.value();
		if(!part->IsRoomVoid())
			continue;
		if(part->AssociatedPartId())
		{
			if(part->GravityType() == G_Natural)
				++naturalDoorways;
			continue;
		}
		AuPoint mn, mx;
		part->ModelExtents(mn, mx);
		for(const AuScPathSeg& walk : walks)
		{
			bool found = false;
			for(const AuPoint& end : { walk.Loc1(), walk.Loc2() })
			{
				bool onLadder = false;
				for(const AuScPathSeg& ladder : ladders)
					onLadder = onLadder || ladder.IsAt(end);
				if(onLadder || !part->IsInsideVoid(end))
					continue;
				double z;
				if(!floorUnder(end, 8, z) || z < mn.z - .1)
					continue;
				spots << AuPoint(end.x, end.y, z + standing);
				names << part->GroupName();
				found = true;
				break;
			}
			if(found)
				break;
		}
	}

	int routes = 0, good = 0;
	QMap<QString, int> problems;
	for(int a = 0; a < spots.size(); ++a)
		for(int b = 0; b < spots.size(); ++b)
		{
			if(a == b)
				continue;
			++routes;
			AuScRoute route;
			if(!parts.Route(route, spots[a], spots[b], LORI_Belly, true, doors, gear, lifts))
			{
				++problems[QString("no way from %1 to %2").arg(names[a], names[b])];
				continue;
			}
			bool ok = true, climbing = false;
			AuPoint at = spots[a];
			for(int i = 0; i < route.size() && ok; ++i)
			{
				const AuScRouteLoc& step = route[i];
				if(climbing)
				{
					at = step;
					climbing = step.IsLadder();
					AuPoint floorLoc, up(0, 0, 1), terrain;
					if(climbing || parts.QueryGravity(step, floorLoc, up, terrain) == G_Zero)
						continue;
					// Off the ladder: there must be a floor under them, or right beside them.
					bool floored = false;
					for(const AuPoint& nearby : { AuPoint(0, 0, 0), AuPoint(.6, 0, 0), AuPoint(-.6, 0, 0), AuPoint(0, .6, 0), AuPoint(0, -.6, 0) })
					{
						double z;
						floored = floored || (floorUnder(step + nearby, 8, z) && fabs(step.z - z - standing) < 1.0);
					}
					if(!floored)
					{
						++problems[QString("lets go of the ladder over a drop at %1").arg(text(step))];
						ok = false;
					}
					continue;
				}
				// A long walk in one go can count as blocked where nobody would be
				// stopped (it runs along the seam of a void's faces): then again in
				// short steps, as the game moves people.
				bool blocked = parts.IsPathBlocked(at, step, hit, normal, doors, gear, lifts);
				if(blocked)
				{
					blocked = false;
					const int steps = qMax(1, int(ceil(at.Distance(step) / .25)));
					AuPoint was = at;
					for(int s = 1; s <= steps && !blocked; ++s)
					{
						const AuPoint now = at + (step - at) * (double(s) / steps);
						blocked = parts.IsPathBlocked(was, now, hit, normal, doors, gear, lifts);
						was = now;
					}
				}
				if(blocked)
				{
					++problems[QString("walked into something between %1 and %2").arg(text(at), text(step))];
					ok = false;
					continue;
				}
				at = step;
				if(!step.IsLadder())
					continue;
				// Comes up to the ladder on the floor beside it (over a hole they
				// reach out for it from the edge, as they can up to a metre away).
				double top = -1e30;
				const AuPoint around[5] = { AuPoint(0, 0, 0), AuPoint(3, 0, 0), AuPoint(-3, 0, 0), AuPoint(0, 3, 0), AuPoint(0, -3, 0) };
				for(const AuPoint& offset : around)
				{
					double z;
					if(!parts.IsPathBlocked(step + offset, step + offset, hit, normal, doors, gear, lifts) &&
							floorUnder(step + offset, 6, z) && z > top)
						top = z;
				}
				AuPoint standAt = step;
				standAt.z = (top > -1e29 ? top : step.z - standing) + standing;
				AuMatrix4x4 onLadder;
				if(!parts.FindLadderToGrabAt(standAt, step, onLadder, doors, gear, lifts))
				{
					++problems[QString("cannot get hold of the ladder at %1").arg(text(step))];
					ok = false;
				}
				else if(onLadder.Translation().Distance(step) >= 1.0)
				{
					++problems[QString("never reaches the end of the ladder at %1").arg(text(step))];
					ok = false;
				}
				climbing = true;
			}
			if(ok)
				++good;
		}

	int mirrored = 0;
	for(AuScParts::const_iterator it = parts.constBegin(); it != parts.constEnd(); ++it)
		if(const AuScStation* station = dynamic_cast<const AuScStation*>(it.value()))
		{
			AuQuad screen;
			if(!station->ScreenQuad(screen))
				continue;
			const AuMatrix4x4 seat = station->OperatorStation(AuPoint(0, 0, 1)).OpM();
			if(seat.UnProject(screen.vll).x > seat.UnProject(screen.vlr).x)
				++mirrored;
		}

	out() << "Rooms           : " << spots.size() << "\n";
	out() << "Crew routes     : " << good << " of " << routes << " can be followed\n";
	out() << "Natural doorways: " << naturalDoorways << "\n";
	out() << "Mirrored screens: " << mirrored << "\n";
	int shown = 0;
	for(QMap<QString, int>::const_iterator it = problems.constBegin(); it != problems.constEnd(); ++it)
		if(shown++ < 20)
			out() << "  " << it.value() << " x " << it.key() << "\n";
	delete design;
	return good == routes && !naturalDoorways && !mirrored ? 0 : 1;
}

int cmdFaces(const QStringList& given)
{
	QStringList args = given;
	const bool where = args.removeAll("--where") > 0;		// The box each look's faces take up, too.
	QString saveDir;										// --save <dir>: the palette's images as PNG.
	const int saveAt = args.indexOf("--save");
	if(saveAt >= 0 && saveAt + 1 < args.size())
	{
		saveDir = args[saveAt + 1];
		args.removeAt(saveAt + 1);
		args.removeAt(saveAt);
	}
	if(args.isEmpty())
	{
		err() << "usage: shipgen faces <design.SoH> [<part id>] [--where] [--save <dir>]\n";
		return 2;
	}
	AuDesign* design = LoadForTool(args[0]);
	if(!design)
	{
		err() << "could not load: " << args[0] << "\n";
		return 1;
	}
	AuDesignTex palette[SCTEXI_Count];
	design->TexturePalette(palette);
	out() << "Texture palette:\n";
	for(int i = 0; i < SCTEXI_Count; ++i)
		if(palette[i].TexLibId() || !palette[i].Image().isNull())
			out() << "  slot " << i << ": library texture " << palette[i].TexLibId()
				  << (palette[i].Image().isNull() ? QString() : QString(", image %1x%2 %3").arg(palette[i].Image().width())
						.arg(palette[i].Image().height()).arg(palette[i].ImageName())
						+ (palette[i].Image().depth() == 32 ? QString() : QString(" (%1-bit, %2 colours)")
						.arg(palette[i].Image().depth()).arg(palette[i].Image().depth() == 1 ? 2
						: palette[i].Image().colorCount() ? palette[i].Image().colorCount() : 256))) << "\n";
	if(!saveDir.isEmpty())
	{
		QDir().mkpath(saveDir);
		for(int i = 0; i < SCTEXI_Count; ++i)
			if(!palette[i].Image().isNull())
			{
				const QString file = QDir(saveDir).filePath(QString("slot%1.png").arg(i, 2, 10, QChar('0')));
				if(!palette[i].Image().save(file, "PNG"))
					err() << "could not write " << file << "\n";
			}
	}
	const quint16 only = args.size() > 1 ? quint16(args[1].toUInt()) : 0;
	const AuScParts& parts = design->Parts();
	for(AuScParts::const_iterator it = parts.constBegin(); it != parts.constEnd(); ++it)
	{
		const AuScPart* p = it.value();
		if(!p || (only && it.key() != only))
			continue;
		AuScFaceList faces;
		p->Faces(faces);
		if(faces.isEmpty())
			if(const AuScStatePart* sp = dynamic_cast<const AuScStatePart*>(p))
			{
				// A door read from a file has no current state: show its
				// first one (closed, usually).
				AuScStatePart* copy = dynamic_cast<AuScStatePart*>(sp->Clone());
				for(int state = 0; copy && state < 256 && faces.isEmpty(); ++state)
					if(copy->HasState(quint8(state)))
					{
						copy->SetState(quint8(state));
						copy->Faces(faces);
					}
				delete copy;
			}
		if(faces.isEmpty())
			continue;
		QMap<QString, int> looks;
		QMap<QString, QPair<AuPoint, AuPoint> > boxes;
		QMap<QString, QPair<AuPoint, AuPoint> > effectRanges;	// Effect coordinates (x, y) and intensity (z).
		for(const AuScFace* f : faces)
		{
			QString glow;
			for(int v = 0; v < f->VertexCount(); ++v)
				if(f->Vertex(v).IsGlowing())
					glow = f->Vertex(v).Glow().name();
			const QString look = QString("slot %1  theme %2  paint %3  opacity %4  self-lit %5  shine %6  reflect %7  effect %8%9")
					.arg(f->TextureIndex()).arg(int(f->ColorTheme()))
					.arg(f->IsPainted() ? f->Paint().name(QColor::HexArgb) : QString("none"))
					.arg(f->Opacity(), 0, 'f', 2).arg(f->SelfIllumination(), 0, 'f', 2)
					.arg(f->Shine(), 0, 'f', 0).arg(f->Reflectivity(), 0, 'f', 2)
					.arg(SurfaceEffectName(f->Effect()))
					.arg(glow.isEmpty() ? QString() : QString("  glow %1").arg(glow));
			looks[look]++;
			if(where)
			{
				auto box = boxes.find(look);
				if(box == boxes.end())
					box = boxes.insert(look, qMakePair(AuPoint(1e30, 1e30, 1e30), AuPoint(-1e30, -1e30, -1e30)));
				for(int v = 0; v < f->VertexCount(); ++v)
				{
					const AuPoint q(f->Vertex(v));
					box.value().first = box.value().first.Min(q);
					box.value().second = box.value().second.Max(q);
				}
				if(f->Effect() != EFF_None)
				{
					auto er = effectRanges.find(look);
					if(er == effectRanges.end())
						er = effectRanges.insert(look, qMakePair(AuPoint(1e30, 1e30, 1e30), AuPoint(-1e30, -1e30, -1e30)));
					for(int v = 0; v < f->VertexCount(); ++v)
					{
						const AuPoint q(f->Vertex(v).EffectTx(), f->Vertex(v).EffectTy(), f->Vertex(v).EffectIntensity());
						er.value().first = er.value().first.Min(q);
						er.value().second = er.value().second.Max(q);
					}
				}
			}
		}
		out() << "part " << it.key() << " " << p->TypeName()
			  << (p->GroupName().isEmpty() ? QString() : QString(" [%1]").arg(p->GroupName()))
			  << ": " << faces.size() << " faces\n";
		QList<QPair<int, QString> > sorted;
		for(QMap<QString, int>::const_iterator li = looks.constBegin(); li != looks.constEnd(); ++li)
			sorted << qMakePair(-li.value(), li.key());
		std::sort(sorted.begin(), sorted.end());
		for(int i = 0; i < sorted.size() && i < 12; ++i)
		{
			out() << QString("  %1 x  ").arg(-sorted[i].first, 6) << sorted[i].second;
			if(where)
			{
				const QPair<AuPoint, AuPoint> b = boxes.value(sorted[i].second);
				out() << QString("  within x %1..%2 y %3..%4 z %5..%6").arg(b.first.x, 0, 'f', 2).arg(b.second.x, 0, 'f', 2)
						.arg(b.first.y, 0, 'f', 2).arg(b.second.y, 0, 'f', 2).arg(b.first.z, 0, 'f', 2).arg(b.second.z, 0, 'f', 2);
				if(effectRanges.contains(sorted[i].second))
				{
					const QPair<AuPoint, AuPoint> e = effectRanges.value(sorted[i].second);
					out() << QString("  effect at s %1..%2 t %3..%4 intensity %5..%6").arg(e.first.x, 0, 'f', 2)
							.arg(e.second.x, 0, 'f', 2).arg(e.first.y, 0, 'f', 2).arg(e.second.y, 0, 'f', 2)
							.arg(e.first.z, 0, 'f', 2).arg(e.second.z, 0, 'f', 2);
				}
			}
			out() << "\n";
		}
		if(sorted.size() > 12)
			out() << "  ... and " << sorted.size() - 12 << " more looks\n";
	}
	delete design;
	return 0;
}

// The Aether kit: a set of blueprints in the high-tech and magic style.
int cmdKit(const QStringList& args)
{
	if(args.isEmpty() || args[0] == "list")
	{
		out() << "The Aether kit (shipgen kit <key|all> [--out <dir>]):\n";
		for(const KitItem& item : KitItems())
			out() << QString("  %1  %2 (%3)\n      %4\n").arg(item.key, -22).arg(item.label).arg(item.kind).arg(item.description);
		return 0;
	}
	QString outDir = ".";
	const int o = args.indexOf("--out");
	if(o >= 0 && o + 1 < args.size())
		outDir = args[o + 1];
	QDir().mkpath(outDir);
	QStringList keys;
	if(args[0] == "all")
		for(const KitItem& item : KitItems())
			keys << item.key;
	else
		keys << args[0];
	int failed = 0;
	for(const QString& key : keys)
	{
		QStringList log;
		const bool ok = BuildKitItem(key, outDir, log);
		out() << "== " << key << "\n";
		for(const QString& line : log)
			out() << "  " << line << "\n";
		if(!ok)
			++failed;
	}
	return failed ? 3 : 0;
}

int cmdResave(const QStringList& args)
{
	if(args.size() != 2)
	{
		err() << "usage: shipgen resave <in.SoH> <out.SoH>\n";
		return 2;
	}
	DesignLoadReport report;
	AuDesign* design = LoadDesign(args[0], &report);
	if(!design)
	{
		err() << "could not load: " << args[0] << "\n";
		return 1;
	}
	for(const QString& note : report.notes)
		out() << "Note: " << note << "\n";
	if(report.truncated)
	{
		err() << "refusing to write an incomplete design\n";
		return 1;
	}
	if(!SaveDesign(*design, args[1], report.opaque))
	{
		err() << "could not write: " << args[1] << "\n";
		return 1;
	}
	out() << "wrote " << args[1] << " (" << design->Parts().size() << " parts, " << report.opaque.size() << " kept unread)\n";
	return 0;
}

// shipgen decal <in.SoH> <out.SoH> <image> [options]
int cmdDecal(const QStringList& args)
{
	const char* usageText =
		"usage: shipgen decal <in.SoH> <out.SoH> <image|marking> [--from <side|x,y,z>] [--at <x,y,z>] [--width <ft>]\n"
		"                     [--rotate <deg>] [--mirror] [--flat | --wrap] [--sides one|both|both-mirrored]\n"
		"                     [--self-lit <0..1>] [--opacity <0..1>] [--max-faces <n>] [--force]\n"
		"  a marking (empire-flag, empire-name, ship-name, captain-name) is drawn by the game with the owner's own\n"
		"  flag or name: one flat panel square to the hull where it lands.\n";
	if(args.size() < 3)
	{
		err() << usageText;
		return 2;
	}
	DecalOptions opts;
	opts.image = args[2];
	if(DecalMarkingFromName(args[2]) && !QFileInfo(args[2]).exists())
	{
		opts.marking = DecalMarkingFromName(args[2]);
		opts.image.clear();
		opts.width = opts.marking == 1 ? 10 : 30;
	}
	int maxFaces = 0;
	bool force = false;
	for(int i = 3; i < args.size(); ++i)
	{
		const QString a = args.at(i);
		const bool hasNext = i + 1 < args.size();
		if(a == "--from" && hasNext)
		{
			if(!DecalFromDirection(args.at(++i), opts.fromX, opts.fromY, opts.fromZ))
			{
				err() << "unknown direction: " << args.at(i) << "\n";
				return 2;
			}
		}
		else if(a == "--at" && hasNext)
		{
			const QStringList p = args.at(++i).split(',');
			if(p.size() != 3)
			{
				err() << "--at takes x,y,z in feet\n";
				return 2;
			}
			opts.haveAim = true;
			opts.aimX = p.at(0).toDouble();
			opts.aimY = p.at(1).toDouble();
			opts.aimZ = p.at(2).toDouble();
		}
		else if(a == "--width" && hasNext)		opts.width = args.at(++i).toDouble();
		else if(a == "--rotate" && hasNext)		opts.rotate = args.at(++i).toDouble();
		else if(a == "--mirror")				opts.mirror = true;
		else if(a == "--flat")					opts.projection = DecalProjection::Flat;
		else if(a == "--wrap")					opts.projection = DecalProjection::Wrap;
		else if(a == "--sides" && hasNext)
		{
			if(!DecalSidesFromName(args.at(++i), opts.sides))
			{
				err() << "--sides takes one, both or both-mirrored\n";
				return 2;
			}
		}
		else if(a == "--self-lit" && hasNext)	opts.selfLit = args.at(++i).toDouble();
		else if(a == "--opacity" && hasNext)	opts.opacity = args.at(++i).toDouble();
		else if(a == "--max-faces" && hasNext)	maxFaces = args.at(++i).toInt();
		else if(a == "--force")					force = true;
		else
		{
			err() << "unknown option: " << a << "\n" << usageText;
			return 2;
		}
	}

	DesignLoadReport report;
	AuDesign* design = LoadDesign(args[0], &report);
	if(!design)
	{
		err() << "could not load: " << args[0] << "\n";
		return 1;
	}
	if(report.truncated)
	{
		err() << "refusing to write an incomplete design\n";
		delete design;
		return 1;
	}
	const int facesBefore = DesignFaceCount(*design);
	DecalResult result;
	QString error;
	if(!AddDecal(*design, opts, result, error))
	{
		err() << "decal: " << error << "\n";
		delete design;
		return 1;
	}
	for(const QString& note : result.notes)
		out() << note << "\n";
	const int facesAfter = DesignFaceCount(*design);
	const double size = DesignSizePercent(*design);
	out() << QString("the design now has %1 faces (was %2) and is at %3% of the game's size limit.\n")
			.arg(facesAfter).arg(facesBefore).arg(size, 0, 'f', 1);
	const bool overFaces = maxFaces > 0 && facesAfter > maxFaces;
	if((overFaces || size > 100) && !force)
	{
		if(overFaces)
			err() << "that is over the face budget of " << maxFaces << ".";
		else
			err() << "that is over the game's size limit.";
		err() << " Nothing was written; add --force to write it anyway.\n";
		delete design;
		return 3;
	}
	if(!SaveDesign(*design, args[1], report.opaque))
	{
		err() << "could not write: " << args[1] << "\n";
		delete design;
		return 1;
	}
	out() << "wrote " << args[1] << "\n";
	delete design;
	return 0;
}

int cmdPlanExample(const QStringList& args)
{
	if(args.size() != 1)
	{
		err() << "usage: shipgen plan-example <plan.json>\n";
		return 2;
	}
	QString error;
	if(!TriPlan::Example().Save(args.first(), error))
	{
		err() << error << "\n";
		return 1;
	}
	out() << "wrote " << args.first() << "\n";
	return 0;
}

int cmdPlanFlip(const QStringList& args)
{
	QStringList files;
	bool foreAft = false, portStarboard = false, upsideDown = false;
	int deck = -1, quarter = 0;
	for(int i = 0; i < args.size(); ++i)
	{
		const QString& a = args.at(i);
		if(a == "--clockwise")
			quarter = 1;
		else if(a == "--anticlockwise")
			quarter = -1;
		else if(a == "--turn")
			foreAft = portStarboard = true;
		else if(a == "--fore-aft")
			foreAft = true;
		else if(a == "--mirror")
			portStarboard = !portStarboard;
		else if(a == "--upside-down")
			upsideDown = true;
		else if(a == "--deck" && i + 1 < args.size())
			deck = args.at(++i).toInt() - 1;
		else
			files << a;
	}
	if(files.size() != 2 || (!foreAft && !portStarboard && !upsideDown && !quarter))
	{
		err() << "usage: shipgen plan-flip <plan.json> <out.json> [--turn] [--mirror] [--fore-aft] [--upside-down] "
				 "[--clockwise | --anticlockwise] [--deck <n>]\n";
		return 2;
	}
	TriPlan plan;
	QString error;
	if(!plan.Load(files.at(0), error))
	{
		err() << error << "\n";
		return 1;
	}
	if(deck >= plan.Decks())
	{
		err() << "the plan has " << plan.Decks() << " decks\n";
		return 2;
	}
	int lost = plan.Flip(foreAft, portStarboard, upsideDown, deck);
	bool grew = false;
	if(quarter)
		lost += plan.Rotate(quarter > 0, deck, &grew);
	if(!plan.Save(files.at(1), error))
	{
		err() << error << "\n";
		return 1;
	}
	out() << "wrote " << files.at(1);
	if(grew)
		out() << " (the grid grew to " << plan.Width() << " by " << plan.Depth() << " for the turned deck)";
	if(lost > 0)
		out() << " (" << lost << " ladder(s), stairs or parking spot(s) no longer fitted)";
	out() << "\n";
	return 0;
}

int cmdPlanFromBlueprint(const QStringList& args)
{
	// shipgen plan-from-blueprint <design.SoH> <plan.json> [--cell <ft>] [--deck <ft>]
	QString designFile, planFile;
	PlanFromModelOptions options;
	for(int i = 0; i < args.size(); ++i)
	{
		const QString& a = args.at(i);
		if((a == "--cell" || a == "--deck") && i + 1 < args.size())
			(a == "--cell" ? options.cellFeet : options.deckFeet) = args.at(++i).toDouble();
		else if(designFile.isEmpty())
			designFile = a;
		else if(planFile.isEmpty())
			planFile = a;
		else
		{
			err() << "unknown option: " << a << "\n";
			return 2;
		}
	}
	if(designFile.isEmpty() || planFile.isEmpty())
	{
		err() << "usage: shipgen plan-from-blueprint <design.SoH> <plan.json> [--cell <ft>] [--deck <ft>]\n";
		return 2;
	}
	TriPlan plan;
	QStringList notes;
	QString error;
	if(!PlanFromBlueprint(designFile, options, plan, notes, error))
	{
		err() << error << "\n";
		return 1;
	}
	for(const QString& n : notes)
		out() << n << "\n";
	if(!plan.Save(planFile, error))
	{
		err() << error << "\n";
		return 1;
	}
	out() << "wrote " << planFile << "\n";
	return 0;
}

int cmdPlanFromModel(const QStringList& args)
{
	QString modelFile, planFile;
	PlanFromModelOptions options;
	double faces = options.maxFaces, decks = 0, slices = 0, minPiece = options.minPiece;
	bool fighter = false, cellGiven = false, deckGiven = false;
	for(int i = 0; i < args.size(); ++i)
	{
		const QString& a = args.at(i);
		auto number = [&](double& v) {
			bool ok = false;
			if(i + 1 < args.size())
				v = args.at(++i).toDouble(&ok);
			return ok;
		};
		if(a == "--length" ? !number(options.lengthFeet) :
				a == "--threshold" ? !number(options.threshold) :
				a == "--cell" ? !number(options.cellFeet) :
				a == "--deck" ? !number(options.deckFeet) :
				a == "--faces" ? !number(faces) :
				a == "--decks" ? !number(decks) :
				a == "--slices" ? !number(slices) :
				a == "--seal" ? !number(options.sealFeet) :
				a == "--min-piece" ? !number(minPiece) :
				a == "--fit-tolerance" ? !number(options.fitTolerance) : false)
		{
			err() << a << " needs a number\n";
			return 2;
		}
		else if(a == "--length" || a == "--threshold" || a == "--cell" || a == "--deck" || a == "--seal" ||
				a == "--fit-tolerance")
		{
			cellGiven = cellGiven || a == "--cell";
			deckGiven = deckGiven || a == "--deck";
			continue;
		}
		else if(a == "--fighter")
			fighter = true;
		else if(a == "--decks")
			options.decks = int(decks);
		else if(a == "--min-piece")
			options.minPiece = int(minPiece);
		else if(a == "--no-pinholes")
			options.fillPinholes = false;
		else if(a == "--grid-hull")
			options.modelAsHull = false;
		else if(a == "--grid-fit")
			options.gridFit = true;
		else if(a == "--slices")
			options.slicesPerDeck = int(slices);
		else if(a == "--method" && i + 1 < args.size())
		{
			const QString m = args.at(++i);
			if(m == "slices")
				options.method = ModelInside::Slices;
			else if(m == "solid")
				options.method = ModelInside::Solid;
			else
			{
				err() << "--method is slices or solid\n";
				return 2;
			}
		}
		else if(a == "--faces")
			options.maxFaces = int(faces);
		else if(a == "--flip")
			options.flip = true;
		else if(a == "--y-up")
			options.yUp = true;
		else if(a == "--slices-only")
			;	// Handled once the plan is made.
		else if(modelFile.isEmpty())
			modelFile = a;
		else if(planFile.isEmpty())
			planFile = a;
		else
		{
			err() << "unexpected argument " << a << "\n";
			return 2;
		}
	}
	if(modelFile.isEmpty() || planFile.isEmpty())
	{
		err() << "usage: shipgen plan-from-model <model.stl|3ds|obj> <plan.json> [--length <ft>] [--threshold <0..1>]\n"
				 "         [--decks <n>] [--slices <per deck>] [--method slices|solid] [--seal <ft>]\n"
				 "         [--min-piece <triangles>] [--no-pinholes] [--grid-hull] [--grid-fit [--fit-tolerance <cells>]]\n"
				 "         [--cell <ft>] [--deck <ft>] [--faces <n>] [--flip] [--y-up] [--fighter] [--slices-only]\n";
		return 2;
	}
	TriPlan plan;
	QStringList notes;
	QString error;
	// Each step and how long it took, on stderr.
	QElapsedTimer clock;
	clock.start();
	options.progress = [&clock](const QString& what, int, int) {
		err() << QString("  [%1 s] %2\n").arg(clock.elapsed() / 1000.0, 0, 'f', 1).arg(what);
		return true;
	};
	if(fighter)
	{
		if(!cellGiven)
			options.cellFeet = TriPlan::kFighterCellFeet;
		if(!deckGiven)
			options.deckFeet = TriPlan::kFighterDeckFeet;
	}
	const bool made = PlanFromModel(modelFile, options, plan, notes, error);
	if(made && fighter)
	{
		plan.MakeFighter(false);
		plan.floorFeet = .5;
		plan.skinFeet = .5;
		plan.windowSillFeet = 1.0;
		plan.windowTopFeet = 3.5;
		notes << "Fighter mode (experimental): draw the cockpit room, a hull door with a button, and a canopy "
				 "(windows or ceiling windows that follow the hull).";
	}
	if(made && args.contains("--slices-only"))
	{
		plan.model = PlanModel();
		notes << "Slices only: the model was let go; the hull is made from the drawn triangles alone.";
	}
	for(const QString& n : notes)
		out() << n << "\n";
	if(!made || !plan.Save(planFile, error))
	{
		err() << error << "\n";
		return 1;
	}
	out() << "wrote " << planFile << "\n";
	return 0;
}

// A plan made from a seed, a style and a purpose (plangen.h).
// A length given as "70m", "70 m", "230ft" or a bare number (feet), in feet.
static double LengthInFeet(QString t)
{
	t = t.trimmed().toLower();
	if(t.endsWith("ft"))
		return t.left(t.size() - 2).trimmed().toDouble();
	if(t.endsWith("m"))
		return t.left(t.size() - 1).trimmed().toDouble() / 0.3048;
	return t.toDouble();
}

// Draws a plan's sketch (sketch.h) and tells its size and colours.
static int SaveSketch(const TriPlan& plan, const QString& file, double yaw, double pitch, const QSize& size)
{
	const PlanSketch sketch = MakePlanSketch(plan);
	if(sketch.IsEmpty())
	{
		err() << "there is no hull to draw\n";
		return 1;
	}
	if(!DrawPlanSketch(sketch, size, yaw, pitch).save(file))
	{
		err() << "could not write " << file << "\n";
		return 1;
	}
	const QVector3D box = sketch.high - sketch.low;
	out() << "wrote " << file << ": " << qRound(box.x()) << " x " << qRound(box.y()) << " x " << qRound(box.z()) << " ft, "
		  << sketch.faces.size() << " faces\n";
	for(const SketchColour& c : sketch.colours)
		out() << "  " << c.colour.name() << " " << qRound(c.share * 100) << " % " << c.name << "\n";
	return 0;
}

int cmdPlanSketch(const QStringList& args)
{
	double yaw = 40, pitch = 25;
	QSize size(640, 420);
	QStringList files;
	for(int i = 0; i < args.size(); ++i)
	{
		const QString& a = args.at(i);
		if(a == "--yaw" && i + 1 < args.size())
			yaw = args.at(++i).toDouble();
		else if(a == "--pitch" && i + 1 < args.size())
			pitch = args.at(++i).toDouble();
		else if(a == "--size" && i + 1 < args.size())
		{
			const QStringList wh = args.at(++i).split('x');
			size = QSize(qBound(16, wh.value(0).toInt(), 4096), qBound(16, wh.value(1).toInt(), 4096));
		}
		else
			files << a;
	}
	if(files.size() != 2)
	{
		err() << "usage: shipgen plan-sketch <plan.json> <picture.png> [--yaw <degrees>] [--pitch <degrees>] [--size 640x420]\n";
		return 2;
	}
	TriPlan plan;
	QString error;
	if(!plan.Load(files.at(0), error))
	{
		err() << error << "\n";
		return 1;
	}
	return SaveSketch(plan, files.at(1), yaw, pitch, size);
}

int cmdGeneratePlan(const QStringList& args)
{
	PlanGenSettings settings;
	QString outFile, sketchFile, size;
	bool list = false;
	for(int i = 0; i < args.size(); ++i)
	{
		const QString& a = args.at(i);
		const bool hasNext = i + 1 < args.size();
		if(a == "--list")							list = true;
		else if(a == "--kind" && hasNext)			settings.kind = args.at(++i);
		else if(a == "--style" && hasNext)			settings.style = args.at(++i);
		else if(a == "--purpose" && hasNext)		settings.purpose = args.at(++i);
		else if(a == "--seed" && hasNext)			settings.seed = args.at(++i).toUInt();
		else if(a == "--length" && hasNext)			settings.lengthFeet = LengthInFeet(args.at(++i));
		else if(a == "--width" && hasNext)			settings.widthFeet = LengthInFeet(args.at(++i));
		else if(a == "--decks" && hasNext)			settings.decks = args.at(++i).toInt();
		else if(a == "--size" && hasNext)			size = args.at(++i);
		else if(a == "--towers" && hasNext)			settings.towers = args.at(++i).toInt();
		else if(a == "--wings" && hasNext)			settings.wings = args.at(++i).toInt();
		else if(a == "--look" && hasNext)			settings.look = args.at(++i);
		else if(a == "--console" && hasNext)		settings.console = args.at(++i);
		else if(a == "--bays" && hasNext)			settings.bays = args.at(++i);
		else if(a == "--launchers")					settings.launchers = true;
		else if(a == "--no-transporter")			settings.transporter = false;
		else if(a == "--no-sick-bay")				settings.sickBay = false;
		else if(a == "--no-weapons")				settings.weapons = settings.turrets = false;
		else if(a == "--no-turrets")				settings.turrets = false;
		else if(a == "--weapon-bays" && hasNext)	settings.weaponBays = args.at(++i).toInt();
		else if(a == "--hangar")					settings.hangar = 1;
		else if(a == "--no-hangar")					settings.hangar = 0;
		else if(a == "--bridge" && hasNext)			settings.bridge = args.at(++i) == "rows" ? QString() : args.at(i);
		else if(a == "--bridge-tall")				settings.bridgeTall = true;
		else if(a == "--ftl-drives" && hasNext)		settings.ftlDrives = args.at(++i).toInt();
		else if(a == "--ftl" && hasNext)			settings.ftlDrive = args.at(++i);
		else if(a == "--no-shields")				settings.shields = false;
		else if(a == "--screens" && hasNext)		settings.screens = args.at(++i);
		else if(a == "--no-signs")					settings.signs = false;
		else if(a == "--no-scale")					settings.scaleParts = false;
		else if(a == "--sketch" && hasNext)			sketchFile = args.at(++i);
		else if(a == "--tries" && hasNext)			settings.tries = args.at(++i).toInt();
		else if(a == "--builds" && hasNext)			settings.builds = args.at(++i).toInt();
		else if(!a.startsWith("--") && outFile.isEmpty())	outFile = a;
		else
		{
			err() << "generate-plan: what is " << a << "?\n";
			return 2;
		}
	}
	if(list)
	{
		for(const PlanGenStyle& st : PlanGenStyles())
		{
			double l = 0, w = 0;
			int d = 0;
			const bool sized = PlanGenStyleSize(st.kind, st.key, settings.seed, l, w, d);
			out() << st.kind << " " << st.key << ": " << st.label << ". " << st.description << " (for "
				  << st.purpose << (st.look.isEmpty() ? QString() : ", look " + st.look)
				  << (st.console.isEmpty() ? QString() : ", consoles " + st.console)
				  << (sized ? QString(", its own size %1 x %2 ft, %3 decks").arg(qRound(l)).arg(qRound(w)).arg(d) : QString())
				  << ")\n";
		}
		return 0;
	}
	if(!size.isEmpty() && !PlanGenSetSize(settings, size))
	{
		err() << "generate-plan: --size is planet, medium or biggest, for a ship\n";
		return 2;
	}
	if(!sketchFile.isEmpty() && outFile.isEmpty())
	{
		// Only the picture of the seed's shape and colours: no rooms are laid out.
		settings.shapeOnly = true;
		settings.tries = 1;
		settings.builds = 0;
		const PlanGenResult shape = GeneratePlan(settings);
		if(!shape.ok)
		{
			err() << shape.error << "\n";
			return 1;
		}
		return SaveSketch(shape.plan, sketchFile, 40, 25, QSize(640, 420));
	}
	if(outFile.isEmpty())
	{
		err() << "usage: shipgen generate-plan <plan.json> [--kind building|ship] [--style <key>] [--purpose <template>]\n"
				 "         [--seed <n>] [--length <ft or 70m>] [--width <ft or 30m>] [--decks <n>] [--towers <n>] [--wings <n>]\n"
				 "         [--look <style guide look>] [--console <bridge style>] [--tries <n>] [--builds <n>]\n"
				 "         [--bays none|ground|fighters|both] [--launchers] [--no-transporter] [--no-sick-bay]\n"
				 "         [--no-weapons] [--no-turrets] [--weapon-bays <n>] [--hangar|--no-hangar] [--bridge rows|round|platform|walkway|oval|throne|tiers|lookout] [--bridge-tall] [--ftl-drives 0|1|2] [--ftl <drive>]\n"
				 "         [--size planet|medium|biggest] (a ship that can be built on a planet, of 200 m, or as big as the game takes)\n"
				 "         [--no-shields] [--no-scale] [--no-signs]\n"
				 "       or: shipgen generate-plan --list\n"
				 "       or: shipgen generate-plan --sketch <picture.png> [the same settings]: a simplified picture only\n";
		return 2;
	}
	const PlanGenResult res = GeneratePlan(settings, [](int step, int steps, const QString& what) {
		err() << "[" << step << "/" << steps << "] " << what << "\n";
		return true;
	});
	if(!res.ok)
	{
		err() << res.error << "\n";
		return 1;
	}
	for(const QString& n : res.notes)
		out() << n << "\n";
	for(const QString& w : res.warnings)
		out() << "Build check: " << w << "\n";
	QString error;
	if(!res.plan.Save(outFile, error))
	{
		err() << error << "\n";
		return 1;
	}
	out() << "saved as " << outFile << "\n";
	return 0;
}

int cmdBuildPlan(const QStringList& args)
{
	QString planFile, outFile, afterFile;
	int panels = -1, faces = -1, gridHull = -1;
	bool hullVolumeOnly = false;
	PlanBuildOptions options;
	for(int i = 0; i < args.size(); ++i)
	{
		const QString& a = args.at(i);
		if(a == "--out" && i + 1 < args.size())	outFile = args.at(++i);
		else if(a == "--after" && i + 1 < args.size())	afterFile = args.at(++i);
		else if(a == "--no-hull-cache")			SetHullCache(false);
		else if(a == "--no-furnish")			options.furnish = false;
		else if(a == "--no-paths")				options.walkPaths = false;
		else if(a == "--no-ramps")				options.ramps = false;
		else if(a == "--no-hull-clearance")		options.hullClearance = false;
		else if(a == "--panels" && i + 1 < args.size())	panels = args.at(++i).toInt();
		else if(a == "--grid-hull")				gridHull = 1;
		else if(a == "--model-hull")			gridHull = 0;
		else if(a == "--faces" && i + 1 < args.size())	faces = args.at(++i).toInt();
		else if(a == "--hull-volume")			hullVolumeOnly = true;
		else if(planFile.isEmpty() && !a.startsWith("--"))	planFile = a;
		else
		{
			err() << "unknown or incomplete option: " << a << "\n";
			return 2;
		}
	}
	if(planFile.isEmpty())
	{
		err() << "usage: shipgen build-plan <plan.json> [--out <file.SoH>] [--after <earlier-plan.json>] [--no-hull-cache] [--no-furnish] [--no-paths] [--no-ramps] [--no-hull-clearance]\n"
				 "         [--panels <n>] [--faces <budget>] [--grid-hull|--model-hull] [--hull-volume]\n";
		return 2;
	}
	TriPlan plan;
	QString error;
	if(!plan.Load(planFile, error))
	{
		err() << error << "\n";
		return 1;
	}
	if(panels >= 0)
		plan.panels = panels;
	if(gridHull >= 0)
		plan.model.asHull = plan.model.IsSet() && gridHull == 0;
	if(faces > 0)
		plan.maxFaces = faces;
	if(hullVolumeOnly)
	{
		// What the designer shows as it goes: the shaped hull's volume, no build.
		QElapsedTimer clock;
		clock.start();
		const PlanHull hull = BuildPlanHull(plan);
		const double shaped = clock.nsecsElapsed() / 1e9;
		clock.restart();
		const quint32 volume = PlanHullVolume(plan, hull);
		out() << "Shaped hull volume: " << volume << " cubic meters (" << hull.tris.size() << " faces; shaped in "
			  << QString::number(shaped, 'f', 2) << " s, counted in " << QString::number(clock.nsecsElapsed() / 1e9, 'f', 3)
			  << " s)\n";
		return volume ? 0 : 1;
	}
	if(outFile.isEmpty())
		outFile = QFileInfo(planFile).dir().filePath(SanitiseName(plan.name) + ".SoH");

	// --after <plan>: that plan is built first, as the designer has built the
	// ship before the paint changed, and then this one in the same run: the
	// hull kept from the first is used again when only paint differs (the
	// check that a repaint equals a full build, test.sh).
	if(!afterFile.isEmpty())
	{
		TriPlan before;
		if(!before.Load(afterFile, error))
		{
			err() << error << "\n";
			return 1;
		}
		PlanBuildReport beforeReport;
		QElapsedTimer beforeClock;
		beforeClock.start();
		delete BuildPlanDesign(before, options, beforeReport);
		if(!qgetenv("SHIPGEN_DEBUG").isEmpty())
			fprintf(stderr, "build-plan: the earlier plan took %lld ms\n", beforeClock.elapsed());
	}
	PlanBuildReport report;
	QElapsedTimer buildClock;
	buildClock.start();
	AuDesign* design = BuildPlanDesign(plan, options, report);
	if(!qgetenv("SHIPGEN_DEBUG").isEmpty())
		fprintf(stderr, "build-plan: the plan took %lld ms\n", buildClock.elapsed());
	if(!afterFile.isEmpty())
		out() << "Hull cache   : " << (HullCacheReused() ? "kept" : "shaped again") << "\n";
	out() << "Plan         : " << plan.name << " (" << plan.Width() << " x " << plan.Depth() << " cells of "
		  << plan.cellFeet << " feet, " << plan.Decks() << " decks)\n";
	out() << "Hull         : " << report.hullFaces << " faces, about " << qRound(report.hullVolumeM3) << " cubic meters\n";
	out() << "Shaped hull  : " << report.shapedFaces << " faces before the doors and windows were cut\n";
	out() << "Rooms        : " << report.rooms << "\n";
	out() << "Doors        : " << report.doors << "\n";
	out() << "Windows      : " << report.windows << "\n";
	out() << "Ceiling wind.: " << report.skylights;
	if(report.hullSkylights)
		out() << " (" << report.hullSkylights << " following the hull)";
	out() << "\n";
	if(report.canopies)
		out() << "Canopies     : " << report.canopies << "\n";
	out() << "Ladders      : " << report.ladders << "\n";
	if(report.hatches)
		out() << "Floor doors  : " << report.hatches << "\n";
	if(report.windowLining)
		out() << "Window lining: " << report.windowLining << " faces\n";
	out() << "Zero-G joins : " << report.zeroGJoins;
	if(report.zeroGNoLadder)
		out() << " (" << report.zeroGNoLadder << " without a ladder)";
	out() << "\n";
	out() << "Open to below: " << report.openJoins << "\n";
	out() << "Pieces       : " << report.pieces << " (" << report.pieceFaces << " faces)\n";
	out() << "Parking      : " << report.parking << "\n";
	if(report.launchers)
		out() << "Launchers    : " << report.launchers << "\n";
	if(report.recoveries)
		out() << "Recovery     : " << report.recoveries << "\n";
	out() << "Ramps        : " << report.ramps << "\n";
	out() << "Stairs       : " << report.stairs << "\n";
	out() << "Contrails    : " << report.contrails << "\n";
	out() << "Markings     : " << report.markings << "\n";
	if(report.decals)
		out() << "Decals       : " << report.decals << " (" << report.decalFaces << " faces)\n";
	out() << "Door buttons : " << report.doorButtons << "\n";
	out() << "Inner windows: " << report.innerWindows << "\n";
	out() << "Hull windows : " << report.hullWindows << "\n";
	out() << "Balconies    : " << report.balconies << "\n";
	out() << "Openings     : " << report.openings << " (" << report.shields << " with a shield), shield doors " << report.shieldDoors << "\n";
	out() << "Screens      : " << report.screens << "\n";
	out() << "Lifts        : " << report.lifts << " (" << report.liftStops << " stops)\n";
	out() << "Weapon emit  : " << report.weaponEmitters << "\n";
	out() << "Stations     : " << report.stations;
	if(report.handStations)
		out() << " (" << report.handStations << " placed by hand)";
	out() << "\n";
	out() << "Berths       : " << report.berths;
	if(report.handBerths)
		out() << " (" << report.handBerths << " placed by hand)";
	out() << "\n";
	if(report.handPads)
		out() << "Hand pads    : " << report.handPads << "\n";
	if(report.handPaths)
		out() << "Hand paths   : " << report.handPaths << "\n";
	for(const QString& n : report.notes)
		out() << "Note: " << n << "\n";
	for(const QString& w : report.warnings)
		out() << "Warning: " << w << "\n";
	out() << "\nThe engine's report:\n";
	out() << "Errors (" << report.errors.size() << "):\n";
	for(const QString& e : report.errors)
		out() << "  " << e << "\n";
	out() << "Warnings (" << report.engineWarnings.size() << "):\n";
	for(const QString& w : report.engineWarnings)
		out() << "  " << w << "\n";

	const bool saved = SaveDesign(*design, outFile, QList<OpaquePart>(), report.vehicleSpots);
	if(!report.vehicleSpots.isEmpty())
		out() << "Vehicle spots: " << report.vehicleSpots.size() << " (saved as part type 93)\n";
	out() << (saved ? "\nsaved as " : "\ncould not write ") << outFile << "\n";
	delete design;
	return saved ? (report.ok ? 0 : 3) : 1;
}

// The hull volume counted the new way (rows of bits, AuScSilhouette3d::MakeGrid)
// and the old way (a point test for every cube), on random hulls and on the
// blueprints given: the cube counts and the results have to be the same.
// The game's hull volume counted on a 3D model scaled to a length, with the
// game's limit on a ship told (the estimate the importer gives).
int cmdModelHullVolume(const QStringList& args)
{
	QString file;
	double lengthFeet = 0, scale = 0;
	bool yUp = false;
	for(int i = 0; i < args.size(); ++i)
	{
		if(args[i] == "--length" && i + 1 < args.size())
			lengthFeet = LengthInFeet(args[++i]);
		else if(args[i] == "--scale" && i + 1 < args.size())
			scale = args[++i].toDouble();
		else if(args[i] == "--y-up")
			yUp = true;
		else
			file = args[i];
	}
	if(file.isEmpty() || (lengthFeet <= 0 && scale <= 0))
	{
		err() << "usage: shipgen model-hull-volume <model> (--length <ft|70m> | --scale <feet per model unit>) [--y-up]\n";
		return 2;
	}
	AuScTriList tris;
	QString error;
	if(!LoadModelForVolume(file, tris, error))
	{
		err() << error << "\n";
		return 1;
	}
	AuPoint mn, mx;
	MeshExtents(tris, mn, mx);
	const double along = yUp ? qMax(mx.x - mn.x, mx.z - mn.z) : qMax(mx.x - mn.x, mx.y - mn.y);
	if(scale <= 0)
		scale = lengthFeet / along;
	QElapsedTimer clock;
	clock.start();
	const quint32 volume = ModelHullVolume(tris, scale);
	out() << HullLimitText(volume, along * scale) << "\n"
		  << "Counted in " << QString::number(clock.nsecsElapsed() / 1e9, 'f', 2) << " s (" << tris.size() << " faces)\n";
	return volume ? 0 : 1;
}

int cmdHullVolumeCheck(const QStringList& args)
{
	int shapes = 200;
	quint32 seed = 1;
	QStringList files;
	for(int i = 0; i < args.size(); ++i)
	{
		if(args[i] == "--shapes" && i + 1 < args.size())
			shapes = args[++i].toInt();
		else if(args[i] == "--seed" && i + 1 < args.size())
			seed = args[++i].toUInt();
		else
			files << args[i];
	}
	int failed = 0;
	auto compare = [&failed](const AuScParts& parts, const QString& what) {
		quint64 fresh[3] = { 0, 0, 0 }, old[3] = { 0, 0, 0 };
		QElapsedTimer t;
		t.start();
		const quint32 a = parts.HullVolumeCounted(false, fresh);
		const double ta = t.nsecsElapsed() / 1e9;
		t.restart();
		const quint32 b = parts.HullVolumeCounted(true, old);
		const double tb = t.nsecsElapsed() / 1e9;
		// And with one pixel in seven taken as unsure, so that the point
		// tests the rows fall back on are checked as well.
		quint64 mixed[3] = { 0, 0, 0 };
		const quint32 c = parts.HullVolumeCounted(false, mixed, 7);
		const bool same = a == b && c == b && fresh[0] == old[0] && fresh[1] == old[1] && fresh[2] == old[2]
				&& mixed[0] == old[0];
		if(!same)
			++failed;
		return QString("%1 %2: %3 m3 (cubes %4, silhouettes %5, box %6), old way %7 m3 (cubes %8); %9 s against %10 s")
				.arg(same ? "same" : "DIFFERENT").arg(what).arg(a).arg(fresh[0]).arg(fresh[1]).arg(fresh[2]).arg(b)
				.arg(old[0]).arg(ta, 0, 'f', 3).arg(tb, 0, 'f', 3);
	};
	for(const QString& file : files)
	{
		AuDesign* design = LoadForTool(file);
		if(!design)
		{
			err() << "could not load: " << file << "\n";
			return 1;
		}
		out() << compare(design->Parts(), QFileInfo(file).fileName()) << "\n";
		delete design;
	}

	// Random hulls: boxes on the half-meter grid (their faces fall on pixel
	// edges, where rounding decides), turned boxes, and lumpy ellipsoids,
	// one to three overlapping parts, a few meters to a hundred and more.
	quint64 state = seed * 6364136223846793005ULL + 1442695040888963407ULL;
	auto next = [&state]() {
		state = state * 6364136223846793005ULL + 1442695040888963407ULL;
		return double(state >> 11) / double(1ULL << 53);
	};
	const double m = FeetPerMeter();
	int sameCount = 0;
	for(int n = 0; n < shapes; ++n)
	{
		AuScParts parts;
		const int count = 1 + int(next() * 3);
		QStringList kinds;
		for(int k = 0; k < count; ++k)
		{
			const int kind = int(next() * 3);
			const double size = (next() < .15 ? 60 + next() * 90 : 2 + next() * 30) * m;
			AuPoint centre((next() - .5) * size, (next() - .5) * size, (next() - .5) * size);
			AuMatrix4x4 turn;
			QVector<AuPoint> corners;
			QVector<int> tris;
			if(kind == 0 || kind == 1)
			{
				// A box; for kind 0 on the half-meter grid and not turned.
				AuPoint half(size * (.2 + next() * .5), size * (.2 + next() * .5), size * (.2 + next() * .5));
				if(kind == 0)
				{
					auto snap = [m](double v) { return round(v / (m / 2)) * (m / 2); };
					centre = AuPoint(snap(centre.x), snap(centre.y), snap(centre.z));
					half = AuPoint(snap(half.x) + m / 2, snap(half.y) + m / 2, snap(half.z) + m / 2);
				}
				else
				{
					turn.RotateZ(next() * 2 * PI);
					turn.RotateX(next() * 2 * PI);
				}
				for(int c = 0; c < 8; ++c)
					corners << AuPoint(c & 1 ? half.x : -half.x, c & 2 ? half.y : -half.y, c & 4 ? half.z : -half.z);
				const int quads[6][4] = { {0,2,3,1}, {4,5,7,6}, {0,1,5,4}, {2,6,7,3}, {0,4,6,2}, {1,3,7,5} };
				for(const auto& q : quads)
					tris << q[0] << q[1] << q[2] << q[0] << q[2] << q[3];
			}
			else
			{
				// A lumpy ellipsoid.
				const int rings = 6 + int(next() * 10), segments = 6 + int(next() * 14);
				const AuPoint radius(size * (.2 + next() * .5), size * (.2 + next() * .5), size * (.2 + next() * .5));
				turn.RotateY(next() * 2 * PI);
				corners << AuPoint(0, 0, radius.z) << AuPoint(0, 0, -radius.z);
				for(int r = 1; r < rings; ++r)
					for(int sg = 0; sg < segments; ++sg)
					{
						const double a = PI * r / rings, b = 2 * PI * sg / segments, lump = .8 + next() * .4;
						corners << AuPoint(radius.x * sin(a) * cos(b) * lump, radius.y * sin(a) * sin(b) * lump,
								radius.z * cos(a));
					}
				auto at = [segments](int r, int sg) { return 2 + (r - 1) * segments + (sg % segments); };
				for(int sg = 0; sg < segments; ++sg)
				{
					tris << 0 << at(1, sg) << at(1, sg + 1);
					tris << 1 << at(rings - 1, sg + 1) << at(rings - 1, sg);
					for(int r = 1; r < rings - 1; ++r)
						tris << at(r, sg) << at(r + 1, sg) << at(r + 1, sg + 1) << at(r, sg) << at(r + 1, sg + 1) << at(r, sg + 1);
				}
			}
			AuScFaceList faceList;
			for(int i = 0; i + 2 < tris.size(); i += 3)
			{
				const AuPoint a = turn.Project(corners[tris[i]]) + centre, b = turn.Project(corners[tris[i + 1]]) + centre,
						c = turn.Project(corners[tris[i + 2]]) + centre;
				AuPoint normal = (b - a).Cross(c - a);
				if(normal.Length() < 1e-9)
					continue;
				normal = normal / normal.Length();
				faceList.AddFace(AuScFaceTri(AuScPoint(a, 0.f, 0.f, normal), AuScPoint(b, 0.f, 0.f, normal),
						AuScPoint(c, 0.f, 0.f, normal)));
			}
			OrientAsHull(faceList);
			AuScHull hull;
			hull.AddFaces(faceList);
			if(hull.IsValid())
				parts.AddPart(hull);
			kinds << (kind == 0 ? "grid box" : kind == 1 ? "turned box" : "ellipsoid");
		}
		const QString line = compare(parts, QString("shape %1 (%2)").arg(n).arg(kinds.join(", ")));
		if(line.startsWith("same"))
			++sameCount;
		else
			out() << line << "\n";
	}
	if(shapes > 0)
		out() << sameCount << " of " << shapes << " random hulls counted the same both ways\n";
	return failed ? 1 : 0;
}

int cmdInspect(const QStringList& args)
{
	if(args.isEmpty())
	{
		err() << "usage: shipgen inspect <design.SoH>\n";
		return 2;
	}
	AuDesign* design = LoadForTool(args.first());
	if(!design)
	{
		err() << "could not load: " << args.first() << "\n";
		return 1;
	}

	out() << "Design name  : " << design->Name() << "\n";
	out() << "Architect    : " << design->ArchitectName() << "\n";

	AuScDesign* sc = dynamic_cast<AuScDesign*>(design);
	AuBdDesign* bd = dynamic_cast<AuBdDesign*>(design);
	if(!sc && !bd)
	{
		err() << "not a spacecraft or building design\n";
		delete design;
		return 1;
	}

	const AuScParts& parts = design->Parts();
	QMap<QString, int> byType;
	QMap<QString, quint64> memByType;
	QStringList roomVoids;
	QStringList stations;
	for(AuScParts::const_iterator it = parts.constBegin(); it != parts.constEnd(); ++it)
	{
		const AuScPart* p = it.value();
		if(!p)
			continue;
		byType[p->TypeName()]++;
		memByType[p->TypeName()] += p->MemoryUsage();
		if(p->IsRoomVoid())
			roomVoids << QString("%1 (part %2%3)").arg(p->GroupName()).arg(it.key())
					.arg(p->AssociatedPartId() ? QString(", doorway of door %1").arg(p->AssociatedPartId()) : QString());
		if(p->IsCommandStation() || p->IsControlStation())
			stations << QString("part %1  %2  %3").arg(it.key()).arg(p->TypeName()).arg(p->GroupName());
	}

	if(sc)
		out() << "Structure    : " << int(sc->Structure()) << (sc->Structure() == SC_Station ? " (space station)\n" : " (spacecraft)\n");
	else
	{
		out() << "Structure    : " << int(bd->Structure()) << " (building)\n";
		out() << "Industry     : " << int(bd->IndustryId()) << "\n";
	}
	out() << "Parts        : " << parts.size() << "\n";
	{
		QElapsedTimer counting;
		counting.start();
		const quint32 volume = parts.HullVolume();
		out() << "Hull volume  : " << volume << " cubic meters\n";
		if(!qgetenv("SHIPGEN_DEBUG").isEmpty())
			fprintf(stderr, "hull volume counted in %.3f s\n", counting.nsecsElapsed() / 1e9);
	}
	out() << "Crew berths  : " << parts.CrewBerths() << "\n\n";
	out() << "Parts by type (count, memory the game counts against its blueprint size limit):\n";
	for(QMap<QString, int>::const_iterator it = byType.constBegin(); it != byType.constEnd(); ++it)
		out() << "  " << it.key() << ": " << it.value() << "  " << memByType.value(it.key()) << " bytes\n";
	{
		QList<QPair<quint64, QString>> heavy;
		for(AuScParts::const_iterator it = parts.constBegin(); it != parts.constEnd(); ++it)
			if(it.value())
				heavy << qMakePair(it.value()->MemoryUsage(), [&]() { AuPoint mn, mx; QString b; if(PartBounds(it.value(), mn, mx)) b = QString(" x %1..%2 y %3..%4 z %5..%6").arg(int(mn.x)).arg(int(mx.x)).arg(int(mn.y)).arg(int(mx.y)).arg(int(mn.z)).arg(int(mx.z)); AuScFaceList fl; it.value()->Faces(fl); AuScTriList tl; fl.Triangles(tl); return QString("part %1 %2 [%3]%4 faces %5 tris %6").arg(it.key()).arg(it.value()->TypeName()).arg(it.value()->GroupName()).arg(b).arg(fl.size()).arg(tl.size()); }());
		std::sort(heavy.begin(), heavy.end(), [](const QPair<quint64, QString>& x, const QPair<quint64, QString>& y) { return x.first > y.first; });
		out() << "Heaviest parts:\n";
		for(int i = 0; i < qMin(12, heavy.size()); ++i)
			out() << "  " << heavy.at(i).second << ": " << heavy.at(i).first << " bytes\n";
	}
	out() << "Blueprint memory: " << design->MemoryUsage() << " bytes (the game's limit is 120000000 for ships, 60000000 for buildings)\n";

	out() << "\nHull parts:\n";
	int hullPartsSeen = 0;
	for(AuScParts::const_iterator it = parts.constBegin(); it != parts.constEnd(); ++it)
	{
		const AuScPart* p = it.value();
		if(!p || p->Type() != AuScPart::Part_Hull)
			continue;
		++hullPartsSeen;
		AuScFaceList faces;
		p->Faces(faces);
		AuPoint hmn, hmx;
		QString bounds;
		if(PartBounds(p, hmn, hmx))
			bounds = QString("  x %1..%2  y %3..%4  z %5..%6")
					.arg(qRound(hmn.x)).arg(qRound(hmx.x))
					.arg(qRound(hmn.y)).arg(qRound(hmx.y))
					.arg(qRound(hmn.z)).arg(qRound(hmx.z));
		out() << QString("  part %1  %2  hull mesh: %3  mesh: %4  omitted: %5  faces: %6%7\n")
				.arg(it.key()).arg(p->TypeName())
				.arg(p->IsHullMesh() ? "yes" : "no")
				.arg(p->IsMesh() ? "yes" : "no")
				.arg(p->IsOmitted() ? "yes" : "no")
				.arg(faces.size()).arg(bounds);
	}
	if(!hullPartsSeen)
		out() << "  (none)\n";

	// The exact audit. A hull part that is not closed has no inside, so the
	// rooms in it cannot be certified; the silhouette below is only a rough
	// fallback for that case.
	QList<HullSolidity> hullSolids;
	QList<RoomContainment> roomAudit;
	QStringList auditNotes;
	AuditDesign(parts, hullSolids, roomAudit, auditNotes);
	QHash<quint16, RoomContainment> auditById;
	for(const RoomContainment& r : roomAudit)
		auditById.insert(r.partId, r);

	out() << "\nHull solidity (a closed hull is what makes an inside):\n";
	for(const HullSolidity& h : hullSolids)
	{
		out() << QString("  part %1  %2 triangles  ").arg(h.id).arg(h.mesh.triangles);
		if(h.mesh.Closed())
			out() << "closed solid\n";
		else
			out() << QString("NOT CLOSED (%1 open, %2 thick, %3 folded edge(s))\n")
					.arg(h.mesh.openEdges).arg(h.mesh.thickEdges).arg(h.mesh.foldedEdges);
	}
	if(hullSolids.isEmpty())
		out() << "  (no hull mesh)\n";

	// The texture palette and whether the hull faces actually have texture
	// coordinates. A palette entry on its own does nothing; the faces have to
	// be given a slot and coordinates as well.
	{
		AuDesignTex palette[SCTEXI_Count];
		design->TexturePalette(palette);
		out() << "\nTextures:\n";
		int textureCount = 0;
		for(int i = 0; i < SCTEXI_Count; ++i)
		{
			const QImage& image = palette[i].Image();
			if(image.isNull() && palette[i].ImageName().isEmpty())
				continue;
			++textureCount;
			out() << QString("  slot %1  %2  %3x%4\n").arg(i)
					.arg(palette[i].ImageName().isEmpty() ? QString("(colour)") : palette[i].ImageName())
					.arg(image.width()).arg(image.height());
		}
		if(!textureCount)
			out() << "  (none)\n";

		out() << "\nHull texture coverage:\n";
		int covered = 0;
		for(AuScParts::const_iterator it = parts.constBegin(); it != parts.constEnd(); ++it)
		{
			const AuScPart* p = it.value();
			if(!p || !p->IsHullMesh() || p->IsOmitted())
				continue;
			AuScFaceList faces;
			p->Faces(faces);
			QSet<int> slotIds;
			int vertices = 0;
			int withUv = 0;
			for(int fi = 0; fi < faces.size(); ++fi)
			{
				const AuScFace* face = faces.at(fi);
				if(!face)
					continue;
				slotIds.insert(int(face->TextureIndex()));
				for(int vi = 0; vi < face->VertexCount(); ++vi)
				{
					const AuScPoint v = face->Vertex(vi);
					++vertices;
					if(v.m_Tx != 0.f || v.m_Ty != 0.f)
						++withUv;
				}
			}
			QStringList slotNames;
			QList<int> sorted;
			for(int slot : slotIds)
				sorted << slot;
			std::sort(sorted.begin(), sorted.end());
			for(int slot : sorted)
				slotNames << QString("%1").arg(slot);
			out() << QString("  part %1  slots: %2  UVs on %3 of %4 vertices\n")
					.arg(it.key())
					.arg(slotNames.isEmpty() ? QString("(none)") : slotNames.join(", "))
					.arg(withUv).arg(vertices);
			if(withUv > 0)
				++covered;
		}
		if(!covered)
			out() << "  (no hull part has texture coordinates)\n";
	}

	out() << "\nRoom voids (these define the rooms):\n";
	for(const QString& rv : roomVoids)
		out() << "  " << rv << "\n";
	if(roomVoids.isEmpty())
		out() << "  (none)\n";

	// Does each room really sit inside the hull? The engine's obstruction
	// model takes in the faces of anything that touches it, so it can call a
	// room inside even when the room pokes out. The exact audit uses the hull
	// triangles and a closed-solid test, which is the answer to trust. When
	// no hull part is closed there is no inside to test, so the old
	// silhouette test is shown and labelled as unverified.
	AuScSilhouette3d hullOnly;
	QList<AuScSilhouette3d> hullParts;
	const bool haveSilhouette = HullOnlySilhouette(parts, hullOnly, &hullParts);
	out() << "\nRoom fit (exact, against the hull triangles):\n";
	int roomCount = 0;
	int outsideCount = 0;
	int uncheckedCount = 0;
	for(AuScParts::const_iterator it = parts.constBegin(); it != parts.constEnd(); ++it)
	{
		const AuScPart* p = it.value();
		if(!p || !(p->IsRoomVoid() || p->IsRoomMesh()))
			continue;
		if(p->IsOmitted())
			continue;
		if(p->AssociatedPartId())
			continue;		// A doorway, which reaches through the wall (or the hull) on purpose.
		++roomCount;
		AuPoint mn, mx;
		PartBounds(p, mn, mx);
		const QString bounds = QString("x %1..%2  y %3..%4  z %5..%6")
				.arg(qRound(mn.x)).arg(qRound(mx.x))
				.arg(qRound(mn.y)).arg(qRound(mx.y))
				.arg(qRound(mn.z)).arg(qRound(mx.z));

		const RoomContainment audit = auditById.value(it.key());
		QString verdict;
		if(audit.checked)
		{
			if(audit.inside)
				verdict = QString("inside hull part %1").arg(audit.hullId);
			else
			{
				verdict = "OUTSIDE";
				++outsideCount;
			}
		}
		else
		{
			// Fallback only. It is a projection test, so it cannot see a
			// concavity; say so rather than calling it inside.
			++uncheckedCount;
			if(!haveSilhouette)
				verdict = "CANNOT BE CHECKED: no closed hull and no silhouette";
			else
			{
				QSet<quint32> ids;
				p->VertexIds(ids);
				int outside = 0;
				for(QSet<quint32>::const_iterator vi = ids.constBegin(); vi != ids.constEnd(); ++vi)
					if(!PointInsideAnyHull(hullParts, hullOnly, p->VertexLoc(*vi)))
						++outside;
				verdict = QString("UNVERIFIED (silhouette says %1): %2")
						.arg(outside ? QString("outside") : QString("inside"))
						.arg(audit.note);
			}
		}
		out() << QString("  part %1  %2  %3  %4\n")
				.arg(it.key()).arg(p->TypeName()).arg(verdict).arg(bounds);
	}
	if(!roomCount)
		out() << "  (no room parts)\n";
	out() << QString("\nRooms outside the hull: %1\n").arg(outsideCount);
	if(uncheckedCount)
		out() << QString("Rooms that could not be checked exactly: %1\n").arg(uncheckedCount);
	for(const QString& note : auditNotes)
		out() << "Note: " << note << "\n";

	// Rooms must not share space. Two rooms that only touch at a wall are
	// fine; anything more means the furniture and the air of one room are
	// inside the other.
	if(roomCount)
	{
		bool haveVoids = false;
		for(AuScParts::const_iterator it = parts.constBegin(); it != parts.constEnd(); ++it)
		{
			const AuScPart* p = it.value();
			if(p && p->IsRoomVoid() && !p->IsOmitted())
				haveVoids = true;
		}
		QList<QPair<quint16, QPair<AuPoint, AuPoint> > > boxes;
		for(AuScParts::const_iterator it = parts.constBegin(); it != parts.constEnd(); ++it)
		{
			const AuScPart* p = it.value();
			if(!p || p->IsOmitted())
				continue;
			if(haveVoids ? !p->IsRoomVoid() : !p->IsRoomMesh())
				continue;
			if(p->AssociatedPartId())
				continue;		// Doorways overlap the rooms they join.
			if(p->GroupName().startsWith(LadderGroupPrefix()))
				continue;		// So do ladder shafts.
			AuPoint mn, mx;
			if(!PartBounds(p, mn, mx))
				continue;
			boxes << qMakePair(it.key(), qMakePair(mn, mx));
		}
		QStringList overlaps;
		const double e = .05;
		for(int i = 0; i < boxes.size(); ++i)
			for(int j = i + 1; j < boxes.size(); ++j)
			{
				const AuPoint& amn = boxes.at(i).second.first;
				const AuPoint& amx = boxes.at(i).second.second;
				const AuPoint& bmn = boxes.at(j).second.first;
				const AuPoint& bmx = boxes.at(j).second.second;
				if(amn.x < bmx.x - e && amx.x > bmn.x + e
						&& amn.y < bmx.y - e && amx.y > bmn.y + e
						&& amn.z < bmx.z - e && amx.z > bmn.z + e)
					overlaps << QString("%1 and %2").arg(boxes.at(i).first).arg(boxes.at(j).first);
			}
		if(overlaps.isEmpty())
			out() << "\nRoom overlaps: none\n";
		else
			out() << "\nRoom overlaps: " << overlaps.join(", ") << "\n";
	}

	// Doors and the room voids associated with their open state. A door that
	// has no open state or no associated room is not functional.
	out() << "\nDoors:\n";
	int doorCount = 0;
	for(AuScParts::const_iterator it = parts.constBegin(); it != parts.constEnd(); ++it)
	{
		const AuScDoor* door = dynamic_cast<const AuScDoor*>(it.value());
		if(!door || door->IsOmitted())
			continue;
		++doorCount;
		QString kind = door->IsHullDoor() ? "hull door" : (door->IsAutomaticDoor() ? "automatic" : "standard");
		if(door->IsTurboLiftDoor())
			kind += ", lift stop " + door->StopName();
		QStringList states;
		const QMap<quint8, QString> names = door->StateNames();
		for(QMap<quint8, QString>::const_iterator si = names.constBegin(); si != names.constEnd(); ++si)
			states << si.value();
		QStringList openVoids, openHullVoids;
		for(AuScParts::const_iterator vi = parts.constBegin(); vi != parts.constEnd(); ++vi)
		{
			const AuScPart* v = vi.value();
			if(!v || v->IsOmitted())
				continue;
			if(v->AssociatedPartId() != it.key())
				continue;
			if(v->AssociatedPartState() != AuScDoor::Open)
				continue;
			if(v->IsRoomVoid())
			{
				openVoids << QString("%1").arg(vi.key());
			}
			else if(v->IsHullVoid())
				openHullVoids << QString("%1").arg(vi.key());
		}
		out() << QString("  part %1  %2  states: %3\n")
				.arg(it.key()).arg(kind)
				.arg(states.isEmpty() ? QString("(none)") : states.join(", "));
		out() << QString("    open state room voids: %1\n")
				.arg(openVoids.isEmpty() ? QString("NONE") : openVoids.join(", "));
		if(door->IsHullDoor())
			out() << QString("    open state hull voids: %1\n")
					.arg(openHullVoids.isEmpty() ? QString("NONE") : openHullVoids.join(", "));
	}
	if(!doorCount)
		out() << "  (no doors)\n";

	// A constant room void (one not tied to a door) is a room. It can be
	// reached when a void that comes with an open door touches it: the
	// doorway. A void tied to a door is not a room of its own: the engine
	// skips it when it lists the rooms (AuScParts::ListRoomNames), so a room
	// whose only void is tied to a door is there only while the door is open.
	// A ladder shaft (interior.h) joins the rooms above and below it.
	QStringList roomsWithoutDoor;
	QStringList comeAndGo;
	{
		struct VoidBox { quint16 id; QString group; AuPoint mn, mx; };
		QList<VoidBox> rooms, doorways, connectors;
		QSet<QString> constantGroups;
		for(AuScParts::const_iterator it = parts.constBegin(); it != parts.constEnd(); ++it)
		{
			const AuScPart* p = it.value();
			if(!p || p->IsOmitted() || !p->IsRoomVoid())
				continue;
			VoidBox b;
			b.id = it.key();
			b.group = p->GroupName();
			if(!PartBounds(p, b.mn, b.mx))
				continue;
			if(p->AssociatedPartId())
				doorways << b;
			else if(b.group.startsWith(LadderGroupPrefix()))
				connectors << b;
			else
			{
				rooms << b;
				constantGroups.insert(b.group);
			}
		}
		for(const VoidBox& d : doorways)
			if(!constantGroups.contains(d.group))
				comeAndGo << QString("%1 (%2)").arg(d.id).arg(d.group);

		auto touches = [](const VoidBox& a, const VoidBox& b) {
			const double tol = .1;
			return a.mn.x <= b.mx.x + tol && a.mx.x >= b.mn.x - tol && a.mn.y <= b.mx.y + tol && a.mx.y >= b.mn.y - tol &&
				a.mn.z <= b.mx.z + tol && a.mx.z >= b.mn.z - tol;
		};

		// Rooms joined by ladder shafts are one space; a door into any
		// room of that space reaches all of it.
		QVector<int> parent(rooms.size());
		for(int i = 0; i < parent.size(); ++i)
			parent[i] = i;
		std::function<int(int)> root = [&parent, &root](int i) { return parent[i] == i ? i : (parent[i] = root(parent[i])); };
		for(const VoidBox& c : connectors)
		{
			int first = -1;
			for(int i = 0; i < rooms.size(); ++i)
				if(touches(c, rooms[i]))
				{
					if(first < 0)
						first = i;
					else
						parent[root(i)] = root(first);
				}
		}
		QSet<int> withDoor;
		for(const VoidBox& d : doorways)
			for(int i = 0; i < rooms.size(); ++i)
				if(touches(d, rooms[i]))
					withDoor.insert(root(i));
		for(int i = 0; i < rooms.size(); ++i)
			if(!withDoor.contains(root(i)))
				roomsWithoutDoor << QString("%1 (%2)").arg(rooms[i].id).arg(rooms[i].group);
	}
	if(!comeAndGo.isEmpty())
		out() << "\nRooms that are only there while a door is open: " << comeAndGo.size() << "  "
				<< comeAndGo.join(", ") << "\n"
				<< "  Their only room void is tied to a door's open state. Give each room a void of its own\n"
				<< "  that is not tied to anything, and tie a small doorway void to the door instead.\n";
	if(!roomsWithoutDoor.isEmpty())
		out() << "\nRooms without a door: " << roomsWithoutDoor.size()
				<< "  " << roomsWithoutDoor.join(", ") << "\n";

	out() << "\nStations:\n";
	for(const QString& s : stations)
		out() << "  " << s << "\n";
	if(stations.isEmpty())
		out() << "  (none)\n";

	out() << flush;
	delete design;
	return 0;
}

//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|
// The exact version of the room check: it uses the hull's triangles rather
// than the raster silhouettes that placement works on. This is what answers
// "is the room really inside the model", not "does the engine's silhouette
// think it is".

// The walk paths of a blueprint as networks: paths that meet end to end
// (within a tenth of a foot) are one network. Each network with how many
// paths it has, where it lies, and the rooms its points are in.
// Every triangle of one part, corner by corner, with its game normal.
// A procedural texture to an image, to look at it: one repeat, or 2 by 2
// to see that it tiles without a seam.
int cmdProcTex(const QStringList& args)
{
	if(args.size() < 2)
	{
		err() << "usage: shipgen proctex <kind|proc:recipe> <out.png> [--tiled]\n"
				 "  kinds: " << ProcTexKinds().join(", ") << "\n";
		return 2;
	}
	QString spec = args.at(0);
	if(!IsProcTexSpec(spec))
		spec = "proc:" + spec;
	ProcTex tex;
	QString error;
	if(!ParseProcTex(spec, tex, error))
	{
		err() << error << "\n";
		return 1;
	}
	QImage image = MakeProcTex(tex);
	if(args.contains("--tiled"))
	{
		QImage four(image.width() * 2, image.height() * 2, image.format());
		QPainter painter(&four);
		for(int i = 0; i < 4; ++i)
			painter.drawImage((i % 2) * image.width(), (i / 2) * image.height(), image);
		painter.end();
		image = four;
	}
	if(!image.save(args.at(1)))
	{
		err() << "could not write " << args.at(1) << "\n";
		return 1;
	}
	out() << ProcTexSpec(tex) << "\n";
	return 0;
}

// An image (or procedural texture) as one compression would store it (#26):
// what it takes against the size limit before and after, and the stored
// image written out to look at.
int cmdTexCompress(const QStringList& args)
{
	if(args.size() < 3)
	{
		err() << "usage: shipgen texcompress <image|proc:recipe> <compression> <out.png> [--side 256|512|1024|2048]\n"
				 "  compressions: " << TexCompressionKeys().join(", ") << " (palette ones take -flat: no dithering)\n";
		return 2;
	}
	QImage image;
	QString error;
	const int sideAt = args.indexOf("--side");
	const int most = TextureSideLimit(sideAt >= 0 && sideAt + 1 < args.size() ? args.at(sideAt + 1).toInt() : 0);
	if(!LoadPaintImage(args.at(0), image, error, most))
	{
		err() << error << "\n";
		return 1;
	}
	if(image.width() > most || image.height() > most)
		image = image.scaled(most, most, Qt::KeepAspectRatio, Qt::SmoothTransformation);
	const QString key = args.at(1);
	if(!IsTexCompressionKey(key))
	{
		err() << "unknown compression " << key << "\n";
		return 2;
	}
	const QImage small = CompressTexture(image, key);
	// Through the blueprint stream and back, as the game reads it.
	QByteArray ba;
	{
		QDataStream o(&ba, QIODevice::WriteOnly);
		o.setVersion(QDataStream::Qt_4_1);
		o << small;
	}
	QImage back;
	{
		QDataStream in(ba);
		in.setVersion(QDataStream::Qt_4_1);
		in >> back;
	}
	out() << "as it is: " << DescribeTexture(image) << "\n";
	out() << "stored:   " << DescribeTexture(small) << "\n";
	out() << "read back by the game: " << DescribeTexture(back) << (back.format() == small.format() ? "" : " (format changed!)")
			<< "\n";
	if(!small.save(args.at(2)))
	{
		err() << "could not write " << args.at(2) << "\n";
		return 1;
	}
	return 0;
}

int cmdTris(const QStringList& args)
{
	if(args.size() < 2)
	{
		err() << "usage: shipgen tris <design.SoH> <part id>\n";
		return 2;
	}
	AuDesign* design = LoadForTool(args.first());
	if(!design)
	{
		err() << "could not load: " << args.first() << "\n";
		return 1;
	}
	AuScPart* part = design->Parts().value(quint16(args.at(1).toUInt()));
	if(!part)
	{
		err() << "no part " << args.at(1) << "\n";
		return 1;
	}
	if(dynamic_cast<AuScDoor*>(part))
		part->SetState(args.size() > 2 ? quint8(args.at(2).toUInt()) : quint8(AuScDoor::Closed));	// A door: its closed state, or the one given.
	AuScFaceList faces;
	part->Faces(faces);
	if(args.contains("--uv"))
	{
		// Each face: its texture slot and its corners with their texture coordinates.
		for(int i = 0; i < faces.size(); ++i)
		{
			const AuScFace* f = faces.at(i);
			QString line = QString("slot %1 ").arg(f->TextureIndex());
			for(int v = 0; v < f->VertexCount(); ++v)
			{
				const AuScPoint q = f->Vertex(v);
				line += QString(" (%1 %2 %3 | %4 %5)").arg(q.x, 0, 'f', 2).arg(q.y, 0, 'f', 2).arg(q.z, 0, 'f', 2)
						.arg(q.m_Tx, 0, 'f', 3).arg(q.m_Ty, 0, 'f', 3);
			}
			out() << line << "\n";
		}
		return 0;
	}
	AuScTriList tris;
	faces.Triangles(tris);
	for(const AuScTri& t : tris)
	{
		const AuPoint n = t.Normal();
		auto pt = [](const AuPoint& p) { return QString("(%1 %2 %3)").arg(p.x, 0, 'f', 2).arg(p.y, 0, 'f', 2).arg(p.z, 0, 'f', 2); };
		out() << pt(t.V0()) << " " << pt(t.V1()) << " " << pt(t.V2()) << "  n " << pt(n) << "\n";
	}
	return 0;
}

int cmdPathCheck(const QStringList& args)
{
	if(args.isEmpty())
	{
		err() << "usage: shipgen path-check <design.SoH>\n";
		return 2;
	}
	AuDesign* design = LoadForTool(args.first());
	if(!design)
	{
		err() << "could not load: " << args.first() << "\n";
		return 1;
	}
	auto key = [](const AuPoint& p) { return QString("%1,%2,%3").arg(p.x, 0, 'f', 1).arg(p.y, 0, 'f', 1).arg(p.z, 0, 'f', 1); };
	QHash<QString, QString> parent;
	std::function<QString(const QString&)> root = [&](const QString& k) {
		QString at = k;
		while(parent.value(at, at) != at)
			at = parent.value(at);
		return at;
	};
	QList<QPair<AuPoint, AuPoint> > segs;
	for(AuScParts::const_iterator it = design->Parts().constBegin(); it != design->Parts().constEnd(); ++it)
	{
		if(!it.value() || (it.value()->Type() != AuScPart::Part_PathWalk && it.value()->Type() != AuScPart::Part_PathLadder))
			continue;
		const AuScPathSeg& seg = it.value()->PathSegment(0);
		segs << qMakePair(AuPoint(seg.Loc1()), AuPoint(seg.Loc2()));
		const QString ka = key(seg.Loc1()), kb = key(seg.Loc2());
		if(!parent.contains(ka))
			parent[ka] = ka;
		if(!parent.contains(kb))
			parent[kb] = kb;
		const QString a = root(ka), b = root(kb);
		if(a != b)
			parent[a] = b;
	}
	// The rooms, to say where each network is.
	struct RoomBox { QString name; AuPoint mn, mx; };
	QList<RoomBox> rooms;
	for(AuScParts::const_iterator it = design->Parts().constBegin(); it != design->Parts().constEnd(); ++it)
	{
		const AuScPart* part = it.value();
		if(!part || part->Type() != AuScPart::Part_Room)
			continue;
		RoomBox r;
		r.name = part->GroupName();
		if(PartBounds(part, r.mn, r.mx))
			rooms << r;
	}
	struct Net { int paths = 0; AuPoint mn{1e30, 1e30, 1e30}, mx{-1e30, -1e30, -1e30}; QMap<QString, int> in; };
	QHash<QString, Net> nets;
	for(const QPair<AuPoint, AuPoint>& sg : segs)
	{
		Net& n = nets[root(key(sg.first))];
		++n.paths;
		const AuPoint ends[2] = { sg.first, sg.second };
		for(const AuPoint& e : ends)
		{
			n.mn = n.mn.Min(e);
			n.mx = n.mx.Max(e);
			for(const RoomBox& r : rooms)
				if(e.x >= r.mn.x && e.y >= r.mn.y && e.z >= r.mn.z - 1 && e.x <= r.mx.x && e.y <= r.mx.y && e.z <= r.mx.z)
					++n.in[r.name];
		}
	}
	QList<Net> list = nets.values();
	std::sort(list.begin(), list.end(), [](const Net& a, const Net& b) { return a.paths > b.paths; });
	out() << QString("%1 walk paths in %2 network(s)\n").arg(segs.size()).arg(list.size());
	for(const Net& n : list)
	{
		QStringList where;
		for(auto w = n.in.constBegin(); w != n.in.constEnd(); ++w)
			where << w.key();
		if(where.size() > 6)
			where = where.mid(0, 6) << QString("and %1 more").arg(n.in.size() - 6);
		out() << QString("  %1 path(s)  x %2..%3  y %4..%5  z %6..%7  %8\n").arg(n.paths)
				.arg(n.mn.x, 0, 'f', 0).arg(n.mx.x, 0, 'f', 0).arg(n.mn.y, 0, 'f', 0).arg(n.mx.y, 0, 'f', 0)
				.arg(n.mn.z, 0, 'f', 0).arg(n.mx.z, 0, 'f', 0).arg(where.isEmpty() ? QString("(in no room)") : where.join(", "));
	}
	return 0;
}

// The displays a hook in the game's client may draw on (livedisplay.h).
int cmdDisplays(const QStringList& args)
{
	if(args.isEmpty())
	{
		err() << "usage: shipgen displays <design.SoH>\n";
		return 2;
	}
	AuDesign* design = LoadForTool(args[0]);
	if(!design)
	{
		err() << "could not load: " << args[0] << "\n";
		return 1;
	}
	const QList<LiveDisplay> displays = FindLiveDisplays(*design);
	auto point = [](const AuPoint& p) {
		return QString("(%1 %2 %3)").arg(p.x, 0, 'f', 2).arg(p.y, 0, 'f', 2).arg(p.z, 0, 'f', 2);
	};
	int bad = 0;
	out() << "Live displays: " << displays.size() << "\n";
	for(const LiveDisplay& d : displays)
	{
		out() << QString("part %1  %2  v%3  %4 x %5 ft  ").arg(d.part).arg(d.kind, -8).arg(d.version)
				.arg(d.width, 0, 'f', 2).arg(d.height, 0, 'f', 2)
			  << "ll " << point(d.ll) << "  lr " << point(d.lr) << "  ur " << point(d.ur) << "  ul " << point(d.ul)
			  << "  facing " << point(d.normal) << (d.lift > 0 ? QString("  floating %1 ft up").arg(d.lift, 0, 'f', 1) : QString())
			  << "  [" << d.name << "]\n";
		if(!d.problem.isEmpty())
		{
			out() << "  not usable: " << d.problem << "\n";
			++bad;
		}
	}
	delete design;
	return bad ? 1 : 0;
}

// Which way the hull triangles face, by the game's own rule: AuScTri's
// normal is (V2 - V0) x (V1 - V0), so a triangle is seen from the side its
// corners go round clockwise. For each triangle a ray goes out from its
// middle along that normal; crossing the hull an odd number of times means
// it points into the solid, so the triangle faces the wrong way.
int cmdFacingCheck(const QStringList& args)
{
	if(args.isEmpty())
	{
		err() << "usage: shipgen facing-check <design.SoH> [--where]\n";
		return 2;
	}
	AuDesign* design = LoadForTool(args.first());
	if(!design)
	{
		err() << "could not load: " << args.first() << "\n";
		return 1;
	}
	struct T { AuPoint a, b, c, n, vn; };
	auto hit = [](const AuPoint& o, const AuPoint& d, const T& t) {
		// Moller-Trumbore, either side.
		const AuPoint e1 = t.b - t.a, e2 = t.c - t.a, p = d.Cross(e2);
		const double det = e1.Dot(p);
		if(fabs(det) < 1e-12)
			return false;
		const AuPoint s = o - t.a;
		const double u = s.Dot(p) / det;
		if(u < 0 || u > 1)
			return false;
		const AuPoint q = s.Cross(e1);
		const double v = d.Dot(q) / det;
		if(v < 0 || u + v > 1)
			return false;
		return e2.Dot(q) / det > 1e-6;
	};
	int total = 0, totalIn = 0, litInside = 0;
	for(AuScParts::const_iterator it = design->Parts().constBegin(); it != design->Parts().constEnd(); ++it)
	{
		const AuScPart* part = it.value();
		if(!part || part->IsOmitted() || !part->IsHullMesh())
			continue;
		AuScFaceList faces;
		part->Faces(faces);
		AuScTriList tris;
		faces.Triangles(tris);
		QVector<T> ts;
		double volume = 0;
		for(const AuScTri& tri : tris)
		{
			T t;
			t.a = AuPoint(tri.V0());
			t.b = AuPoint(tri.V1());
			t.c = AuPoint(tri.V2());
			t.n = tri.Normal();
			t.vn = tri.V0().m_N + tri.V1().m_N + tri.V2().m_N;
			ts << t;
			// Six times the signed volume, by the usual (anticlockwise) rule.
			volume += t.a.Dot(t.b.Cross(t.c));
		}
		// Shared edges walked the same way by both their triangles: one of the
		// two is wound the wrong way round (holes do not upset this count).
		QHash<QString, int> walked;
		auto key = [](const AuPoint& p) {
			return QString("%1,%2,%3").arg(qRound64(p.x * 1000)).arg(qRound64(p.y * 1000)).arg(qRound64(p.z * 1000));
		};
		for(const T& t : ts)
		{
			const QString k[3] = { key(t.a), key(t.b), key(t.c) };
			for(int e = 0; e < 3; ++e)
				++walked[k[e] + ">" + k[(e + 1) % 3]];
		}
		// Four triangles on one edge, two each way, are a seam, not a fault:
		// only the surplus one way over the other counts.
		int conflicts = 0, seams = 0;
		for(auto w = walked.constBegin(); w != walked.constEnd(); ++w)
			if(w.value() > 1)
			{
				const QStringList ab = w.key().split('>');
				const int back = walked.value(ab.at(1) + ">" + ab.at(0));
				if(w.value() <= back)
				{
					++seams;
					continue;
				}
				conflicts += w.value() - qMax(1, back);
				if(args.contains("--where"))
					out() << "  same way twice: " << w.key() << " (thousandths of a foot)\n";
			}
		int out_ = 0, in_ = 0, flat = 0, shadeAgree = 0, shadeAgainst = 0;
		const AuPoint jitter(1.3e-4, -0.7e-4, 0.9e-4);
		for(const T& t : ts)
		{
			if(t.n.IsZero())
			{
				++flat;
				continue;
			}
			AuPoint d = t.n + jitter;
			d.Unit();
			const AuPoint o = (t.a + t.b + t.c) / 3.0 + d * 1e-3;
			int crossings = 0;
			for(const T& u : ts)
				if(hit(o, d, u))
					++crossings;
			++((crossings % 2) ? in_ : out_);
			if(!t.vn.IsZero())
				++(t.vn.Dot(t.n) >= 0 ? shadeAgree : shadeAgainst);
		}
		out() << QString("part %1  %2 triangles: game normal points out %3, into the solid %4, no area %5; "
						 "signed volume by the anticlockwise rule %6 (negative: wound clockwise round the outside); "
						 "vertex normals with the face %7, against it %8; edges wound the wrong way %9, seams of 4+ triangles %10\n")
				.arg(it.key()).arg(ts.size()).arg(out_).arg(in_).arg(flat).arg(volume / 6, 0, 'f', 0)
				.arg(shadeAgree).arg(shadeAgainst).arg(conflicts).arg(seams);
		total += ts.size();
		totalIn += in_;
		litInside += shadeAgainst;
	}
	out() << QString("%1 hull triangles, %2 facing into the solid by the game's rule\n").arg(total).arg(totalIn);
	out() << QString("Hull shading: %1 triangle(s) lit from the inside\n").arg(litInside);

	// Open pieces (signs, displays, strips, decals): no inside to test, so
	// each triangle's game normal against the vertex normals it was given,
	// which say which way it is meant to be seen. Group by group.
	QMap<QString, QPair<int, int> > shown;		// Group: with, against.
	for(AuScParts::const_iterator it = design->Parts().constBegin(); it != design->Parts().constEnd(); ++it)
	{
		const AuScPart* part = it.value();
		if(!part || part->IsOmitted() || part->IsHullMesh() || part->IsRoomVoid() || part->IsRoomMesh())
			continue;
		// The game's own screens and markers are left to it.
		if(part->Type() != AuScPart::Part_Mesh && part->Type() != AuScPart::Part_Decal)
			continue;
		AuScFaceList faces;
		part->Faces(faces);
		AuScTriList tris;
		faces.Triangles(tris);
		QPair<int, int>& c = shown[args.contains("--where") ? QString("part %1 %2 [%3]").arg(it.key()).arg(part->TypeName(), part->GroupName())
				: QString("%1 [%2]").arg(part->TypeName(), part->GroupName())];
		for(const AuScTri& tri : tris)
		{
			const AuPoint n = tri.Normal(), vn = tri.V0().m_N + tri.V1().m_N + tri.V2().m_N;
			if(n.IsZero() || vn.IsZero())
				continue;
			++(n.Dot(vn) >= 0 ? c.first : c.second);
		}
	}
	int against = 0;
	for(auto s = shown.constBegin(); s != shown.constEnd(); ++s)
		if(s.value().second)
		{
			against += s.value().second;
			out() << QString("  %1: %2 triangle(s) seen from the back (%3 the right way)\n").arg(s.key()).arg(s.value().second).arg(s.value().first);
		}
	out() << QString("Other meshes and decals: %1 triangle(s) seen from the back by the game's rule\n").arg(against);
	return 0;
}

int cmdAudit(const QStringList& args)
{
	if(args.isEmpty())
	{
		err() << "usage: shipgen audit <design.SoH>\n";
		return 2;
	}
	AuDesign* design = LoadForTool(args.first());
	if(!design)
	{
		err() << "could not load: " << args.first() << "\n";
		return 1;
	}
	QList<HullSolidity> hulls;
	QList<RoomContainment> rooms;
	QStringList notes;
	AuditDesign(design->Parts(), hulls, rooms, notes);

	out() << "Design: " << design->Name() << "\n\nHull solidity:\n";
	for(const HullSolidity& h : hulls)
	{
		out() << QString("  part %1  %2 triangles, %3 vertices  ")
				.arg(h.id).arg(h.mesh.triangles).arg(h.mesh.vertices);
		if(h.mesh.Closed())
			out() << "closed solid\n";
		else if(h.mesh.ClosedButForOpenings())
			out() << QString("closed but for openings (doors, windows: %1 open edge(s)); rooms are tested by a vote of rays\n")
					.arg(h.mesh.openEdges);
		else
			out() << QString("NOT CLOSED (%1 open, %2 thick, %3 folded edge(s))\n")
					.arg(h.mesh.openEdges).arg(h.mesh.thickEdges).arg(h.mesh.foldedEdges);
	}
	if(hulls.isEmpty())
		out() << "  (no hull mesh)\n";

	out() << "\nRooms, tested against the hull triangles:\n";
	int outside = 0;
	int unchecked = 0;
	for(const RoomContainment& r : rooms)
	{
		out() << QString("  part %1  %2  ").arg(r.partId).arg(r.type);
		if(!r.checked)
		{
			out() << "CANNOT BE CHECKED: " << r.note << "\n";
			++unchecked;
		}
		else if(r.inside)
			out() << QString("inside hull part %1%2\n").arg(r.hullId)
					.arg(r.throughOpenings ? QString(" (which has openings)") : QString());
		else
		{
			out() << "OUTSIDE\n";
			++outside;
		}
	}
	if(rooms.isEmpty())
		out() << "  (no room parts)\n";

	out() << "\nRooms outside the hull: ";
	if(outside)
		out() << outside << "\n";
	else
		out() << "none\n";
	if(unchecked)
		out() << "Rooms that could not be checked: " << unchecked << "\n";

	// Everything else that belongs inside: frames, linings, furniture,
	// stations, berths.
	// Not for a building: its kit and decorations stand outside on purpose.
	// It is a note, not a failure: the exact containment above is the test.
	const bool building = dynamic_cast<AuBdDesign*>(design) != 0;
	const QList<StickOut> sticking = building ? QList<StickOut>() : AuditStickOut(design->Parts());
	if(!building)
		out() << "\nParts sticking out of the hull: " << (sticking.isEmpty() ? QString("none") : QString::number(sticking.size())) << "\n";
	for(const StickOut& st : sticking)
		out() << QString("  part %1  %2%3  %4 of %5 corners out, up to %6 ft  x %7..%8  y %9..%10  z %11..%12\n")
				.arg(st.partId).arg(st.type).arg(st.group.isEmpty() ? QString() : QString(" [%1]").arg(st.group))
				.arg(st.outside).arg(st.corners).arg(st.worst, 0, 'f', 1)
				.arg(st.mn.x, 0, 'f', 1).arg(st.mx.x, 0, 'f', 1).arg(st.mn.y, 0, 'f', 1).arg(st.mx.y, 0, 'f', 1)
				.arg(st.mn.z, 0, 'f', 1).arg(st.mx.z, 0, 'f', 1);
	for(const QString& note : notes)
		out() << "Note: " << note << "\n";

	out() << flush;
	delete design;
	return (outside || unchecked || !notes.isEmpty()) ? 1 : 0;
}

//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|

//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|

// What a design is expected to do at a quality, its berths and its materials.
// Runs one of the plan tools (plantools.h) on a plan file, as the designer's
// MCP server does: the plan is saved back when the tool changed it.
int cmdPlanTool(const QStringList& args)
{
	if(args.size() < 2)
	{
		err() << "usage: shipgen plan-tool <plan.json> <tool> [<json arguments>] [--new]\n"
				 "       shipgen plan-tool --list\n";
		if(!args.isEmpty() && args.first() == "--list")
		{
			for(const QJsonValue& v : PlanToolDefinitions())
				out() << v.toObject()["name"].toString() << "  " << v.toObject()["description"].toString() << "\n";
			out() << flush;
			return 0;
		}
		return 2;
	}
	const QString file = args.at(0), tool = args.at(1);
	QJsonObject toolArgs;
	bool fresh = false;
	for(int i = 2; i < args.size(); ++i)
	{
		if(args.at(i) == "--new")
		{
			fresh = true;
			continue;
		}
		QJsonParseError perr;
		const QJsonDocument doc = QJsonDocument::fromJson(args.at(i).toUtf8(), &perr);
		if(!doc.isObject())
		{
			err() << "the arguments are not a JSON object: " << perr.errorString() << "\n";
			return 2;
		}
		toolArgs = doc.object();
	}
	TriPlan plan;
	QString error;
	if(!fresh && !plan.Load(file, error))
	{
		err() << error << "\n";
		return 1;
	}
	const PlanToolResult res = RunPlanTool(plan, tool, toolArgs);
	out() << res.text << "\n" << flush;
	if(!res.ok)
		return 3;
	if(res.changed && !plan.Save(file, error))
	{
		err() << error << "\n";
		return 1;
	}
	return 0;
}

int cmdStats(const QStringList& args)
{
	if(args.isEmpty())
	{
		err() << "usage: shipgen stats <design.SoH> [--q N] [--html]\n";
		return 2;
	}
	int q = 1;
	bool html = false;
	for(int i = 1; i < args.size(); ++i)
	{
		if(args.at(i) == "--q" && i + 1 < args.size())
			q = args.at(++i).toInt();
		else if(args.at(i) == "--html")
			html = true;
	}
	AuDesign* design = LoadForTool(args.first());
	if(!design)
	{
		err() << "could not load: " << args.first() << "\n";
		return 1;
	}
	if(AuScDesign* sc = dynamic_cast<AuScDesign*>(design))
		sc->RefreshObstructionsCache();
	const DesignStats stats = WorkOutStats(*design, q);
	delete design;

	if(html)
	{
		out() << stats.html << "\n" << flush;
		return 0;
	}
	out() << StatsText(stats) << flush;
	return 0;
}

int cmdValidate(const QStringList& args)
{
	if(args.isEmpty())
	{
		err() << "usage: shipgen validate <design.SoH>\n";
		return 2;
	}
	AuDesign* design = LoadForTool(args.first());
	if(!design)
	{
		err() << "could not load: " << args.first() << "\n";
		return 1;
	}

	QStringList errors, warnings;
	AuScDesign* sc = dynamic_cast<AuScDesign*>(design);
	AuBdDesign* bd = dynamic_cast<AuBdDesign*>(design);
	if(sc)
		ValidateDesign(*sc, errors, warnings);
	else if(bd)
		ValidateBuilding(*bd, errors, warnings);
	else
	{
		err() << "not a spacecraft or building design\n";
		delete design;
		return 1;
	}

	out() << "Errors (" << errors.size() << "):\n";
	for(const QString& e : errors)
		out() << "  " << e << "\n";
	out() << "\nWarnings (" << warnings.size() << "):\n";
	for(const QString& w : warnings)
		out() << "  " << w << "\n";
	out() << flush;

	delete design;
	return errors.isEmpty() ? 0 : 1;
}

//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|

int cmdTemplates()
{
	out() << "Ship templates:\n\n";
	const QList<ShipTemplate> all = AllTemplates();
	for(const ShipTemplate& t : all)
	{
		out() << "  " << t.key << "\n";
		out() << "    " << t.label << " - " << t.description << "\n";
		out() << "    crew " << t.crew << ", " << t.rooms.size() << " room types, "
			  << t.stations.size() << " station types\n\n";
	}

	out() << "Building templates:\n\n";
	const QList<BuildingTemplate> balls = AllBuildingTemplates();
	for(const BuildingTemplate& t : balls)
	{
		out() << "  " << t.key << "\n";
		out() << "    " << t.label << " - " << t.description << "\n";
		out() << "    " << qRound(t.footprintX) << " x " << qRound(t.footprintY) << " feet, "
			  << t.floors << " floor(s), " << t.rooms.size() << " room types\n\n";
	}

	out() << "Write a starting brief with:  shipgen brief <template> <file.json>\n";
	out() << "                            shipgen building-brief <template> <file.json>\n";
	out() << flush;
	return 0;
}

//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|

int cmdBrief(const QStringList& args)
{
	if(args.size() < 2)
	{
		err() << "usage: shipgen brief <template> <file.json>\n";
		return 2;
	}
	Brief brief;
	if(!FindTemplate(args.first()))
	{
		err() << "unknown template: " << args.first() << "\n";
		return 2;
	}
	ApplyTemplate(brief, args.first());

	QString error;
	if(!SaveBrief(args.at(1), brief, error))
	{
		err() << error << "\n";
		return 1;
	}
	out() << "wrote " << args.at(1) << "\n";
	out() << flush;
	return 0;
}

//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|

int cmdBuildingBrief(const QStringList& args)
{
	if(args.size() < 2)
	{
		err() << "usage: shipgen building-brief <template> <file.json>\n";
		return 2;
	}
	if(!FindBuildingTemplate(args.first()))
	{
		err() << "unknown building template: " << args.first() << "\n";
		return 2;
	}
	BuildingBrief brief;
	brief.name = FindBuildingTemplate(args.first())->label;
	ApplyBuildingTemplate(brief, args.first());

	QString error;
	if(!SaveBuildingBrief(args.at(1), brief, error))
	{
		err() << error << "\n";
		return 1;
	}
	out() << "wrote " << args.at(1) << "\n";
	out() << flush;
	return 0;
}

//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|

int cmdGenerate(const QStringList& args)
{
	QString hullFile, briefFile, outDir, name, layout;
	QStringList modelFiles;
	QStringList textureFiles;
	PaintOptions paint;
	double scale = 1.0;
	double fit = 0.0;
	double wall = 8.0;
	double deck = 4.0;
	double decimate = 0.0;
	int candidates = 0;
	quint32 maxFaces = 5000;
	ModelShape shape;
	BaseShape base;
	bool repair = true;
	bool allowOpenHull = false;
	bool keepAxes = false;
	bool station = false;
	QString ftlDrive;
	QString maneuverDrive;
	QString presetKey;
	int variations = 1;

	for(int i = 0; i < args.size(); ++i)
	{
		const QString& a = args.at(i);
		bool hasNext = (i + 1) < args.size();
		if(a == "--model" && hasNext)			modelFiles << args.at(++i);
		else if(a == "--hull" && hasNext)		hullFile = args.at(++i);
		else if(a == "--brief" && hasNext)		briefFile = args.at(++i);
		else if(a == "--out" && hasNext)		outDir = args.at(++i);
		else if(a == "--texture" && hasNext)	textureFiles << args.at(++i);
		else if(a == "--paint" && hasNext)
		{
			if(!PaintProjectionFromName(args.at(++i), paint.projection))
			{
				err() << "unknown paint projection: " << args.at(i) << "\n";
				return 2;
			}
		}
		else if(a == "--paint-scale" && hasNext)	paint.size = args.at(++i).toDouble();
		else if(a == "--paint-per-part")		paint.perPart = true;
		else if(a == "--paint-single")			paint.perPart = false;
		else if(a == "--name" && hasNext)		name = args.at(++i);
		else if(a == "--layout" && hasNext)	layout = args.at(++i);
		else if(a == "--scale" && hasNext)		scale = args.at(++i).toDouble();
		else if(a == "--faces" && hasNext)	maxFaces = args.at(++i).toUInt();
		else if(a == "--taper" && hasNext)	shape.taperTop = args.at(++i).toDouble();
		else if(a == "--taper-bottom" && hasNext)	shape.taperBottom = args.at(++i).toDouble();
		else if(a == "--twist" && hasNext)	shape.twist = args.at(++i).toDouble();
		else if(a == "--repeat" && hasNext)	shape.repeats = args.at(++i).toInt();
		else if(a == "--repeat-radius" && hasNext)	shape.repeatRadius = args.at(++i).toDouble();
		else if(a == "--stack" && hasNext)	shape.stack = args.at(++i).toInt();
		else if(a == "--noise" && hasNext)	shape.noise = args.at(++i).toDouble();
		else if(a == "--noise-scale" && hasNext)	shape.noiseScale = args.at(++i).toDouble();
		else if(a == "--stretch" && hasNext)	shape.stretch = args.at(++i).toDouble();
		else if(a == "--seed" && hasNext)	shape.seed = args.at(++i).toInt();
		else if(a == "--preset" && hasNext)	presetKey = args.at(++i);
		else if(a == "--no-repair")			repair = false;
		else if(a == "--allow-open-hull")		allowOpenHull = true;
		else if(a == "--keep-axes")			keepAxes = true;
		else if(a == "--station")			station = true;
		else if(a == "--ftl" && hasNext)		ftlDrive = args.at(++i);
		else if(a == "--maneuver" && hasNext)	maneuverDrive = args.at(++i);
		else if(a == "--vary" && hasNext)	variations = args.at(++i).toInt();
		else if(a == "--wall" && hasNext)		wall = args.at(++i).toDouble();
		else if(a == "--deck" && hasNext)		deck = args.at(++i).toDouble();
		else if(a == "--decimate" && hasNext)	decimate = args.at(++i).toDouble();
		else if(a == "--fit" && hasNext)		fit = args.at(++i).toDouble();
		else if(a == "--base" && hasNext)
		{
			BaseShapeKind kind;
			if(!FindBaseShape(args.at(++i), kind))
			{
				err() << "unknown base shape: " << args.at(i) << "\n";
				return 2;
			}
			base.kind = kind;
		}
		else if(a == "--base-size" && hasNext)
		{
			const QStringList parts = args.at(++i).toLower().split('x');
			if(parts.size() != 2 || parts.at(0).toDouble() <= 0 || parts.at(1).toDouble() <= 0)
			{
				err() << "--base-size wants width x depth, like 140x100\n";
				return 2;
			}
			base.width = parts.at(0).toDouble();
			base.depth = parts.at(1).toDouble();
		}
		else if(a == "--base-height" && hasNext)	base.height = args.at(++i).toDouble();
		else if(a == "--base-together")			base.separateModels = false;
		else if(a == "--base-separate")			base.separateModels = true;
		else if(a == "--candidates" && hasNext)	candidates = args.at(++i).toInt();
		else
		{
			err() << "unknown or incomplete option: " << a << "\n";
			return 2;
		}
	}

	if(modelFiles.isEmpty() && hullFile.isEmpty() && !base.IsSet())
	{
		err() << "one of --model, --hull or --base is required\n";
		return 2;
	}
	paint.textures = textureFiles;
	if(!presetKey.isEmpty())
	{
		ShapePreset preset;
		if(!FindShapePreset(presetKey, preset))
		{
			err() << "unknown shape preset: " << presetKey << "\n";
			return 2;
		}
		shape = preset.shape;
	}
	if(briefFile.isEmpty())
	{
		err() << "--brief is required\n";
		return 2;
	}
	if(outDir.isEmpty())
		outDir = ".";
	QDir().mkpath(outDir);

	// The brief.
	Brief brief;
	QString error;
	if(!LoadBrief(briefFile, brief, error))
	{
		err() << error << "\n";
		return 1;
	}
	if(!brief.templateName.isEmpty())
		ApplyTemplate(brief, brief.templateName);
	if(station && ftlDrive.isEmpty())
		ftlDrive = "none";	// A station has no FTL drive.
	if(!ftlDrive.isEmpty())
	{
		if(ftlDrive != "none" && FtlDriveModule(ftlDrive) == CID_Invalid)
		{
			QStringList keys;
			for(const auto& choice : FtlDriveChoices())
				keys << choice.first;
			err() << "unknown FTL drive '" << ftlDrive << "'; one of: " << keys.join(", ") << "\n";
			return 2;
		}
		brief.ftlDrive = ftlDrive;
	}
	if(!maneuverDrive.isEmpty())
	{
		if(maneuverDrive != "gravity" && maneuverDrive != "rocket")
		{
			err() << "unknown maneuver drive '" << maneuverDrive << "'; gravity or rocket\n";
			return 2;
		}
		brief.maneuverDrive = maneuverDrive;
	}
	if(brief.name.isEmpty())
		brief.name = name.isEmpty() ? QString("Generated Ship") : name;

	// Which strategies to run.
	QStringList strategies;
	if(!layout.isEmpty() && layout != "auto")
	{
		if(!LayoutStrategies().contains(layout))
		{
			err() << "unknown layout strategy: " << layout << "\n";
			return 2;
		}
		strategies << layout;
	}
	else
		strategies = LayoutStrategies();
	if(candidates > 0 && candidates < strategies.size())
		strategies = strategies.mid(0, candidates);

	// The layout options are the same for every variation.
	LayoutOptions opts;
	opts.wallThickness = wall;
	opts.deckThickness = deck;
	opts.foreAlongLongAxis = !keepAxes;

	// Generate one candidate per strategy, for each variation of the shape.
	int index = 0;
	for(int variation = 0; variation < qMax(1, variations); ++variation)
	{
		// The hull.
		QStringList importNotes;
		AuScDesign baseDesign;
		baseDesign.SetId(1);
		baseDesign.SetArchitectId(AuId(0));
		baseDesign.SetArchitectName("shipgen");
		baseDesign.SetName(variations > 1 ? QString("%1 %2").arg(brief.name).arg(variation + 1) : brief.name);
		baseDesign.SetStructure(station ? SC_Station : SC_Spaceship);
		baseDesign.SetStreamline(SLINE_None);
		if(!brief.description.isEmpty())
			baseDesign.SetDescription(brief.description);

		if(!hullFile.isEmpty())
		{
			AuDesign* src = LoadForTool(hullFile);
			if(!src)
			{
				err() << "could not load hull design: " << hullFile << "\n";
				return 1;
			}
			AuScDesign* srcSc = dynamic_cast<AuScDesign*>(src);
			if(!srcSc || !CopyHull(*srcSc, baseDesign, error, allowOpenHull))
			{
				err() << (error.isEmpty() ? QString("not a spacecraft design") : error) << "\n";
				delete src;
				return 1;
			}
			delete src;

			// A new palette can be put on an existing hull as well.
			if(paint.IsSet() && !PaintDesign(baseDesign, paint, &importNotes, error))
			{
				err() << error << "\n";
				return 1;
			}
		}
		else
		{
			ModelImportOptions modelOpts;
			modelOpts.scale = scale;
			modelOpts.fit = fit;
			modelOpts.decimate = decimate;
			modelOpts.maxFaces = maxFaces;
			modelOpts.shape = VaryShape(shape, variation);
			modelOpts.base = base;
			modelOpts.paint = paint;
			modelOpts.repair = repair;
			modelOpts.notes = &importNotes;
			AuPoint modelMin, modelMax;
			if(!ImportHullModel(baseDesign, modelFiles, modelOpts, modelMin, modelMax, error))
			{
				err() << error << "\n";
				return 1;
			}
		}

		// Analyse the hull.
		HullAnalysis hull;
		if(!AnalyseHull(baseDesign, opts, hull, error))
		{
			err() << error << "\n";
			return 1;
		}
		out() << "Hull: " << qRound(hull.max.x - hull.min.x) << " x " << qRound(hull.max.y - hull.min.y) << " x "
			  << qRound(hull.max.z - hull.min.z) << " feet, about " << qRound(hull.volumeM3) << " cubic meters.\n";
		out() << "Faces: " << hull.faces << " (the game wants about 2000, and copes with up to 15000).\n";
		if(hull.turned)
			out() << "Note: the model was longer across than fore to aft, so it was turned a quarter turn: "
					 "the game takes +Y as fore. Use --keep-axes to leave it as it is.\n";
	for(const QString& note : importNotes)
		out() << "Note: " << note << "\n";
		out() << "Usable interior: " << qRound(hull.usableMax.x - hull.usableMin.x) << " x "
			  << qRound(hull.usableMax.y - hull.usableMin.y) << " x " << qRound(hull.usableMax.z - hull.usableMin.z)
			  << " feet.\n\n";

	for(const QString& strategy : strategies)
	{
		++index;
		AuScDesign design = baseDesign;

		LayoutOptions sOpts = opts;
		sOpts.strategy = strategy;
		const LayoutResult result = GenerateLayout(design, brief, hull, sOpts);

		QStringList errors, warnings;
		ValidateDesign(design, errors, warnings);

		const QString tag = variations > 1 ? QString("%1_%2").arg(strategy).arg(variation + 1) : strategy;
		const QString fileName = QDir(outDir).filePath(SanitiseName(brief.name) + "_" + SanitiseName(tag) + ".SoH");
		const bool saved = design.SaveToFile(fileName, SOH_FILE_TYPE);

		out() << "Candidate " << index << " (" << tag << "):\n";
		out() << "  rooms placed    : " << result.roomsPlaced << "\n";
		out() << "  stations placed : " << result.stationsPlaced << "\n";
		out() << "  berths placed   : " << result.berthsPlaced << "\n";
		out() << "  doors placed    : " << result.doorsPlaced << "\n";
		out() << "  windows placed  : " << result.windowsPlaced << "\n";
		out() << "  door ramps      : " << result.rampsPlaced << "\n";
		if(!result.missingRooms.isEmpty())
			out() << "  missing rooms   : " << result.missingRooms.join(", ") << "\n";
		for(const QString& w : result.warnings)
			out() << "  note            : " << w << "\n";
		for(const QString& e : errors)
			out() << "  ERROR           : " << e << "\n";
		out() << "  saved as        : " << fileName << (saved ? "" : "  (FAILED TO SAVE)") << "\n\n";
	}
	}

	out() << flush;
	return 0;
}

//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|

int cmdGenerateBuilding(const QStringList& args)
{
	QString briefFile, outDir, name, layout;
	QStringList modelFiles;
	QStringList textureFiles;
	PaintOptions paint;
	double fit = 0.0;
	double scale = 1.0;
	quint32 maxFaces = 5000;
	ModelShape shape;
	BaseShape base;
	bool repair = true;
	QString presetKey;
	int variations = 1;
	for(int i = 0; i < args.size(); ++i)
	{
		const QString& a = args.at(i);
		bool hasNext = (i + 1) < args.size();
		if(a == "--brief" && hasNext)		briefFile = args.at(++i);
		else if(a == "--out" && hasNext)		outDir = args.at(++i);
		else if(a == "--name" && hasNext)		name = args.at(++i);
		else if(a == "--layout" && hasNext)	layout = args.at(++i);
		else if(a == "--model" && hasNext)		modelFiles << args.at(++i);
		else if(a == "--texture" && hasNext)	textureFiles << args.at(++i);
		else if(a == "--paint" && hasNext)
		{
			if(!PaintProjectionFromName(args.at(++i), paint.projection))
			{
				err() << "unknown paint projection: " << args.at(i) << "\n";
				return 2;
			}
		}
		else if(a == "--paint-scale" && hasNext)	paint.size = args.at(++i).toDouble();
		else if(a == "--paint-per-part")		paint.perPart = true;
		else if(a == "--paint-single")			paint.perPart = false;
		else if(a == "--fit" && hasNext)		fit = args.at(++i).toDouble();
		else if(a == "--base" && hasNext)
		{
			BaseShapeKind kind;
			if(!FindBaseShape(args.at(++i), kind))
			{
				err() << "unknown base shape: " << args.at(i) << "\n";
				return 2;
			}
			base.kind = kind;
		}
		else if(a == "--base-size" && hasNext)
		{
			const QStringList parts = args.at(++i).toLower().split('x');
			if(parts.size() != 2 || parts.at(0).toDouble() <= 0 || parts.at(1).toDouble() <= 0)
			{
				err() << "--base-size wants width x depth, like 140x100\n";
				return 2;
			}
			base.width = parts.at(0).toDouble();
			base.depth = parts.at(1).toDouble();
		}
		else if(a == "--base-height" && hasNext)	base.height = args.at(++i).toDouble();
		else if(a == "--base-together")			base.separateModels = false;
		else if(a == "--base-separate")			base.separateModels = true;
		else if(a == "--faces" && hasNext)	maxFaces = args.at(++i).toUInt();
		else if(a == "--taper" && hasNext)	shape.taperTop = args.at(++i).toDouble();
		else if(a == "--taper-bottom" && hasNext)	shape.taperBottom = args.at(++i).toDouble();
		else if(a == "--twist" && hasNext)	shape.twist = args.at(++i).toDouble();
		else if(a == "--repeat" && hasNext)	shape.repeats = args.at(++i).toInt();
		else if(a == "--repeat-radius" && hasNext)	shape.repeatRadius = args.at(++i).toDouble();
		else if(a == "--stack" && hasNext)	shape.stack = args.at(++i).toInt();
		else if(a == "--noise" && hasNext)	shape.noise = args.at(++i).toDouble();
		else if(a == "--noise-scale" && hasNext)	shape.noiseScale = args.at(++i).toDouble();
		else if(a == "--stretch" && hasNext)	shape.stretch = args.at(++i).toDouble();
		else if(a == "--seed" && hasNext)	shape.seed = args.at(++i).toInt();
		else if(a == "--preset" && hasNext)	presetKey = args.at(++i);
		else if(a == "--no-repair")			repair = false;
		else if(a == "--vary" && hasNext)	variations = args.at(++i).toInt();
		else if(a == "--scale" && hasNext)		scale = args.at(++i).toDouble();
		else
		{
			err() << "unknown or incomplete option: " << a << "\n";
			return 2;
		}
	}
	if(!presetKey.isEmpty())
	{
		ShapePreset preset;
		if(!FindShapePreset(presetKey, preset))
		{
			err() << "unknown shape preset: " << presetKey << "\n";
			return 2;
		}
		shape = preset.shape;
	}
	paint.textures = textureFiles;
	if(briefFile.isEmpty())
	{
		err() << "--brief is required\n";
		return 2;
	}
	if(outDir.isEmpty())
		outDir = ".";
	QDir().mkpath(outDir);

	BuildingBrief brief;
	QString error;
	if(!LoadBuildingBrief(briefFile, brief, error))
	{
		err() << error << "\n";
		return 1;
	}
	if(brief.name.isEmpty())
		brief.name = name.isEmpty() ? QString("Generated Building") : name;

	QStringList strategies;
	if(!layout.isEmpty() && layout != "auto")
		strategies << layout;
	else
		strategies << QStringList() << "grid" << "corridor";

	int index = 0;
	for(int variation = 0; variation < qMax(1, variations); ++variation)
	{
		QStringList importNotes;
	for(const QString& strategy : strategies)
	{
		++index;
		AuBdDesign design;
		design.SetId(1);
		design.SetArchitectId(AuId(0));
		design.SetArchitectName("shipgen");
		design.SetName(variations > 1 ? QString("%1 %2").arg(brief.name).arg(variation + 1) : brief.name);

		if(!modelFiles.isEmpty() || base.IsSet())
		{
			// The model or the primitive base becomes the shell of the building.
			ModelImportOptions modelOpts;
			modelOpts.scale = scale;
			modelOpts.fit = fit;
			modelOpts.maxFaces = maxFaces;
			modelOpts.shape = VaryShape(shape, variation);
			modelOpts.base = base;
			modelOpts.paint = paint;
			modelOpts.repair = repair;
			modelOpts.notes = &importNotes;
			AuPoint modelMin, modelMax;
			if(!ImportHullModel(design, modelFiles, modelOpts, modelMin, modelMax, error))
			{
				err() << error << "\n";
				return 1;
			}
		}

		const BuildingResult result = GenerateBuilding(design, brief, strategy);

		QStringList errors, warnings;
		ValidateBuilding(design, errors, warnings);

		const QString tag = variations > 1 ? QString("%1_%2").arg(strategy).arg(variation + 1) : strategy;
		const QString fileName = QDir(outDir).filePath(SanitiseName(brief.name) + "_" + SanitiseName(tag) + ".SoH");
		const bool saved = design.SaveToFile(fileName, SOH_FILE_TYPE);

		out() << "Candidate " << index << " (" << tag << "):\n";
		out() << "  rooms placed    : " << result.roomsPlaced << "\n";
		out() << "  doors placed    : " << result.doorsPlaced << "\n";
		out() << "  posts placed    : " << result.postsPlaced << "\n";
		for(const QString& note : importNotes)
			out() << "  note            : " << note << "\n";
		out() << "  faces           : " << result.faces << " ("
			  << (result.hullFaces <= 2000 ? "ideal" : (result.hullFaces <= 5000 ? "fine" : "over the ideal of 5000"))
			  << ")\n";
		out() << "  shell faces     : " << result.hullFaces << "\n";
		if(!result.missingRooms.isEmpty())
			out() << "  missing rooms   : " << result.missingRooms.join(", ") << "\n";
		for(const QString& w : result.warnings)
			out() << "  note            : " << w << "\n";
		for(const QString& e : errors)
			out() << "  ERROR           : " << e << "\n";
		out() << "  saved as        : " << fileName << (saved ? "" : "  (FAILED TO SAVE)") << "\n\n";
	}
	}

	out() << flush;
	return 0;
}

//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|

void usage()
{
	out() << "shipgen " SHIPGEN_VERSION " - Shores of Hazeron layout generator\n\n";
	out() << "usage:\n";
	out() << "  shipgen inspect   <design.SoH>\n";
	out() << "  shipgen hull-volume-check [<design.SoH> ...] [--shapes N] [--seed S]  the hull volume counted by rows\n"
			 "                     against the old point test per cube, on random hulls and the blueprints given\n";
	out() << "  shipgen audit     <design.SoH>    rooms against the hull triangles\n";
	out() << "  shipgen path-check <design.SoH>  the walk paths as networks: how many, how big, which rooms\n";
	out() << "  shipgen tris     <design.SoH> <part> [state] [--uv]  every triangle of one part (a door: closed, or the state given); --uv: faces with texture slots and coordinates\n"
		"  shipgen facing-check <design.SoH> [--where]  which way the hull triangles face, by the game's clockwise rule;\n"
		"                    and signs, displays, strips and decals seen from the back\n";
	out() << "  shipgen displays  <design.SoH>  the bridge displays a client hook can draw live data on: kind, size, corners\n";
	out() << "  shipgen parts     <design.SoH> [<type>]  every part: type, group, door tie, module, bounds\n";
	out() << "  shipgen kit       list | <key> | all  [--out <dir>]  the Aether kit: high-tech and magic blueprints\n";
	out() << "  shipgen faces     <design.SoH> [<part>] [--where] [--save <dir>]  how the faces look: texture slot, paint, opacity, glow,\n"
			 "                     effect (--where: and the box the faces of each look take up)\n";
	out() << "  shipgen walk      <design.SoH> x0 y0 z0 x1 y1 z1 [--closed]  where a straight walk is stopped, as the game moves people\n";
	out() << "  shipgen probe     <design.SoH> x y z  what stops someone standing there, part by part\n";
	out() << "  shipgen effects   <design.SoH> [--all]  its animated surfaces, and when the game runs them\n";
	out() << "  shipgen sight     <design.SoH> x y z dx dy dz  what is seen along a line of sight, as the game draws it\n";
	out() << "  shipgen door-check <design.SoH>  what ladders and ramps at hull doors do with the doors closed and open\n";
	out() << "  shipgen crew-check <design.SoH>  can the crew follow their routes; doorway gravity; mirrored screens\n";
	out() << "  shipgen window-check <design.SoH>  holes round the windows: rays from the room that see out past the glass\n";
	out() << "  shipgen view-check <design.SoH> [--eye ft]  what the helm and the captain see from their seats\n";
	out() << "  shipgen cut       <in.SoH> <out.SoH> window|door <hull part> <room part|0> x0 y0 z0 x1 y1 z1\n";
	out() << "                     cut a window or door through the hull (and a room) the way the game's designer does\n";
	out() << "  shipgen resave    <in.SoH> <out.SoH>  read and write back, keeping parts this build cannot read\n";
	out() << "  shipgen decal     <in.SoH> <out.SoH> <image|marking> [--from <side|x,y,z>] [--at <x,y,z>] [--width <ft>]\n"
			 "                    [--rotate <deg>] [--mirror] [--flat | --wrap] [--sides one|both|both-mirrored]\n"
			 "                    [--self-lit <0..1>] [--opacity <0..1>] [--max-faces <n>] [--force]\n"
			 "                                       put an image onto the hull as a decal (at most 256 pixels)\n";
	out() << "  shipgen plan-example <plan.json>     write a small triangle plan to start from\n";
	out() << "  shipgen plan-flip <plan.json> <out.json> [--turn] [--mirror] [--fore-aft] [--upside-down]\n"
			 "                    [--clockwise | --anticlockwise] [--deck <n>]\n"
			 "                                       turn a plan around, mirror it, turn it upside down, or a\n"
			 "                                       quarter turn (seen from above), all of it or one deck\n";
	out() << "  shipgen plan-from-model <model> <plan.json> [--length <ft>] [--threshold <0..1>] [--flip] [--y-up] [--fighter] [--slices-only]\n";
	out() << "  shipgen model-hull-volume <model> (--length <ft|70m> | --scale <ft per unit>) [--y-up]   (the game's hull volume of a model against its limit)\n";
	out() << "                     a triangle plan with its hull filled in from a 3D model\n";
	out() << "  shipgen plan-from-blueprint <design.SoH> <plan.json> [--cell <ft>] [--deck <ft>]\n";
	out() << "                     a triangle plan from a blueprint: its hull, rooms, doors, ladders and lifts\n";
	out() << "  shipgen build-plan   <plan.json> [--out <file.SoH>] [--no-furnish] [--no-paths] [--no-ramps] [--no-hull-clearance]\n";
	out() << "                     turn a triangle plan (from shipgen-designer) into a blueprint\n";
	out() << "                     (--hull-volume: only the shaped hull's volume, as the designer shows it)\n";
	out() << "  shipgen validate  <design.SoH>\n";
	out() << "  shipgen stats     <design.SoH> [--q N] [--html]   expected stats, berths and materials\n";
	out() << "  shipgen plan-tool <plan.json> <tool> [<json arguments>] [--new]   one of the simple plan tools the\n"
			 "                     designer's MCP server offers an AI (--list: the tools)\n";
	out() << "  shipgen templates\n";
	out() << "  shipgen brief         <template> <file.json>\n";
	out() << "  shipgen building-brief <template> <file.json>\n";
	out() << "  shipgen set-brief      <file.json>\n";
	out() << "  shipgen generate-set   --set <file.json> [--out <dir>]\n";
	out() << "  shipgen mesh-info --model <model file>\n";
	out() << "  shipgen reduce     --model <file.3ds|stl|obj> --faces <n> --out <file>\n";
	out() << "                     [--method quadric|cluster] [--no-repair]\n";
	out() << "  shipgen generate  --model <file.3ds|file.stl> | --hull <design.SoH> | --base <shape>\n";
	out() << "                     --brief <file.json> [--out <dir>] [--texture <file.png|#rrggbb>]...\n";
	out() << "                     [--paint by-face|planar|cylindrical|spherical|keep]\n";
	out() << "                     [--paint-scale <feet>] [--paint-per-part|--paint-single]\n";
	out() << "                     [--name <name>] [--layout decks|spine|blocks|auto]\n";
	out() << "                     [--scale <n>] [--fit <feet>] [--wall <feet>] [--deck <feet>]\n";
	out() << "                     [--decimate <feet>] [--faces <n>]\n";
	out() << "                     [--base none|rectangle|circle|hexagon] [--base-size <w>x<d>]\n";
	out() << "                     [--base-height <feet>] [--base-together|--base-separate]\n";
	out() << "                     [--allow-open-hull]  place rooms in a hull that is not closed (unverified)\n";
	out() << "                     [--ftl none|warp1..warp9|wormhole-p|wormhole-pn|wormhole-pnn]  default wormhole-p\n";
	out() << "                     [--maneuver gravity|rocket]  the maneuver drive (default gravity)\n";
	out() << "                     [--keep-axes]  do not turn a hull that is longer along X (the game's fore is +Y)\n";
	out() << "                     [--station]  a space station: built in space, no FTL drive (experimental)\n";
	out() << "  shipgen generate-building --brief <file.json> [--out <dir>] [--name <name>]\n";
	out() << "  shipgen plan-sketch <plan.json> <picture.png> [--yaw <degrees>] [--pitch <degrees>] [--size 640x420]\n";
	out() << "  shipgen generate-plan <plan.json> [--kind building|ship] [--style <key>] [--purpose <template>] [--seed <n>]\n"
			 "                    [--length <ft>] [--width <ft>] [--decks <n>] [--towers <n>] [--wings <n>] [--look <look>]\n"
			 "                    [--console <bridge style>] [--tries <n>] [--builds <n>]  a plan from a seed, a style and a\n"
			 "                    purpose; --list: the styles. Ships: [--bays none|ground|fighters|both] vehicle bays\n"
			 "                    (else the style's), [--launchers] fighter launchers and a recovery runway,\n"
			 "                    [--screens none|few|many] media screens on a building (else the style's),\n"
			 "                    [--no-transporter] [--no-sick-bay] [--no-weapons] [--no-turrets] [--no-shields] without them; [--no-signs]\n"
			 "                    without direction signs and deck plans;\n"
			 "                    --no-scale: a length or width set stretches the hull, the style's parts keep their size\n";
	out() << "                     [--layout grid|corridor|auto] [--model <file>] [--fit <feet>]\n";
	out() << "                     [--texture <file.png|#rrggbb>]... [--paint <mode>] [--paint-scale <feet>]\n";
	out() << "                     [--scale <n>] [--faces <n>]\n";
	out() << "                     [--base none|rectangle|circle|hexagon] [--base-size <w>x<d>]\n";
	out() << "                     [--base-height <feet>] [--base-together|--base-separate]\n";
	out() << "\n";
	out() << "  The shape of the model:\n";
	out() << "    --preset <name>       put the model into a named look\n";
	out() << "    --taper <n>            how wide it is at the top\n";
	out() << "    --taper-bottom <n>     how wide it is at the bottom\n";
	out() << "    --twist <degrees>      how far it turns about its axis\n";
	out() << "    --repeat <n>           copies around a circle\n";
	out() << "    --repeat-radius <n>    how far apart the copies are\n";
	out() << "    --stack <n>            copies on top of each other\n";
	out() << "    --noise <n>            how rough the surface is\n";
	out() << "    --noise-scale <n>      how big the lumps are\n";
	out() << "    --stretch <n>          how tall it is\n";
	out() << "    --seed <n>             the seed for the roughness\n";
	out() << "    --vary <n>             make this many, each one a little different\n";
	out() << "\n";
	out() << "  The named looks:\n";
	out() << "    as-is spire obelisk column flared spiral spiral-cluster\n";
	out() << "    cathedral ring tower rough wide\n";
	out() << flush;
}

//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|
// Taking a model down to a number of faces.

int cmdReduce(const QStringList& args)
{
	QStringList modelFiles;
	QString outFile;
	int faces = 5000;
	QString method = "quadric";
	bool repair = true;

	for(int i = 0; i < args.size(); ++i)
	{
		const QString& a = args.at(i);
		const bool hasNext = (i + 1) < args.size();
		if(a == "--model" && hasNext)			modelFiles << args.at(++i);
		else if(a == "--faces" && hasNext)	faces = args.at(++i).toInt();
		else if(a == "--out" && hasNext)		outFile = args.at(++i);
		else if(a == "--method" && hasNext)	method = args.at(++i);
		else if(a == "--no-repair")		repair = false;
		else
		{
			err() << "unknown or incomplete option: " << a << "\n";
			return 2;
		}
	}
	if(modelFiles.isEmpty())
	{
		err() << "--model is required\n";
		return 2;
	}
	if(outFile.isEmpty())
	{
		err() << "--out is required\n";
		return 2;
	}

	SimplifyMethod how = SimplifyMethod::Quadric;
	if(method == "cluster")
		how = SimplifyMethod::Cluster;
	else if(method != "quadric")
	{
		err() << "unknown method: " << method << " (use quadric or cluster)\n";
		return 2;
	}

	// Read every file.
	AuScTriList all;
	for(const QString& fileName : modelFiles)
	{
		AuScTriList tris;
		QString error;
		if(!LoadMeshFile(fileName, tris, error))
		{
			err() << error << "\n";
			return 1;
		}
		out() << fileName << ": " << tris.size() << " faces\n";
		all.append(tris);
	}

	// A model that is not closed cannot be measured, so the holes are closed
	// and the windings put right before anything else happens.
	if(repair)
	{
		const MeshReport before = InspectMesh(all);
		if(!before.windingsAgree)
		{
			all = FixWindings(all);
			out() << "turned the triangles that were the wrong way round\n";
		}
		if(before.loose > 0)
		{
			all = FillHoles(all);
			const MeshReport after = InspectMesh(all);
			out() << "closed " << before.loose << " loose edge(s), " << after.loose << " left\n";
		}
	}

	// Thin it out.
	QElapsedTimer timer;
	timer.start();
	AuScTriList reduced = SimplifyMesh(all, faces, how);

	// Thinning a model out can open holes in it, so they are closed again.
	if(repair)
	{
		const MeshReport before = InspectMesh(reduced);
		if(before.loose > 0)
		{
			reduced = FillHoles(reduced);
			const MeshReport after = InspectMesh(reduced);
			out() << "closed " << before.loose << " hole(s) that the thinning opened, "
				  << after.loose << " left\n";
		}
	}
	const qint64 ms = timer.elapsed();

	// Write it out.
	QString error;
	if(!SaveMeshFile(outFile, reduced, error))
	{
		err() << error << "\n";
		return 1;
	}

	out() << "kept " << reduced.size() << " faces out of " << all.size() << " in " << ms << " ms\n";
	out() << "wrote " << outFile << "\n";
	out() << flush;
	return 0;
}

// Looking at a model.

int cmdMeshInfo(const QStringList& args)
{
	QStringList modelFiles;
	for(int i = 0; i < args.size(); ++i)
	{
		const QString& a = args.at(i);
		if(a == "--model" && i + 1 < args.size())
			modelFiles << args.at(++i);
		else
		{
			err() << "unknown or incomplete option: " << a << "\n";
			return 2;
		}
	}
	if(modelFiles.isEmpty())
	{
		err() << "--model is required\n";
		return 2;
	}

	AuScTriList all;
	for(const QString& fileName : modelFiles)
	{
		AuScTriList tris;
		QString error;
		if(!LoadMeshFile(fileName, tris, error))
		{
			err() << error << "\n";
			return 1;
		}
		all.append(tris);
	}

	const MeshReport report = InspectMesh(all);
	AuPoint min, max;
	MeshExtents(all, min, max);

	out() << "triangles      : " << report.triangles << "\n";
	out() << "vertices       : " << report.vertices << "\n";
	out() << "size           : " << (max.x - min.x) << " x " << (max.y - min.y) << " x " << (max.z - min.z) << "\n";
	out() << "edges          : " << report.edges << "\n";
	out() << "loose edges    : " << report.loose << (report.loose ? "  (the model has holes in it)" : "  (the model is closed)") << "\n";
	out() << "no area        : " << report.degenerate << "\n";
	out() << "duplicates     : " << report.duplicate << "\n";
	out() << "windings       : " << (report.windingsAgree ? "all the same way round" : "some of them are the wrong way round") << "\n";
	const MeshSolidity solid = AuditSolidity(all);
	out() << "solid          : "
			<< (solid.Closed() ? QString("yes, closed")
					: QString("no (%1 open, %2 thick, %3 folded edge(s))")
						.arg(solid.openEdges).arg(solid.thickEdges).arg(solid.foldedEdges))
			<< "\n";
	out() << flush;
	return 0;
}

// Making a set of buildings.

int cmdGenerateSet(const QStringList& args)
{
	QString setFile, outDir;
	for(int i = 0; i < args.size(); ++i)
	{
		const QString& a = args.at(i);
		const bool hasNext = (i + 1) < args.size();
		if(a == "--set" && hasNext)			setFile = args.at(++i);
		else if(a == "--out" && hasNext)	outDir = args.at(++i);
		else
		{
			err() << "unknown or incomplete option: " << a << "\n";
			return 2;
		}
	}
	if(setFile.isEmpty())
	{
		err() << "--set is required\n";
		return 2;
	}
	if(outDir.isEmpty())
		outDir = ".";
	QDir().mkpath(outDir);

	BuildingSet set;
	QString error;
	if(!LoadBuildingSet(setFile, set, error))
	{
		err() << error << "\n";
		return 1;
	}

	const BuildingSetResult result = GenerateBuildingSet(set, outDir);
	for(const QString& w : result.warnings)
		out() << "  warning         : " << w << "\n";
	for(const QString& e : result.errors)
		out() << "  ERROR           : " << e << "\n";
	out() << "Built " << result.built << " blueprint(s):\n";
	for(const QString& f : result.fileNames)
		out() << "  " << f << "\n";
	out() << flush;
	return result.errors.isEmpty() ? 0 : 1;
}

int cmdSetBrief(const QStringList& args)
{
	if(args.isEmpty())
	{
		err() << "usage: shipgen set-brief <file.json>\n";
		return 2;
	}
	BuildingSet set;
	set.name = "Aetherite Buildings";
	set.fit = 397;
	set.maxFaces = 5000;

	BuildingSetEntry entry;
	entry.templateKey = "capitol";
	entry.shapeKey = "cathedral";
	entry.name = "Crystal Capitol";
	set.buildings << entry;

	entry.templateKey = "arena";
	entry.shapeKey = "spiral";
	entry.name = "Spiral Arena";
	set.buildings << entry;

	entry.templateKey = "office_block";
	entry.shapeKey = "tower";
	entry.name = "Crystal Tower";
	entry.variations = 2;
	set.buildings << entry;

	QString error;
	if(!SaveBuildingSet(args.first(), set, error))
	{
		err() << error << "\n";
		return 1;
	}
	out() << "wrote " << args.first() << "\n";
	out() << flush;
	return 0;
}

} // namespace

int main(int argc, char* argv[])
{
	// The engine keeps a ship's parts in a QHash and cuts them in its order, and
	// Qt picks a new order for every run. A fixed order makes the same plan build
	// to the same blueprint.
	qSetGlobalQHashSeed(0);

	// The engine's obstruction-cache warning does not apply to an offline
	// tool; see logging.h. Everything else is reported as usual.
	InstallShipgenMessageHandler();

	QCoreApplication app(argc, argv);
	const QStringList args = app.arguments();

	// The engine's report and design code reaches for the global data object.
	// It is normally created by the game client, so make a bare one here.
	static DgData g_data;
	if(!gp_AuGlobal)
		gp_AuGlobal = new AuGlobal("Shipgen", "Hazeron Freehold", AuGlobal::WebCGI, &g_data);
	InstallIndustryTable(&g_data);

	if(args.size() < 2)
	{
		usage();
		return 2;
	}

	const QString command = args.at(1);
	const QStringList rest = args.mid(2);

	if(command == "--version" || command == "version")
	{
		out() << "shipgen " SHIPGEN_VERSION "\n";
		return 0;
	}

	if(command == "inspect")			return cmdInspect(rest);
	if(command == "model-hull-volume")	return cmdModelHullVolume(rest);
	if(command == "hull-volume-check")	return cmdHullVolumeCheck(rest);
	if(command == "audit")				return cmdAudit(rest);
	if(command == "displays")			return cmdDisplays(rest);
	if(command == "facing-check")		return cmdFacingCheck(rest);
	if(command == "path-check")			return cmdPathCheck(rest);
	if(command == "tris")				return cmdTris(rest);
	if(command == "proctex")			return cmdProcTex(rest);
	if(command == "texcompress")		return cmdTexCompress(rest);
	if(command == "resave")				return cmdResave(rest);
	if(command == "decal")				return cmdDecal(rest);
	if(command == "parts")				return cmdParts(rest);
	if(command == "cut")				return cmdCut(rest);
	if(command == "faces")				return cmdFaces(rest);
	if(command == "sight")				return cmdSight(rest);
	if(command == "walk")				return cmdWalk(rest);
	if(command == "probe")				return cmdProbe(rest);
	if(command == "effects")			return cmdEffects(rest);
	if(command == "crew-check")			return cmdCrewCheck(rest);
	if(command == "window-check")		return cmdWindowCheck(rest);
	if(command == "view-check")			return cmdViewCheck(rest);
	if(command == "door-check")			return cmdDoorCheck(rest);
	if(command == "kit")				return cmdKit(rest);
	if(command == "plan-example")		return cmdPlanExample(rest);
	if(command == "plan-flip")			return cmdPlanFlip(rest);
	if(command == "plan-from-model")	return cmdPlanFromModel(rest);
	if(command == "plan-from-blueprint")	return cmdPlanFromBlueprint(rest);
	if(command == "build-plan")			return cmdBuildPlan(rest);
	if(command == "validate")			return cmdValidate(rest);
	if(command == "stats")				return cmdStats(rest);
	if(command == "plan-tool")			return cmdPlanTool(rest);
	if(command == "templates")			return cmdTemplates();
	if(command == "brief")				return cmdBrief(rest);
	if(command == "building-brief")	return cmdBuildingBrief(rest);
	if(command == "generate")			return cmdGenerate(rest);
	if(command == "generate-building")	return cmdGenerateBuilding(rest);
	if(command == "generate-plan")		return cmdGeneratePlan(rest);
	if(command == "plan-sketch")		return cmdPlanSketch(rest);
	if(command == "generate-set")		return cmdGenerateSet(rest);
	if(command == "reduce")			return cmdReduce(rest);
	if(command == "mesh-info")		return cmdMeshInfo(rest);
	if(command == "set-brief")			return cmdSetBrief(rest);
	if(command == "help" || command == "--help" || command == "-h")
	{
		usage();
		return 0;
	}

	err() << "unknown command: " << command << "\n";
	usage();
	return 2;
}
