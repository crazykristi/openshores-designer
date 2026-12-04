// Copyright (c) 2026 OpenShores

#ifndef AuScFaceStore_H
#define AuScFaceStore_H

#include "aumath.h"
#include <QByteArray>
#include <QString>

class AuScTri;

class AUMATH_DLL AuScFaceStore
{
public:
	static bool Enabled();

	static QString Folder();

	static const AuScTri* Share(const QByteArray& tris, const QString& key, QString& error);

	static const char* ShareBytes(const QByteArray& bytes, const QString& key, QString& error);

	static char* MapPrivateCopy(const QByteArray& bytes, const QString& key, QString& error);

	static void UnmapPrivateCopy(char* data, qint64 size);

	static quint64 SharedBytes();

	static int SharedFiles();

	static int FilesWritten();

	static int FilesReused();
};

#endif
