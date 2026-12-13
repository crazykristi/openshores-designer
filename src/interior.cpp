//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|
// shipgen - the parts that make an interior walkable.
//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|

#include "interior.h"
#include "austation.h"
#include "names.h"
#include "audit.h"
#include "proctex.h"
#include "auglsl.h"

#include <QMap>
#include <QSet>
#include <cmath>

#include "audesign.h"
#include "auscparts.h"

AuScFaceList BoxFaces(const AuPoint& mn, const AuPoint& mx)
{
	AuPointArray bnd;
	bnd.append(AuPoint(mn.x, mn.y, mn.z));
	bnd.append(AuPoint(mx.x, mn.y, mn.z));
	bnd.append(AuPoint(mx.x, mx.y, mn.z));
	bnd.append(AuPoint(mn.x, mx.y, mn.z));

	AuScFaceList faces;
	faces.MakeExtrusion(bnd, AuPoint(0, 0, mx.z - mn.z), AuMatrix4x4::IdentityMatrix(), 1, true);
	return faces;
}

double SignedVolume(const AuScFaceList& faces)
{
	AuScTriList tris;
	faces.Triangles(tris);
	double volume = 0;
	for(const AuScTri& t : tris)
		volume += AuPoint(t.V0()).Dot(AuPoint(t.V1()).Cross(AuPoint(t.V2()))) / 6.0;
	return volume;
}

void OrientFaces(AuScFaceList& faces, bool positive)
{
	const double volume = SignedVolume(faces);
	if(volume != 0 && (volume > 0) != positive)
		faces.ReverseTriangleFacing();
	// The vertex normals (the shading) belong on the side the face is seen
	// from: the engine's own normal, (V2 - V0) x (V1 - V0). Turning a triangle
	// round swaps whole corners, normals and all, so it leaves them pointing
	// the way they did; turn them only where most of them point against the
	// face (always negating them after a turn put every one of a plan hull's
	// normals inside it).
	AuScTriList tris;
	faces.Triangles(tris);
	double agree = 0;
	for(const AuScTri& t : tris)
	{
		const AuPoint n = t.Normal();
		agree += n.Dot(t.V0().m_N) + n.Dot(t.V1().m_N) + n.Dot(t.V2().m_N);
	}
	if(agree < 0)
		faces.ReverseVertexNormals();
}

// Splits a part's faces into those near a box and the rest.
static void SplitFacesNear(const AuScPart* part, const AuPoint& mn, const AuPoint& mx, AuScFaceList& nearFaces, AuScFaceList& otherFaces)
{
	AuScFaceList faces;
	part->Faces(faces);
	for(const AuScFace* f : faces)
	{
		AuPoint fmn(1e30, 1e30, 1e30), fmx(-1e30, -1e30, -1e30);
		for(int v = 0; v < f->VertexCount(); ++v)
		{
			fmn = fmn.Min(f->Vertex(v));
			fmx = fmx.Max(f->Vertex(v));
		}
		const bool touches = fmn.x <= mx.x && fmx.x >= mn.x && fmn.y <= mx.y && fmx.y >= mn.y && fmn.z <= mx.z && fmx.z >= mn.z;
		(touches ? nearFaces : otherFaces).AddFace(*f);
	}
}

// Drops faces that are exact copies of another (the same corners in the same
// order), which the engine's lining can produce.
static AuScFaceList WithoutDuplicates(const AuScFaceList& faces)
{
	auto key = [](const AuPoint& p) {
		return QString("%1,%2,%3").arg(p.x, 0, 'f', 3).arg(p.y, 0, 'f', 3).arg(p.z, 0, 'f', 3);
	};
	QSet<QString> seen;
	AuScFaceList out;
	for(const AuScFace* f : faces)
	{
		const int n = f->VertexCount();
		if(n < 3)
			continue;
		// Start the loop at its smallest corner so that a copy gives the same key.
		QStringList corners;
		for(int v = 0; v < n; ++v)
			corners << key(f->Vertex(v));
		int first = 0;
		for(int v = 1; v < n; ++v)
			if(corners[v] < corners[first])
				first = v;
		QString k;
		for(int v = 0; v < n; ++v)
			k += corners[(first + v) % n] + "|";
		if(seen.contains(k))
			continue;
		seen.insert(k);
		out.AddFace(*f);
	}
	return out;
}

// Four thin boxes round an opening (three for a door, which has no sill): 'a'
// along its axis, 'c' across it. A hull part, not a mesh: the game wants every
// mesh part of a ship inside its hull, and the frame reaches its surface.
static quint16 AddOpeningFrame(AuDesign& design, int axis, double a0, double a1, double c0, double c1, double z0, double z1,
		bool frameBottom, const AuScFace* hullLook, const AuMatrix4x4& place)
{
	const double t = .3;
	auto box = [&](double b0, double b1, double zb, double zt) {
		return axis == 0 ? BoxFaces(AuPoint(a0, b0, zb), AuPoint(a1, b1, zt))
				: BoxFaces(AuPoint(b0, a0, zb), AuPoint(b1, a1, zt));
	};
	AuScFaceList frameFaces;
	frameFaces.AddFaces(box(c0 - t, c0, z0 - (frameBottom ? t : 0), z1 + t));
	frameFaces.AddFaces(box(c1, c1 + t, z0 - (frameBottom ? t : 0), z1 + t));
	frameFaces.AddFaces(box(c0, c1, z1, z1 + t));
	if(frameBottom)
		frameFaces.AddFaces(box(c0, c1, z0 - t, z0));
	frameFaces.Transform(place);
	OrientAsHull(frameFaces);
	AuScSelectInfo all;
	for(int i = 0; i < frameFaces.size(); ++i)
		all.m_Faces.insert(i);
	const quint8 slot = hullLook ? hullLook->TextureIndex() : 0;
	frameFaces.TextureUnwrap(all, slot, 4.0, AuScFaceList::UNWRAP_ByFace, 45.f, true, 0, AuMatrix4x4::IdentityMatrix());
	if(hullLook)
		for(AuScFace* f : frameFaces)
		{
			f->SetPaint(hullLook->Paint());
			if(hullLook->ColorTheme() != AuScFace::THEME_Count)
				f->SetPaint(hullLook->ColorTheme(), quint8(hullLook->Paint().alpha()));
			f->SetShine(hullLook->Shine());
			f->SetReflectivity(hullLook->Reflectivity());
		}
	AuScHull framePart;
	framePart.AddFaces(frameFaces);
	framePart.SetGroupName("Frame");
	return framePart.IsValid() ? design.Parts().AddPart(framePart) : 0;
}

bool JigCut(AuDesign& design, int jigType, const AuScFaceList& jigFaces, quint16 hullId, quint16 roomId,
		QList<quint16>* added, int axis, bool frameBottom, double sleeveTo)
{
	AuScPart* jig = AuScPart::Create(AuScPart::PART_TYPE(jigType));
	if(!jig)
		return false;
	jig->AddFaces(jigFaces);
	const quint16 jigId = jig->IsValid() ? design.Parts().AddPart(*jig) : 0;
	delete jig;
	if(!jigId)
		return false;

	// The engine slices every face of the parts it cuts along the planes of
	// the jig, across the whole part. On a flat hull it joins the pieces
	// again; on a curved one they stay, thousands of slivers. So only the
	// faces near the jig are handed to it, and the rest are put back after.
	AuPoint jmn(1e30, 1e30, 1e30), jmx(-1e30, -1e30, -1e30);
	for(const AuScFace* f : jigFaces)
		for(int v = 0; v < f->VertexCount(); ++v)
		{
			jmn = jmn.Min(f->Vertex(v));
			jmx = jmx.Max(f->Vertex(v));
		}
	jmn -= AuPoint(.5, .5, .5);
	jmx += AuPoint(.5, .5, .5);
	QMap<quint16, AuScFaceList> farFaces;
	for(quint16 id : { hullId, roomId })
	{
		AuScPart* part = id ? design.Parts().value(id) : 0;
		if(!part)
			continue;
		AuScFaceList nearFaces, otherFaces;
		SplitFacesNear(part, jmn, jmx, nearFaces, otherFaces);
		if(nearFaces.isEmpty())
			continue;
		part->SetFaces(nearFaces);
		farFaces.insert(id, otherFaces);
	}

	// The engine lines the hole by clipping the jig against every near face
	// of both parts, again and again: a 79 ft bay door on a curved hull gave
	// tens of thousands of fragments and a blueprint far over the game's size
	// limit, and how bad it gets cannot be told from the face counts. A hull
	// door with a known axis gets a frame instead of the lining anyway, so
	// there the lining is left out.
	int nearCount[2] = { 0, 0 };
	for(int i = 0; i < 2; ++i)
		if(AuScPart* part = (i ? roomId : hullId) ? design.Parts().value(i ? roomId : hullId) : 0)
		{
			AuScFaceList f;
			part->Faces(f);
			nearCount[i] = f.size();
		}
	const bool skipLining = hullId && axis >= 0 && axis <= 1;
	if(!qgetenv("SHIPGEN_DEBUG").isEmpty())
		fprintf(stderr, "jig cut: %d and %d near faces%s\n", nearCount[0], nearCount[1], skipLining ? ", without lining" : "");
	AuScSelection sel;
	sel.insert(jigId, AuScSelectInfo());
	if(hullId)
		sel.insert(hullId, AuScSelectInfo());
	if(roomId)
		sel.insert(roomId, AuScSelectInfo());
	AuScParts partsAdded, partsChanged, partsDeleted;
	AuScFaceList::s_JigCutWithoutLining = skipLining;
	const bool ok = design.Parts().JigCutParts(AuId(0), sel, partsAdded, partsChanged, partsDeleted);
	AuScFaceList::s_JigCutWithoutLining = false;

	// The engine sometimes leaves the jig's own end faces in a room it cut:
	// a panel across the whole opening, on the plane where the jig ends
	// inside the room. A room is drawn from inside only, so the panel shows
	// from one side and not the other: an opening between decks kept a
	// floor seen from below (issue #3), a window between rooms showed a
	// wall from one room (#4), and doors and stair openings the same. Faces
	// of a room lying wholly inside the jig, on one of its two end planes
	// across its thinnest side, are those panels; they are taken away.
	if(ok)
	{
		const AuPoint jlo = jmn + AuPoint(.5, .5, .5), jhi = jmx - AuPoint(.5, .5, .5);
		const AuPoint size = jhi - jlo;
		const int thin = size.x <= size.y && size.x <= size.z ? 0 : size.y <= size.z ? 1 : 2;
		auto coord = [](const AuPoint& p, int k) { return k == 0 ? p.x : k == 1 ? p.y : p.z; };
		const double e = .02;
		for(quint16 id : { hullId, roomId })
		{
			AuScPart* part = id ? design.Parts().value(id) : 0;
			if(!part || part->Type() != AuScPart::Part_Room)
				continue;
			AuScFaceList faces, kept;
			part->Faces(faces);
			int dropped = 0;
			for(const AuScFace* f : faces)
			{
				bool inside = f->VertexCount() >= 3, onLo = true, onHi = true;
				for(int v = 0; v < f->VertexCount() && inside; ++v)
				{
					const AuPoint& q = f->Vertex(v);
					inside = q.x >= jlo.x - e && q.x <= jhi.x + e && q.y >= jlo.y - e && q.y <= jhi.y + e &&
							q.z >= jlo.z - e && q.z <= jhi.z + e;
					onLo = onLo && fabs(coord(q, thin) - coord(jlo, thin)) < e;
					onHi = onHi && fabs(coord(q, thin) - coord(jhi, thin)) < e;
				}
				if(inside && (onLo || onHi))
					++dropped;
				else
					kept.AddFace(*f);
			}
			if(dropped && !kept.empty())
				part->SetFaces(kept);
		}
	}

	// On a curved hull the engine's lining of the hole comes out as many
	// overlapping fragments. With the axis of the opening known, the lining
	// is taken out of the hull and a clean frame is put round the opening.
	AuPoint cmn = jmn + AuPoint(.5, .5, .5), cmx = jmx - AuPoint(.5, .5, .5);	// The jig itself.
	const bool frame = ok && hullId && axis >= 0 && axis <= 1;
	AuPoint liningMin(1e30, 1e30, 1e30), liningMax(-1e30, -1e30, -1e30);
	AuScFace* hullLook = 0;
	if(frame)
		if(AuScPart* hull = design.Parts().value(hullId))
		{
			AuScFaceList faces, kept;
			hull->Faces(faces);
			const double e = .01;
			for(const AuScFace* f : faces)
			{
				bool inJig = true;
				for(int v = 0; v < f->VertexCount() && inJig; ++v)
				{
					const AuPoint& p = f->Vertex(v);
					inJig = p.x >= cmn.x - e && p.x <= cmx.x + e && p.y >= cmn.y - e && p.y <= cmx.y + e &&
							p.z >= cmn.z - e && p.z <= cmx.z + e;
				}
				if(!inJig)
				{
					kept.AddFace(*f);
					continue;
				}
				for(int v = 0; v < f->VertexCount(); ++v)
				{
					liningMin = liningMin.Min(f->Vertex(v));
					liningMax = liningMax.Max(f->Vertex(v));
				}
			}
			hull->SetFaces(kept);
			// The frame takes the look of a painted hull face by the opening.
			// (Linings of earlier cuts have no paint, and a frame without any
			// shows bare, in the palette's first texture.)
			const AuPoint middle = (cmn + cmx) / 2.0;
			double best = 1e30;
			for(AuScFace* f : faces)
			{
				if(f->Paint().alpha() == 0 && f->ColorTheme() == AuScFace::THEME_Count)
					continue;
				const double d = (AuPoint(f->Vertex(0)) - middle).Length();
				if(d < best)
				{
					best = d;
					delete hullLook;
					hullLook = f->Clone();
				}
			}
		}

	for(QMap<quint16, AuScFaceList>::const_iterator it = farFaces.constBegin(); it != farFaces.constEnd(); ++it)
		if(AuScPart* part = design.Parts().value(it.key()))
		{
			AuScFaceList faces;
			part->Faces(faces);
			faces = WithoutDuplicates(faces);
			faces.AddFaces(it.value());
			part->SetFaces(faces);
		}

	if(frame && liningMin.x < 1e29)
	{
		// Four thin boxes round the opening (three for a door, which has no
		// sill), from where the lining began to where it ended: flush with the
		// hull surface, proud only by enough not to flicker against it.
		const double lip = .03;
		double a0 = (axis == 0 ? liningMin.x : liningMin.y) - lip;
		double a1 = (axis == 0 ? liningMax.x : liningMax.y) + lip;
		if(!qIsNaN(sleeveTo))
		{
			a0 = qMin(a0, sleeveTo - lip);
			a1 = qMax(a1, sleeveTo + lip);
		}
		const double c0 = axis == 0 ? cmn.y : cmn.x, c1 = axis == 0 ? cmx.y : cmx.x;
		const quint16 frameId = AddOpeningFrame(design, axis, a0, a1, c0, c1, cmn.z, cmx.z, frameBottom, hullLook, AuMatrix4x4());
		if(added && frameId)
			*added << frameId;
	}
	delete hullLook;

	AuScParts jigDeleted;
	design.Parts().DeletePart(jigId, jigDeleted);
	if(added)
		for(AuScParts::const_iterator it = partsAdded.constBegin(); it != partsAdded.constEnd(); ++it)
			*added << it.key();
	return ok;
}

// Whether the vertex normals of a closed mesh point inwards: against the
// way its faces are wound outwards (the winding is outward when the signed
// volume is positive).
static bool NormalsPointIn(const AuScFaceList& faces)
{
	AuScTriList tris;
	faces.Triangles(tris);
	double along = 0;
	for(const AuScTri& t : tris)
	{
		const AuPoint n = (AuPoint(t.V1()) - AuPoint(t.V0())).Cross(AuPoint(t.V2()) - AuPoint(t.V0()));
		for(int i = 0; i < 3; ++i)
			along += n.Dot(t.Vertex(i).m_N);
	}
	return (along < 0) == (SignedVolume(faces) > 0);
}

// The default texture palette's slots used inside (the engine's own
// defaults, which shipgen keeps): 0 Wall Metal, 1 Plate Metal Box, 2 Wall
// Cargo, 5 Tile Metal.
enum { kSlotWall = 0, kSlotCeiling = 1, kSlotDoor = 2, kSlotFloor = 5 };

QColor RoomTint(const QString& roomName)
{
	const QString n = roomName.toLower();
	struct Tint { const char* word; QColor colour; };
	static const Tint tints[] = {
		{ "bridge", QColor(170, 192, 220) }, { "command", QColor(170, 192, 220) },
		{ "engine", QColor(222, 190, 150) }, { "reactor", QColor(222, 175, 140) }, { "power", QColor(222, 190, 150) },
		{ "quarters", QColor(182, 210, 180) }, { "barracks", QColor(182, 210, 180) }, { "berth", QColor(182, 210, 180) },
		{ "sick", QColor(215, 238, 232) }, { "medical", QColor(215, 238, 232) }, { "hospital", QColor(215, 238, 232) },
		{ "galley", QColor(225, 205, 170) }, { "lounge", QColor(225, 205, 170) }, { "cantina", QColor(225, 205, 170) },
		{ "weapon", QColor(212, 170, 165) }, { "armory", QColor(212, 170, 165) },
		{ "store", QColor(210, 204, 165) }, { "hold", QColor(210, 204, 165) }, { "cargo", QColor(210, 204, 165) },
		{ "sensor", QColor(190, 175, 215) }, { "shield", QColor(165, 205, 222) }, { "transporter", QColor(200, 180, 222) },
		{ "hall", QColor(205, 205, 200) }, { "corridor", QColor(205, 205, 200) },
	};
	for(const Tint& t : tints)
		if(n.contains(t.word))
			return t.colour;
	return QColor(205, 208, 212);
}

// Floors, walls and ceilings told apart (the user found the rooms all one
// texture, and disorienting): metal tiles on the floor, wall panels
// tinted for the room, plates overhead painted light. The faces' vertex
// normals point into the room.
static void StyleRoomFaces(AuScFaceList& faces, const QColor& wallTint)
{
	AuScSelectInfo floors, walls, ceilings;
	for(int i = 0; i < faces.size(); ++i)
	{
		const AuScFace* f = faces.at(i);
		AuPoint n(0, 0, 0);
		for(int v = 0; v < f->VertexCount(); ++v)
			n += f->Vertex(v).m_N;
		if(n.Length() > 1e-9)
			n.Unit();
		(n.z > .7 ? floors : n.z < -.7 ? ceilings : walls).m_Faces.insert(i);
	}
	struct Part { AuScSelectInfo* sel; int slot; double feet; QColor paint; };
	const Part parts[] = {
		{ &floors, kSlotFloor, 6.0, QColor(150, 152, 158) },
		{ &walls, kSlotWall, 8.0, wallTint },
		{ &ceilings, kSlotCeiling, 8.0, QColor(225, 228, 232) },
	};
	for(const Part& part : parts)
	{
		if(part.sel->m_Faces.isEmpty())
			continue;
		faces.TextureUnwrap(*part.sel, quint8(part.slot), part.feet, AuScFaceList::UNWRAP_ByFace, 45.f, true, 0,
				AuMatrix4x4::IdentityMatrix());
		for(quint32 i : part.sel->m_Faces)
		{
			faces[i]->SetTextureIndex(quint8(part.slot));
			faces[i]->SetPaint(part.paint);
		}
	}
}

void RestyleRoom(AuDesign& design, quint16 meshId, const RoomLook& look)
{
	AuScPart* part = design.Parts().value(meshId);
	if(!part)
		return;
	AuScFaceList faces;
	part->Faces(faces);
	AuScSelectInfo floors, walls, ceilings;
	for(int i = 0; i < faces.size(); ++i)
	{
		const AuScFace* f = faces.at(i);
		const double nz = f->FaceNormal().z;
		const int kind = nz > .7 ? 0 : nz < -.7 ? 2 : 1;
		const int wanted = kind == 0 ? look.floorSlot : kind == 2 ? look.ceilingSlot : look.wallSlot;
		if(wanted < 0 && f->Paint().alpha() != 0)
			continue;
		(kind == 0 ? floors : kind == 2 ? ceilings : walls).m_Faces.insert(i);
	}
	struct Part { AuScSelectInfo* sel; int slot, usual; double feet; QColor paint; };
	const Part kinds[] = {
		{ &floors, look.floorSlot, kSlotFloor, look.floorFeet > 0 ? look.floorFeet : 6.0, QColor(150, 152, 158) },
		{ &walls, look.wallSlot, kSlotWall, look.wallFeet > 0 ? look.wallFeet : 8.0, look.wallTint },
		{ &ceilings, look.ceilingSlot, kSlotCeiling, look.ceilingFeet > 0 ? look.ceilingFeet : 8.0, QColor(225, 228, 232) },
	};
	bool changed = false;
	for(const Part& kind : kinds)
	{
		if(kind.sel->m_Faces.isEmpty())
			continue;
		const int slot = kind.slot >= 0 ? kind.slot : kind.usual;
		faces.TextureUnwrap(*kind.sel, quint8(slot), kind.feet, AuScFaceList::UNWRAP_ByFace, 45.f, true, 0,
				AuMatrix4x4::IdentityMatrix());
		for(quint32 i : kind.sel->m_Faces)
		{
			faces[i]->SetTextureIndex(quint8(slot));
			faces[i]->SetPaint(kind.slot >= 0 ? QColor(0, 0, 0, 0) : kind.paint);
		}
		changed = true;
	}
	if(changed)
		part->SetFaces(faces);
}

void RestyleDoor(AuScPart* part, int slot)
{
	AuScStatePart* door = dynamic_cast<AuScStatePart*>(part);
	if(!door)
		return;
	const quint8 was = door->State();
	for(int state = 0; state < 256; ++state)
	{
		if(!door->HasState(quint8(state)))
			continue;
		door->SetState(quint8(state));
		AuScFaceList faces;
		door->Faces(faces);
		AuScSelectInfo all;
		for(int i = 0; i < faces.size(); ++i)
			all.m_Faces.insert(i);
		door->TextureUnwrap(all, SC_TEXTURE_INDEX(slot), 6.0, AuScFaceList::UNWRAP_ByFace, 45.f, true, 0,
				AuMatrix4x4::IdentityMatrix());
		door->PaintFaces(all, QColor(0, 0, 0, 0));
	}
	door->SetState(was);
}

int StyleDoorPicture(AuScPart* part, int slot, bool hullDoor)
{
	AuScStatePart* door = dynamic_cast<AuScStatePart*>(part);
	if(!door)
		return -1;
	const quint8 was = door->State();
	// The door's box when closed (the other states are the same door, or
	// nothing while it is open).
	AuPoint mn(1e30, 1e30, 1e30), mx(-1e30, -1e30, -1e30);
	for(int state = 0; state < 256 && mn.x > mx.x; ++state)
	{
		if(!door->HasState(quint8(state)))
			continue;
		door->SetState(quint8(state));
		AuScFaceList faces;
		door->Faces(faces);
		for(const AuScFace* f : faces)
			for(int v = 0; v < f->VertexCount(); ++v)
			{
				mn = mn.Min(AuPoint(f->Vertex(v)));
				mx = mx.Max(AuPoint(f->Vertex(v)));
			}
	}
	if(mn.x > mx.x)
	{
		door->SetState(was);
		return -1;
	}
	const AuPoint ext = mx - mn;
	auto at = [](const AuPoint& q, int axis) { return axis == 0 ? q.x : axis == 1 ? q.y : q.z; };
	// Its thin way through, and the two ways across its face (u, v).
	const int thin = ext.x <= ext.y && ext.x <= ext.z ? 0 : ext.y <= ext.z ? 1 : 2;
	int ua, va;
	DoorPicture which;
	if(thin == 2)
	{
		ua = ext.x >= ext.y ? 0 : 1;
		va = 1 - ua;
		const double longer = qMax(ext.x, ext.y), shorter = qMax(0.01, qMin(ext.x, ext.y));
		which = longer / shorter <= 1.4 ? DOORPIC_HatchRound : DOORPIC_HatchWide;
	}
	else
	{
		ua = 1 - thin;
		va = 2;
		const bool wide = at(ext, ua) > .7 * ext.z;
		which = hullDoor ? (wide ? DOORPIC_HullWide : DOORPIC_Hull) : (wide ? DOORPIC_RoomWide : DOORPIC_Room);
	}
	double u0, v0, u1, v1, e0, f0, e1, f1;
	DoorPictureArea(which, u0, v0, u1, v1);
	DoorPictureArea(DOORPIC_Edge, e0, f0, e1, f1);
	const double eu = (e0 + e1) / 2, ev = (f0 + f1) / 2;
	// A corner's texture coordinates set (a face can only move them).
	auto to = [](AuScFace* f, int v, double u, double t) {
		const QPointF now = f->Vertex(v).TexCoord();
		f->TextureMove(v, QPointF(u - now.x(), t - now.y()));
	};
	for(int state = 0; state < 256; ++state)
	{
		if(!door->HasState(quint8(state)))
			continue;
		door->SetState(quint8(state));
		AuScFaceList faces;
		door->Faces(faces);
		if(faces.isEmpty())
			continue;
		for(AuScFace* f : faces)
		{
			const bool side = fabs(at(f->FaceNormal(), thin)) > .5;
			for(int v = 0; v < f->VertexCount(); ++v)
			{
				const AuPoint p(f->Vertex(v));
				if(side)
				{
					const double s = qBound(0.0, (at(p, ua) - at(mn, ua)) / qMax(0.01, at(ext, ua)), 1.0);
					const double t = qBound(0.0, (at(p, va) - at(mn, va)) / qMax(0.01, at(ext, va)), 1.0);
					to(f, v, u0 + s * (u1 - u0), v0 + t * (v1 - v0));
				}
				else
					to(f, v, eu, ev);
			}
			f->SetTextureIndex(quint8(slot));
			f->SetPaint(QColor(0, 0, 0, 0));
		}
		door->SetFaces(faces);
	}
	door->SetState(was);
	return int(which);
}

void ClearWindowGlass(AuDesign& design)
{
	for(AuScParts::iterator it = design.Parts().begin(); it != design.Parts().end(); ++it)
	{
		AuScPart* part = it.value();
		if(!part || !part->IsWindow())
			continue;
		AuScFaceList faces;
		part->Faces(faces);
		for(AuScFace* f : faces)
		{
			f->SetPaint(QColor(0, 0, 0, 0));
			f->SetTextureIndex(0);
			f->SetShine(0);
			f->SetReflectivity(0);
		}
		part->SetFaces(faces);
	}
}

void SetFlatPane(AuScPart* window, double x, double width, double z0, double z1)
{
	const AuPoint a(x, -width / 2, z0), b(x, width / 2, z0), c(x, width / 2, z1), d(x, -width / 2, z1);
	const AuPoint a2 = a + AuPoint(.02, 0, 0), b2 = b + AuPoint(.02, 0, 0), c2 = c + AuPoint(.02, 0, 0), d2 = d + AuPoint(.02, 0, 0);
	auto tri = [](const AuPoint& p, const AuPoint& q, const AuPoint& r, const AuPoint& n) {
		return AuScFaceTri(AuScPoint(p, 0.f, 0.f, n), AuScPoint(q, 0.f, 0.f, n), AuScPoint(r, 0.f, 0.f, n));
	};
	const AuPoint outward(1, 0, 0), inward(-1, 0, 0);
	AuScFaceList faces;
	faces.AddFace(tri(a2, b2, c2, outward));
	faces.AddFace(tri(a2, c2, d2, outward));
	faces.AddFace(tri(a, c, b, inward));
	faces.AddFace(tri(a, d, c, inward));
	window->SetFaces(faces);
}

bool CutFlatWindow(AuDesign& design, const AuMatrix4x4& toWall, const AuMatrix4x4& back, double depth, double width,
		double sill, double top, const QString& groupName)
{
	const double y0 = -width / 2, y1 = width / 2, x0 = -.5;
	// Planes to slice along, far bigger than the ship.
	auto cutter = [&back](const AuPoint& a, const AuPoint& b, const AuPoint& c, const AuPoint& d) {
		const AuPoint n(0, 0, 1);
		return AuScFaceQuad(AuScPoint(back.Project(a), 0.f, 0.f, n), AuScPoint(back.Project(b), 0.f, 0.f, n),
				AuScPoint(back.Project(c), 0.f, 0.f, n), AuScPoint(back.Project(d), 0.f, 0.f, n));
	};
	const double far_ = 5000;
	QList<AuScFaceQuad> cutters;
	for(double y : { y0, y1 })
		cutters << cutter(AuPoint(-far_, y, -far_), AuPoint(far_, y, -far_), AuPoint(far_, y, far_), AuPoint(-far_, y, far_));
	for(double z : { sill, top })
		cutters << cutter(AuPoint(-far_, -far_, z), AuPoint(far_, -far_, z), AuPoint(far_, far_, z), AuPoint(-far_, far_, z));
	// The hole ends a little past the pane (the hull can have a thin layer just
	// beyond it, which would hide the pane from outside); a ledge further out stays.
	const double x1 = depth + 2.0;
	cutters << cutter(AuPoint(x1, -far_, -far_), AuPoint(x1, far_, -far_), AuPoint(x1, far_, far_), AuPoint(x1, -far_, far_));

	const AuScFace* look = 0;
	AuScFace* lookCopy = 0;
	double best = 1e30;
	const AuPoint middle = back.Project(AuPoint(depth, 0, (sill + top) / 2));
	bool cutAny = false;
	for(AuScParts::iterator it = design.Parts().begin(); it != design.Parts().end(); ++it)
	{
		AuScPart* part = it.value();
		if(!part || !part->IsHullMesh() || part->GroupName() == "Frame")
			continue;
		AuScFaceList faces, kept;
		part->Faces(faces);
		bool changed = false;
		for(const AuScFace* f : faces)
		{
			AuPoint mn(1e30, 1e30, 1e30), mx(-1e30, -1e30, -1e30);
			for(int v = 0; v < f->VertexCount(); ++v)
			{
				const AuPoint p = toWall.Project(AuPoint(f->Vertex(v)));
				mn = mn.Min(p);
				mx = mx.Max(p);
			}
			if(mx.x < x0 || mn.x >= x1 || mx.y <= y0 || mn.y >= y1 || mx.z <= sill || mn.z >= top)
			{
				kept.AddFace(*f);
				continue;
			}
			if(f->Paint().alpha() != 0 || f->ColorTheme() != AuScFace::THEME_Count)
			{
				const double d = (AuPoint(f->Vertex(0)) - middle).Length();
				if(d < best)
				{
					best = d;
					delete lookCopy;
					lookCopy = f->Clone();
				}
			}
			AuScFaceList pieces;
			pieces.AddFace(*f);
			for(const AuScFaceQuad& plane : cutters)
			{
				AuScFaceList next;
				for(const AuScFace* piece : pieces)
				{
					AuScFaceList sliced;
					if(piece->Slice(plane, sliced) && !sliced.isEmpty())
						next.AddFaces(sliced);
					else
						next.AddFace(*piece);
				}
				pieces = next;
			}
			for(const AuScFace* piece : pieces)
			{
				AuPoint c(0, 0, 0);
				for(int v = 0; v < piece->VertexCount(); ++v)
					c += toWall.Project(AuPoint(piece->Vertex(v)));
				c = c / double(piece->VertexCount());
				if(c.x >= x0 && c.x < x1 && c.y > y0 && c.y < y1 && c.z > sill && c.z < top)
				{
					changed = true;
					continue;
				}
				kept.AddFace(*piece);
			}
		}
		if(changed)
		{
			part->SetFaces(kept);
			cutAny = true;
		}
	}
	look = lookCopy;
	if(!cutAny)
	{
		delete lookCopy;
		return false;
	}
	AddOpeningFrame(design, 0, -.03, depth + .03, y0, y1, sill, top, true, look, back);
	delete lookCopy;

	AuScPart* window = AuScPart::Create(AuScPart::Part_Window);
	if(!window)
		return false;
	SetFlatPane(window, depth, width, sill, top);
	window->SetOpacity(.25f);
	window->Transform(back);
	window->SetGroupName(groupName);
	const bool ok = window->IsValid() && design.Parts().AddPart(*window) != 0;
	delete window;
	return ok;
}

void StyleDoor(AuScPart* part, bool hullDoor)
{
	AuScStatePart* door = dynamic_cast<AuScStatePart*>(part);
	if(!door)
		return;
	// Every state has its own mesh, and painting touches the current one.
	const QColor paint = hullDoor ? QColor(230, 180, 40) : QColor(70, 120, 175);
	const quint8 was = door->State();
	for(int state = 0; state < 256; ++state)
	{
		if(!door->HasState(quint8(state)))
			continue;
		door->SetState(quint8(state));
		AuScFaceList faces;
		door->Faces(faces);
		AuScSelectInfo all;
		for(int i = 0; i < faces.size(); ++i)
			all.m_Faces.insert(i);
		door->TextureUnwrap(all, SC_TEXTURE_INDEX(kSlotDoor), 6.0, AuScFaceList::UNWRAP_ByFace, 45.f, true, 0,
				AuMatrix4x4::IdentityMatrix());
		door->PaintFaces(all, paint);
	}
	door->SetState(was);
}

// A face lit like a field of light.
static void MakeShieldFace(AuScFace& face, const QColor& colour, float opacity)
{
	face.SetPaint(QColor(colour.red(), colour.green(), colour.blue()));
	face.SetOpacity(qBound(0.f, opacity, 1.f));
	face.SetSelfIllumination(1.f);
	for(int v = 0; v < face.VertexCount(); ++v)
		face.SetVertexGlow(v, colour);
}

quint16 AddShieldPane(AuDesign& design, const AuPoint& mn, const AuPoint& mx, const QColor& colour, float opacity,
		const QString& groupName, const AuPoint& facing)
{
	const AuPoint size = mx - mn;
	// The thin axis: across the pane.
	int axis = 0;
	if(size.y < size.x)
		axis = 1;
	if(size.z < (axis == 0 ? size.x : size.y))
		axis = 2;
	const AuPoint c = (mn + mx) * .5;
	AuPoint n(axis == 0 ? 1 : 0, axis == 1 ? 1 : 0, axis == 2 ? 1 : 0);
	// The pane's corners, in its plane.
	AuPoint p[4];
	if(axis == 0)
	{
		p[0] = AuPoint(c.x, mn.y, mn.z); p[1] = AuPoint(c.x, mx.y, mn.z);
		p[2] = AuPoint(c.x, mx.y, mx.z); p[3] = AuPoint(c.x, mn.y, mx.z);
	}
	else if(axis == 1)
	{
		p[0] = AuPoint(mn.x, c.y, mn.z); p[1] = AuPoint(mx.x, c.y, mn.z);
		p[2] = AuPoint(mx.x, c.y, mx.z); p[3] = AuPoint(mn.x, c.y, mx.z);
	}
	else
	{
		p[0] = AuPoint(mn.x, mn.y, c.z); p[1] = AuPoint(mx.x, mn.y, c.z);
		p[2] = AuPoint(mx.x, mx.y, c.z); p[3] = AuPoint(mn.x, mx.y, c.z);
	}
	return AddShieldQuad(design, p, facing.Length() > .5 ? (facing.Dot(n) < 0 ? n * -1.0 : n) : n,
			facing.Length() <= .5, colour, opacity, groupName);
}

quint16 AddShieldQuad(AuDesign& design, const AuPoint corners[4], const AuPoint& normal, bool bothSides,
		const QColor& colour, float opacity, const QString& groupName)
{
	QList<AuPoint> sides;
	sides << normal;
	if(bothSides)
		sides << normal * -1.0;
	AuScFaceList faces;
	for(const AuPoint& side : sides)
	{
		// Seen from 'side': the game sees a triangle from where
		// (V2 - V0) x (V1 - V0) points.
		const AuPoint& a = corners[0];
		const bool flip = (corners[2] - a).Cross(corners[1] - a).Dot(side) < 0;
		for(int t = 0; t < 2; ++t)
		{
			const AuPoint& b = corners[t + 1];
			const AuPoint& d = corners[t + 2];
			AuScFaceTri tri(AuScPoint(a, 0.f, 0.f, side), AuScPoint(flip ? d : b, 0.f, 0.f, side),
					AuScPoint(flip ? b : d, 0.f, 0.f, side));
			MakeShieldFace(tri, colour, opacity);
			faces.AddFace(tri);
		}
	}
	AuScDecal pane;
	pane.AddFaces(faces);
	pane.SetGroupName(groupName);
	if(!pane.IsValid())
		return 0;
	return design.Parts().AddPart(pane);
}

bool OpenForGood(AuDesign& design, quint16 doorId, AuPoint& mn, AuPoint& mx)
{
	AuScPart* door = design.Parts().value(doorId);
	if(!door || !door->IsDoor())
		return false;
	if(!door->ModelExtents(mn, mx))
		return false;
	for(AuScParts::iterator it = design.Parts().begin(); it != design.Parts().end(); ++it)
		if(it.value() && it.key() != doorId && it.value()->AssociatedPartId() == doorId)
			it.value()->SetAssociatedPart(0, 0);
	AuScParts deleted;
	return design.Parts().DeletePart(doorId, deleted);
}

void StyleShieldDoor(AuScPart* part, const QColor& colour, float opacity)
{
	AuScStatePart* door = dynamic_cast<AuScStatePart*>(part);
	if(!door)
		return;
	const quint8 was = door->State();
	for(int state = 0; state < 256; ++state)
	{
		if(!door->HasState(quint8(state)))
			continue;
		door->SetState(quint8(state));
		AuScFaceList faces;
		door->Faces(faces);
		for(AuScFace* f : faces)
			MakeShieldFace(*f, colour, opacity);
		door->SetFaces(faces);
	}
	door->SetState(was);
}

void SetUpRoomVoid(AuScRoomVoid& roomVoid, const QString& groupName, bool naturalGravity)
{
	roomVoid.SetGroupName(groupName);
	roomVoid.SetGravity(naturalGravity ? G_Natural : G_Artificial, AuPoint(0, 0, 1));
	roomVoid.SetHoldAccess(HOLD_Hold);
	roomVoid.SetPersonnelAccess(PERSONNEL_Everyone);
}

HOLD_ACCESS ShipRoomHoldAccess(const QString& roomType)
{
	const QString t = roomType.toLower();
	if(t == "galley")
		return HOLD_Pantry;
	if(t == "sick bay")
		return HOLD_Pharmacy;
	if(t == "engine room" || t == "fuel cell")
		return HOLD_FuelCoupling;
	if(t == "brig")
		return HOLD_Feeder;
	if(t == "barracks")
		return HOLD_Armory;
	if(t == "lounge")
		return HOLD_Bar;
	if(t == "crew cabin" || t == "officer cabin" || t == "stateroom" || t == "crew quarters")
		return HOLD_Wardrobe;
	if(t == "vehicle bay")
		return HOLD_VehicleBay;
	if(t == "hold" || t == "cargo hold" || t == "store")
		return HOLD_Hold;
	return HOLD_Inaccessible;
}

QString ShipRoomUse(const QString& roomType)
{
	switch(ShipRoomHoldAccess(roomType))
	{
	case HOLD_Pantry:		return "food (a galley)";
	case HOLD_Pharmacy:		return "medicine (a sick bay); the medic station goes here";
	case HOLD_FuelCoupling:	return "refuelling (an engine room)";
	case HOLD_Feeder:		return "feeding prisoners (a brig)";
	case HOLD_Armory:		return "the armory; troops' sea chests (barracks)";
	case HOLD_Bar:			return "the bar (a lounge)";
	case HOLD_Wardrobe:		return "clothes (a stateroom)";
	case HOLD_VehicleBay:	return "vehicles park, refuel and rearm here (a vehicle bay)";
	case HOLD_Hold:			return "the cargo hold";
	default:				break;
	}
	const QString t = roomType.toLower();
	if(t == "bridge")
		return "the bridge stations go here; no hold";
	if(t == "transporter room")
		return "the transporter station and its pads go here; no hold";
	if(t == "open to deck below")
		return "no floor: the room below reaches up through it";
	if(t == "zero-g shaft" || t == "gravity well")
		return "no gravity: people float up and down";
	if(t == "sensor room" || t == "shield room" || t == "weapon bay")
		return "its station goes here; no hold";
	if(t == "turbo lift" || t == "public lift")
		return "a turbolift: draw it on the same cells of each deck; it stops where it has a door, and carries "
				"people and vehicles";
	return "nothing in the game (a corridor)";
}

bool SetRoomUse(AuDesign& design, quint16 voidId, const QString& roomType)
{
	AuScPart* part = design.Parts().value(voidId);
	AuScRoomVoid* roomVoid = dynamic_cast<AuScRoomVoid*>(part);
	if(!roomVoid)
		return false;
	roomVoid->SetHoldAccess(ShipRoomHoldAccess(roomType));
	return true;
}

int GiveCargoAccess(AuDesign& design, const QList<QPair<quint16, QString> >& rooms)
{
	auto voidOf = [&design](quint16 id) { return dynamic_cast<AuScRoomVoid*>(design.Parts().value(id)); };
	for(const auto& r : rooms)
		if(AuScRoomVoid* v = voidOf(r.first))
			if(v->HoldAccess() == HOLD_Hold)
				return 0;
	int given = 0;
	for(const auto& r : rooms)
		if(AuScRoomVoid* v = voidOf(r.first))
			if(v->HoldAccess() == HOLD_Inaccessible && !IsLiftRoomType(r.second) && !IsZeroGRoomType(r.second))
			{
				v->SetHoldAccess(HOLD_Hold);
				++given;
			}
	return given;
}

bool SetRoomAccess(AuDesign& design, quint16 voidId, int access)
{
	AuScRoomVoid* roomVoid = dynamic_cast<AuScRoomVoid*>(design.Parts().value(voidId));
	if(!roomVoid)
		return false;
	roomVoid->SetPersonnelAccess(quint8(access & PERSONNEL_Everyone));
	return true;
}

bool AddBoxRoom(AuDesign& design, const QString& groupName, const AuPoint& mn, const AuPoint& mx,
		quint16& voidId, quint16& meshId, bool naturalGravity, const QColor& wallTint)
{
	return AddMeshRoom(design, groupName, BoxFaces(mn, mx), voidId, meshId, naturalGravity, wallTint);
}

bool AddMeshRoom(AuDesign& design, const QString& groupName, const AuScFaceList& faces,
		quint16& voidId, quint16& meshId, bool naturalGravity, const QColor& wallTint)
{
	voidId = meshId = 0;

	// The void is the air of the room. It is not associated with anything,
	// so it is always there.
	AuScFaceList voidFaces = faces;
	OrientAsVoid(voidFaces);
	AuScRoomVoid roomVoid;
	roomVoid.AddFaces(voidFaces);
	SetUpRoomVoid(roomVoid, groupName, naturalGravity);
	if(!roomVoid.IsValid())
		return false;
	voidId = design.Parts().AddPart(roomVoid);

	// The mesh is the visible interior surface.
	AuScFaceList roomFaces = faces;
	OrientAsRoom(roomFaces);
	// Every vertex normal square to its face and pointing into the room, as
	// in the user's scout. Ours pointed every way (most of them straight up,
	// along the walls), and the rooms came out very dark in the game.
	roomFaces.FlattenVertexNormals();
	if(!NormalsPointIn(roomFaces))
		roomFaces.ReverseVertexNormals();
	StyleRoomFaces(roomFaces, wallTint.isValid() ? wallTint : RoomTint(groupName));
	AuScRoom room;
	room.AddFaces(roomFaces);
	room.SetGroupName(groupName);
	// Sunlit and bright, the engine's default and what the rooms of the
	// working designs have. Rooms that were not sunlit came out very dark in
	// the game (the user's test of the Wedge, 2026-10-31).
	room.SetInteriorLighting(true, INTLIGHT_Bright);
	if(!room.IsValid())
		return false;
	meshId = design.Parts().AddPart(room);
	return voidId && meshId;
}

static bool AddDoorPart(AuDesign& design, const AuPoint& mn, const AuPoint& mx, bool hullDoor, quint16& doorId)
{
	AuScDoor door;
	door.AddFaces(BoxFaces(mn, mx));
	door.AddState(AuScDoor::Open);
	door.SetGroupName(hullDoor ? "Hull Door" : "Door");
	if(hullDoor)
		door.SetHullDoor(true);
	if(!door.IsValid())
		return false;
	doorId = design.Parts().AddPart(door);
	return doorId != 0;
}

// A void that only exists while the door is open.
template<class VoidType>
static bool AddDoorVoid(AuDesign& design, const AuPoint& mn, const AuPoint& mx, const QString& groupName, quint16 doorId)
{
	VoidType v;
	v.AddFaces(BoxFaces(mn, mx));
	v.SetGroupName(groupName);
	v.SetAssociatedPart(doorId, AuScDoor::Open);
	// The rooms' gravity. Left to its default a doorway has natural gravity: near
	// a planet that pulls towards the planet, whichever way the ship lies, which
	// turned people round in the doorway and could trap them there. (A void for
	// the hull has no gravity of its own to set.)
	v.SetGravity(G_Artificial, AuPoint(0, 0, 1));
	if(!v.IsValid())
		return false;
	return design.Parts().AddPart(v) != 0;
}

bool AddInteriorDoor(AuDesign& design, const AuPoint& slabMin, const AuPoint& slabMax, int normalAxis,
		const QString& groupName, quint16& doorId, quint16 roomMeshA, quint16 roomMeshB)
{
	doorId = 0;
	if(roomMeshA && roomMeshB)
	{
		// Cut the opening through both walls; the cut-away pieces become the door.
		AuPoint mn = slabMin, mx = slabMax;
		mn.z += .01;		// Not flush with the floor, so the cut has no coplanar faces.
		AuScFaceList jig = BoxFaces(mn, mx);
		OrientAsHull(jig);
		QList<quint16> added;
		if(JigCut(design, AuScPart::Part_DoorJig, jig, roomMeshA, roomMeshB, &added))
			for(quint16 id : added)
				if(AuScDoor* door = dynamic_cast<AuScDoor*>(design.Parts().value(id)))
				{
					door->SetGroupName("Door");
					doorId = id;
				}
	}
	if(!doorId && !AddDoorPart(design, slabMin, slabMax, false, doorId))
		return false;
	// So that it can be told from the wall it is cut out of.
	StyleDoor(design.Parts().value(doorId), false);

	// The doorway reaches into the room on both sides of the wall.
	AuPoint mn = slabMin, mx = slabMax;
	if(normalAxis == 0)
	{
		const double cx = (slabMin.x + slabMax.x) / 2;
		mn.x = cx - SHIPGEN_DOORWAY_REACH;
		mx.x = cx + SHIPGEN_DOORWAY_REACH;
	}
	else
	{
		const double cy = (slabMin.y + slabMax.y) / 2;
		mn.y = cy - SHIPGEN_DOORWAY_REACH;
		mx.y = cy + SHIPGEN_DOORWAY_REACH;
	}
	return AddDoorVoid<AuScRoomVoid>(design, mn, mx, groupName, doorId);
}

bool AddHatch(AuDesign& design, const AuPoint& jigMin, const AuPoint& jigMax, double reach,
		const QString& groupName, quint16& doorId, quint16 lowerMeshId, quint16 upperMeshId)
{
	doorId = 0;
	if(lowerMeshId && upperMeshId)
	{
		AuScFaceList jig = BoxFaces(jigMin, jigMax);
		OrientAsHull(jig);
		QList<quint16> added;
		if(JigCut(design, AuScPart::Part_DoorJig, jig, lowerMeshId, upperMeshId, &added))
			for(quint16 id : added)
				if(AuScDoor* door = dynamic_cast<AuScDoor*>(design.Parts().value(id)))
				{
					door->SetGroupName("Door");
					doorId = id;
				}
	}
	if(!doorId)
	{
		// No cut: a plate in the floor between the rooms.
		const double mid = (jigMin.z + jigMax.z) / 2;
		if(!AddDoorPart(design, AuPoint(jigMin.x, jigMin.y, mid - .2), AuPoint(jigMax.x, jigMax.y, mid + .2), false, doorId))
			return false;
	}
	StyleDoor(design.Parts().value(doorId), false);
	return AddDoorVoid<AuScRoomVoid>(design, AuPoint(jigMin.x, jigMin.y, jigMin.z - reach),
			AuPoint(jigMax.x, jigMax.y, jigMax.z + reach), groupName, doorId);
}

// The point of triangle abc closest to p (Ericson, Real-Time Collision
// Detection, 5.1.5).
static AuPoint ClosestOnTriangle(const AuPoint& p, const AuPoint& a, const AuPoint& b, const AuPoint& c)
{
	const AuPoint ab = b - a, ac = c - a, ap = p - a;
	const double d1 = ab.Dot(ap), d2 = ac.Dot(ap);
	if(d1 <= 0 && d2 <= 0)
		return a;
	const AuPoint bp = p - b;
	const double d3 = ab.Dot(bp), d4 = ac.Dot(bp);
	if(d3 >= 0 && d4 <= d3)
		return b;
	const double vc = d1 * d4 - d3 * d2;
	if(vc <= 0 && d1 >= 0 && d3 <= 0)
		return a + ab * (d1 / (d1 - d3));
	const AuPoint cp = p - c;
	const double d5 = ab.Dot(cp), d6 = ac.Dot(cp);
	if(d6 >= 0 && d5 <= d6)
		return c;
	const double vb = d5 * d2 - d1 * d6;
	if(vb <= 0 && d2 >= 0 && d6 <= 0)
		return a + ac * (d2 / (d2 - d6));
	const double va = d3 * d6 - d5 * d4;
	if(va <= 0 && (d4 - d3) >= 0 && (d5 - d6) >= 0)
		return b + (c - b) * ((d4 - d3) / ((d4 - d3) + (d5 - d6)));
	const double denom = 1.0 / (va + vb + vc);
	return a + ab * (vb * denom) + ac * (vc * denom);
}

quint16 HullPartAt(const AuDesign& design, const AuPoint& p)
{
	quint16 best = 0;
	double bestDistance = 1e30;
	const AuScParts& parts = design.Parts();
	for(AuScParts::const_iterator it = parts.constBegin(); it != parts.constEnd(); ++it)
	{
		const AuScPart* part = it.value();
		// The frames round openings are hull parts too, but never the hull
		// to cut.
		if(!part || part->IsOmitted() || !part->IsHullMesh() || part->GroupName() == "Frame")
			continue;
		AuScFaceList faces;
		part->Faces(faces);
		AuScTriList tris;
		faces.Triangles(tris);
		for(const AuScTri& t : tris)
		{
			const double d = (ClosestOnTriangle(p, AuPoint(t.V0()), AuPoint(t.V1()), AuPoint(t.V2())) - p).Length();
			if(d < bestDistance)
			{
				bestDistance = d;
				best = it.key();
			}
		}
	}
	return best;
}

bool AddHullHatch(AuDesign& design, const AuPoint& mn, const AuPoint& mx, double roomZ, double surfaceZ, double floorZ,
		bool up, const QString& groupName, quint16& doorId, quint16 roomMeshId)
{
	doorId = 0;
	const double sgn = up ? 1.0 : -1.0;
	auto span = [&](double from, double to, AuPoint& a, AuPoint& b) {
		a = AuPoint(mn.x, mn.y, qMin(from, to));
		b = AuPoint(mx.x, mx.y, qMax(from, to));
	};
	// The cut: from a little inside the room, through the ceiling or floor
	// and the hull, to well beyond the surface.
	if(roomMeshId)
	{
		AuPoint a, b;
		span(roomZ - sgn * .4, surfaceZ + sgn * 3.0, a, b);
		const quint16 hullId = HullPartAt(design, AuPoint((mn.x + mx.x) / 2, (mn.y + mx.y) / 2, surfaceZ));
		AuScFaceList jig = BoxFaces(a, b);
		OrientAsHull(jig);
		QList<quint16> added;
		if(hullId && JigCut(design, AuScPart::Part_DoorJig, jig, hullId, roomMeshId, &added))
			for(quint16 id : added)
				if(AuScDoor* door = dynamic_cast<AuScDoor*>(design.Parts().value(id)))
				{
					door->SetHullDoor(true);
					door->SetGroupName("Hull Door");
					doorId = id;
				}
	}
	if(!doorId)
	{
		// No cut: a plate in the hull's surface.
		const double z = surfaceZ - sgn * .3;
		if(!AddDoorPart(design, AuPoint(mn.x, mn.y, z - .2), AuPoint(mx.x, mx.y, z + .2), true, doorId))
			return false;
	}
	if(AuScDoor* door = dynamic_cast<AuScDoor*>(design.Parts().value(doorId)))
	{
		const AuPoint middle((mn.x + mx.x) / 2, (mn.y + mx.y) / 2, 0);
		door->SetDoorOpLocs(AuPoint(middle.x, middle.y, floorZ + 4.0), AuPoint(middle.x, middle.y, surfaceZ + sgn * (up ? 4.0 : 1.0)));
	}
	StyleDoor(design.Parts().value(doorId), true);
	// The doorway, from inside the room to just outside the hull, and the
	// opening through the hull, a margin bigger across.
	AuPoint a, b;
	span(roomZ - sgn * SHIPGEN_DOORWAY_REACH, surfaceZ + sgn * SHIPGEN_DOORWAY_OUTSIDE, a, b);
	if(!AddDoorVoid<AuScRoomVoid>(design, a, b, groupName, doorId))
		return false;
	// Out of a ceiling someone climbs out head first, so the hull's margin is
	// taken away a person's height over the surface as well.
	span(roomZ - sgn * .5, surfaceZ + sgn * (SHIPGEN_DOORWAY_OUTSIDE + (up ? 6.5 : 0.0)), a, b);
	a -= AuPoint(SHIPGEN_HULL_VOID_MARGIN, SHIPGEN_HULL_VOID_MARGIN, 0);
	b += AuPoint(SHIPGEN_HULL_VOID_MARGIN, SHIPGEN_HULL_VOID_MARGIN, 0);
	return AddDoorVoid<AuScHullVoid>(design, a, b, "Hull Door", doorId);
}

bool AddHullDoor(AuDesign& design, const AuPoint& slabMin, const AuPoint& slabMax, const AuPoint& outward,
		double roomWall, double surface, const QString& groupName, quint16& doorId,
		quint16 roomMeshId, double clearBelowZ)
{
	doorId = 0;
	const bool alongX = fabs(outward.x) > fabs(outward.y);
	const double sgn = alongX ? (outward.x > 0 ? 1. : -1.) : (outward.y > 0 ? 1. : -1.);
	auto span = [&](AuPoint& mn, AuPoint& mx, double from, double to) {
		if(alongX)
		{
			mn.x = qMin(from, to);
			mx.x = qMax(from, to);
		}
		else
		{
			mn.y = qMin(from, to);
			mx.y = qMax(from, to);
		}
	};
	auto widen = [&](AuPoint& mn, AuPoint& mx, double by) {
		if(alongX)
		{
			mn.y -= by;
			mx.y += by;
		}
		else
		{
			mn.x -= by;
			mx.x += by;
		}
	};

	// The door: cut through the room wall and the hull, like the game's
	// designer does it, or a plain slab.
	if(roomMeshId)
	{
		AuPoint mn = slabMin, mx = slabMax;
		mn.z += .01;		// Not flush with the floor, so the cut has no coplanar faces.
		span(mn, mx, roomWall - sgn * .05, surface + sgn * 3.0);
		AuPoint middle = (slabMin + slabMax) / 2.0;
		if(alongX)
			middle.x = surface;
		else
			middle.y = surface;
		const quint16 hullId = HullPartAt(design, middle);
		AuScFaceList jig = BoxFaces(mn, mx);
		OrientAsHull(jig);
		QList<quint16> added;
		if(!qgetenv("SHIPGEN_DEBUG").isEmpty())
			fprintf(stderr, "hull door of '%s': cutting hull part %d, slab %.1f %.1f %.1f .. %.1f %.1f %.1f\n",
					qPrintable(groupName), int(hullId), slabMin.x, slabMin.y, slabMin.z, slabMax.x, slabMax.y, slabMax.z);
		if(hullId && JigCut(design, AuScPart::Part_DoorJig, jig, hullId, roomMeshId, &added, alongX ? 0 : 1, false))
			for(quint16 id : added)
				if(AuScDoor* door = dynamic_cast<AuScDoor*>(design.Parts().value(id)))
				{
					door->SetHullDoor(true);
					door->SetGroupName("Hull Door");
					doorId = id;
				}
	}
	if(!doorId && !AddDoorPart(design, slabMin, slabMax, true, doorId))
		return false;

	// Where the door is opened and closed: just in front of it inside the
	// room, and just outside the hull, 4 ft up. Left unset, the game takes
	// the middle of the closed door, which for a door made of the room
	// wall and the hull far apart (a bay door some way in from the hull)
	// is inside the hull, out of reach: the user could not find where to
	// open the Wedge's bay door.
	if(AuScDoor* door = dynamic_cast<AuScDoor*>(design.Parts().value(doorId)))
	{
		AuPoint in = (slabMin + slabMax) / 2.0, out = in;
		in.z = out.z = slabMin.z + 4.0;
		if(alongX)
		{
			in.x = roomWall - sgn * 1.0;
			out.x = surface + sgn * 1.0;
		}
		else
		{
			in.y = roomWall - sgn * 1.0;
			out.y = surface + sgn * 1.0;
		}
		door->SetDoorOpLocs(in, out);
	}
	StyleDoor(design.Parts().value(doorId), true);

	// The doorway, from inside the room to just outside the hull.
	AuPoint mn = slabMin, mx = slabMax;
	span(mn, mx, roomWall - sgn * SHIPGEN_DOORWAY_REACH, surface + sgn * SHIPGEN_DOORWAY_OUTSIDE);
	if(!AddDoorVoid<AuScRoomVoid>(design, mn, mx, groupName, doorId))
		return false;

	// The opening through the hull, while the door is open. It is bigger than
	// the door all round except at the floor, so that nobody gets caught on
	// its edge.
	AuPoint hmn = slabMin, hmx = slabMax;
	span(hmn, hmx, roomWall - sgn * .5, surface + sgn * SHIPGEN_DOORWAY_OUTSIDE);
	widen(hmn, hmx, SHIPGEN_HULL_VOID_MARGIN);
	hmx.z += SHIPGEN_HULL_VOID_MARGIN;
	if(!AddDoorVoid<AuScHullVoid>(design, hmn, hmx, "Hull Door", doorId))
		return false;

	// A floor through the doorway, flush with the room's floor: cutting the
	// opening takes away whatever was under it, and without a floor there
	// the user had to jump to get in. It reaches a little past the hull
	// surface, towards the ladder.
	{
		AuPoint tmn = slabMin, tmx = slabMax;
		span(tmn, tmx, roomWall - sgn * .2, surface + sgn * SHIPGEN_THRESHOLD_OUTSIDE);
		tmx.z = slabMin.z;
		tmn.z = slabMin.z - .4;
		AuScFaceList faces = BoxFaces(tmn, tmx);
		OrientAsHull(faces);
		AuScHull threshold;
		threshold.AddFaces(faces);
		threshold.SetGroupName("Frame");
		if(threshold.IsValid())
			design.Parts().AddPart(threshold);
	}

	// The way up to the door from outside, always clear: from just beyond
	// the threshold outwards (as in the scout, where it starts 0.9 ft out, so
	// that it does not take the floor of the doorway away), and from where
	// the hull stops being in the way of the ladder to above the door.
	//
	// Outwards as far as the game's zone round the hull reaches: it keeps
	// everyone out of the hull's outlines seen from above, the side and the
	// front, each 2 ft bigger (AuScSilhouette3d), so beside a hull that is
	// wider below the door, people stepping out were stopped 1 to 2 m past
	// the door, and could not come in from outside (the arness, 7 November
	// 2026). Asked of the hull parts themselves, across the door's width and
	// height.
	double reach = SHIPGEN_HULL_VOID_OUTSIDE;
	{
		// Only the parts' own obstructions are asked here: not the hull's
		// volume, which the game counts on a grid of 1 m cubes, so that
		// working it out again at every door made a big ship's build take
		// many minutes.
		design.Parts().RefreshObstructionsCache();
		QList<const AuScPart*> hulls;
		for(AuScParts::const_iterator it = design.Parts().constBegin(); it != design.Parts().constEnd(); ++it)
			if(it.value() && it.value()->IsHullMesh())
				hulls << it.value();
		auto blocked = [&](double d) {
			for(double fu : { .05, .5, .95 })
				for(double fz : { .05, .5, .95 })
				{
					AuPoint p(slabMin.x + (slabMax.x - slabMin.x) * fu, slabMin.y + (slabMax.y - slabMin.y) * fu,
							slabMin.z + .5 + (slabMax.z - slabMin.z - .5) * fz);
					if(alongX)
						p.x = surface + sgn * d;
					else
						p.y = surface + sgn * d;
					AuPoint hit, normal;
					for(const AuScPart* hull : hulls)
						if(hull->IsPathBlocked(p, p, hit, normal))
							return true;
				}
			return false;
		};
		for(double d = SHIPGEN_HULL_VOID_OUTSIDE; d < SHIPGEN_HULL_VOID_OUTSIDE_MOST; d += .5)
			if(!blocked(d))
			{
				reach = qMax(reach, d + 1.0);
				break;
			}
			else
				reach = d + 1.0;
	}
	AuPoint omn = slabMin, omx = slabMax;
	span(omn, omx, surface + sgn * (SHIPGEN_THRESHOLD_OUTSIDE + .05), surface + sgn * reach);
	widen(omn, omx, SHIPGEN_HULL_VOID_MARGIN);
	omx.z += SHIPGEN_HULL_VOID_MARGIN;
	omn.z = qMin(slabMin.z, clearBelowZ);
	AuScHullVoid outside;
	outside.AddFaces(BoxFaces(omn, omx));
	outside.SetGroupName("Hull Door");
	return outside.IsValid() && design.Parts().AddPart(outside) != 0;
}

// A side view ('profile': points (u, h, 0), u along 'dir', h up) made solid
// across 'dir', 'halfWidth' to either side, with (0, 0) at 'origin'. 'dir'
// is along x or y.
static AuScFaceList ProfilePrism(const AuPointArray& profile, const AuPoint& dir, const AuPoint& origin, double halfWidth)
{
	const bool alongX = fabs(dir.x) > fabs(dir.y);
	const double sgn = alongX ? (dir.x > 0 ? 1. : -1.) : (dir.y > 0 ? 1. : -1.);
	AuScFaceList faces;
	faces.MakeExtrusion(profile, AuPoint(0, 0, 2 * halfWidth), AuMatrix4x4::IdentityMatrix(), 1, true);
	// From (u, h, w) to the design: u along 'dir', h up, w across.
	AuMatrix4x4 t;
	t.LoadIdentity();
	t.Translate(origin);
	if(!alongX)
		t.RotateAxis(M_PI/2, 0, 0, 1);
	if(sgn < 0)
		t.RotateAxis(M_PI, 0, 0, 1);
	t.RotateAxis(M_PI/2, 1, 0, 0);
	t.Translate(AuPoint(0, 0, -halfWidth));
	faces.Transform(t);
	OrientAsHull(faces);
	return faces;
}

bool AddDoorRamp(AuDesign& design, const AuPoint& slabMin, const AuPoint& slabMax, const AuPoint& outward,
		double surface, double groundZ, AuPoint& top, AuPoint& foot, double runPerRise, double maxRise)
{
	const bool alongX = fabs(outward.x) > fabs(outward.y);
	const double sgn = alongX ? (outward.x > 0 ? 1. : -1.) : (outward.y > 0 ? 1. : -1.);
	const double z0 = slabMin.z;
	const double rise = z0 - groundZ;
	if(rise < .5 || rise > maxRise)
		return false;
	const double width = alongX ? slabMax.y - slabMin.y : slabMax.x - slabMin.x;
	const double across = alongX ? (slabMin.y + slabMax.y)/2 : (slabMin.x + slabMax.x)/2;

	// The side view, out from the hull surface ('u') and up from the floor
	// ('h'): a landing level with the floor across the threshold, then the
	// slope down to the ground, as at the door of the user's aircraft
	// factory (a level barrier, then a sloped one).
	const double u0 = -.2, uLanding = SHIPGEN_THRESHOLD_OUTSIDE + 1.0;
	const double u1 = uLanding + rise * runPerRise;
	// A wedge: thick under the landing, coming to an edge at the foot. The
	// visible ramp is a hull part, and the game sets a landed ship down on
	// its lowest hull part, so a ramp as thick at the foot as at the top
	// put the ground a foot below the end of the slope: a ledge that stopped
	// people and vehicles alike (the user's door test, 2026-11-06).
	// The full thickness holds until the slope is that close to the ground:
	// the game misses thin parts of a part.
	const double thick = qMin(1.0, rise);
	const double uFlat = qMax(uLanding, u1 - thick * runPerRise);
	AuPointArray profile;
	profile.append(AuPoint(u0, -thick, 0));
	profile.append(AuPoint(uFlat, -rise, 0));
	profile.append(AuPoint(u1, -rise, 0));
	profile.append(AuPoint(uLanding, 0, 0));
	profile.append(AuPoint(u0, 0, 0));
	const AuPoint origin = alongX ? AuPoint(surface, across, z0) : AuPoint(across, surface, z0);
	auto ramp = [&](double halfWidth) { return ProfilePrism(profile, outward, origin, halfWidth); };

	// What is walked on (invisible), and what is seen, a little narrower.
	AuScBarrier barrier;
	// The Barrier goes on down the slope a foot into the ground, at its full
	// thickness: the game does not find the last thin part of a slope (the
	// probe found the walk ending 0.6 ft above the ground), and a Barrier does
	// not count when the game sets the ship down, so it does not move the
	// ground.
	const double sink = 1.0, u2 = u1 + sink * runPerRise;
	AuPointArray deeper;
	deeper.append(AuPoint(u0, -1.0, 0));
	deeper.append(AuPoint(u2, -rise - sink - 1.0, 0));
	deeper.append(AuPoint(u2, -rise - sink, 0));
	deeper.append(AuPoint(uLanding, 0, 0));
	deeper.append(AuPoint(u0, 0, 0));
	barrier.AddFaces(ProfilePrism(deeper, outward, origin, width/2));
	barrier.SetGroupName("Hull Door");
	// The visible ramp is a hull part, not a mesh: the engine only looks for
	// barriers inside the extents of the hull parts (AuScParts::
	// IsPathBlocked), so with a mesh the part of the ramp beyond the hull
	// side was a ghost in the user's test. The hull void over it keeps it
	// from blocking anyone itself.
	AuScHull mesh;
	mesh.AddFaces(ramp(width/2 - .1));
	mesh.SetGroupName("Frame");
	if(!barrier.IsValid() || !mesh.IsValid())
		return false;
	if(!design.Parts().AddPart(mesh))
		return false;
	top = alongX ? AuPoint(surface + sgn * uLanding, across, z0) : AuPoint(across, surface + sgn * uLanding, z0);
	foot = alongX ? AuPoint(surface + sgn * u1, across, groundZ) : AuPoint(across, surface + sgn * u1, groundZ);
	if(!design.Parts().AddPart(barrier))
		return false;

	// The hull does not stop anyone anywhere over the ramp.
	AuPoint vmn = slabMin, vmx = slabMax;
	// Out past the foot by more than the 2 ft the game keeps clear round a hull
	// part (the visible ramp is one): with only 1.5 ft, an invisible strip
	// 2.5 ft high stood just past the foot (door-check's walk up the ramp).
	const double pastFoot = SHIPGEN_OBSTRUCT_MARGIN + .5;
	// And past the end of the Barrier sunk into the ground, which on a long,
	// gentle ramp reaches further: past it, the end stood 1 ft out of the
	// ground.
	const double a = surface + sgn * (SHIPGEN_THRESHOLD_OUTSIDE + .05), b = surface + sgn * (qMax(u1, u2) + pastFoot);
	if(alongX)
	{
		vmn.x = qMin(a, b);
		vmx.x = qMax(a, b);
		vmn.y -= pastFoot;
		vmx.y += pastFoot;
	}
	else
	{
		vmn.y = qMin(a, b);
		vmx.y = qMax(a, b);
		vmn.x -= pastFoot;
		vmx.x += pastFoot;
	}
	vmn.z = groundZ - 1.0;
	vmx.z += SHIPGEN_HULL_VOID_MARGIN;
	AuScHullVoid clear;
	clear.AddFaces(BoxFaces(vmn, vmx));
	clear.SetGroupName("Hull Door");
	return clear.IsValid() && design.Parts().AddPart(clear) != 0;
}

int AddHullClearance(AuDesign& design, double gap, double height, int* blockedCells, int* clearedCells)
{
	if(blockedCells)
		*blockedCells = 0;
	if(clearedCells)
		*clearedCells = 0;
	AuScParts& parts = design.Parts();
	AuPoint hmn, hmx;
	parts.HullExtents(hmn, hmx);
	if(!(hmx.x > hmn.x && hmx.y > hmn.y && hmx.z > hmn.z))
		return 0;
	// The game's outlines of each part are cached; the caller builds them
	// afresh first, when every part is in place.

	// Everything that is there to bump into: every part but the voids, the
	// walk paths and the decals.
	AuScFaceList solidFaces;
	for(AuScParts::const_iterator it = parts.constBegin(); it != parts.constEnd(); ++it)
	{
		const AuScPart* p = it.value();
		if(!p || p->IsOmitted() || p->IsRoomVoid() || p->IsHullVoid() || p->IsEnvironmentVoid() || p->IsPath()
				|| p->IsDecal())
			continue;
		AuScFaceList faces;
		p->Faces(faces);
		solidFaces.AddFaces(faces);
	}
	AuScTriList triangles;
	solidFaces.Triangles(triangles);
	const SolidMesh solid(triangles);
	if(!solid.IsValid())
		return 0;

	// The ground is the bottom of the hull: the game sets a landed ship down
	// on its lowest hull part.
	const double ground = hmn.z, zLo = ground - 1.0, zHi = ground + height;
	// A grid of columns over the hull and the 2 ft round it, and a column
	// more, which is always clear, to start the flood from.
	const double reach = SHIPGEN_OBSTRUCT_MARGIN + 2.0;
	double cell = 1.0;
	const double x0 = floor(hmn.x - reach), y0 = floor(hmn.y - reach);
	int nx = int(ceil((hmx.x + reach - x0) / cell)), ny = int(ceil((hmx.y + reach - y0) / cell));
	while(double(nx) * ny > 4e6)
	{
		cell *= 2;
		nx = int(ceil((hmx.x + reach - x0) / cell));
		ny = int(ceil((hmx.y + reach - y0) / cell));
	}
	if(nx < 3 || ny < 3)
		return 0;
	auto at = [&](int i, int j) { return j * nx + i; };

	// Open: no part within 'gap' of the column, from below the ground to
	// above head height.
	QVector<char> open(nx * ny, 0);
	for(int j = 0; j < ny; ++j)
		for(int i = 0; i < nx; ++i)
		{
			const double cx = x0 + i * cell, cy = y0 + j * cell;
			open[at(i, j)] = !solid.BoxHitsSurface(AuPoint(cx - gap, cy - gap, zLo), AuPoint(cx + cell + gap, cy + cell + gap, zHi + gap));
		}

	// Outside: open and reached from the edge of the grid.
	QVector<char> outside(nx * ny, 0);
	QVector<int> queue;
	queue.reserve(nx * ny / 4);
	auto seed = [&](int i, int j) {
		const int k = at(i, j);
		if(open.at(k) && !outside.at(k))
		{
			outside[k] = 1;
			queue << k;
		}
	};
	for(int i = 0; i < nx; ++i)
	{
		seed(i, 0);
		seed(i, ny - 1);
	}
	for(int j = 0; j < ny; ++j)
	{
		seed(0, j);
		seed(nx - 1, j);
	}
	for(int q = 0; q < queue.size(); ++q)
	{
		const int k = queue.at(q), i = k % nx, j = k / nx;
		if(i > 0)
			seed(i - 1, j);
		if(i < nx - 1)
			seed(i + 1, j);
		if(j > 0)
			seed(i, j - 1);
		if(j < ny - 1)
			seed(i, j + 1);
	}

	// Of that, what the game would block, at the feet, the middle or the
	// head. Only the solids count: out here a void could only clear what is
	// already clear, and a barrier stops people even in a void. Each solid
	// blocks no further out than its box and the margin round it, so most
	// are skipped at once; the hull goes first, as the likeliest.
	struct Solid
	{
		const AuScPart*	part;
		AuPoint			mn, mx;
	};
	QVector<Solid> solids;
	for(int pass = 0; pass < 2; ++pass)
		for(AuScParts::const_iterator it = parts.constBegin(); it != parts.constEnd(); ++it)
		{
			const AuScPart* p = it.value();
			if(!p || p->IsOmitted() || p->IsRoomVoid() || p->IsHullVoid() || p->IsEnvironmentVoid() || p->IsPath()
					|| p->IsDecal() || p->IsBarrier() || p->IsHullMesh() != (pass == 0))
				continue;
			Solid sd;
			sd.part = p;
			if(!p->ModelExtents(sd.mn, sd.mx))
				continue;
			const double m = SHIPGEN_OBSTRUCT_MARGIN + 1.0;	// And a silhouette pixel.
			sd.mn -= AuPoint(m, m, m);
			sd.mx += AuPoint(m, m, m);
			if(sd.mn.z > ground + 5.0 || sd.mx.z < ground)
				continue;
			solids << sd;
		}
	auto blockedAt = [&](const AuPoint& p) {
		for(const Solid& sd : solids)
			if(p.x >= sd.mn.x && p.x <= sd.mx.x && p.y >= sd.mn.y && p.y <= sd.mx.y && p.z >= sd.mn.z && p.z <= sd.mx.z)
			{
				AuPoint hit, normal;
				if(sd.part->IsPathBlocked(p, p, hit, normal))
					return true;
			}
		return false;
	};
	QVector<char> need(nx * ny, 0);
	int blocked = 0, needed = 0;
	for(int j = 0; j < ny; ++j)
		for(int i = 0; i < nx; ++i)
		{
			const int k = at(i, j);
			if(!outside.at(k))
			{
				// Next to the hull or under it: only the rim, the ground a
				// walker could reach, is counted (for the report).
				bool rim = false;
				for(int dj = -1; dj <= 1 && !rim; ++dj)
					for(int di = -1; di <= 1 && !rim; ++di)
					{
						const int ii = i + di, jj = j + dj;
						if(ii >= 0 && jj >= 0 && ii < nx && jj < ny && outside.at(at(ii, jj)))
							rim = true;
					}
				if(!rim)
					continue;
			}
			const double cx = x0 + (i + .5) * cell, cy = y0 + (j + .5) * cell;
			bool isBlocked = false;
			for(double h : { .05, 2.5, 5.0 })
				if(blockedAt(AuPoint(cx, cy, ground + h)))
				{
					isBlocked = true;
					break;
				}
			if(!isBlocked)
				continue;
			++blocked;
			if(outside.at(k))
			{
				need[k] = 1;
				++needed;
			}
		}
	const double cellArea = cell * cell;
	if(blockedCells)
		*blockedCells = int(blocked * cellArea);
	if(clearedCells)
		*clearedCells = int(needed * cellArea);
	if(!needed)
		return 0;

	// The cells as few boxes as will do: each grows along x, then along y
	// while the whole row is still wanted.
	QList<QPair<AuPoint, AuPoint> > boxes;
	for(int j = 0; j < ny; ++j)
		for(int i = 0; i < nx; ++i)
		{
			if(!need.at(at(i, j)))
				continue;
			int w = 1;
			while(i + w < nx && need.at(at(i + w, j)))
				++w;
			int h = 1;
			for(;;)
			{
				if(j + h >= ny)
					break;
				bool full = true;
				for(int ii = i; ii < i + w && full; ++ii)
					full = need.at(at(ii, j + h));
				if(!full)
					break;
				++h;
			}
			for(int jj = j; jj < j + h; ++jj)
				for(int ii = i; ii < i + w; ++ii)
					need[at(ii, jj)] = 0;
			boxes << qMakePair(AuPoint(x0 + i * cell, y0 + j * cell, zLo),
					AuPoint(x0 + (i + w) * cell, y0 + (j + h) * cell, zHi));
		}

	// A few dozen boxes to a part: the game tests a point against a void's
	// faces one by one once it is inside the void's bounds.
	const int perPart = 48;
	int added = 0;
	for(int b = 0; b < boxes.size(); b += perPart)
	{
		AuScHullVoid clear;
		for(int k = b; k < qMin(boxes.size(), b + perPart); ++k)
			clear.AddFaces(BoxFaces(boxes.at(k).first, boxes.at(k).second));
		clear.SetGroupName("Hull Clearance");
		if(clear.IsValid() && design.Parts().AddPart(clear))
			added += qMin(boxes.size(), b + perPart) - b;
	}
	return added;
}

const char* LadderGroupPrefix()
{
	return "Ladder";
}

bool AddShaft(AuDesign& design, const QString& groupName, const AuPoint& mn, const AuPoint& mx, quint16& voidId)
{
	voidId = 0;
	AuScRoomVoid shaft;
	shaft.AddFaces(BoxFaces(mn, mx));
	SetUpRoomVoid(shaft, groupName, false);
	shaft.SetHoldAccess(HOLD_Inaccessible);		// A way through, not a hold.
	if(!shaft.IsValid())
		return false;
	voidId = design.Parts().AddPart(shaft);
	return voidId != 0;
}

bool AddVoid(AuDesign& design, const QString& groupName, const AuScFaceList& faces, quint16& voidId)
{
	voidId = 0;
	AuScFaceList voidFaces = faces;
	OrientAsVoid(voidFaces);
	AuScRoomVoid v;
	v.AddFaces(voidFaces);
	SetUpRoomVoid(v, groupName, false);
	if(!v.IsValid())
		return false;
	voidId = design.Parts().AddPart(v);
	return voidId != 0;
}

bool SetVoidGravity(AuDesign& design, quint16 voidId, GRAVITY gravity)
{
	AuScPart* part = voidId ? design.Parts().value(voidId) : 0;
	if(!part)
		return false;
	part->SetGravity(gravity, AuPoint(0, 0, 1));
	return part->GravityType() == gravity;
}

bool CutLadderOpening(AuDesign& design, const AuPoint& mn, const AuPoint& mx, quint16 lowerRoomId, quint16 upperRoomId)
{
	return CutOpening(design, BoxFaces(mn, mx), lowerRoomId, upperRoomId);
}

bool CutOpening(AuDesign& design, const AuScFaceList& jigFaces, quint16 lowerRoomId, quint16 upperRoomId)
{
	// One of them may be 0: one wall cut (a tall hull door's upper decks).
	if(!lowerRoomId && !upperRoomId)
		return false;
	AuScFaceList jig = jigFaces;
	OrientAsHull(jig);
	QList<quint16> added;
	if(!JigCut(design, AuScPart::Part_CuttingJig, jig, lowerRoomId, upperRoomId, &added))
		return false;
	// The cutting jig keeps the cut-away plug as a part of its own; the
	// opening is what is wanted.
	AuScParts deleted;
	for(quint16 id : added)
		design.Parts().DeletePart(id, deleted);
	return true;
}

bool AddLadderMesh(AuDesign& design, const AuPoint& bottom, const AuPoint& top, const AuPoint& facing,
		const QString& groupName, double ahead, double above, bool asHull)
{
	const bool alongX = fabs(facing.x) > fabs(facing.y);
	const double sgn = alongX ? (facing.x > 0 ? 1. : -1.) : (facing.y > 0 ? 1. : -1.);
	const double rail = .15, halfWidth = .75;
	const double z0 = bottom.z, z1 = top.z + above;
	auto box = [&](double a0, double a1, double b0, double b1, double c0, double c1) {
		// 'a' is ahead of the climber, 'b' across, 'c' up.
		const double ax = alongX ? bottom.x : bottom.y, bx = alongX ? bottom.y : bottom.x;
		const AuPoint p0 = alongX ? AuPoint(ax + sgn * a0, bx + b0, c0) : AuPoint(bx + b0, ax + sgn * a0, c0);
		const AuPoint p1 = alongX ? AuPoint(ax + sgn * a1, bx + b1, c1) : AuPoint(bx + b1, ax + sgn * a1, c1);
		return BoxFaces(p0.Min(p1), p0.Max(p1));
	};
	AuScFaceList faces;
	faces.AddFaces(box(ahead, ahead + rail, -halfWidth - rail, -halfWidth, z0, z1));
	faces.AddFaces(box(ahead, ahead + rail, halfWidth, halfWidth + rail, z0, z1));
	for(double z = z0 + 1.0; z < z1 - .2; z += 1.0)
		faces.AddFaces(box(ahead, ahead + rail, -halfWidth, halfWidth, z, z + rail * .7));
	OrientAsHull(faces);
	if(asHull)
	{
		AuScHull ladder;
		ladder.AddFaces(faces);
		ladder.SetGroupName(groupName);
		return ladder.IsValid() && design.Parts().AddPart(ladder) != 0;
	}
	AuScMesh ladder;
	ladder.AddFaces(faces);
	ladder.SetGroupName(groupName);
	if(!ladder.IsValid())
		return false;
	return design.Parts().AddPart(ladder) != 0;
}

bool AddOutsideLadderClearance(AuDesign& design, const AuPoint& ladderFoot, const AuPoint& outward, double surface,
		double doorFloor)
{
	const bool alongX = fabs(outward.x) > fabs(outward.y);
	const double sgn = alongX ? (outward.x > 0 ? 1. : -1.) : (outward.y > 0 ? 1. : -1.);
	// From just beyond the doorway's floor to well past the 2 ft the game
	// keeps clear round the hull, and round the ladder's own rails (a hull
	// part), and wide enough to come at it slantwise.
	const double out0 = surface + sgn * (SHIPGEN_THRESHOLD_OUTSIDE + .05), out1 = surface + sgn * 3.5;
	const double halfWidth = 3.5;
	AuPoint mn, mx;
	(alongX ? mn.x : mn.y) = qMin(out0, out1);
	(alongX ? mx.x : mx.y) = qMax(out0, out1);
	(alongX ? mn.y : mn.x) = (alongX ? ladderFoot.y : ladderFoot.x) - halfWidth;
	(alongX ? mx.y : mx.x) = (alongX ? ladderFoot.y : ladderFoot.x) + halfWidth;
	mn.z = ladderFoot.z - 1.0;
	mx.z = doorFloor - .01;
	if(mx.z - mn.z < .5)
		return false;
	AuScHullVoid clear;
	clear.AddFaces(BoxFaces(mn, mx));
	clear.SetGroupName("Hull Door");
	return clear.IsValid() && design.Parts().AddPart(clear) != 0;
}

bool AddStairFlight(AuDesign& design, const AuPoint& foot, const AuPoint& dir, double width, double run, double rise,
		const QString& groupName, bool ramp, bool outdoors)
{
	// What is seen: a mesh indoors, a hull part outdoors.
	auto addSeen = [&](const AuScFaceList& faces) {
		if(outdoors)
		{
			AuScHull hull;
			hull.AddFaces(faces);
			hull.SetGroupName("Frame");
			return hull.IsValid() && design.Parts().AddPart(hull) != 0;
		}
		AuScMesh mesh;
		mesh.AddFaces(faces);
		mesh.SetGroupName(groupName);
		return mesh.IsValid() && design.Parts().AddPart(mesh) != 0;
	};
	if(run < 1 || rise < .5 || width < 1)
		return false;
	const bool alongX = fabs(dir.x) > fabs(dir.y);
	const double sgn = alongX ? (dir.x > 0 ? 1. : -1.) : (dir.y > 0 ? 1. : -1.);

	// What is walked on: an invisible slope from the foot to the top, and a
	// little way on over the floor above, as in the user's aircraft factory.
	const double thick = 1.0, onto = .5;
	AuPointArray slope;
	slope.append(AuPoint(0, -thick, 0));
	slope.append(AuPoint(run + onto, rise - thick, 0));
	slope.append(AuPoint(run + onto, rise, 0));
	slope.append(AuPoint(run, rise, 0));
	slope.append(AuPoint(0, 0, 0));
	AuScBarrier barrier;
	barrier.AddFaces(ProfilePrism(slope, dir, foot, width / 2));
	barrier.SetGroupName(groupName);

	// A ramp: what is seen is a wedge from the floor up to the slope, a
	// little inside the opening's sides.
	if(ramp)
	{
		AuPointArray wedge;
		wedge.append(AuPoint(0, 0, 0));
		wedge.append(AuPoint(run, 0, 0));
		wedge.append(AuPoint(run, rise, 0));
		AuScFaceList faces;
		faces.AddFaces(ProfilePrism(wedge, dir, foot, width / 2 - .1));
		OrientAsHull(faces);
		if(!barrier.IsValid())
			return false;
		return design.Parts().AddPart(barrier) != 0 && addSeen(faces);
	}

	// What is seen: the steps, each a block from the floor up, about 0.65 ft
	// high, its top half a step above the slope where it starts and half a
	// step below where it ends, so that the slope runs through the middle
	// of the steps.
	const int steps = qMax(2, int(ceil(rise / .65)));
	const double going = run / steps, step = rise / steps;
	const double halfWidth = width / 2 - .1;
	AuScFaceList faces;
	for(int i = 1; i <= steps; ++i)
	{
		const double u0 = (i - 1) * going, u1 = i * going, h = (i - .5) * step;
		AuPoint a = foot, b = foot;
		if(alongX)
		{
			a.x += sgn * u0;
			b.x += sgn * u1;
			a.y -= halfWidth;
			b.y += halfWidth;
		}
		else
		{
			a.y += sgn * u0;
			b.y += sgn * u1;
			a.x -= halfWidth;
			b.x += halfWidth;
		}
		b.z += h;
		faces.AddFaces(BoxFaces(a.Min(b), a.Max(b)));
	}
	OrientAsHull(faces);
	if(!barrier.IsValid())
		return false;
	return design.Parts().AddPart(barrier) != 0 && addSeen(faces);
}

const double kDeskWidth = 4.0, kDeskReach = 3.4, kDeskBehind = 1.2;

bool AddStationDesk(AuDesign& design, const AuPoint& floorLoc, double yaw, const QString& groupName,
		AuMatrix4x4& plane, AuPoint& corner1, AuPoint& corner2, const QColor& deskPaint, const QColor& stoolPaint,
		double topFeet, bool withStool, const ConsoleStyle& style)
{
	// Each shape is a side profile (x ahead of the operator, y up), stretched
	// kDeskWidth across. The screen lies on the profile's edge from 'screenA'
	// to 'screenB' (near and low to far and high), a little clear of it.
	const double t = topFeet;
	AuPointArray profile;
	AuPoint screenA, screenB;
	bool deckFace = false;				// An upright screen: the desk top before it shows the deck picture.
	AuPoint deckA, deckB;
	AuScFaceList extra;					// Pieces that are not the profile: a post, in the profile's frame.
	switch(style.shape)
	{
	case CONSOLE_Curved:
	{
		// A wide low slope with a rounded front lip, on a plinth to the floor.
		const double gap = 1.5, depth = 1.8, rise = .9, low = t - rise;
		screenA = AuPoint(gap, low, 0);
		screenB = AuPoint(gap + depth - .2, t, 0);
		for(const AuPoint& q : { AuPoint(gap + .6, 0, 0), AuPoint(gap + depth + .1, 0, 0),
				AuPoint(gap + depth + .1, t - .3, 0), AuPoint(gap + depth - .05, t - .06, 0), screenB, screenA,
				AuPoint(gap + .04, low - .15, 0), AuPoint(gap + .2, low - .3, 0), AuPoint(gap + .6, low - .5, 0) })
			profile.append(q);
		break;
	}
	case CONSOLE_Angular:
	{
		// A steep slope under a raised hood at the back, the body deep and square.
		const double gap = 1.5, low = t - 1.1;
		screenA = AuPoint(gap, low, 0);
		screenB = AuPoint(gap + 1.25, t, 0);
		for(const AuPoint& q : { AuPoint(gap + .7, 0, 0), AuPoint(gap + 1.9, 0, 0), AuPoint(gap + 1.9, t + .4, 0),
				AuPoint(gap + 1.25, t + .4, 0), screenB, screenA, AuPoint(gap + .1, low - .25, 0),
				AuPoint(gap + .7, low - .8, 0) })
			profile.append(q);
		break;
	}
	case CONSOLE_Slab:
	{
		// A thin panel, nearly flat, on one post in the middle.
		const double gap = 1.6, thick = .1;
		screenA = AuPoint(gap, t - .55, 0);
		screenB = AuPoint(gap + 1.7, t, 0);
		for(const AuPoint& q : { AuPoint(screenA.x, screenA.y - thick, 0),
				AuPoint(screenB.x, screenB.y - thick, 0), screenB, screenA })
			profile.append(q);
		const double postX = gap + .8, under = screenA.y - thick + (screenB.y - screenA.y) * (.8 / 1.7);
		extra = BoxFaces(AuPoint(postX, 0, kDeskWidth / 2 - .25), AuPoint(postX + .3, under + .02, kDeskWidth / 2 + .25));
		break;
	}
	case CONSOLE_Upright:
	{
		// A flat desk, the screen standing at its back, leaning back a little.
		const double gap = 1.5;
		deckFace = true;
		deckA = AuPoint(gap, t, 0);
		deckB = AuPoint(gap + 1.2, t, 0);
		screenA = deckB;
		screenB = AuPoint(gap + 1.4, t + 1.7, 0);
		for(const AuPoint& q : { AuPoint(gap + .6, 0, 0), AuPoint(gap + 1.6, 0, 0), AuPoint(gap + 1.6, t + 1.7, 0),
				screenB, screenA, deckA, AuPoint(gap, t - .15, 0), AuPoint(gap + .6, t - .15, 0) })
			profile.append(q);
		break;
	}
	default:
	{
		// From the side: a sloping panel on a post, out of the way of the knees. In
		// proportion to the stations of the Atlantis: its screen 1.4 ft to 4 ft ahead
		// of the seat, 5.25 ft wide, half as high as wide (this one is narrower, to
		// fit a bridge's rows). That one lies almost flat,
		// and from a seat is seen at a slant; this one leans back to face the seated
		// eye, and stays below it.
		const double gap = 1.7, depth = 1.5, rise = 1.4, low = t - rise, thick = .12, knee = .7;
		profile.append(AuPoint(gap + knee, 0, 0));
		profile.append(AuPoint(gap + depth, 0, 0));
		profile.append(AuPoint(gap + depth, low - thick * .6 + rise * (depth - thick) / depth, 0));
		profile.append(AuPoint(gap + depth + thick, low - thick * .6 + rise, 0));
		profile.append(AuPoint(gap + depth, low + rise, 0));
		profile.append(AuPoint(gap, low, 0));
		profile.append(AuPoint(gap + thick, low - thick * .6, 0));
		profile.append(AuPoint(gap + knee, low - thick * .6 + rise * (knee - thick) / depth, 0));
		screenA = AuPoint(gap, low, 0);
		screenB = AuPoint(gap + depth, low + rise, 0);
		break;
	}
	}
	AuScFaceList beam;					// Holographic: the faint light from the pad up to the panel.
	if(style.holo)
	{
		// Only a thin panel along the screen's slope, held by nothing: an
		// emitter pad on the floor under it, a faint column of light between.
		deckFace = false;
		const double thick = .04;
		profile.clear();
		for(const AuPoint& q : { AuPoint(screenA.x, screenA.y - thick, 0), AuPoint(screenB.x, screenB.y - thick, 0),
				screenB, screenA })
			profile.append(q);
		const double mid = (screenA.x + screenB.x) / 2, under = qMin(screenA.y, screenB.y) - thick;
		extra = BoxFaces(AuPoint(mid - .45, 0, kDeskWidth / 2 - 1.3), AuPoint(mid + .45, .12, kDeskWidth / 2 + 1.3));
		beam = BoxFaces(AuPoint(mid - .3, .12, kDeskWidth / 2 - 1.1), AuPoint(mid + .3, under - .02, kDeskWidth / 2 + 1.1));
	}
	AuScFaceList desk;
	desk.MakeExtrusion(profile, AuPoint(0, 0, kDeskWidth), AuMatrix4x4::IdentityMatrix(), 1, true);
	AuMatrix4x4 tm;
	tm.LoadIdentity();
	tm.Translate(floorLoc);
	tm.RotateAxis(yaw, 0, 0, 1);
	AuMatrix4x4 standUp(tm);
	standUp.RotateAxis(M_PI/2, 1, 0, 0);
	standUp.Translate(AuPoint(0, 0, -kDeskWidth / 2));
	desk.Transform(standUp);
	extra.Transform(standUp);
	beam.Transform(standUp);
	AuScFaceList stool = BoxFaces(AuPoint(-.3, -.3, 0), AuPoint(.3, .3, AuStation::SeatHeight() - .1));
	if(style.shape == CONSOLE_Slab)
		// A couch with a high back, for a ship under thrust.
		stool.AddFaces(BoxFaces(AuPoint(-.5, -.35, AuStation::SeatHeight() - .1), AuPoint(-.3, .35, AuStation::SeatHeight() + 2.2)));
	stool.Transform(tm);
	OrientAsHull(desk);
	OrientAsHull(extra);
	OrientAsHull(beam);
	OrientAsHull(stool);
	auto paint = [](AuScFaceList& faces, const QColor& colour) {
		AuScSelectInfo all;
		for(int i = 0; i < faces.size(); ++i)
			all.m_Faces.insert(i);
		faces.TextureUnwrap(all, quint8(kSlotWall), 6.0, AuScFaceList::UNWRAP_ByFace, 45.f, true, 0, AuMatrix4x4::IdentityMatrix());
		for(AuScFace* f : faces)
		{
			f->SetTextureIndex(quint8(kSlotWall));
			f->SetPaint(colour);
		}
	};
	paint(desk, style.holo ? style.glass : style.ownColours ? style.body : deskPaint);
	paint(extra, style.ownColours ? style.trim : deskPaint);
	paint(beam, style.glass);
	paint(stool, style.ownColours ? style.seat : stoolPaint);

	// The operator's frame: ahead, to the right, and a profile point in the world.
	const AuPoint f(cos(yaw), sin(yaw), 0);
	const AuPoint right(f.y, -f.x, 0);
	auto world = [&](const AuPoint& q) { return floorLoc + f * q.x + AuPoint(0, 0, q.y); };

	// The undersides in the trim colour.
	if(style.ownColours && !style.holo)
		for(AuScFace* face : desk)
			if(face->VertexCount() >= 3)
			{
				AuPoint n = (AuPoint(face->Vertex(1)) - AuPoint(face->Vertex(0))).Cross(AuPoint(face->Vertex(2)) - AuPoint(face->Vertex(0)));
				if(n.Length() > 1e-9 && fabs(n.z / n.Length()) > .5 && n.z < 0)
					face->SetPaint(style.trim);
			}

	// The pictures: the faces on the screen's edge (and the deck before an
	// upright screen) show the style's controls, across the whole desk.
	if(style.picture >= 0)
	{
		auto picture = [&](const AuPoint& a, const AuPoint& b, ConsolePicture which) {
			const AuPoint wa = world(a), wb = world(b);
			AuPoint along = wb - wa;
			const double length = along.Length();
			if(length < 1e-6)
				return;
			along = along * (1.0 / length);
			AuPoint normal = right.Cross(along);
			normal.Unit();
			double u0, v0, u1, v1;
			ConsolePictureArea(style.picture, which, u0, v0, u1, v1);
			for(AuScFace* face : desk)
			{
				if(face->VertexCount() < 3)
					continue;
				bool on = true;
				for(int v = 0; v < face->VertexCount() && on; ++v)
				{
					const AuPoint p(face->Vertex(v));
					const double up = along.Dot(p - wa);
					on = fabs(normal.Dot(p - wa)) < .01 && up > -.01 && up < length + .01;
				}
				if(!on)
					continue;
				face->SetTextureIndex(quint8(SCTEXI_Material));
				face->SetPaint(QColor(0, 0, 0, 0));
				for(int v = 0; v < face->VertexCount(); ++v)
				{
					const AuPoint p(face->Vertex(v));
					const double su = qBound(0.0, .5 + right.Dot(p - floorLoc) / kDeskWidth, 1.0);
					const double sv = qBound(0.0, along.Dot(p - wa) / length, 1.0);
					const QPointF now = face->Vertex(v).TexCoord();
					face->TextureMove(v, QPointF(u0 + (u1 - u0) * su - now.x(), v0 + (v1 - v0) * sv - now.y()));
				}
			}
		};
		picture(screenA, screenB, CONSOLEPIC_Panel);
		if(deckFace)
			picture(deckA, deckB, CONSOLEPIC_Deck);
	}

	if(style.holo)
	{
		// Light, not matter: the panel see-through and glowing, its controls
		// brightest; the beam fainter still; the pad's top glowing.
		for(AuScFace* face : desk)
		{
			const bool pictured = face->TextureIndex() == quint8(SCTEXI_Material);
			face->SetOpacity(pictured ? .6f : .3f);
			face->SetSelfIllumination(1.f);
		}
		for(AuScFace* face : beam)
		{
			face->SetOpacity(.1f);
			face->SetSelfIllumination(1.f);
		}
		for(AuScFace* face : extra)
			if(face->VertexCount() >= 3)
			{
				AuPoint n = (AuPoint(face->Vertex(1)) - AuPoint(face->Vertex(0))).Cross(AuPoint(face->Vertex(2)) - AuPoint(face->Vertex(0)));
				if(n.Length() > 1e-9 && fabs(n.z / n.Length()) > .5)
				{
					face->SetPaint(style.glass);
					face->SetSelfIllumination(1.f);
				}
			}
	}

	AuScFaceList faces;
	faces.AddFaces(desk);
	faces.AddFaces(extra);
	faces.AddFaces(beam);
	if(withStool)
		faces.AddFaces(stool);
	AuScMesh mesh;
	mesh.AddFaces(faces);
	mesh.SetGroupName(groupName);
	if(!mesh.IsValid() || !design.Parts().AddPart(mesh))
		return false;

	// The screen lies on the slope, a little clear of it. The plane's x runs to
	// the operator's right and its y up the slope: MakeScreen puts the image's
	// lower left at the lowest x and y, so that way it reads the right way round.
	// (Every station of the Atlantis has its lower left corner on the operator's
	// left. This had it on the right, and showed the image mirrored.)
	const double dx = screenB.x - screenA.x, dy = screenB.y - screenA.y;
	const double slope = atan2(dy, dx), along = sqrt(dx * dx + dy * dy);
	const AuPoint up = f * cos(slope) + AuPoint(0, 0, 1) * sin(slope);
	const AuPoint middle = world((screenA + screenB) * .5) + right.Cross(up) * .08;
	plane = AuMatrix4x4(middle, right, up);
	const double halfW = style.screenWidth / 2, halfH = qMax(.3, along / 2 - style.screenMargin);
	corner1 = plane.Project(AuPoint(-halfW, -halfH, 0));
	corner2 = plane.Project(AuPoint(halfW, halfH, 0));
	return true;
}

int SetConsolePictureSlot(AuDesign& design, int slot)
{
	int desks = 0;
	for(AuScParts::iterator it = design.Parts().begin(); it != design.Parts().end(); ++it)
	{
		AuScMesh* mesh = dynamic_cast<AuScMesh*>(it.value());
		if(!mesh || mesh->IsHullMesh())
			continue;
		AuScFaceList faces;
		mesh->Faces(faces);
		bool any = false;
		for(AuScFace* face : faces)
			if(face->TextureIndex() == quint8(SCTEXI_Material) && face->Paint().alpha() == 0)
			{
				if(slot >= 0)
					face->SetTextureIndex(quint8(slot));
				any = true;
			}
		if(!any)
			continue;
		++desks;
		if(slot >= 0)
			mesh->SetFaces(faces);
	}
	return desks;
}

bool AddRail(AuDesign& design, const AuPoint& from, const AuPoint& to, const QString& groupName)
{
	const double height = 3.5, bar = .15;
	const AuPoint along = to - from;
	const double length = along.Length();
	if(length < .5)
		return false;
	const bool alongX = fabs(along.x) > fabs(along.y);
	auto box = [&](const AuPoint& a, const AuPoint& b, double half, double z0, double z1) {
		AuPoint mn = a.Min(b), mx = a.Max(b);
		if(alongX)
		{
			mn.y -= half;
			mx.y += half;
		}
		else
		{
			mn.x -= half;
			mx.x += half;
		}
		mn.z = from.z + z0;
		mx.z = from.z + z1;
		return BoxFaces(mn, mx);
	};

	// It stops anyone walking through it,
	AuScFaceList wall = box(from, to, .15, 0, height);
	OrientAsHull(wall);
	AuScBarrier barrier;
	barrier.AddFaces(wall);
	barrier.SetGroupName(groupName);

	// and looks like a rail on posts.
	AuScFaceList faces = box(from, to, bar / 2, height - bar, height);
	const int posts = qMax(2, int(ceil(length / 4.0)) + 1);
	const AuPoint unit = along / length;
	for(int i = 0; i < posts; ++i)
	{
		const AuPoint at = from + unit * (bar / 2 + (length - bar) * i / (posts - 1));
		faces.AddFaces(box(at - unit * (bar / 2), at + unit * (bar / 2), bar / 2, 0, height - bar));
	}
	OrientAsHull(faces);
	AuScMesh mesh;
	mesh.AddFaces(faces);
	mesh.SetGroupName(groupName);
	if(!barrier.IsValid() || !mesh.IsValid())
		return false;
	return design.Parts().AddPart(barrier) != 0 && design.Parts().AddPart(mesh) != 0;
}

bool AddLadderPath(AuDesign& design, const AuPoint& bottom, const AuPoint& top, const AuPoint& facing, quint16 doorId)
{
	AuScPathLadder ladder;
	ladder.MakePath(bottom, top);
	ladder.SetFacing(facing);
	if(doorId)
		ladder.SetAssociatedPart(doorId, AuScDoor::Open);
	if(!ladder.IsValid())
		return false;
	return design.Parts().AddPart(ladder) != 0;
}

bool AddWalkPath(AuDesign& design, const AuPoint& from, const AuPoint& to, quint16 doorId)
{
	if((to - from).Length() < 0.5)
		return false;
	AuScPathWalk path;
	path.MakePath(from, to);
	if(doorId)
		path.SetAssociatedPart(doorId, AuScDoor::Open);
	if(!path.IsValid())
		return false;
	return design.Parts().AddPart(path) != 0;
}

bool AddDoorButton(AuDesign& design, const AuPoint& onWall, const AuPoint& inward, const QString& groupName,
		AuPoint& switchLoc, bool outsideHull)
{
	// Built facing +x at the origin, then turned to face 'inward'. The plate
	// stands a little off the wall: with its back in the wall's plane, the
	// back showed through the room on the other side.
	const double off = .04;
	AuScFaceList plate = BoxFaces(AuPoint(off, -.35, -.45), AuPoint(off + .05, .35, .45));
	AuScFaceList button = BoxFaces(AuPoint(off + .05, -.22, -.28), AuPoint(off + .15, .22, .28));
	OrientAsHull(plate);
	OrientAsHull(button);
	auto paint = [](AuScFaceList& faces, const QColor& colour, float glow) {
		AuScSelectInfo all;
		for(int i = 0; i < faces.size(); ++i)
			all.m_Faces.insert(i);
		faces.TextureUnwrap(all, quint8(kSlotWall), 6.0, AuScFaceList::UNWRAP_ByFace, 45.f, true, 0, AuMatrix4x4::IdentityMatrix());
		for(AuScFace* f : faces)
		{
			f->SetTextureIndex(quint8(kSlotWall));
			f->SetPaint(colour);
			f->SetSelfIllumination(glow);
		}
	};
	paint(plate, QColor(60, 64, 70), 0.f);
	paint(button, QColor(70, 230, 110), .8f);
	AuScFaceList faces;
	faces.AddFaces(plate);
	faces.AddFaces(button);
	AuPoint in(inward.x, inward.y, 0);
	if(in.Length() < 1e-6)
		return false;
	in.Unit();
	AuMatrix4x4 turn;
	turn.RotateZ(atan2(in.y, in.x));
	AuMatrix4x4 at;
	at.Translate(onWall);
	faces.Transform(turn);
	faces.Transform(at);
	// Outside the hull, a hull part: the game wants every mesh part inside
	// the hull (as for the frames round openings).
	AuScHull hull;
	AuScMesh mesh;
	AuScPart& part = outsideHull ? static_cast<AuScPart&>(hull) : static_cast<AuScPart&>(mesh);
	part.AddFaces(faces);
	part.SetGroupName(groupName);
	if(!part.IsValid() || !design.Parts().AddPart(part))
		return false;
	switchLoc = onWall + in * (off + .15);
	return true;
}

int ClearDoorways(AuDesign& design)
{
	// The doorways: the void tied to each interior door's open state, a
	// little smaller, so what only touches its sides (the walls the door is
	// cut through, a frame round the opening) stays.
	QList<QPair<AuPoint, AuPoint> > doorways;
	for(AuScParts::const_iterator it = design.Parts().constBegin(); it != design.Parts().constEnd(); ++it)
	{
		const AuScPart* door = it.value();
		if(!door || !door->IsDoor() || door->IsHullDoor())
			continue;
		for(AuScParts::const_iterator v = design.Parts().constBegin(); v != design.Parts().constEnd(); ++v)
			if(v.value() && v.value()->IsRoomVoid() && v.value()->AssociatedPartId() == it.key())
			{
				AuPoint mn(1e30, 1e30, 1e30), mx(-1e30, -1e30, -1e30);
				QSet<quint32> ids;
				v.value()->VertexIds(ids);
				for(quint32 id : ids)
				{
					mn = mn.Min(v.value()->VertexLoc(id));
					mx = mx.Max(v.value()->VertexLoc(id));
				}
				if(mn.x < mx.x)
					doorways << qMakePair(mn + AuPoint(.2, .2, .2), mx - AuPoint(.2, .2, .2));
			}
	}
	int cleared = 0;
	for(const auto& box : doorways)
	{
		const AuPoint mn = box.first, mx = box.second;
		bool any = false;
		QList<quint16> frames;
		for(AuScParts::const_iterator it = design.Parts().constBegin(); it != design.Parts().constEnd(); ++it)
			if(it.value() && it.value()->IsHullMesh() && it.value()->GroupName() == "Frame")
				frames << it.key();
		for(quint16 id : frames)
		{
			AuScPart* part = design.Parts().value(id);
			AuScFaceList faces;
			part->Faces(faces);
			AuPoint fmn, fmx;
			faces.Extents(fmn, fmx);
			if(fmx.x <= mn.x || fmn.x >= mx.x || fmx.y <= mn.y || fmn.y >= mx.y || fmx.z <= mn.z || fmn.z >= mx.z)
				continue;
			// Cut along the doorway's sides, then drop what is inside it.
			AuScFaceList cutters = BoxFaces(mn, mx);
			for(const AuScFace* cutter : cutters)
				faces.Slice(*cutter);
			AuScFaceList kept;
			bool cut = false;
			for(const AuScFace* f : faces)
			{
				const AuPoint c = f->FaceLocation();
				if(c.x > mn.x && c.x < mx.x && c.y > mn.y && c.y < mx.y && c.z > mn.z && c.z < mx.z)
					cut = true;
				else
					kept.AddFace(*f);
			}
			if(!cut)
				continue;
			any = true;
			if(kept.isEmpty())
			{
				AuScParts deleted;
				design.Parts().DeletePart(id, deleted);
			}
			else
				part->SetFaces(kept);
		}
		if(any)
			++cleared;
	}
	return cleared;
}
