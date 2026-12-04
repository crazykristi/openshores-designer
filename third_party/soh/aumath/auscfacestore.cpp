// Copyright (c) 2026 OpenShores

#include "auscfacestore.h"
#include "auscface.h"
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QMutex>
#include <QMutexLocker>
#include <QRandomGenerator>
#include <QSysInfo>
#include <string.h>
#ifdef Q_OS_UNIX
#include <errno.h>
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

struct AuScFaceStoreMap
{
	const char*							m_Data;
	qint64								m_Size;
};

static QMutex s_StoreMutex;
static QHash<QString, AuScFaceStoreMap> s_Maps;
static quint64 s_MappedBytes = 0;
static int s_Written = 0;
static int s_Reused = 0;

static QString StoreFolder()
{
	static QString s_Folder = qEnvironmentVariable("AU_DESIGN_SHARE");
	return s_Folder;
}

bool AuScFaceStore::Enabled()
{
#ifdef Q_OS_UNIX
	return !StoreFolder().isEmpty() && sizeof(void*) == 8;
#else
	return false;
#endif
}

QString AuScFaceStore::Folder()
{
	return StoreFolder();
}

quint64 AuScFaceStore::SharedBytes()
{
	QMutexLocker lock(&s_StoreMutex);
	return s_MappedBytes;
}

int AuScFaceStore::SharedFiles()
{
	QMutexLocker lock(&s_StoreMutex);
	return s_Maps.size();
}

int AuScFaceStore::FilesWritten()
{
	QMutexLocker lock(&s_StoreMutex);
	return s_Written;
}

int AuScFaceStore::FilesReused()
{
	QMutexLocker lock(&s_StoreMutex);
	return s_Reused;
}

#ifdef Q_OS_UNIX
static const char* MapFile(const QString& path, qint64 size, QString& error, bool privateCopy = false)
{
	int fd = ::open(QFile::encodeName(path).constData(), O_RDONLY | O_CLOEXEC);
	if(fd < 0)
	{
		error = QString("open %1: %2").arg(path).arg(strerror(errno));
		return 0;
	}
	struct stat st;
	if(fstat(fd, &st) != 0 || st.st_size != size)
	{
		error = QString("size of %1 is %2, expected %3").arg(path).arg((qint64)st.st_size).arg(size);
		::close(fd);
		return 0;
	}
	void* p = privateCopy ? mmap(0, (size_t)size, PROT_READ | PROT_WRITE, MAP_PRIVATE, fd, 0)
			: mmap(0, (size_t)size, PROT_READ, MAP_SHARED, fd, 0);
	::close(fd);
	if(p == MAP_FAILED)
	{
		error = QString("mmap %1: %2").arg(path).arg(strerror(errno));
		return 0;
	}
	return (const char*)p;
}

static bool WriteFile(const QString& path, const QByteArray& data, QString& error)
{
	QString temp = QString("%1.%2.%3.%4.tmp").arg(path).arg(QSysInfo::machineHostName()).arg((qint64)getpid())
			.arg(QRandomGenerator::global()->generate64(), 16, 16, QChar('0'));
	QFile f(temp);
	if(!f.open(QIODevice::WriteOnly | QIODevice::Truncate))
	{
		error = QString("create %1: %2").arg(temp).arg(f.errorString());
		return false;
	}
	if(f.write(data) != data.size() || !f.flush())
	{
		error = QString("write %1: %2").arg(temp).arg(f.errorString());
		f.close();
		QFile::remove(temp);
		return false;
	}
	f.close();
	if(::rename(QFile::encodeName(temp).constData(), QFile::encodeName(path).constData()) != 0)
	{
		error = QString("rename %1: %2").arg(temp).arg(strerror(errno));
		QFile::remove(temp);
		return false;
	}
	return true;
}

#endif

const AuScTri* AuScFaceStore::Share(const QByteArray& tris, const QString& key, QString& error)
{
	if(tris.size() % sizeof(AuScTri))
	{
		error = QString("not whole triangles");
		return 0;
	}
	return (const AuScTri*)ShareBytes(tris, key + ".tris", error);
}

#ifdef Q_OS_UNIX
static QString StoredFile(const QByteArray& tris, const QString& key, QString& name, QString& error)
{
	QByteArray hash = QCryptographicHash::hash(tris, QCryptographicHash::Sha1).toHex().left(20);
	name = key;
	name.insert(name.lastIndexOf('.'), QString("-%1-%2").arg(QString::fromLatin1(hash)).arg(tris.size()));
	QDir dir(StoreFolder());
	if(!dir.exists() && !dir.mkpath("."))
	{
		error = QString("cannot create %1").arg(StoreFolder());
		return QString();
	}
	QString path = dir.filePath(name);
	if(QFileInfo::exists(path))
		s_Reused++;
	else if(WriteFile(path, tris, error))
		s_Written++;
	else
		return QString();
	return path;
}
#endif

char* AuScFaceStore::MapPrivateCopy(const QByteArray& bytes, const QString& key, QString& error)
{
#ifndef Q_OS_UNIX
	Q_UNUSED(bytes);
	Q_UNUSED(key);
	error = QString("not available");
	return 0;
#else
	if(!Enabled() || bytes.isEmpty())
	{
		error = QString("not enabled or empty");
		return 0;
	}
	QMutexLocker lock(&s_StoreMutex);
	QString name;
	QString path = StoredFile(bytes, key, name, error);
	if(path.isEmpty())
		return 0;
	char* data = (char*)MapFile(path, bytes.size(), error, true);
	if(!data)
		return 0;
	if(memcmp(data, bytes.constData(), bytes.size()) != 0)
	{
		munmap(data, (size_t)bytes.size());
		error = QString("%1 differs from the design").arg(name);
		return 0;
	}
	s_MappedBytes += (quint64)bytes.size();
	return data;
#endif
}

void AuScFaceStore::UnmapPrivateCopy(char* data, qint64 size)
{
#ifdef Q_OS_UNIX
	if(!data || size <= 0)
		return;
	munmap(data, (size_t)size);
	QMutexLocker lock(&s_StoreMutex);
	s_MappedBytes -= (quint64)size;
#else
	Q_UNUSED(data);
	Q_UNUSED(size);
#endif
}

const char* AuScFaceStore::ShareBytes(const QByteArray& tris, const QString& key, QString& error)
{
#ifndef Q_OS_UNIX
	Q_UNUSED(tris);
	Q_UNUSED(key);
	error = QString("not available");
	return 0;
#else
	if(!Enabled() || tris.isEmpty())
	{
		error = QString("not enabled or empty");
		return 0;
	}
	QByteArray hash = QCryptographicHash::hash(tris, QCryptographicHash::Sha1).toHex().left(20);
	QString name = key;
	name.insert(name.lastIndexOf('.'), QString("-%1-%2").arg(QString::fromLatin1(hash)).arg(tris.size()));

	QMutexLocker lock(&s_StoreMutex);
	QHash<QString, AuScFaceStoreMap>::const_iterator mi = s_Maps.constFind(name);
	if(mi != s_Maps.cend())
	{
		if((*mi).m_Size == tris.size() && memcmp((*mi).m_Data, tris.constData(), tris.size()) == 0)
			return (*mi).m_Data;
		error = QString("mapped %1 differs from the design").arg(name);
		return 0;
	}

	QString stored;
	QString path = StoredFile(tris, key, stored, error);
	if(path.isEmpty())
		return 0;
	const char* data = MapFile(path, tris.size(), error);
	if(!data)
		return 0;
	if(memcmp(data, tris.constData(), tris.size()) != 0)
	{
		munmap((void*)data, (size_t)tris.size());
		error = QString("%1 differs from the design").arg(name);
		return 0;
	}
	AuScFaceStoreMap m;
	m.m_Data = data;
	m.m_Size = tris.size();
	s_Maps.insert(name, m);
	s_MappedBytes += (quint64)tris.size();
	return data;
#endif
}
