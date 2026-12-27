//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|
// shipgen - the inside of a closed cockpit under a canopy (see cockpit.h).
//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|

#include "cockpit.h"

#include <QLineF>
#include <QList>
#include <QMap>
#include <QPointF>
#include <QSet>
#include <QVector>
#include <algorithm>
#include <cmath>

#include "audesign.h"
#include "auscface.h"
#include "auscparts.h"
#include "view.h"

namespace {

// Where the plane at 'level' along 'axis' cuts the triangles, in the other
// two coordinates.
QList<QLineF> Section(const AuScTriList& tris, int axis, double level)
{
	auto along = [axis](const AuPoint& p) { return axis == 0 ? p.x : axis == 1 ? p.y : p.z; };
	auto flat = [axis](const AuPoint& p) {
		return axis == 0 ? QPointF(p.y, p.z) : axis == 1 ? QPointF(p.x, p.z) : QPointF(p.x, p.y);
	};
	QList<QLineF> lines;
	for(const AuScTri& t : tris)
	{
		const AuPoint v[3] = { AuPoint(t.V0()), AuPoint(t.V1()), AuPoint(t.V2()) };
		QList<QPointF> at;
		for(int i = 0; i < 3; ++i)
		{
			const AuPoint& a = v[i];
			const AuPoint& b = v[(i + 1) % 3];
			const double da = along(a) - level, db = along(b) - level;
			if((da > 0) != (db > 0))
				at << flat(a + (b - a) * (da / (da - db)));
		}
		if(at.size() == 2)
			lines << QLineF(at.at(0), at.at(1));
	}
	return lines;
}

// The area inside 'in' (outlines, inside by the even-odd rule) and outside
// every one of 'out', within 'clip', in strips across x: quads of four points.
QList<QVector<QPointF> > Fill(const QList<QLineF>& in, const QList<QList<QLineF> >& out, const QRectF& clip)
{
	QList<QLineF> all = in;
	for(const QList<QLineF>& o : out)
		all += o;
	QList<double> cuts { clip.top(), clip.bottom() };
	for(const QLineF& l : all)
		for(const QPointF& p : { l.p1(), l.p2() })
			if(p.y() > clip.top() && p.y() < clip.bottom() && p.x() > clip.left() - 1 && p.x() < clip.right() + 1)
				cuts << p.y();
	// Where outlines cross each other.
	for(const QLineF& a : in)
		for(const QList<QLineF>& o : out)
			for(const QLineF& b : o)
			{
				QPointF at;
#if QT_VERSION >= QT_VERSION_CHECK(5, 14, 0)
				if(a.intersects(b, &at) == QLineF::BoundedIntersection && at.y() > clip.top() && at.y() < clip.bottom())
#else
				if(a.intersect(b, &at) == QLineF::BoundedIntersection && at.y() > clip.top() && at.y() < clip.bottom())
#endif
					cuts << at.y();
			}
	std::sort(cuts.begin(), cuts.end());
	QList<double> rows;
	for(double c : cuts)
		if(rows.isEmpty() || c - rows.last() > .04)
			rows << c;
	QList<QVector<QPointF> > quads;
	for(int r = 0; r + 1 < rows.size(); ++r)
	{
		const double y0 = rows.at(r), y1 = rows.at(r + 1), mid = (y0 + y1) / 2 + 1e-7;
		struct Cross { double x; int set; QLineF line; };
		QVector<Cross> crossings;
		auto add = [&](const QList<QLineF>& lines, int set) {
			for(const QLineF& l : lines)
				if((l.y1() > mid) != (l.y2() > mid))
					crossings << Cross{ l.x1() + (l.x2() - l.x1()) * (mid - l.y1()) / (l.y2() - l.y1()), set, l };
		};
		add(in, 0);
		// A hole in the hull on this strip (a doorway): inside is not known.
		if(crossings.size() % 2)
			continue;
		for(int o = 0; o < out.size(); ++o)
			add(out.at(o), o + 1);
		std::sort(crossings.begin(), crossings.end(), [](const Cross& a, const Cross& b) { return a.x < b.x; });
		auto xAt = [&](const QLineF& l, double y) {
			const double x = l.x1() + (l.x2() - l.x1()) * (y - l.y1()) / (l.y2() - l.y1());
			return qBound(qMin(l.x1(), l.x2()), x, qMax(l.x1(), l.x2()));
		};
		QVector<bool> inside(out.size() + 1, false);
		for(int i = 0; i + 1 < crossings.size(); ++i)
		{
			inside[crossings.at(i).set] = !inside.at(crossings.at(i).set);
			bool filled = inside.at(0);
			for(int o = 1; o < inside.size() && filled; ++o)
				filled = !inside.at(o);
			if(!filled || crossings.at(i + 1).x - crossings.at(i).x < .02)
				continue;
			const QLineF& a = crossings.at(i).line;
			const QLineF& b = crossings.at(i + 1).line;
			const double l = clip.left(), h = clip.right();
			const QPointF q[4] = { QPointF(qBound(l, xAt(a, y0), h), y0), QPointF(qBound(l, xAt(b, y0), h), y0),
					QPointF(qBound(l, xAt(b, y1), h), y1), QPointF(qBound(l, xAt(a, y1), h), y1) };
			// Slivers show nothing and only end up in the hull's skin.
			if(q[1].x() - q[0].x() + q[2].x() - q[3].x() < .3)
				continue;
			quads << QVector<QPointF>{ q[0], q[1], q[2], q[3] };
		}
	}
	return quads;
}

// Two triangles, seen from the side 'normal' points to (clockwise there).
int AddQuad(AuScFaceList& faces, const AuScFace& look, const AuPoint (&p)[4], const AuPoint& normal)
{
	int added = 0;
	for(int k = 1; k <= 2; ++k)
	{
		AuPoint a = p[0], b = p[k], c = p[k + 1];
		const AuPoint n = (c - a).Cross(b - a);
		if(n.Length() < 1e-4)
			continue;
		if(n.Dot(normal) < 0)
			std::swap(b, c);
		AuScFaceTri tri(look, AuScPoint(a, 0.f, 0.f, normal), AuScPoint(b, 0.f, 0.f, normal), AuScPoint(c, 0.f, 0.f, normal));
		faces.AddFace(tri);
		++added;
	}
	return added;
}

// How far along unit 'd' from 'o' the triangle is met, or a negative number.
double Meets(const AuPoint& o, const AuPoint& d, const AuPoint& a, const AuPoint& b, const AuPoint& c)
{
	const AuPoint e1 = b - a, e2 = c - a, p = d.Cross(e2);
	const double det = e1.Dot(p);
	if(fabs(det) < 1e-12)
		return -1;
	const AuPoint s = o - a;
	const double u = s.Dot(p) / det;
	if(u < 0 || u > 1)
		return -1;
	const AuPoint q = s.Cross(e1);
	const double v = d.Dot(q) / det;
	return v < 0 || u + v > 1 ? -1 : e2.Dot(q) / det;
}

} // namespace

CockpitShell CloseCockpit(AuDesign& design, const QString& group, double eyeAboveSeat)
{
	CockpitShell shell;
	AuScParts& parts = design.Parts();
	const StationView* pilot = 0;
	const QList<StationView> views = CheckStationViews(parts, eyeAboveSeat);
	for(const StationView& v : views)
		if(v.type.contains("Helm"))
		{
			pilot = &v;
			break;
		}
	quint16 roomId = 0, windowId = 0;
	const AuScPart* voidPart = 0;
	QList<quint16> hulls;
	QList<const AuScPart*> doorways;
	for(AuScParts::const_iterator it = parts.constBegin(); it != parts.constEnd(); ++it)
	{
		const AuScPart* p = it.value();
		if(!p || p->IsOmitted())
			continue;
		if(p->IsRoomVoid() || p->IsHullVoid())
		{
			if(p->AssociatedPartId())
				doorways << p;
			else if(p->IsRoomVoid() && p->GroupName() == group && !voidPart)
				voidPart = p;
		}
		else if(p->IsRoomMesh())
		{
			if(p->GroupName() == group && !roomId)
				roomId = it.key();
		}
		else if(p->IsWindow())
		{
			if(p->GroupName() == group)
			{
				AuPoint mn, mx, wmn, wmx;
				p->ModelExtents(mn, mx);
				if(windowId)
					parts.value(windowId)->ModelExtents(wmn, wmx);
				if(!windowId || mx.z > wmx.z)
					windowId = it.key();
			}
		}
		else if(p->IsHullMesh() && p->GroupName() != "Frame")
			hulls << it.key();
	}
	if(!pilot || !roomId || !windowId || !voidPart || hulls.isEmpty())
		return shell;
	// Ahead along one axis (a seat turned some other way is left alone).
	const int axis = fabs(pilot->facing.x) > .9 ? 0 : fabs(pilot->facing.y) > .9 ? 1 : 2;
	if(axis == 2)
		return shell;
	const double way = (axis == 0 ? pilot->facing.x : pilot->facing.y) > 0 ? 1 : -1;
	auto along = [&](const AuPoint& p) { return (axis == 0 ? p.x : p.y) * way; };

	// The walls' tops ahead of the seat and beside it.
	AuPoint vmn, vmx;
	voidPart->ModelExtents(vmn, vmx);
	AuScFaceList roomFaces;
	parts.value(roomId)->Faces(roomFaces);
	const AuScFace* look = 0;
	double top = 1e30;
	const double front = qMax(along(vmn), along(vmx)), back = qMin(along(vmn), along(vmx));
	{
		double frontTop = -1e30;
		for(const AuScFace* f : roomFaces)
		{
			AuPoint n = f->FaceNormal();
			if(n.Length() < 1e-9)
				continue;
			n.Unit();
			if(fabs(n.z) > .5 || along(f->FaceLocation()) < front - 1.5)
				continue;
			for(int v = 0; v < f->VertexCount(); ++v)
				frontTop = qMax(frontTop, AuPoint(f->Vertex(v)).z);
			if(!look)
				look = f;
		}
		if(look)
			top = frontTop;
	}
	if(!look || top > pilot->eye.z)
		return shell;

	// Glass: what of the hull is seen from inside ahead of the pilot above
	// the walls. What lies behind it is looked for again.
	struct Tri { AuPoint a, b, c, out; quint16 part; int face; };
	QVector<Tri> tris;
	for(quint16 id : hulls)
	{
		AuScFaceList faces;
		parts.value(id)->Faces(faces);
		for(int i = 0; i < faces.size(); ++i)
		{
			AuScTriList list;
			faces.at(i)->Triangles(list);
			for(const AuScTri& t : list)
				tris << Tri{ AuPoint(t.V0()), AuPoint(t.V1()), AuPoint(t.V2()), t.Normal(), id, i };
		}
	}
	QMap<quint16, QSet<int> > take;
	const AuPoint ahead = pilot->facing, side(-ahead.y, ahead.x, 0);
	for(int round = 0; round < 4; ++round)
	{
		int more = 0;
		for(double lift : { -.3, 0.0, .3 })
		{
			AuPoint eye = pilot->eye;
			eye.z = qMax(top + .1, eye.z + lift);
			for(double pitch = -6; pitch <= 45; pitch += 1.5)
				for(double yaw = -50; yaw <= 50; yaw += 2)
				{
					const double p = pitch * M_PI / 180, y = yaw * M_PI / 180;
					const AuPoint d = (ahead * cos(y) + side * sin(y)) * cos(p) + AuPoint(0, 0, sin(p));
					double best = 25;		// Not the far end of a long nose.
					int hit = -1;
					for(int i = 0; i < tris.size(); ++i)
					{
						const Tri& t = tris.at(i);
						const double at = Meets(eye, d, t.a, t.b, t.c);
						if(at > 1e-3 && at < best && !take.value(t.part).contains(t.face))
						{
							best = at;
							hit = i;
						}
					}
					if(hit < 0 || tris.at(hit).out.Dot(d) <= 0 || eye.z + d.z * best < top + .02)
						continue;
					take[tris.at(hit).part].insert(tris.at(hit).face);
					++more;
				}
		}
		if(!more)
			break;
	}
	for(quint16 id : hulls)
	{
		AuScFaceList faces, kept, glass;
		parts.value(id)->Faces(faces);
		if(!take.contains(id))
			continue;
		for(int i = 0; i < faces.size(); ++i)
			(take.value(id).contains(i) ? glass : kept).AddFace(*faces.at(i));
		// The glass's own look, not the hull's.
		AuScFaceList panes, all;
		parts.value(windowId)->Faces(panes);
		if(panes.isEmpty())
			continue;
		all.AddFaces(panes);
		for(const AuScFace* f : glass)
		{
			AuScTriList list;
			f->Triangles(list);
			for(const AuScTri& t : list)
			{
				all.AddFace(AuScFaceTri(*panes.at(0), t.V0(), t.V1(), t.V2()));
				++shell.glass;
			}
		}
		parts.value(id)->SetFaces(kept);
		parts.value(windowId)->SetFaces(all);
	}
	AuScTriList solid;		// The hull with its glass, each face once: closed.
	for(quint16 id : hulls)
	{
		AuScFaceList faces;
		parts.value(id)->Faces(faces);
		faces.Triangles(solid);
	}
	for(AuScParts::const_iterator it = parts.constBegin(); it != parts.constEnd(); ++it)
		if(it.value() && it.value()->IsWindow() && it.value()->GroupName() == group)
		{
			AuScFaceList faces;
			it.value()->Faces(faces);
			faces.Triangles(solid);
		}

	// Overlapping pieces of hull can fool a section's in and out: a piece is
	// kept when most of three skew rays from it say it is inside.
	auto within = [&solid](const AuPoint (&p)[4]) {
		const AuPoint mid = (p[0] + p[1] + p[2] + p[3]) * .25;
		for(int i = 0; i < 4; ++i)
		{
			const AuPoint at = p[i] + (mid - p[i]) * .1;
			int in = 0;
			for(const AuPoint& d : { AuPoint(.031, .047, .998), AuPoint(.997, .053, .041), AuPoint(.043, -.996, .037) })
			{
				int met = 0;
				for(const AuScTri& t : solid)
					if(Meets(at, d, AuPoint(t.V0()), AuPoint(t.V1()), AuPoint(t.V2())) > 0)
						++met;
				in += met % 2;
			}
			if(in < 2)
				return false;
		}
		return true;
	};

	// The bulkhead right behind the room, or where the glass ends when the
	// room runs on further back under its ceiling.
	double glassBack = 1e30;
	{
		AuScFaceList panes;
		parts.value(windowId)->Faces(panes);
		for(const AuScFace* f : panes)
			for(int v = 0; v < f->VertexCount(); ++v)
				glassBack = qMin(glassBack, along(AuPoint(f->Vertex(v))));
	}
	const double rear = qMax(back - .03, glassBack + .03), level = top - .013;
	const double sideMin = (axis == 0 ? vmn.y : vmn.x) - 12, sideMax = (axis == 0 ? vmx.y : vmx.x) + 12;
	AuScFaceList made;
	{
		const QList<QVector<QPointF> > quads = Fill(Section(solid, axis, rear * way), QList<QList<QLineF> >(),
				QRectF(QPointF(sideMin, level), QPointF(sideMax, vmx.z + 40)));
		for(const QVector<QPointF>& q : quads)
		{
			AuPoint p[4];
			for(int i = 0; i < 4; ++i)
				p[i] = axis == 0 ? AuPoint(rear * way, q[i].x(), q[i].y()) : AuPoint(q[i].x(), rear * way, q[i].y());
			if(within(p))
				shell.bulkhead += AddQuad(made, *look, p, ahead);
		}
	}
	// The ledge, round the room and clear of the doorways.
	{
		AuScTriList room;
		AuScFaceList faces;
		voidPart->Faces(faces);
		faces.Triangles(room);
		QList<QList<QLineF> > out { Section(room, 2, qMin(level, vmx.z - .05)) };
		for(const AuScPart* door : doorways)
		{
			AuPoint mn, mx;
			door->ModelExtents(mn, mx);
			if(!door->IsRoomVoid() || mn.z > level || mx.z < level)
				continue;
			const QPointF c[4] = { QPointF(mn.x, mn.y), QPointF(mx.x, mn.y), QPointF(mx.x, mx.y), QPointF(mn.x, mx.y) };
			out << QList<QLineF>{ QLineF(c[0], c[1]), QLineF(c[1], c[2]), QLineF(c[2], c[3]), QLineF(c[3], c[0]) };
		}
		const double a0 = qMin(rear * way, (front + 40) * way), a1 = qMax(rear * way, (front + 40) * way);
		const QRectF clip = axis == 0 ? QRectF(QPointF(a0, sideMin), QPointF(a1, sideMax))
				: QRectF(QPointF(sideMin, a0), QPointF(sideMax, a1));
		for(const QVector<QPointF>& q : Fill(Section(solid, 2, level), out, clip))
		{
			AuPoint p[4];
			for(int i = 0; i < 4; ++i)
				p[i] = AuPoint(q[i].x(), q[i].y(), level);
			if(within(p))
				shell.ledge += AddQuad(made, *look, p, AuPoint(0, 0, 1));
		}
	}
	if(!made.isEmpty())
	{
		AuScMesh mesh;
		mesh.AddFaces(made);
		mesh.SetGroupName(group);
		if(!mesh.IsValid() || !parts.AddPart(mesh))
			shell.ledge = shell.bulkhead = 0;
	}
	return shell;
}
