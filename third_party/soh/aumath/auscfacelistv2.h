// Copyright (c) 2026 OpenShores

#ifndef AuScFaceListV2_H
#define AuScFaceListV2_H

#include <QByteArray>
#include <QString>

class AuScFaceList;
class QDataStream;

namespace AuScFaceListV2
{
	int Mode();
	void SetMode(int mode);

	struct Scope
	{
		Scope(int mode);
		~Scope();
		int m_Old;
	};

	void ClearError();
	QString Error();

	bool Encode(const AuScFaceList& list, QByteArray& block, QString& error);
	bool Decode(const QByteArray& block, AuScFaceList& list, QString& error);

	void Write(const AuScFaceList& list, QDataStream& out);
	void Read(AuScFaceList& list, QDataStream& in);
}

#endif // AuScFaceListV2_H
