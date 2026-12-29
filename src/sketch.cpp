//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|
// shipgen - a simplified picture of a plan (sketch.h).
//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|

#include "sketch.h"

#include <QMap>
#include <algorithm>
#include <cmath>
#include <limits>

#include "pieceparts.h"
#include "pieces.h"

PlanSketch MakePlanSketch(const TriPlan& plan)
{
	PlanSketch out;
	const int W = plan.Width(), D = plan.Depth(), decks = plan.Decks();
	QMap<int, double> area;		// Palette entry to square feet seen.
	auto entry = [&](int i) { return i >= 0 && i < plan.palette.size() ? plan.palette.at(i) : PlanPaint(); };
	QVector<QRgb> colours;
	QVector<char> lit;
	for(const PlanPaint& p : plan.palette)
	{
		colours << p.colour.rgb();
		lit << char(p.selfLit > .5f);
	}
	auto add = [&](const QVector3D& a, const QVector3D& b, const QVector3D& c, int paint) {
		SketchFace f;
		f.a = a;
		f.b = b;
		f.c = c;
		const bool known = paint >= 0 && paint < colours.size();
		f.colour = known ? colours.at(paint) : entry(-1).colour.rgb();
		f.lit = known && lit.at(paint);
		out.faces << f;
		area[paint] += QVector3D::crossProduct(b - a, c - a).length() / 2;
	};
	auto quad = [&](const QVector3D& a, const QVector3D& b, const QVector3D& c, const QVector3D& d, int paint) {
		add(a, b, c, paint);
		add(a, c, d, paint);
	};
	auto hull = [&](int d, int cx, int cy, int k) {
		return d >= 0 && d < decks && cx >= 0 && cy >= 0 && cx < W && cy < D && plan.Hull(TriRef(d, cx, cy, k));
	};
	auto at = [&](double x, double y, double z) {
		const QPointF q = plan.CellPointToWorld(x, y);
		return QVector3D(float(q.x()), float(q.y()), float(z));
	};
	// The hull's slanted sides are straight lines (PlanLine), the triangles
	// steps just inside them: a side's corners go out onto the line.
	auto onLine = [&](int deck, const QPointF& p) {
		for(const PlanLine& l : plan.lines)
		{
			if(deck < l.deck0 || deck > l.deck1)
				continue;
			const double dx = l.x1 - l.x0, dy = l.y1 - l.y0, len = std::hypot(dx, dy);
			if(len < 1e-6)
				continue;
			const double along = ((p.x() - l.x0) * dx + (p.y() - l.y0) * dy) / len;
			const double off = ((p.x() - l.x0) * dy - (p.y() - l.y0) * dx) / len;
			if(along >= -.01 && along <= len + .01 && std::fabs(off) < 1.01)
				return QPointF(l.x0 + dx * along / len, l.y0 + dy * along / len);
		}
		return p;
	};
	// A cell's corners, going round: triangle k has the edge from k to k + 1.
	const int px[4] = { 0, 1, 1, 0 }, py[4] = { 0, 0, 1, 1 };
	const int nx[4] = { 0, 1, 0, -1 }, ny[4] = { -1, 0, 1, 0 };
	for(int d = 0; d < decks; ++d)
	{
		const double z0 = plan.DeckFloor(d), z1 = plan.DeckFloor(d + 1);
		// Its top (up 1) and its underside (up 0), where no deck covers it.
		for(int up = 0; up < 2; ++up)
		{
			const int other = up ? d + 1 : d - 1;
			const double z = up ? z1 : z0;
			for(int cy = 0; cy < D; ++cy)
				for(int cx = 0; cx < W; ++cx)
				{
					// The paint of a cell that is open all over in one colour, else -1.
					auto whole = [&](int x) {
						const int paint = x < W ? plan.Paint(TriRef(d, x, cy, 0)) : -1;
						for(int k = 0; k < 4 && x < W; ++k)
							if(!hull(d, x, cy, k) || hull(other, x, cy, k) || plan.Paint(TriRef(d, x, cy, k)) != paint)
								return -1;
						return paint;
					};
					const int paint = whole(cx);
					if(paint >= 0)
					{
						int end = cx + 1;
						while(end < W && whole(end) == paint)
							++end;
						quad(at(cx, cy, z), at(end, cy, z), at(end, cy + 1, z), at(cx, cy + 1, z), paint);
						cx = end - 1;
						continue;
					}
					for(int k = 0; k < 4; ++k)
						if(hull(d, cx, cy, k) && !hull(other, cx, cy, k))
							add(at(cx + px[k], cy + py[k], z), at(cx + px[(k + 1) % 4], cy + py[(k + 1) % 4], z),
									at(cx + .5, cy + .5, z), plan.Paint(TriRef(d, cx, cy, k)));
				}
		}
		// Its sides: the edges with hull on one side only.
		for(int cy = 0; cy < D; ++cy)
			for(int cx = 0; cx < W; ++cx)
				for(int k = 0; k < 4; ++k)
				{
					if(!hull(d, cx, cy, k))
						continue;
					const int paint = plan.Paint(TriRef(d, cx, cy, k)), n = (k + 1) % 4;
					auto wall = [&](double xa, double ya, double xb, double yb) {
						const QPointF a = onLine(d, QPointF(xa, ya)), b = onLine(d, QPointF(xb, yb));
						quad(at(a.x(), a.y(), z0), at(b.x(), b.y(), z0), at(b.x(), b.y(), z1), at(a.x(), a.y(), z1), paint);
						// The top and the underside, out to the line.
						if(a != QPointF(xa, ya) || b != QPointF(xb, yb))
							for(double z : { z0, z1 })
								quad(at(xa, ya, z), at(xb, yb, z), at(b.x(), b.y(), z), at(a.x(), a.y(), z), paint);
					};
					if(!hull(d, cx + nx[k], cy + ny[k], (k + 2) % 4))
						wall(cx + px[k], cy + py[k], cx + px[n], cy + py[n]);
					if(!hull(d, cx, cy, n))
						wall(cx + px[n], cy + py[n], cx + .5, cy + .5);
					if(!hull(d, cx, cy, (k + 3) % 4))
						wall(cx + px[k], cy + py[k], cx + .5, cy + .5);
				}
	}
	// The top of the hull under a point, as the build finds where a piece
	// stands (planbuild.cpp, OutdoorStandAt).
	auto standAt = [&](int d, double x, double y) {
		const int cx = int(std::floor(x)), cy = int(std::floor(y));
		const double u = x - cx - .5, v = y - cy - .5;
		const int k = std::fabs(u) > std::fabs(v) ? (u > 0 ? int(TRI_E) : int(TRI_W)) : (v > 0 ? int(TRI_N) : int(TRI_S));
		if(hull(d - 1, cx, cy, k))
			return plan.DeckFloor(d);
		return plan.IsBuilding() && d == 0 ? 0.0 : plan.DeckFloor(d);
	};
	for(const PlanPiece& raw : plan.pieces)
	{
		if(raw.skip || raw.deck < 0 || raw.deck >= decks || !PieceProblem(plan, raw).isEmpty())
			continue;
		const PlanPiece p = PieceFilled(plan, raw);
		QList<QPointF> spots;
		spots << QPointF(p.x, p.y);
		const PiecePick pick = PiecePickOf(p);
		if(pick == PickLine || pick == PickRect)
			spots << QPointF(p.x2, p.y2) << QPointF((p.x + p.x2) / 2, (p.y + p.y2) / 2);
		if(pick == PickRect)
			spots << QPointF(p.x, p.y2) << QPointF(p.x2, p.y);
		const bool part = IsPartKind(p.kind);
		double z = part ? 1e30 : -1e30;
		for(const QPointF& q : spots)
		{
			const double s = p.base == "deck" || p.base == "under" ? plan.DeckFloor(p.deck) : standAt(p.base == "roof" ? p.deck + 1 : p.deck, q.x(), q.y());
			z = part ? qMin(z, s) : qMax(z, s);
		}
		PieceFaces pf = MakePiece(plan, p, z, 0);
		pf.Still();
		auto put = [&](const AuScFaceList& list, int paint, const QColor& own, bool glows) {
			for(const AuScFace* f : list)
				for(int v = 2; v < f->VertexCount(); ++v)
				{
					const AuScPoint a = f->Vertex(0), b = f->Vertex(v - 1), c = f->Vertex(v);
					const QVector3D va(a.x, a.y, a.z), vb(b.x, b.y, b.z), vc(c.x, c.y, c.z);
					if(paint >= 0)
						add(va, vb, vc, paint);
					else
					{
						SketchFace s;
						s.a = va;
						s.b = vb;
						s.c = vc;
						s.colour = own.rgb();
						s.lit = glows;
						out.faces << s;
					}
				}
		};
		const bool tinted = p.tint >= 0 && p.tint < plan.palette.size();
		auto tint = [&](const QColor& own) { return tinted ? plan.palette.at(p.tint).colour : own; };
		put(pf.structure, p.paint, QColor(), false);
		put(pf.trim, p.trim, QColor(62, 66, 72), false);
		put(pf.glass, -1, tint(QColor(190, 225, 235)), false);
		put(pf.crystal, -1, tint(QColor(150, 225, 255)), true);
		put(pf.light, -1, tint(QColor(255, 236, 190)), true);
		if(tinted && !pf.light.empty())
			area[p.tint] += 1;		// Named, though it is a small thing.
	}
	if(!out.faces.isEmpty())
	{
		out.low = out.high = out.faces.first().a;
		for(const SketchFace& f : out.faces)
			for(const QVector3D* v : { &f.a, &f.b, &f.c })
				for(int i = 0; i < 3; ++i)
				{
					out.low[i] = qMin(out.low[i], (*v)[i]);
					out.high[i] = qMax(out.high[i], (*v)[i]);
				}
	}
	double all = 0;
	for(double a : area)
		all += a;
	for(auto it = area.constBegin(); it != area.constEnd() && all > 0; ++it)
	{
		SketchColour c;
		c.name = entry(it.key()).name;
		c.colour = entry(it.key()).colour;
		c.share = it.value() / all;
		bool same = false;
		for(SketchColour& o : out.colours)
			if(o.colour.rgb() == c.colour.rgb())
			{
				o.share += c.share;
				same = true;
			}
		if(!same)
			out.colours << c;
	}
	std::stable_sort(out.colours.begin(), out.colours.end(),
			[](const SketchColour& a, const SketchColour& b) { return a.share > b.share; });
	return out;
}

QImage DrawPlanSketch(const PlanSketch& sketch, const QSize& size, double yaw, double pitch, double zoom, const QColor& back)
{
	const int fine = 2;			// Drawn twice as big and made smaller: smooth edges.
	const int W = qMax(1, size.width()) * fine, H = qMax(1, size.height()) * fine;
	QImage image(W, H, QImage::Format_RGB32);
	image.fill(back);
	if(sketch.IsEmpty())
		return image.scaled(size, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
	const double y = yaw * M_PI / 180, p = pitch * M_PI / 180;
	const QVector3D toEye(float(cos(y) * cos(p)), float(sin(y) * cos(p)), float(sin(p)));
	const QVector3D right(float(-sin(y)), float(cos(y)), 0), up = QVector3D::crossProduct(toEye, right);
	const QVector3D sun = (toEye * .55f + up * .75f - right * .45f).normalized();
	const QVector3D middle = (sketch.low + sketch.high) / 2;
	// It fits however it is turned: the picture does not jump while it is dragged.
	const QVector3D box = sketch.high - sketch.low;
	const double across = std::hypot(double(box.x()), double(box.y()));
	const double tall = across * std::fabs(sin(p)) + box.z() * std::fabs(cos(p));
	const double scale = .94 * zoom * qMin(W / qMax(1.0, across), H / qMax(1.0, tall));
	QVector<float> depth(W * H, -std::numeric_limits<float>::max());
	for(const SketchFace& f : sketch.faces)
	{
		QVector3D n = QVector3D::crossProduct(f.b - f.a, f.c - f.a);
		if(n.lengthSquared() < 1e-9f)
			continue;
		n.normalize();
		if(QVector3D::dotProduct(n, toEye) < 0)
			n = -n;
		QRgb colour = f.colour;
		if(!f.lit)
		{
			const double shade = .34 + .7 * qMax(0.f, QVector3D::dotProduct(n, sun));
			auto part = [shade](int c) { return qBound(0, int(c * shade + 6), 255); };
			colour = qRgb(part(qRed(colour)), part(qGreen(colour)), part(qBlue(colour)));
		}
		double sx[3], sy[3], sz[3];
		const QVector3D* v[3] = { &f.a, &f.b, &f.c };
		for(int i = 0; i < 3; ++i)
		{
			const QVector3D q = *v[i] - middle;
			sx[i] = W / 2.0 + scale * QVector3D::dotProduct(q, right);
			sy[i] = H / 2.0 - scale * QVector3D::dotProduct(q, up);
			sz[i] = QVector3D::dotProduct(q, toEye);
		}
		const double whole = (sx[1] - sx[0]) * (sy[2] - sy[0]) - (sx[2] - sx[0]) * (sy[1] - sy[0]);
		if(std::fabs(whole) < 1e-9)
			continue;
		const int x0 = qMax(0, int(std::ceil(qMin(sx[0], qMin(sx[1], sx[2])) - .5)));
		const int x1 = qMin(W - 1, int(std::floor(qMax(sx[0], qMax(sx[1], sx[2])) - .5)));
		const int y0 = qMax(0, int(std::ceil(qMin(sy[0], qMin(sy[1], sy[2])) - .5)));
		const int y1 = qMin(H - 1, int(std::floor(qMax(sy[0], qMax(sy[1], sy[2])) - .5)));
		for(int py = y0; py <= y1; ++py)
		{
			QRgb* line = reinterpret_cast<QRgb*>(image.scanLine(py));
			for(int px = x0; px <= x1; ++px)
			{
				const double qx = px + .5, qy = py + .5;
				const double b = ((qx - sx[0]) * (sy[2] - sy[0]) - (sx[2] - sx[0]) * (qy - sy[0])) / whole;
				const double c = ((sx[1] - sx[0]) * (qy - sy[0]) - (qx - sx[0]) * (sy[1] - sy[0])) / whole;
				if(b < -1e-9 || c < -1e-9 || b + c > 1 + 1e-9)
					continue;
				const float z = float(sz[0] + b * (sz[1] - sz[0]) + c * (sz[2] - sz[0]));
				float& there = depth[py * W + px];
				if(z > there)
				{
					there = z;
					line[px] = colour;
				}
			}
		}
	}
	// A darker line where something stands before something else, so that
	// shapes in one colour are told apart.
	const float step = float(qMax(3.0, .012 * across));
	QImage lined = image;
	for(int py = 1; py < H; ++py)
	{
		QRgb* line = reinterpret_cast<QRgb*>(lined.scanLine(py));
		for(int px = 1; px < W; ++px)
		{
			const float z = depth[py * W + px], l = depth[py * W + px - 1], a = depth[(py - 1) * W + px];
			if(z > -1e30f && (std::fabs(z - l) > step || std::fabs(z - a) > step))
				line[px] = qRgb(qRed(line[px]) * 11 / 20, qGreen(line[px]) * 11 / 20, qBlue(line[px]) * 11 / 20);
		}
	}
	return lined.scaled(size, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
}
