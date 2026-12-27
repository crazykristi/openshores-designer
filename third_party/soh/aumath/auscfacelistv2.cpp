// Copyright (c) 2026 OpenShores

#include "auscfacelistv2.h"
#include "auscface.h"
#include <QDataStream>
#include <QHash>
#include <QIODevice>
#include <vector>

namespace
{
thread_local int t_Mode = 0;
thread_local QString t_Error;

const int c_PointFixed = 56;

void PutV(QByteArray& b, quint64 v)
{
	while(v >= 0x80)
	{
		b.append((char)((v & 0x7f) | 0x80));
		v >>= 7;
	}
	b.append((char)v);
}

int BaseLen(const uchar* p, const uchar* e)
{
	if(p >= e)
		return -1;
	quint8 h = p[0];
	int n = 1;
	if(h & 0x01)
		n += 1;
	if(h & 0x02)
		n += 1;
	if(h & 0x04)
		n += 4;
	if(h & 0x08)
		n += 11;
	if(h & 0x10)
		n += 4;
	if(h & 0x20)
		n += 4;
	if(h & 0x40)
		n += 4;
	if(h & 0x80)
		n += 1;
	return n <= e - p ? n : -1;
}

int TailLen(const uchar* p, const uchar* e)
{
	if(p >= e)
		return -1;
	quint8 h = p[0];
	if(h & ~(0x02 | 0x04 | 0x10))
		return -1;
	int n = 1;
	if(h & 0x02)
		n += 8;
	if(h & 0x04)
		n += 4;
	if(h & 0x10)
		n += 11;
	return n <= e - p ? n : -1;
}

int PointLen(const uchar* p, const uchar* e)
{
	if(e - p < c_PointFixed + 1)
		return -1;
	int t = TailLen(p + c_PointFixed, e);
	return t < 0 ? -1 : c_PointFixed + t;
}

quint32 Be32(const uchar* p)
{
	return ((quint32)p[0] << 24) | ((quint32)p[1] << 16) | ((quint32)p[2] << 8) | (quint32)p[3];
}

struct Table
{
	QHash<QByteArray, quint32>	m_Index;
	QByteArray					m_Bytes;
	quint32						m_Count = 0;

	quint32 Add(const char* p, int n)
	{
		QByteArray key = QByteArray::fromRawData(p, n);
		QHash<QByteArray, quint32>::const_iterator it = m_Index.constFind(key);
		if(it != m_Index.cend())
			return *it;
		m_Index.insert(QByteArray(p, n), m_Count);
		m_Bytes.append(p, n);
		return m_Count++;
	}
};

struct Encoder
{
	Table						m_Pos;
	Table						m_Nrm;
	Table						m_Uv;
	Table						m_Tail;
	QHash<QByteArray, quint32>	m_VertIndex;
	QByteArray					m_Verts;
	quint32						m_VertCount = 0;
	QByteArray					m_Kinds;
	QByteArray					m_Bases;
	QByteArray					m_Idx;
	QByteArray					m_Poly;

	quint32 Vertex(const uchar* p, int len)
	{
		const char* c = (const char*)p;
		quint32 k[4];
		k[0] = m_Pos.Add(c, 24);
		k[1] = m_Uv.Add(c + 24, 8);
		k[2] = m_Nrm.Add(c + 32, 24);
		k[3] = m_Tail.Add(c + c_PointFixed, len - c_PointFixed);
		QByteArray key((const char*)k, sizeof(k));
		QHash<QByteArray, quint32>::const_iterator it = m_VertIndex.constFind(key);
		if(it != m_VertIndex.cend())
			return *it;
		m_VertIndex.insert(key, m_VertCount);
		for(int i = 0; i < 4; i++)
			PutV(m_Verts, k[i]);
		return m_VertCount++;
	}

	bool Points(const uchar*& p, const uchar* e, quint64 count, QString& error)
	{
		for(quint64 i = 0; i < count; i++)
		{
			int pl = PointLen(p, e);
			if(pl < 0)
			{
				error = "corner does not parse";
				return false;
			}
			PutV(m_Idx, Vertex(p, pl));
			p += pl;
		}
		return true;
	}
};

struct Cursor
{
	const uchar*				m_P;
	const uchar*				m_E;
	bool						m_Ok = true;

	Cursor(const uchar* p, const uchar* e) : m_P(p), m_E(e)
	{
	}

	quint64 V()
	{
		quint64 v = 0;
		for(int shift = 0; shift < 64; shift += 7)
		{
			if(m_P >= m_E)
			{
				m_Ok = false;
				return 0;
			}
			quint8 b = *m_P++;
			v |= (quint64)(b & 0x7f) << shift;
			if(!(b & 0x80))
				return v;
		}
		m_Ok = false;
		return 0;
	}

	const uchar* Take(quint64 n)
	{
		if(!m_Ok || n > (quint64)(m_E - m_P))
		{
			m_Ok = false;
			return 0;
		}
		const uchar* r = m_P;
		m_P += n;
		return r;
	}

	quint64 Left() const
	{
		return m_E - m_P;
	}
};

struct Vert
{
	quint32						m_Pos;
	quint32						m_Uv;
	quint32						m_Nrm;
	quint32						m_Tail;
};
}

int AuScFaceListV2::Mode()
{
	return t_Mode;
}

void AuScFaceListV2::SetMode(int mode)
{
	t_Mode = mode;
}

AuScFaceListV2::Scope::Scope(int mode) : m_Old(t_Mode)
{
	t_Mode = mode;
}

AuScFaceListV2::Scope::~Scope()
{
	t_Mode = m_Old;
}

void AuScFaceListV2::ClearError()
{
	t_Error.clear();
}

QString AuScFaceListV2::Error()
{
	return t_Error;
}

bool AuScFaceListV2::Encode(const AuScFaceList& list, QByteArray& block, QString& error)
{
	Encoder en;
	quint64 faces = 0;
	for(AuScFaceList::const_iterator fi = list.cbegin(); fi != list.cend(); fi++)
	{
		const AuScFace* f = *fi;
		quint8 kind;
		quint8 type = f->Type();
		if(type == AuScFaceTri::TypeStatic())
			kind = 1;
		else if(type == AuScFaceQuad::TypeStatic())
			kind = 2;
		else if(type == AuScFacePolygon::TypeStatic())
			kind = 3;
		else
		{
			error = QString("unknown face type %1").arg(type);
			return false;
		}
		QByteArray whole;
		{
			QDataStream o(&whole, QIODevice::WriteOnly);
			o.setVersion(QDataStream::Qt_4_1);
			o << *f;
		}
		const uchar* p = (const uchar*)whole.constData();
		const uchar* e = p + whole.size();
		int bl = BaseLen(p, e);
		if(bl < 0)
		{
			error = "face attributes do not parse";
			return false;
		}
		en.m_Bases.append((const char*)p, bl);
		p += bl;
		if(kind == 1 || kind == 2)
		{
			if(!en.Points(p, e, kind == 1 ? 3 : 6, error))
				return false;
		}
		else
		{
			if(e - p < 4)
			{
				error = "polygon edges missing";
				return false;
			}
			quint64 nSeg = Be32(p);
			p += 4;
			if(nSeg > (quint64)(e - p) / 48)
			{
				error = "polygon edges truncated";
				return false;
			}
			PutV(en.m_Poly, nSeg);
			en.m_Poly.append((const char*)p, (int)(nSeg * 48));
			p += nSeg * 48;
			if(e - p < 4)
			{
				error = "polygon triangles missing";
				return false;
			}
			quint64 nTri = Be32(p);
			p += 4;
			if(nTri > (quint64)(e - p) / (3 * (c_PointFixed + 1)))
			{
				error = "polygon triangles truncated";
				return false;
			}
			PutV(en.m_Poly, nTri);
			if(!en.Points(p, e, nTri * 3, error))
				return false;
		}
		if(p != e)
		{
			error = "face bytes unknown";
			return false;
		}
		en.m_Kinds.append((char)kind);
		faces++;
	}

	block.clear();
	PutV(block, faces);
	PutV(block, en.m_Pos.m_Count);
	block.append(en.m_Pos.m_Bytes);
	PutV(block, en.m_Nrm.m_Count);
	block.append(en.m_Nrm.m_Bytes);
	PutV(block, en.m_Uv.m_Count);
	block.append(en.m_Uv.m_Bytes);
	PutV(block, en.m_Tail.m_Count);
	PutV(block, en.m_Tail.m_Bytes.size());
	block.append(en.m_Tail.m_Bytes);
	PutV(block, en.m_VertCount);
	PutV(block, en.m_Verts.size());
	block.append(en.m_Verts);
	block.append(en.m_Kinds);
	PutV(block, en.m_Bases.size());
	block.append(en.m_Bases);
	PutV(block, en.m_Idx.size());
	block.append(en.m_Idx);
	PutV(block, en.m_Poly.size());
	block.append(en.m_Poly);
	return true;
}

bool AuScFaceListV2::Decode(const QByteArray& block, AuScFaceList& list, QString& error)
{
	list.Clear();
	const uchar* b = (const uchar*)block.constData();
	Cursor c(b, b + block.size());
	quint64 faces = c.V();
	if(!c.m_Ok || faces > c.Left())
	{
		error = "face count";
		return false;
	}
	quint64 nPos = c.V();
	const uchar* pos = (c.m_Ok && nPos <= c.Left() / 24) ? c.Take(nPos * 24) : 0;
	quint64 nNrm = c.V();
	const uchar* nrm = (c.m_Ok && nNrm <= c.Left() / 24) ? c.Take(nNrm * 24) : 0;
	quint64 nUv = c.V();
	const uchar* uv = (c.m_Ok && nUv <= c.Left() / 8) ? c.Take(nUv * 8) : 0;
	if(!c.m_Ok || (nPos && !pos) || (nNrm && !nrm) || (nUv && !uv))
	{
		error = "vertex tables";
		return false;
	}
	quint64 nTail = c.V();
	quint64 tailBytes = c.V();
	const uchar* tail = c.Take(tailBytes);
	if(!c.m_Ok || nTail > tailBytes)
	{
		error = "corner extras table";
		return false;
	}
	std::vector<quint32> tailOff;
	tailOff.reserve(nTail + 1);
	{
		const uchar* p = tail;
		const uchar* e = tail + tailBytes;
		for(quint64 i = 0; i < nTail; i++)
		{
			int tl = TailLen(p, e);
			if(tl < 0)
			{
				error = "corner extras entry";
				return false;
			}
			tailOff.push_back(p - tail);
			p += tl;
		}
		if(p != e)
		{
			error = "corner extras length";
			return false;
		}
		tailOff.push_back(tailBytes);
	}
	quint64 nVert = c.V();
	quint64 vertBytes = c.V();
	const uchar* vb = c.Take(vertBytes);
	if(!c.m_Ok || nVert > vertBytes / 4)
	{
		error = "corner table";
		return false;
	}
	std::vector<Vert> verts(nVert);
	{
		Cursor vc(vb, vb + vertBytes);
		for(quint64 i = 0; i < nVert; i++)
		{
			quint64 p = vc.V(), u = vc.V(), n = vc.V(), t = vc.V();
			if(!vc.m_Ok || p >= nPos || u >= nUv || n >= nNrm || t >= nTail)
			{
				error = "corner table entry";
				return false;
			}
			verts[i].m_Pos = p;
			verts[i].m_Uv = u;
			verts[i].m_Nrm = n;
			verts[i].m_Tail = t;
		}
		if(vc.Left())
		{
			error = "corner table length";
			return false;
		}
	}
	const uchar* kinds = c.Take(faces);
	quint64 baseBytes = c.V();
	const uchar* bases = c.Take(baseBytes);
	quint64 idxBytes = c.V();
	const uchar* idx = c.Take(idxBytes);
	quint64 polyBytes = c.V();
	const uchar* poly = c.Take(polyBytes);
	if(!c.m_Ok || c.Left())
	{
		error = "columns";
		return false;
	}

	Cursor bc(bases, bases + baseBytes), ic(idx, idx + idxBytes), pc(poly, poly + polyBytes);
	QByteArray fb;
	for(quint64 fi = 0; fi < faces; fi++)
	{
		quint8 kind = kinds[fi];
		quint8 type;
		if(kind == 1)
			type = AuScFaceTri::TypeStatic();
		else if(kind == 2)
			type = AuScFaceQuad::TypeStatic();
		else if(kind == 3)
			type = AuScFacePolygon::TypeStatic();
		else
		{
			error = "face kind";
			return false;
		}
		int bl = BaseLen(bc.m_P, bc.m_E);
		if(bl < 0)
		{
			error = "face attributes";
			return false;
		}
		fb.clear();
		fb.append((const char*)bc.Take(bl), bl);
		quint64 corners;
		if(kind == 3)
		{
			quint64 nSeg = pc.V();
			const uchar* seg = (pc.m_Ok && nSeg <= pc.Left() / 48) ? pc.Take(nSeg * 48) : 0;
			quint64 nTri = pc.V();
			if(!pc.m_Ok || (nSeg && !seg) || nSeg > 0xffffffffull || nTri > ic.Left() / 3)
			{
				error = "polygon";
				return false;
			}
			quint32 s32 = (quint32)nSeg, t32 = (quint32)nTri;
			char sb[4] = { (char)(s32 >> 24), (char)(s32 >> 16), (char)(s32 >> 8), (char)s32 };
			fb.append(sb, 4);
			fb.append((const char*)seg, (int)(nSeg * 48));
			char tb[4] = { (char)(t32 >> 24), (char)(t32 >> 16), (char)(t32 >> 8), (char)t32 };
			fb.append(tb, 4);
			corners = nTri * 3;
		}
		else
			corners = kind == 1 ? 3 : 6;
		for(quint64 k = 0; k < corners; k++)
		{
			quint64 vi = ic.V();
			if(!ic.m_Ok || vi >= nVert)
			{
				error = "corner index";
				return false;
			}
			const Vert& v = verts[vi];
			fb.append((const char*)pos + (quint64)v.m_Pos * 24, 24);
			fb.append((const char*)uv + (quint64)v.m_Uv * 8, 8);
			fb.append((const char*)nrm + (quint64)v.m_Nrm * 24, 24);
			fb.append((const char*)tail + tailOff[v.m_Tail], tailOff[v.m_Tail + 1] - tailOff[v.m_Tail]);
		}
		AuScFace* f = AuScFace::Create(type);
		if(!f)
		{
			error = "face create";
			return false;
		}
		QDataStream fs(fb);
		fs.setVersion(QDataStream::Qt_4_1);
		fs >> *f;
		if(fs.status() != QDataStream::Ok || !fs.atEnd())
		{
			delete f;
			error = "face does not parse";
			return false;
		}
		list.append(f);
	}
	if(bc.Left() || ic.Left() || pc.Left() || !bc.m_Ok || !ic.m_Ok || !pc.m_Ok)
	{
		error = "columns not fully used";
		return false;
	}
	return true;
}

void AuScFaceListV2::Write(const AuScFaceList& list, QDataStream& out)
{
	QByteArray block;
	QString error;
	if(!Encode(list, block, error))
	{
		if(t_Error.isEmpty())
			t_Error = error;
		block.clear();
	}
	out << (quint32)block.size();
	out.writeRawData(block.constData(), block.size());
}

void AuScFaceListV2::Read(AuScFaceList& list, QDataStream& in)
{
	list.Clear();
	quint32 len = 0;
	in >> len;
	QIODevice* dev = in.device();
	if(in.status() != QDataStream::Ok || !dev || (qint64)len > dev->bytesAvailable())
	{
		in.setStatus(QDataStream::ReadCorruptData);
		if(t_Error.isEmpty())
			t_Error = "face list length";
		return;
	}
	QByteArray block(len, Qt::Uninitialized);
	if(in.readRawData(block.data(), len) != (int)len)
	{
		in.setStatus(QDataStream::ReadPastEnd);
		if(t_Error.isEmpty())
			t_Error = "face list truncated";
		return;
	}
	QString error;
	if(!Decode(block, list, error))
	{
		list.Clear();
		in.setStatus(QDataStream::ReadCorruptData);
		if(t_Error.isEmpty())
			t_Error = error;
	}
}
