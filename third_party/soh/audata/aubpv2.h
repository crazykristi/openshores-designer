// Copyright (c) 2026 OpenShores

#ifndef AuBpV2_H
#define AuBpV2_H

#include <QByteArray>
#include <QString>

class AuDesign;
class AuScParts;

namespace AuBpV2
{
	enum Codec
	{
		CodecNone = 0,
		CodecZstd = 1,
		CodecZlib = 2,
	};

	const int HeaderSize = 14;
	const quint32 MaxPayload = 512u * 1024u * 1024u;

	bool IsV2(const QByteArray& blob);
	quint32 Crc32(const char* data, qint64 size);

	bool Encode(const AuScParts& parts, int codec, int level, QByteArray& blob, QString& error);
	bool Decode(const QByteArray& blob, AuScParts& parts, QString& error);

	bool EncodePayload(const AuScParts& parts, QByteArray& payload, QString& error);
	bool DecodePayload(const QByteArray& payload, AuScParts& parts, QString& error);

	enum Purpose
	{
		ForDatabase = 0,
		ForNetwork = 1,
	};

	bool HasZstd();
	QByteArray StoreBlob(const AuScParts& parts, const QByteArray& oldStream, Purpose purpose);
	bool Load(const QByteArray& blob, AuScParts& parts, const QString& hint);

	enum Rule
	{
		RuleOld = 0,
		RuleNew = 1,
		RuleClient = 2,
	};

	const unsigned ServerZstdVersion = 10507;
	const int SizeLevelZstd = 19;
	const int SizeLevelZlib = 9;
	const int EstimateLevelZstd = 3;
	const int EstimateLevelZlib = 6;
	const int ClientMargin = 2;

	struct SizeCheck
	{
		Rule							m_Rule = RuleOld;
		qint64							m_Limit = 0;
		qint64							m_Ceiling = 0;
		qint64							m_Zlib = 0;
		qint64							m_V2 = -1;
		qint64							m_V2Bound = -1;
		qint64							m_V2Estimate = -1;
		int								m_Codec = CodecNone;
		bool							m_Ok = false;
		int								m_Percent = 0;
		qint64							m_Shown = 0;
		qint64							m_ShownLimit = 0;
		QByteArray						m_Payload;

		bool ReportError() const
		{
			return m_Rule == RuleOld ? m_Percent > 100 : !m_Ok;
		}
	};

	inline qint64 CompressBound(qint64 size)
	{
		qint64 block = 128 * 1024;
		return size + (size >> 8) + (size < block ? (block - size) >> 11 : 0);
	}

	inline int Percent(qint64 size, qint64 limit)
	{
		qint64 step = limit / 100;
		if(step < 1)
			step = 1;
		return (int)(size / step);
	}

	inline void ApplyClientMargin(SizeCheck& c, bool exactZstd)
	{
		c.m_Ceiling -= c.m_Ceiling * ClientMargin / 100;
		if(!exactZstd)
			c.m_Limit -= c.m_Limit * ClientMargin / 100;
	}

	inline void Judge(SizeCheck& c)
	{
		c.m_Shown = c.m_Zlib;
		if(c.m_Rule == RuleOld)
		{
			c.m_ShownLimit = c.m_Limit;
			c.m_Percent = Percent(c.m_Zlib, c.m_Limit);
			c.m_Ok = c.m_Zlib <= c.m_Limit;
			return;
		}
		c.m_ShownLimit = c.m_Ceiling;
		c.m_Percent = Percent(c.m_Zlib, c.m_Ceiling);
		bool v2Ok = c.m_V2 >= 0 ? c.m_V2 <= c.m_Limit : c.m_V2Bound >= 0 && c.m_V2Bound <= c.m_Limit;
		c.m_Ok = v2Ok && c.m_Zlib <= c.m_Ceiling;
		qint64 v2 = c.m_V2 >= 0 ? c.m_V2 : c.m_V2Estimate;
		if(v2 >= 0 && Percent(v2, c.m_Limit) >= c.m_Percent)
		{
			c.m_Shown = v2;
			c.m_ShownLimit = c.m_Limit;
			c.m_Percent = Percent(v2, c.m_Limit);
		}
	}

	Rule ActiveRule();
	unsigned ZstdVersion();
	SizeCheck PrepareSize(const AuDesign& design, Rule rule, qint64 zlibSize = -1);
	void FinishSize(SizeCheck& check);
	SizeCheck CheckSize(const AuDesign& design, Rule rule, qint64 zlibSize = -1);

	class WorkerScope
	{
	public:
		WorkerScope();
		~WorkerScope();
	};
}

#endif // AuBpV2_H
