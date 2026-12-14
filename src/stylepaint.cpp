/*
 * stylepaint.cpp - see stylepaint.h.
 *
 * The rules, most specific last (a later role paints over an earlier one):
 *   base     every hull triangle.
 *   windows  the hull of every deck that has rooms (a facade texture is one
 *            repeat a deck, so each such deck gets a row of windows).
 *   bands    buildings: the ground deck, each deck whose footprint is wider
 *            than the deck above (a setback), the top deck of each tier, and
 *            every 4th to 6th deck of a tall building. Ships: a stripe two
 *            cells wide round the hull two thirds of the way forward.
 *   roof     the hull triangles with no hull above them.
 *   accent   buildings: the outside corner cells (two or more sides outside).
 *            Ships: the column of cells over the bridge, and the pods (parts
 *            of a deck that are not joined to the largest part of it).
 *   neon     buildings: a single row of cells along the roofline and the
 *            setback edges, and (a second neon) one corner up the building.
 *            Ships: none.
 * A role the style does not have is left out. The rules take whole cells so
 * the hull does not gain many small faces.
 */
#include "stylepaint.h"

#include <QHash>
#include <QSet>
#include <QStringList>
#include <QVector>

#include "plantools.h"
#include "styleguide.h"
#include "triplan.h"

bool StylePaintModeFromName(const QString& name, StylePaintMode& mode)
{
	const QString n = name.trimmed().toLower();
	if(n == "palette" || n == "palette_only")
		mode = STYLEPAINT_PALETTE;
	else if(n == "all" || n == "repaint")
		mode = STYLEPAINT_ALL;
	else if(n == "unpainted" || n == "keep" || n == "keepown" || n == "keep_own")
		mode = STYLEPAINT_UNPAINTED;
	else
		return false;
	return true;
}

const char* StylePaintModeName(StylePaintMode mode)
{
	return mode == STYLEPAINT_ALL ? "all" : mode == STYLEPAINT_UNPAINTED ? "unpainted" : "palette";
}

QString StylePaintResult::Summary() const
{
	if(!ok)
		return error;
	QString text = QString("%1 paint(s) added to the palette; the first is now the base coat.").arg(palettePaints);
	if(triangles <= 0 && roles.isEmpty())
		return text;
	QStringList parts;
	for(const QPair<QString, int>& r : roles)
		if(r.second > 0)
			parts << QString("%1 %2").arg(r.first).arg(r.second);
	text += QString(" Painted %1 hull triangle(s): %2.").arg(triangles).arg(parts.isEmpty() ? QString("none") : parts.join(", "));
	return text;
}

namespace
{

enum Role { R_NONE = 0, R_BASE, R_WINDOWS, R_BANDS, R_ROOF, R_ACCENT, R_NEON, R_COUNT };

const char* const kRoleNames[R_COUNT] = { "", "base", "windows", "bands", "roof", "accent", "neon" };

struct Painter
{
	TriPlan& plan;
	const std::function<bool(int, int, int)>& solid;
	const int W, D, N;
	const bool building;
	QVector<QVector<quint8> > hull;			// Per deck, per cell: how many of its 4 triangles are hull.
	QVector<bool> roomed;					// A deck with any room triangle.
	QVector<QVector<char> > roomy;			// Per deck, per cell: a room triangle in it.
	QVector<QVector<qint16> > paintIndex;	// The index each triangle is to get (-1: leave).
	QVector<QVector<quint8> > roleOf;		// And for which role.
	int roleIndex[R_COUNT];
	int neon2 = -1;
	int xmin = 1 << 20, xmax = -1, ymin = 1 << 20, ymax = -1;

	Painter(TriPlan& p, const std::function<bool(int, int, int)>& s)
		: plan(p), solid(s), W(p.Width()), D(p.Depth()), N(p.Decks()), building(p.IsBuilding())
	{
		for(int r = 0; r < R_COUNT; ++r)
			roleIndex[r] = -1;
		hull.resize(N);
		roomy.resize(N);
		roomed.fill(false, N);
		paintIndex.resize(N);
		roleOf.resize(N);
		for(int d = 0; d < N; ++d)
		{
			hull[d].fill(0, W * D);
			roomy[d].fill(0, W * D);
			paintIndex[d].fill(-1, W * D * 4);
			roleOf[d].fill(R_NONE, W * D * 4);
			for(int cy = 0; cy < D; ++cy)
				for(int cx = 0; cx < W; ++cx)
					for(int k = 0; k < 4; ++k)
					{
						const TriRef t(d, cx, cy, k);
						if(plan.Hull(t))
						{
							++hull[d][cy * W + cx];
							xmin = qMin(xmin, cx);
							xmax = qMax(xmax, cx);
							ymin = qMin(ymin, cy);
							ymax = qMax(ymax, cy);
						}
						if(plan.Room(t) >= 0)
						{
							roomy[d][cy * W + cx] = 1;
							roomed[d] = true;
						}
					}
		}
	}

	bool Whole(int d, int cx, int cy) const { return d >= 0 && d < N && cx >= 0 && cy >= 0 && cx < W && cy < D && hull[d][cy * W + cx] == 4; }
	bool Any(int d, int cx, int cy) const { return d >= 0 && d < N && cx >= 0 && cy >= 0 && cx < W && cy < D && hull[d][cy * W + cx] > 0; }
	bool Solid(int d, int cx, int cy) const { return solid && solid(d, cx, cy); }
	bool Outside(int d, int cx, int cy, int side) const
	{
		const TriRef across = plan.AcrossCellEdge(d, cx, cy, side);
		return !plan.Valid(across) || !plan.Hull(across);
	}
	int OutsideSides(int d, int cx, int cy) const
	{
		int n = 0;
		for(int s = 0; s < 4; ++s)
			n += Outside(d, cx, cy, s) ? 1 : 0;
		return n;
	}
	// A cell with no hull above it: its roof.
	bool Capped(int d, int cx, int cy) const { return !Any(d + 1, cx, cy); }

	void Put(int d, int cx, int cy, int k, int role, int index)
	{
		if(index < 0 || !plan.Hull(TriRef(d, cx, cy, k)))
			return;
		paintIndex[d][(cy * W + cx) * 4 + k] = qint16(index);
		roleOf[d][(cy * W + cx) * 4 + k] = quint8(role);
	}
	void PutCell(int d, int cx, int cy, int role, int index)
	{
		for(int k = 0; k < 4; ++k)
			Put(d, cx, cy, k, role, index);
	}
	void PutDeck(int d, int role, int index)
	{
		for(int cy = 0; cy < D; ++cy)
			for(int cx = 0; cx < W; ++cx)
				if(Any(d, cx, cy) && !Solid(d, cx, cy))
					PutCell(d, cx, cy, role, index);
	}

	// A deck's cells in the parts it is made of (4-connected); returns the
	// part of each cell (-1 for none) and the size of each part.
	void Parts(int d, QVector<int>& part, QVector<int>& size) const
	{
		part.fill(-1, W * D);
		for(int s = 0; s < W * D; ++s)
		{
			if(hull[d][s] == 0 || part[s] >= 0)
				continue;
			const int id = size.size();
			size << 0;
			QList<int> todo;
			todo << s;
			part[s] = id;
			while(!todo.isEmpty())
			{
				const int c = todo.takeLast();
				++size[id];
				const int cx = c % W, cy = c / W;
				const int nx[4] = { cx - 1, cx + 1, cx, cx }, ny[4] = { cy, cy, cy - 1, cy + 1 };
				for(int i = 0; i < 4; ++i)
					if(nx[i] >= 0 && ny[i] >= 0 && nx[i] < W && ny[i] < D)
					{
						const int o = ny[i] * W + nx[i];
						if(hull[d][o] > 0 && part[o] < 0)
						{
							part[o] = id;
							todo << o;
						}
					}
			}
		}
	}

	void Lay()
	{
		const int base = roleIndex[R_BASE], windows = roleIndex[R_WINDOWS], bands = roleIndex[R_BANDS];
		const int roof = roleIndex[R_ROOF], accent = roleIndex[R_ACCENT], neon = roleIndex[R_NEON];
		if(xmax < 0)
			return;
		// Which decks are bands.
		QVector<bool> band(N, false);
		if(bands >= 0)
		{
			if(building)
			{
				int ground = -1, tall = 0;
				for(int d = 0; d < N; ++d)
					if(roomed[d])
					{
						if(ground < 0)
							ground = d;
						++tall;
					}
				if(ground >= 0)
					band[ground] = true;
				for(int d = 0; d < N; ++d)
				{
					if(!roomed[d])
						continue;
					// Does the footprint step in above this deck? The top deck of a
					// tier is a band, unless a roof paint takes its top.
					bool steps = false;
					for(int c = 0; c < W * D && !steps; ++c)
						steps = hull[d][c] > 0 && !Any(d + 1, c % W, c / W);
					if(steps && roof < 0)
						band[d] = true;
				}
				// Every 4th to 6th deck of a tall building.
				if(tall >= 8)
				{
					const int every = tall <= 12 ? 4 : tall <= 20 ? 5 : 6;
					int n = 0;
					for(int d = ground; d >= 0 && d < N; ++d)
					{
						if(!roomed[d])
							continue;
						if(n > 0 && n % every == 0 && !band[d] && !(d > 0 && band[d - 1]) && !(d + 1 < N && band[d + 1]))
							band[d] = true;
						++n;
					}
				}
			}
		}
		// Roles in order, the later painting over the earlier.
		if(base >= 0)
			for(int d = 0; d < N; ++d)
				for(int cy = 0; cy < D; ++cy)
					for(int cx = 0; cx < W; ++cx)
						if(Any(d, cx, cy))
							PutCell(d, cx, cy, R_BASE, base);
		if(windows >= 0)
			for(int d = 0; d < N; ++d)
				if(roomed[d])
					for(int cy = 0; cy < D; ++cy)
						for(int cx = 0; cx < W; ++cx)
							if(Any(d, cx, cy) && !Solid(d, cx, cy))
								PutCell(d, cx, cy, R_WINDOWS, windows);
		if(bands >= 0)
		{
			if(building)
			{
				for(int d = 0; d < N; ++d)
					if(band[d])
						PutDeck(d, R_BANDS, bands);
			}
			else
			{
				const int x0 = xmin + int((xmax - xmin + 1) * .64);
				for(int d = 0; d < N; ++d)
					for(int cx = x0; cx < x0 + 2 && cx < W; ++cx)
						for(int cy = 0; cy < D; ++cy)
							if(Any(d, cx, cy))
								PutCell(d, cx, cy, R_BANDS, bands);
			}
		}
		if(roof >= 0)
			for(int d = 0; d < N; ++d)
				for(int cy = 0; cy < D; ++cy)
					for(int cx = 0; cx < W; ++cx)
						if(Any(d, cx, cy) && !Solid(d, cx, cy))
							for(int k = 0; k < 4; ++k)
								if(plan.Hull(TriRef(d, cx, cy, k)) && !plan.Hull(TriRef(d + 1, cx, cy, k)))
									Put(d, cx, cy, k, R_ROOF, roof);
		if(accent >= 0)
		{
			if(building)
			{
				for(int d = 0; d < N; ++d)
					if(roomed[d])
						for(int cy = 0; cy < D; ++cy)
							for(int cx = 0; cx < W; ++cx)
								if(Whole(d, cx, cy) && !Solid(d, cx, cy) && OutsideSides(d, cx, cy) >= 2)
									PutCell(d, cx, cy, R_ACCENT, accent);
			}
			else
			{
				// The bridge: its cells, and the hull above them.
				QSet<int> bridge;
				for(int d = 0; d < N; ++d)
					for(int cy = 0; cy < D; ++cy)
						for(int cx = 0; cx < W; ++cx)
							for(int k = 0; k < 4; ++k)
							{
								const int room = plan.Room(TriRef(d, cx, cy, k));
								if(room >= 0 && room < plan.rooms.size() && plan.rooms.at(room).type == QLatin1String("Bridge"))
									bridge << cy * W + cx;
							}
				for(int c : bridge)
				{
					int first = -1;
					for(int d = 0; d < N; ++d)
					{
						bool in = false;
						for(int k = 0; k < 4 && !in; ++k)
						{
							const int room = plan.Room(TriRef(d, c % W, c / W, k));
							in = room >= 0 && room < plan.rooms.size() && plan.rooms.at(room).type == QLatin1String("Bridge");
						}
						if(in && first < 0)
							first = d;
					}
					for(int d = qMax(0, first); first >= 0 && d < N; ++d)
						PutCell(d, c % W, c / W, R_ACCENT, accent);
				}
				// Pods: the parts of a deck apart from its largest.
				for(int d = 0; d < N; ++d)
				{
					QVector<int> part, size;
					Parts(d, part, size);
					if(size.size() < 2)
						continue;
					int largest = 0;
					for(int i = 1; i < size.size(); ++i)
						if(size[i] > size[largest])
							largest = i;
					for(int c = 0; c < W * D; ++c)
						if(part[c] >= 0 && part[c] != largest)
							PutCell(d, c % W, c / W, R_ACCENT, accent);
				}
			}
		}
		if(neon >= 0 && building)
		{
			for(int d = 0; d < N; ++d)
				if(roomed[d])
					for(int cy = 0; cy < D; ++cy)
						for(int cx = 0; cx < W; ++cx)
							if(Whole(d, cx, cy) && !Solid(d, cx, cy) && Capped(d, cx, cy) && OutsideSides(d, cx, cy) >= 1)
								PutCell(d, cx, cy, R_NEON, neon);
			// One corner, up the building (a second neon, when the look has one).
			if(neon2 >= 0)
			{
				int bx = -1, by = -1, bestDeck = -1;
				double best = 1e30;
				for(int d = 0; d < N && bestDeck < 0; ++d)
				{
					if(!roomed[d])
						continue;
					for(int cy = 0; cy < D; ++cy)
						for(int cx = 0; cx < W; ++cx)
						{
							if(!Whole(d, cx, cy) || Solid(d, cx, cy) || OutsideSides(d, cx, cy) < 2)
								continue;
							const double dist = double(xmax - cx) * (xmax - cx) + double(cy - ymin) * (cy - ymin);
							if(dist < best)
							{
								best = dist;
								bx = cx;
								by = cy;
							}
						}
					if(bx >= 0)
						bestDeck = d;
				}
				for(int d = bestDeck; bx >= 0 && d >= 0 && d < N && roomed[d] && Whole(d, bx, by); ++d)
					PutCell(d, bx, by, R_NEON, neon2);
			}
		}
	}
};

} // namespace

StylePaintResult PaintPlanWithStyle(TriPlan& plan, const QString& style, StylePaintMode mode,
									const std::function<bool(int, int, int)>& solid)
{
	StylePaintResult res;
	QString layOn;
	const QList<QJsonObject> paints = StyleGuidePalette(style, &layOn);
	if(paints.isEmpty())
	{
		res.error = QString("There is no style \"%1\" (style_guide lists them).").arg(style);
		return res;
	}
	const QStringList roles = StyleGuidePaintRoles(style);
	TriPlan work = plan;
	int index[R_COUNT];
	for(int r = 0; r < R_COUNT; ++r)
		index[r] = -1;
	int neonCount = 0, neon2 = -1;
	for(int i = 0; i < paints.size(); ++i)
	{
		QJsonObject args = paints.at(i);
		if(i == 0)
			args["index"] = 0;
		const PlanToolResult r = RunPlanTool(work, "set_paint", args);
		if(!r.ok)
		{
			res.error = r.text;
			return res;
		}
		const int at = i == 0 ? 0 : work.palette.size() - 1;
		const QString role = i < roles.size() ? roles.at(i) : QString();
		for(int k = 1; k < R_COUNT; ++k)
			if(role == QLatin1String(kRoleNames[k]))
			{
				if(index[k] < 0)
					index[k] = at;
				else if(k == R_NEON && ++neonCount == 1)
					neon2 = at;
			}
	}
	res.layOn = layOn;
	res.palettePaints = paints.size();
	if(mode != STYLEPAINT_PALETTE)
	{
		Painter p(work, solid);
		for(int r = 1; r < R_COUNT; ++r)
			p.roleIndex[r] = index[r];
		p.neon2 = neon2;
		p.Lay();
		// Only triangles that still had the base coat when asked to keep the
		// rest; a triangle's own paint is read just before it is set.
		QHash<QString, int> tally;
		for(int d = 0; d < p.N; ++d)
			for(int cy = 0; cy < p.D; ++cy)
				for(int cx = 0; cx < p.W; ++cx)
					for(int k = 0; k < 4; ++k)
					{
						const int i = (cy * p.W + cx) * 4 + k;
						const int to = p.paintIndex[d][i];
						const TriRef t(d, cx, cy, k);
						if(to < 0 || (mode == STYLEPAINT_UNPAINTED && work.Paint(t) != 0))
							continue;
						work.SetPaint(t, to);
						++tally[QString::fromLatin1(kRoleNames[p.roleOf[d][i]])];
					}
		for(int r = 1; r < R_COUNT; ++r)
			if(index[r] >= 0)
			{
				const int n = tally.value(QString::fromLatin1(kRoleNames[r]));
				res.roles << qMakePair(QString::fromLatin1(kRoleNames[r]), n);
				res.triangles += n;
			}
	}
	plan = work;
	res.ok = true;
	return res;
}
