#include "livedisplay.h"
#include "aubddesign.h"
#include "audesign.h"
#include "consolestyle.h"
#include "triplan.h"
#include "auscparts.h"
#include <QRegularExpression>
#include <algorithm>
#include <cmath>

const QStringList& LiveDisplayKinds()
{
	static const QStringList kinds = { "nav", "ship", "tactical", "status", "ftl", "damage" };
	return kinds;
}

const QStringList& LiveHologramKinds()
{
	static const QStringList kinds = { "navmap", "sensmap", "damagemap" };
	return kinds;
}

QStringList PlacedDisplayKinds()
{
	QStringList kinds = LiveDisplayKinds();
	kinds << LiveViewKind;
	return kinds;
}

QString LiveDisplayMark(const QString& kind, const TriPlan& plan, double lift)
{
	if(kind == LiveViewKind)
		return QString(" #osd1-%1").arg(kind);
	const QString key = plan.StationStyle();
	const int look = IsDeskBridgeStyle(key) ? FindConsoleStyle(key).picture : -1;
	return QString(" #osd1-%1").arg(kind) + (look < 0 ? QString() : QString("-%1%2").arg(look).arg(plan.consoleHolo ? "h" : ""))
			+ (lift > 0 ? QString("-z%1").arg(qBound(1, qRound(lift * 10), 999), 2, 10, QChar('0')) : QString());
}

// The rectangle of the part's unpainted faces; false with the display's
// problem set when they are not one.
static bool ScreenOf(const AuScPart& part, LiveDisplay& d)
{
	AuScFaceList faces;
	part.Faces(faces);
	QList<AuPoint> points;
	double area = 0, largest = 0;
	for(const AuScFace* f : faces)
	{
		if(f->IsPainted() || f->VertexCount() != 3)
			continue;
		const AuPoint a(f->Vertex(0)), b(f->Vertex(1)), c(f->Vertex(2));
		const AuPoint n = (c - a).Cross(b - a);		// Towards the side the game shows.
		const double twice = std::sqrt(n.Dot(n));
		area += twice / 2;
		if(twice > largest)
		{
			largest = twice;
			d.normal = n * (1 / twice);
		}
		points << a << b << c;
	}
	if(largest < 1e-6)
	{
		d.problem = "no pictured faces";
		return false;
	}
	const AuPoint z = std::fabs(d.normal.z) > .99 ? AuPoint(0, 1, 0) : AuPoint(0, 0, 1);
	AuPoint up = z - d.normal * z.Dot(d.normal);
	up = up * (1 / std::sqrt(up.Dot(up)));
	const AuPoint right = up.Cross(d.normal), o = points.first();
	double r0 = 0, r1 = 0, u0 = 0, u1 = 0;
	bool flat = true;
	for(const AuPoint& p : points)
	{
		const AuPoint q = p - o;
		r0 = qMin(r0, q.Dot(right));
		r1 = qMax(r1, q.Dot(right));
		u0 = qMin(u0, q.Dot(up));
		u1 = qMax(u1, q.Dot(up));
		flat = flat && std::fabs(q.Dot(d.normal)) < .02;
	}
	d.ll = o + right * r0 + up * u0;
	d.lr = o + right * r1 + up * u0;
	d.ur = o + right * r1 + up * u1;
	d.ul = o + right * r0 + up * u1;
	d.width = r1 - r0;
	d.height = u1 - u0;
	if(!flat)
		d.problem = "its pictured faces are not in one plane";
	else if(std::fabs(area - d.width * d.height) > .02 * d.width * d.height)
		d.problem = "its pictured faces do not fill one rectangle";
	return d.problem.isEmpty();
}

QList<LiveDisplay> FindLiveDisplays(const AuDesign& design)
{
	static const QRegularExpression mark("#osd(\\d+)-([a-z]+)(?:-(\\d+h?))?(?:-z(\\d{2,3}))?"), old("^Holo Display \\d+$");
	QList<LiveDisplay> found;
	int unmarked = 0;
	const AuScParts& parts = design.Parts();
	QList<quint16> ids = parts.keys();		// The parts are a hash: in the order of their numbers, for the old names.
	std::sort(ids.begin(), ids.end());
	for(quint16 id : ids)
	{
		const AuScPart* p = parts.value(id);
		const bool media = p && p->IsHullMesh() && p->GroupName().contains(QString("#osd1-") + LiveMediaKind);
		if(!p || (p->Type() != AuScPart::Part_Mesh && !media))
			continue;
		LiveDisplay d;
		d.part = id;
		d.name = p->GroupName();
		const QRegularExpressionMatch m = mark.match(d.name);
		if(m.hasMatch())
		{
			d.version = m.captured(1).toInt();
			d.kind = m.captured(2);
			d.style = m.captured(3);
			d.lift = m.captured(4).toInt() / 10.0;
		}
		else if(old.match(d.name).hasMatch())
			d.kind = LiveDisplayKinds().at(unmarked++ % 5);	// (The five there were then.)
		else
			continue;
		if(ScreenOf(*p, d) && d.version > 1)
			d.problem = QString("made for version %1 of the mark").arg(d.version);
		else if(d.problem.isEmpty() && LiveHologramKinds().contains(d.kind))
		{
			if(d.normal.z < .99)
				d.problem = "a hologram's pad has to be level and face up";
		}
		else if(d.problem.isEmpty() && d.kind == LiveMediaKind)
		{
			if(!dynamic_cast<const AuBdDesign*>(&design))
				d.problem = "a media screen is for buildings";
		}
		else if(d.problem.isEmpty() && d.kind != LiveViewKind && !LiveDisplayKinds().contains(d.kind))
			d.problem = "not a kind this version knows";
		found << d;
	}
	return found;
}
