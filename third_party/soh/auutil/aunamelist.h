// Copyright (c) 2026 OpenShores

#ifndef AuNameList_H
#define AuNameList_H

#include "auutil.h"
#include <QByteArray>
#include <QDataStream>
#include <QHash>
#include <QList>
#include <QPair>
#include <QSet>
#include <QString>
#include <QStringList>

class AuDice;

class AUUTIL_DLL AuNameList
{
public:
	enum KIND
	{
		KIND_Person,
		KIND_City,
		KIND_Planet,
		KIND_System,
		KIND_Sector,
		KIND_Ship,
		KIND_Count
	};

	enum SEX
	{
		SEX_Unknown,
		SEX_Male,
		SEX_Female
	};

	enum LIMITS
	{
		MaxTextBytes = 65536,
		MaxNamesPerSection = 2000,
		MaxSyllables = 5000,
		MaxNameLength = 32,
		MaxGroups = 64
	};

	struct Section
	{
		Section() : m_Present(false), m_Generated(false) {}

		bool							m_Present;
		bool							m_Generated;
		QStringList						m_Names;

		bool Usable() const { return m_Generated || !m_Names.isEmpty(); }
	};

	struct Affixes
	{
		Affixes() : m_PrefixChance(-1), m_SuffixChance(-1), m_BothChance(-1) {}

		QStringList						m_Prefix;
		QStringList						m_Suffix;
		int								m_PrefixChance;
		int								m_SuffixChance;
		int								m_BothChance;
	};

	struct Group
	{
		Group() : m_Weight(1) {}

		QString							m_Name;
		int								m_Weight;
		Section							m_Male;
		Section							m_Female;
		Section							m_First;
		Section							m_Last;
	};

private:
	QString								m_Title;
	QString								m_Source;
	bool								m_Valid = false;
	bool								m_BySex = false;

	QList<QPair<int,int> >				m_Lengths;
	QStringList							m_Syllables[3];

	QList<Group>						m_Groups;
	Section								m_SharedLast;
	Section								m_Places[KIND_Count];
	QStringList							m_CityPrefix;
	QStringList							m_CitySuffix;
	int									m_PrefixChance = 10;
	int									m_SuffixChance = 15;
	int									m_BothChance = 5;
	Affixes								m_Affixes[KIND_Count];
	Affixes								m_SharedAffixes;

public:
	AuNameList();

	bool Parse(const QString& text, QString* error = 0, bool builtin = false);

	bool IsValid() const { return m_Valid; }
	const QString& Title() const { return m_Title; }
	const QString& Source() const { return m_Source; }
	bool BySex() const { return m_BySex; }
	bool Has(KIND kind) const;

	QString Name(KIND kind, AuDice& dice, SEX sex = SEX_Unknown) const;

	static const AuNameList& Classic();
	static QString ClassicText();
	static const AuNameList& Shared(const QString& text);
	static const QStringList& BuiltinIds();
	static QString BuiltinTitle(const QString& id);
	static const AuNameList* Builtin(const QString& id);

private:
	bool HasSyllables() const;
	QString Word(AuDice& dice) const;
	QString Pick(const Section& section, AuDice& dice) const;
	QString PersonName(AuDice& dice, SEX sex) const;
	QString CityName(AuDice& dice) const;
	QString Affixed(KIND kind, const QString& base, AuDice& dice) const;
	static bool TakesAffixes(KIND kind) { return kind == KIND_System || kind == KIND_Sector || kind == KIND_Ship; }
	static QString Capitalized(const QString& s);
};

class AUUTIL_DLL AuNameListRef
{
public:
	QString								m_Builtin;
	QString								m_Title;
	QString								m_Text;

	bool IsInherit() const { return m_Builtin.isEmpty() && m_Text.isEmpty(); }
	bool IsCustom() const { return !m_Text.isEmpty(); }
	QString DisplayName() const;
	const AuNameList& List() const;

	static AuNameListRef Classic();
	static AuNameListRef Custom(const AuNameList& list, const QString& fallbackTitle);

	bool operator==(const AuNameListRef& c) const { return m_Builtin == c.m_Builtin && m_Title == c.m_Title
			&& m_Text == c.m_Text; }
	bool operator!=(const AuNameListRef& c) const { return !(*this == c); }

	QByteArray ToBytes() const;
	static AuNameListRef FromBytes(const QByteArray& bytes);
};

AUUTIL_DLL QDataStream& operator<<(QDataStream& s, const AuNameListRef& r);
AUUTIL_DLL QDataStream& operator>>(QDataStream& s, AuNameListRef& r);

class AUUTIL_DLL AuNameListChoices
{
public:
	enum LEVEL
	{
		LEVEL_Classic,
		LEVEL_Empire,
		LEVEL_Sector,
		LEVEL_System,
		LEVEL_City
	};

	enum LIMITS
	{
		MaxPlaces = 512
	};

	AuNameListRef						m_Empire;
	QHash<quint64,AuNameListRef>		m_Sectors;
	QHash<quint64,AuNameListRef>		m_Systems;
	QHash<quint64,AuNameListRef>		m_Cities;

	AuNameListRef Resolve(quint64 cityId, quint64 systemId, quint64 sectorId, LEVEL* level = 0) const;
	AuNameListRef At(LEVEL level, quint64 placeId) const;
	bool Set(LEVEL level, quint64 placeId, const AuNameListRef& ref);

	bool IsEmpty() const { return m_Empire.IsInherit() && m_Sectors.isEmpty() && m_Systems.isEmpty() && m_Cities.isEmpty(); }
	QByteArray ToBytes() const;
	static AuNameListChoices FromBytes(const QByteArray& bytes);
};

AUUTIL_DLL QDataStream& operator<<(QDataStream& s, const AuNameListChoices& c);
AUUTIL_DLL QDataStream& operator>>(QDataStream& s, AuNameListChoices& c);

#endif
