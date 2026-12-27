// Copyright (c) 2026 OpenShores

#include "aubpv2.h"
#include "auscfacelistv2.h"
#include "auscparts.h"
#include "audesign.h"
#include "auglobal.h"
#include "aumath.h"
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDataStream>
#include <QDebug>
#include <QEventLoop>
#include <QList>
#include <QMutex>
#include <QThread>

#ifdef AU_BPV2_ZSTD
#include <zstd.h>
static_assert(ZSTD_VERSION_NUMBER == AuBpV2::ServerZstdVersion, "AuBpV2 needs the pinned zstd");
#endif

static const uchar c_Magic[4] = { 0xFF, 'B', 'P', '2' };
static const quint8 c_Version = 1;

static void PutBe32(QByteArray& b, quint32 v)
{
	b.append((char)(v >> 24));
	b.append((char)(v >> 16));
	b.append((char)(v >> 8));
	b.append((char)v);
}

static quint32 GetBe32(const uchar* p)
{
	return ((quint32)p[0] << 24) | ((quint32)p[1] << 16) | ((quint32)p[2] << 8) | (quint32)p[3];
}

bool AuBpV2::IsV2(const QByteArray& blob)
{
	return blob.size() >= HeaderSize && memcmp(blob.constData(), c_Magic, 4) == 0;
}

quint32 AuBpV2::Crc32(const char* data, qint64 size)
{
	struct Table
	{
		quint32 m_Entry[256];
		Table()
		{
			for(quint32 i = 0; i < 256; i++)
			{
				quint32 c = i;
				for(int k = 0; k < 8; k++)
					c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
				m_Entry[i] = c;
			}
		}
	};
	static const Table s_Table;
	quint32 crc = 0xFFFFFFFFu;
	const uchar* p = (const uchar*)data;
	for(qint64 i = 0; i < size; i++)
		crc = s_Table.m_Entry[(crc ^ p[i]) & 0xff] ^ (crc >> 8);
	return crc ^ 0xFFFFFFFFu;
}

bool AuBpV2::EncodePayload(const AuScParts& parts, QByteArray& payload, QString& error)
{
	payload.clear();
	AuScFaceListV2::ClearError();
	{
		AuScFaceListV2::Scope scope(1);
		QDataStream out(&payload, QIODevice::WriteOnly);
		out.setVersion(QDataStream::Qt_4_1);
		out << parts;
		if(out.status() != QDataStream::Ok)
			error = "stream write failed";
	}
	if(error.isEmpty())
		error = AuScFaceListV2::Error();
	AuScFaceListV2::ClearError();
	return error.isEmpty();
}

bool AuBpV2::DecodePayload(const QByteArray& payload, AuScParts& parts, QString& error)
{
	AuScFaceListV2::ClearError();
	{
		AuScFaceListV2::Scope scope(1);
		QDataStream in(payload);
		in.setVersion(QDataStream::Qt_4_1);
		in >> parts;
		if(!AuScFaceListV2::Error().isEmpty())
			error = AuScFaceListV2::Error();
		else if(in.status() != QDataStream::Ok)
			error = "stream read failed";
		else if(!in.atEnd())
			error = "trailing bytes";
	}
	AuScFaceListV2::ClearError();
	return error.isEmpty();
}

bool AuBpV2::Encode(const AuScParts& parts, int codec, int level, QByteArray& blob, QString& error)
{
	QByteArray payload;
	if(!EncodePayload(parts, payload, error))
		return false;
	if((quint64)payload.size() > MaxPayload)
	{
		error = "payload too large";
		return false;
	}
	QByteArray body;
	if(codec == CodecZstd)
	{
#ifdef AU_BPV2_ZSTD
		body.resize((int)ZSTD_compressBound(payload.size()));
		size_t n = ZSTD_compress(body.data(), body.size(), payload.constData(), payload.size(), level);
		if(ZSTD_isError(n))
		{
			error = "zstd compress failed";
			return false;
		}
		body.resize((int)n);
#else
		error = "zstd not available";
		return false;
#endif
	}
	else if(codec == CodecZlib)
		body = qCompress(payload, level);
	else if(codec == CodecNone)
		body = payload;
	else
	{
		error = "unknown codec";
		return false;
	}
	blob.clear();
	blob.reserve(HeaderSize + body.size());
	blob.append((const char*)c_Magic, 4);
	blob.append((char)c_Version);
	blob.append((char)codec);
	PutBe32(blob, (quint32)payload.size());
	PutBe32(blob, Crc32(payload.constData(), payload.size()));
	blob.append(body);
	return true;
}

bool AuBpV2::Decode(const QByteArray& blob, AuScParts& parts, QString& error)
{
	if(!IsV2(blob))
	{
		error = "not a v2 blueprint";
		return false;
	}
	const uchar* h = (const uchar*)blob.constData();
	if(h[4] != c_Version)
	{
		error = QString("unsupported version %1").arg(h[4]);
		return false;
	}
	int codec = h[5];
	quint32 size = GetBe32(h + 6);
	quint32 crc = GetBe32(h + 10);
	if(size > MaxPayload)
	{
		error = "declared size too large";
		return false;
	}
	const char* body = blob.constData() + HeaderSize;
	int bodySize = blob.size() - HeaderSize;
	QByteArray payload;
	if(codec == CodecZstd)
	{
#ifdef AU_BPV2_ZSTD
		payload.resize((int)size);
		size_t n = ZSTD_decompress(payload.data(), payload.size(), body, bodySize);
		if(ZSTD_isError(n) || n != size)
		{
			error = "zstd data damaged";
			return false;
		}
#else
		error = "zstd not available";
		return false;
#endif
	}
	else if(codec == CodecZlib)
	{
		if(bodySize < 4 || GetBe32((const uchar*)body) != size)
		{
			error = "zlib size mismatch";
			return false;
		}
		payload = qUncompress(QByteArray::fromRawData(body, bodySize));
		if((quint32)payload.size() != size)
		{
			error = "zlib data damaged";
			return false;
		}
	}
	else if(codec == CodecNone)
	{
		if((quint32)bodySize != size)
		{
			error = "size mismatch";
			return false;
		}
		payload = QByteArray(body, bodySize);
	}
	else
	{
		error = QString("unknown codec %1").arg(codec);
		return false;
	}
	if(Crc32(payload.constData(), payload.size()) != crc)
	{
		error = "checksum mismatch";
		return false;
	}
	return DecodePayload(payload, parts, error);
}

bool AuBpV2::HasZstd()
{
#ifdef AU_BPV2_ZSTD
	return true;
#else
	return false;
#endif
}

static int Setting(const char* name)
{
	bool ok = false;
	int v = qEnvironmentVariableIntValue(name, &ok);
	return ok && v > 0 ? v : 0;
}

QByteArray AuBpV2::StoreBlob(const AuScParts& parts, const QByteArray& oldStream, Purpose purpose)
{
	static const int s_Database = Setting("AU_BP_V2_DB");
	static const int s_Network = Setting("AU_BP_V2_NET");
	int level = purpose == ForDatabase ? s_Database : s_Network;
	if(level > 0)
	{
		int codec = purpose == ForDatabase && HasZstd() ? CodecZstd : CodecZlib;
		QByteArray blob;
		QString error;
		if(Encode(parts, codec, codec == CodecZstd ? MIN(level, 19) : MIN(level, 9), blob, error))
		{
			if(purpose == ForNetwork)
				return blob;
			AuScParts check;
			if(Decode(blob, check, error) && check.size() == parts.size())
				return blob;
			if(error.isEmpty())
				error = "part count changed";
		}
		qWarning() << "AuBpV2::StoreBlob old format" << error;
	}
	return qCompress(oldStream);
}

bool AuBpV2::Load(const QByteArray& blob, AuScParts& parts, const QString& hint)
{
	QString error;
	if(Decode(blob, parts, error))
		return true;
	qWarning() << "AuBpV2::Load FAILED" << hint << error;
	parts.Clear();
	return false;
}

namespace
{
struct SizeEntry
{
	QByteArray						m_Key;
	qint64							m_Size;
};

QMutex s_SizeMutex;
QList<SizeEntry> s_SizeCache;
const int c_SizeCacheMax = 8;
int s_WorkerScopes = 0;

qint64 Compress(const QByteArray& payload, int codec, int level)
{
	qint64 size = -1;
	if(codec == AuBpV2::CodecZstd)
	{
#ifdef AU_BPV2_ZSTD
		QByteArray body;
		body.resize((int)ZSTD_compressBound(payload.size()));
		size_t n = ZSTD_compress(body.data(), body.size(), payload.constData(), payload.size(), level);
		if(!ZSTD_isError(n))
			size = AuBpV2::HeaderSize + (qint64)n;
#endif
	}
	else if(codec == AuBpV2::CodecZlib)
		size = AuBpV2::HeaderSize + qCompress(payload, level).size();
	else
		size = qCompress(payload, level).size();
	return size;
}

class SizeThread : public QThread
{
public:
	SizeThread(const QByteArray& payload, int codec, int level)
		: m_Payload(payload), m_Codec(codec), m_Level(level), m_Size(-1)
	{
	}

	qint64 Size() const
	{
		return m_Size;
	}

protected:
	virtual void run()
	{
		m_Size = Compress(m_Payload, m_Codec, m_Level);
	}

private:
	const QByteArray&				m_Payload;
	int								m_Codec;
	int								m_Level;
	qint64							m_Size;
};

bool UseWorker()
{
	QCoreApplication* app = QCoreApplication::instance();
	return app && QThread::currentThread() == app->thread() && s_WorkerScopes > 0;
}

qint64 CompressedSize(const QByteArray& payload, int codec, int level)
{
	QByteArray key(QCryptographicHash::hash(payload, QCryptographicHash::Sha1));
	key.append(QByteArray::number(payload.size()));
	key.append((char)codec);
	key.append((char)level);
	{
		QMutexLocker lock(&s_SizeMutex);
		for(int i = 0; i < s_SizeCache.size(); i++)
			if(s_SizeCache.at(i).m_Key == key)
				return s_SizeCache.at(i).m_Size;
	}
	qint64 size = -1;
	if(UseWorker())
	{
		SizeThread thread(payload, codec, level);
		QEventLoop loop;
		QObject::connect(&thread, SIGNAL(finished()), &loop, SLOT(quit()));
		thread.start(QThread::LowPriority);
		loop.exec(QEventLoop::ExcludeUserInputEvents);
		thread.wait();
		size = thread.Size();
	}
	else
		size = Compress(payload, codec, level);
	if(size >= 0)
	{
		SizeEntry entry;
		entry.m_Key = key;
		entry.m_Size = size;
		QMutexLocker lock(&s_SizeMutex);
		s_SizeCache.prepend(entry);
		while(s_SizeCache.size() > c_SizeCacheMax)
			s_SizeCache.removeLast();
	}
	return size;
}
}

unsigned AuBpV2::ZstdVersion()
{
#ifdef AU_BPV2_ZSTD
	return ZSTD_versionNumber();
#else
	return 0;
#endif
}

static bool ExactZstd()
{
	return AuBpV2::HasZstd() && AuBpV2::ZstdVersion() == AuBpV2::ServerZstdVersion;
}

static AuBpV2::Rule ServerRule()
{
	bool ok = false;
	int v = qEnvironmentVariableIntValue("AU_BP_V2_LIMIT", &ok);
	AuBpV2::Rule rule = ok && v <= 0 ? AuBpV2::RuleOld : AuBpV2::RuleNew;
	qDebug() << "AuBpV2::ActiveRule" << (rule == AuBpV2::RuleNew ? "new" : "old") << "zstd" << AuBpV2::ZstdVersion();
	return rule;
}

AuBpV2::Rule AuBpV2::ActiveRule()
{
	if(gp_AuGlobal && g_Au.IsSceneApp())
		return RuleClient;
	static const Rule s_Rule = ServerRule();
	return s_Rule;
}

AuBpV2::SizeCheck AuBpV2::PrepareSize(const AuDesign& design, Rule rule, qint64 zlibSize)
{
	SizeCheck check;
	check.m_Rule = design.Type() == AuDesign::BLUEPRINT_Item ? RuleOld : rule;
	check.m_Limit = design.CompressedSizeLimit();
	check.m_Ceiling = check.m_Limit * 2;
	if(check.m_Rule == RuleClient)
		ApplyClientMargin(check, ExactZstd());
	check.m_Zlib = zlibSize >= 0 ? zlibSize : CompressedSize(design.Pack(), CodecNone, -1);
	if(check.m_Rule == RuleOld || check.m_Zlib > check.m_Ceiling)
		return check;
	AuScFaceListV2::ClearError();
	{
		AuScFaceListV2::Scope scope(1);
		check.m_Payload = design.Pack();
	}
	bool failed = !AuScFaceListV2::Error().isEmpty() || (quint64)check.m_Payload.size() > MaxPayload;
	AuScFaceListV2::ClearError();
	if(failed)
	{
		check.m_Payload.clear();
		check.m_V2 = check.m_Zlib;
		return check;
	}
	check.m_V2Bound = HeaderSize + CompressBound(check.m_Payload.size());
	if(check.m_V2Bound <= check.m_Limit && check.m_Rule != RuleClient)
		check.m_Payload.clear();
	return check;
}

void AuBpV2::FinishSize(SizeCheck& check)
{
	if(!check.m_Payload.isEmpty())
	{
		bool zstd = HasZstd();
		int codec = zstd ? CodecZstd : CodecZlib;
		if(check.m_V2Bound <= check.m_Limit)
			check.m_V2Estimate = CompressedSize(check.m_Payload, codec, zstd ? EstimateLevelZstd : EstimateLevelZlib);
		else
		{
			check.m_Codec = codec;
			check.m_V2 = CompressedSize(check.m_Payload, codec, zstd ? SizeLevelZstd : SizeLevelZlib);
			if(check.m_V2 < 0)
			{
				check.m_Codec = CodecZlib;
				check.m_V2 = CompressedSize(check.m_Payload, CodecZlib, SizeLevelZlib);
			}
		}
		check.m_Payload.clear();
	}
	Judge(check);
}

AuBpV2::SizeCheck AuBpV2::CheckSize(const AuDesign& design, Rule rule, qint64 zlibSize)
{
	SizeCheck check(PrepareSize(design, rule, zlibSize));
	FinishSize(check);
	return check;
}

AuBpV2::WorkerScope::WorkerScope()
{
	s_WorkerScopes++;
}

AuBpV2::WorkerScope::~WorkerScope()
{
	s_WorkerScopes--;
}
