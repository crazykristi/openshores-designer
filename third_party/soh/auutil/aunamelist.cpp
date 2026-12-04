// Copyright (c) 2026 OpenShores

#include "aunamelist.h"
//
#include "audice.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QMutex>

namespace
{
	enum TOKTYPE
	{
		TOK_Word,
		TOK_Open,
		TOK_Close,
		TOK_Equals
	};

	struct Token
	{
		TOKTYPE							m_Type;
		QString							m_Text;
		int								m_Line;
	};

	struct Node
	{
		QString							m_Key;
		int								m_Line;
		bool							m_Block;
		QString							m_Value;
		QList<Node>						m_Kids;
		QStringList						m_Items;
		QList<int>						m_ItemLines;

		Node() : m_Line(0), m_Block(false) {}
	};

	QString LineError(int line, const QString& text)
	{
		return QString("line %1: %2").arg(line).arg(text);
	}

	bool Tokenize(const QString& text, QList<Token>& tokens, QString& error)
	{
		int line = 1;
		int n = text.length();
		int i = 0;
		while(i < n)
		{
			const QChar c = text[i];
			if(c == '\n')
			{
				line++;
				i++;
			}
			else if(c.isSpace())
				i++;
			else if(c == '#')
			{
				while(i < n && text[i] != '\n')
					i++;
			}
			else if(c == '{')
			{
				tokens.append({TOK_Open, "{", line});
				i++;
			}
			else if(c == '}')
			{
				tokens.append({TOK_Close, "}", line});
				i++;
			}
			else if(c == '=')
			{
				tokens.append({TOK_Equals, "=", line});
				i++;
			}
			else if(c == '"')
			{
				int j = i + 1;
				while(j < n && text[j] != '"' && text[j] != '\n')
					j++;
				if(j >= n || text[j] != '"')
				{
					error = LineError(line, "missing closing \"");
					return false;
				}
				tokens.append({TOK_Word, text.mid(i + 1, j - i - 1), line});
				i = j + 1;
			}
			else
			{
				int j = i;
				while(j < n && !text[j].isSpace() && text[j] != '{' && text[j] != '}' && text[j] != '=' && text[j] != '#'
						&& text[j] != '"')
					j++;
				tokens.append({TOK_Word, text.mid(i, j - i), line});
				i = j;
			}
		}
		return true;
	}

	bool ParseBlock(const QList<Token>& tokens, int& pos, Node& node, int depth, QString& error)
	{
		while(pos < tokens.size())
		{
			const Token& t = tokens[pos];
			if(t.m_Type == TOK_Close)
			{
				if(depth == 0)
				{
					error = LineError(t.m_Line, "unexpected }");
					return false;
				}
				pos++;
				return true;
			}
			if(t.m_Type != TOK_Word)
			{
				error = LineError(t.m_Line, QString("unexpected %1").arg(t.m_Text));
				return false;
			}
			bool hasNext = pos + 1 < tokens.size();
			if(hasNext && tokens[pos + 1].m_Type == TOK_Equals)
			{
				if(pos + 2 >= tokens.size())
				{
					error = LineError(t.m_Line, QString("%1 = has no value").arg(t.m_Text));
					return false;
				}
				const Token& v = tokens[pos + 2];
				if(v.m_Type == TOK_Open)
				{
					Node kid;
					kid.m_Key = t.m_Text;
					kid.m_Line = t.m_Line;
					kid.m_Block = true;
					pos += 3;
					if(!ParseBlock(tokens, pos, kid, depth + 1, error))
						return false;
					node.m_Kids.append(kid);
				}
				else if(v.m_Type == TOK_Word)
				{
					Node kid;
					kid.m_Key = t.m_Text;
					kid.m_Line = t.m_Line;
					kid.m_Value = v.m_Text;
					node.m_Kids.append(kid);
					pos += 3;
				}
				else
				{
					error = LineError(v.m_Line, QString("%1 = has no value").arg(t.m_Text));
					return false;
				}
			}
			else if(hasNext && tokens[pos + 1].m_Type == TOK_Open)
			{
				Node kid;
				kid.m_Key = t.m_Text;
				kid.m_Line = t.m_Line;
				kid.m_Block = true;
				pos += 2;
				if(!ParseBlock(tokens, pos, kid, depth + 1, error))
					return false;
				node.m_Kids.append(kid);
			}
			else
			{
				node.m_Items.append(t.m_Text);
				node.m_ItemLines.append(t.m_Line);
				pos++;
			}
		}
		if(depth > 0)
		{
			error = LineError(node.m_Line, QString("%1 is missing }").arg(node.m_Key));
			return false;
		}
		return true;
	}

	bool CheckName(const QString& name, int line, QString& error)
	{
		if(name.trimmed().isEmpty())
		{
			error = LineError(line, "empty name");
			return false;
		}
		if(name.length() > AuNameList::MaxNameLength)
		{
			error = LineError(line, QString("%1 is longer than %2 characters").arg(name).arg((int)AuNameList::MaxNameLength));
			return false;
		}
		for(int i=0; i<name.length(); i++)
		{
			const QChar c = name[i];
			if(!c.isPrint() || c == '<' || c == '>' || c == '&' || c == '|')
			{
				error = LineError(line, QString("%1 has a character that is not allowed").arg(name));
				return false;
			}
		}
		return true;
	}

	bool CheckNoItems(const Node& node, QString& error)
	{
		if(!node.m_Items.isEmpty())
		{
			error = LineError(node.m_ItemLines.first(), QString("unexpected %1 in %2").arg(node.m_Items.first()).arg(node.m_Key));
			return false;
		}
		return true;
	}

	bool ReadSection(const Node& node, AuNameList::Section& section, bool trailingSpaceOk, QString& error,
			int maxNames = AuNameList::MaxNamesPerSection)
	{
		section.m_Present = true;
		if(!node.m_Block)
		{
			if(node.m_Value != "generated")
			{
				error = LineError(node.m_Line, QString("%1 must be a list in { } or generated").arg(node.m_Key));
				return false;
			}
			section.m_Generated = true;
			return true;
		}
		if(!node.m_Kids.isEmpty())
		{
			error = LineError(node.m_Kids.first().m_Line,
					QString("unexpected %1 in %2").arg(node.m_Kids.first().m_Key).arg(node.m_Key));
			return false;
		}
		if(node.m_Items.size() > maxNames)
		{
			error = LineError(node.m_Line, QString("%1 has more than %2 names").arg(node.m_Key).arg(maxNames));
			return false;
		}
		for(int i=0; i<node.m_Items.size(); i++)
		{
			QString name = trailingSpaceOk ? node.m_Items[i] : node.m_Items[i].trimmed();
			if(!CheckName(name, node.m_ItemLines[i], error))
				return false;
			section.m_Names.append(name);
		}
		return true;
	}

	bool ReadInt(const Node& node, int lo, int hi, int& value, QString& error);

	bool ReadAffix(const Node& node, AuNameList::Affixes& affixes, bool& handled, QString& error)
	{
		handled = true;
		if(node.m_Key == "prefix" || node.m_Key == "suffix")
		{
			AuNameList::Section affix;
			if(!ReadSection(node, affix, true, error))
				return false;
			if(affix.m_Generated)
			{
				error = LineError(node.m_Line, QString("%1 cannot be generated").arg(node.m_Key));
				return false;
			}
			(node.m_Key == "prefix" ? affixes.m_Prefix : affixes.m_Suffix) = affix.m_Names;
			return true;
		}
		if(node.m_Key == "prefix_chance")
			return ReadInt(node, 0, 100, affixes.m_PrefixChance, error);
		if(node.m_Key == "suffix_chance")
			return ReadInt(node, 0, 100, affixes.m_SuffixChance, error);
		if(node.m_Key == "both_chance")
			return ReadInt(node, 0, 100, affixes.m_BothChance, error);
		handled = false;
		return true;
	}

	bool ReadInt(const Node& node, int lo, int hi, int& value, QString& error)
	{
		bool ok = false;
		int v = node.m_Value.toInt(&ok);
		if(node.m_Block || !ok || v < lo || v > hi)
		{
			error = LineError(node.m_Line, QString("%1 must be a whole number from %2 to %3").arg(node.m_Key).arg(lo).arg(hi));
			return false;
		}
		value = v;
		return true;
	}

	bool ReadBool(const Node& node, bool& value, QString& error)
	{
		QString v = node.m_Value.toLower();
		if(node.m_Block || (v != "yes" && v != "no" && v != "true" && v != "false"))
		{
			error = LineError(node.m_Line, QString("%1 must be yes or no").arg(node.m_Key));
			return false;
		}
		value = (v == "yes" || v == "true");
		return true;
	}
}

static bool ParseFail(QString* errorOut, const QString& e)
{
	if(errorOut)
		*errorOut = e;
	return false;
}

AuNameList::AuNameList()
{
}

bool AuNameList::Parse(const QString& text, QString* errorOut, bool builtin)
{
	*this = AuNameList();
	QString error;

	if(!builtin && text.toUtf8().size() > MaxTextBytes)
		return ParseFail(errorOut, QString("the file is larger than %1 KB").arg(MaxTextBytes/1024));

	QList<Token> tokens;
	if(!Tokenize(text, tokens, error))
		return ParseFail(errorOut, error);
	Node root;
	int pos = 0;
	if(!ParseBlock(tokens, pos, root, 0, error))
		return ParseFail(errorOut, error);
	if(!CheckNoItems(root, error))
		return ParseFail(errorOut, error);

	const Node* syllables = 0;
	for(QList<Node>::const_iterator ti = root.m_Kids.cbegin(); ti != root.m_Kids.cend(); ti++)
	{
		const Node& top = *ti;
		if(top.m_Key == "title")
		{
			if(top.m_Block)
				return ParseFail(errorOut, LineError(top.m_Line, "title must be text"));
			m_Title = top.m_Value.trimmed();
		}
		else if(top.m_Key == "by_sex")
		{
			if(!ReadBool(top, m_BySex, error))
				return ParseFail(errorOut, error);
		}
		else if(top.m_Key == "syllables")
		{
			if(!top.m_Block || !CheckNoItems(top, error))
				return ParseFail(errorOut, error.isEmpty() ? LineError(top.m_Line, "syllables must be a { } block") : error);
			syllables = &top;
		}
		else if(top.m_Key == "character_names")
		{
			if(!top.m_Block || !CheckNoItems(top, error))
				return ParseFail(errorOut, error.isEmpty() ? LineError(top.m_Line, "character_names must be a { } block") : error);
			for(QList<Node>::const_iterator gi = top.m_Kids.cbegin(); gi != top.m_Kids.cend(); gi++)
			{
				const Node& g = *gi;
				if(g.m_Key == "last_names")
				{
					if(!ReadSection(g, m_SharedLast, false, error))
						return ParseFail(errorOut, error);
					continue;
				}
				if(!g.m_Block || !CheckNoItems(g, error))
					return ParseFail(errorOut, error.isEmpty() ? LineError(g.m_Line, QString("%1 must be a { } block").arg(g.m_Key)) : error);
				if(m_Groups.size() >= MaxGroups)
					return ParseFail(errorOut, LineError(g.m_Line, QString("more than %1 name groups").arg((int)MaxGroups)));
				Group group;
				group.m_Name = g.m_Key;
				for(QList<Node>::const_iterator si = g.m_Kids.cbegin(); si != g.m_Kids.cend(); si++)
				{
					const Node& s = *si;
					bool ok = true;
					if(s.m_Key == "weight")
						ok = ReadInt(s, 1, 1000000, group.m_Weight, error);
					else if(s.m_Key == "first_names_male")
						ok = ReadSection(s, group.m_Male, false, error);
					else if(s.m_Key == "first_names_female")
						ok = ReadSection(s, group.m_Female, false, error);
					else if(s.m_Key == "first_names")
						ok = ReadSection(s, group.m_First, false, error);
					else if(s.m_Key == "last_names")
						ok = ReadSection(s, group.m_Last, false, error);
					else
						return ParseFail(errorOut, LineError(s.m_Line, QString("unknown entry %1 in %2").arg(s.m_Key).arg(g.m_Key)));
					if(!ok)
						return ParseFail(errorOut, error);
				}
				if(!group.m_Male.Usable() && !group.m_Female.Usable() && !group.m_First.Usable())
					return ParseFail(errorOut, LineError(g.m_Line, QString("%1 has no first names").arg(g.m_Key)));
				m_Groups.append(group);
			}
		}
		else if(top.m_Key == "system_names" || top.m_Key == "sector_names" || top.m_Key == "ship_names" || top.m_Key == "affixes")
		{
			bool shared = top.m_Key == "affixes";
			const KIND kind = top.m_Key == "system_names" ? KIND_System : top.m_Key == "sector_names" ? KIND_Sector : KIND_Ship;
			Affixes& affixes = shared ? m_SharedAffixes : m_Affixes[kind];
			if(!top.m_Block || !CheckNoItems(top, error))
				return ParseFail(errorOut, error.isEmpty() ? LineError(top.m_Line, QString("%1 must be a { } block").arg(top.m_Key)) : error);
			for(QList<Node>::const_iterator si = top.m_Kids.cbegin(); si != top.m_Kids.cend(); si++)
			{
				const Node& s = *si;
				bool handled = false;
				if(!ReadAffix(s, affixes, handled, error))
					return ParseFail(errorOut, error);
				if(handled)
					continue;
				if(shared || s.m_Key != "names")
					return ParseFail(errorOut, LineError(s.m_Line, QString("unknown entry %1 in %2").arg(s.m_Key).arg(top.m_Key)));
				if(!ReadSection(s, m_Places[kind], false, error))
					return ParseFail(errorOut, error);
			}
		}
		else if(top.m_Key == "city_names")
		{
			if(!top.m_Block || !CheckNoItems(top, error))
				return ParseFail(errorOut, error.isEmpty() ? LineError(top.m_Line, "city_names must be a { } block") : error);
			for(QList<Node>::const_iterator si = top.m_Kids.cbegin(); si != top.m_Kids.cend(); si++)
			{
				const Node& s = *si;
				bool ok = true;
				if(s.m_Key == "city_names")
					ok = ReadSection(s, m_Places[KIND_City], false, error);
				else if(s.m_Key == "city_prefix" || s.m_Key == "city_suffix")
				{
					Section affix;
					ok = ReadSection(s, affix, true, error);
					if(ok && affix.m_Generated)
					{
						error = LineError(s.m_Line, QString("%1 cannot be generated").arg(s.m_Key));
						ok = false;
					}
					if(ok)
						(s.m_Key == "city_prefix" ? m_CityPrefix : m_CitySuffix) = affix.m_Names;
				}
				else if(s.m_Key == "prefix_chance")
					ok = ReadInt(s, 0, 100, m_PrefixChance, error);
				else if(s.m_Key == "suffix_chance")
					ok = ReadInt(s, 0, 100, m_SuffixChance, error);
				else if(s.m_Key == "both_chance")
					ok = ReadInt(s, 0, 100, m_BothChance, error);
				else
					return ParseFail(errorOut, LineError(s.m_Line, QString("unknown entry %1 in city_names").arg(s.m_Key)));
				if(!ok)
					return ParseFail(errorOut, error);
			}
			if(m_PrefixChance + m_SuffixChance + m_BothChance > 100)
				return ParseFail(errorOut, LineError(top.m_Line, "prefix_chance, suffix_chance and both_chance add up to more than 100"));
		}
		else
			return ParseFail(errorOut, LineError(top.m_Line, QString("unknown section %1").arg(top.m_Key)));
	}

	if(syllables)
	{
		for(QList<Node>::const_iterator si = syllables->m_Kids.cbegin(); si != syllables->m_Kids.cend(); si++)
		{
			const Node& s = *si;
			if(s.m_Key == "lengths")
			{
				if(!s.m_Block || !CheckNoItems(s, error))
					return ParseFail(errorOut, error.isEmpty() ? LineError(s.m_Line, "lengths must be a { } block") : error);
				for(QList<Node>::const_iterator li = s.m_Kids.cbegin(); li != s.m_Kids.cend(); li++)
				{
					const Node& l = *li;
					bool ok = false;
					int len = l.m_Key.toInt(&ok);
					if(!ok || len < 1 || len > 6)
						return ParseFail(errorOut, LineError(l.m_Line, "a length must be 1 to 6 syllables"));
					int weight = 0;
					if(!ReadInt(l, 0, 1000000, weight, error))
						return ParseFail(errorOut, error);
					if(weight)
						m_Lengths.append(qMakePair(len, weight));
				}
			}
			else if(s.m_Key == "cv" || s.m_Key == "vc" || s.m_Key == "cvc")
			{
				Section table;
				if(!ReadSection(s, table, false, error, AuNameList::MaxSyllables))
					return ParseFail(errorOut, error);
				if(table.m_Generated)
					return ParseFail(errorOut, LineError(s.m_Line, QString("%1 cannot be generated").arg(s.m_Key)));
				m_Syllables[s.m_Key == "cv" ? 0 : s.m_Key == "vc" ? 1 : 2] = table.m_Names;
			}
			else
				return ParseFail(errorOut, LineError(s.m_Line, QString("unknown entry %1 in syllables").arg(s.m_Key)));
		}
	}

	for(int k=0; k<KIND_Count; k++)
	{
		if(!TakesAffixes((KIND)k))
			continue;
		const Affixes& own = m_Affixes[k];
		int prefix = own.m_PrefixChance >= 0 ? own.m_PrefixChance : m_SharedAffixes.m_PrefixChance >= 0
				? m_SharedAffixes.m_PrefixChance : 10;
		int suffix = own.m_SuffixChance >= 0 ? own.m_SuffixChance : m_SharedAffixes.m_SuffixChance >= 0
				? m_SharedAffixes.m_SuffixChance : 15;
		int both = own.m_BothChance >= 0 ? own.m_BothChance : m_SharedAffixes.m_BothChance >= 0
				? m_SharedAffixes.m_BothChance : 5;
		if(prefix + suffix + both > 100)
			return ParseFail(errorOut, QString("prefix_chance, suffix_chance and both_chance for %1 add up to more than 100")
					.arg(k == KIND_System ? "system_names" : k == KIND_Sector ? "sector_names" : "ship_names"));
	}

	bool anyGenerated = m_SharedLast.m_Generated;
	for(QList<Group>::const_iterator gi = m_Groups.cbegin(); gi != m_Groups.cend(); gi++)
		anyGenerated = anyGenerated || gi->m_Male.m_Generated || gi->m_Female.m_Generated || gi->m_First.m_Generated
				|| gi->m_Last.m_Generated;
	for(int k=0; k<KIND_Count; k++)
		anyGenerated = anyGenerated || m_Places[k].m_Generated;
	if(anyGenerated && !HasSyllables())
		return ParseFail(errorOut, syllables ? LineError(syllables->m_Line, "syllables needs lengths and at least one of cv, vc, cvc") :
				QString("generated names need a syllables section"));

	m_Source = text;
	m_Valid = true;
	return true;
}

bool AuNameList::HasSyllables() const
{
	return !m_Lengths.isEmpty() && (!m_Syllables[0].isEmpty() || !m_Syllables[1].isEmpty() || !m_Syllables[2].isEmpty());
}

bool AuNameList::Has(KIND kind) const
{
	if(!m_Valid)
		return false;
	if(kind == KIND_Person)
		return !m_Groups.isEmpty();
	return m_Places[kind].Usable();
}

QString AuNameList::Capitalized(const QString& s)
{
	if(s.isEmpty())
		return s;
	QString r(s);
	r[0] = r[0].toUpper();
	return r;
}

QString AuNameList::Word(AuDice& dice) const
{
	int total = 0;
	for(QList<QPair<int,int> >::const_iterator li = m_Lengths.cbegin(); li != m_Lengths.cend(); li++)
		total += li->second;
	int roll = dice.Roll(1, total, -1);
	int syllables = m_Lengths.last().first;
	for(QList<QPair<int,int> >::const_iterator li = m_Lengths.cbegin(); li != m_Lengths.cend(); li++)
	{
		if(roll < li->second)
		{
			syllables = li->first;
			break;
		}
		roll -= li->second;
	}

	int tables[3];
	int kinds = 0;
	for(int t=0; t<3; t++)
		if(!m_Syllables[t].isEmpty())
			tables[kinds++] = t;

	int patterns = 1;
	for(int s=0; s<syllables; s++)
		patterns *= kinds;
	int pattern = dice.Roll(1, patterns, -1);

	int place = patterns;
	QString word;
	for(int s=0; s<syllables; s++)
	{
		place /= kinds;
		const QStringList& table = m_Syllables[tables[(pattern / place) % kinds]];
		word += table[dice.Roll(1, table.size(), -1)];
	}
	return word;
}

QString AuNameList::Pick(const Section& section, AuDice& dice) const
{
	int listed = section.m_Names.size();
	if(section.m_Generated && !listed)
		return Capitalized(Word(dice));
	if(!section.m_Generated)
		return section.m_Names[dice.Roll(1, listed, -1)];
	int i = dice.Roll(1, listed + 1, -1);
	return i < listed ? section.m_Names[i] : Capitalized(Word(dice));
}

QString AuNameList::PersonName(AuDice& dice, SEX sex) const
{
	const Group* group = &m_Groups.first();
	if(m_Groups.size() > 1)
	{
		int total = 0;
		for(QList<Group>::const_iterator gi = m_Groups.cbegin(); gi != m_Groups.cend(); gi++)
			total += gi->m_Weight;
		int roll = dice.Roll(1, total, -1);
		for(QList<Group>::const_iterator gi = m_Groups.cbegin(); gi != m_Groups.cend(); gi++)
		{
			if(roll < gi->m_Weight)
			{
				group = &*gi;
				break;
			}
			roll -= gi->m_Weight;
		}
	}

	QString first;
	const Section* own = 0;
	if(m_BySex && sex == SEX_Male && group->m_Male.Usable())
		own = &group->m_Male;
	else if(m_BySex && sex == SEX_Female && group->m_Female.Usable())
		own = &group->m_Female;
	if(own)
		first = Pick(*own, dice);
	else
	{
		QList<const Section*> pool;
		if(m_BySex && sex == SEX_Male && group->m_First.Usable())
			pool.append(&group->m_First);
		else if(m_BySex && sex == SEX_Female && group->m_First.Usable())
			pool.append(&group->m_First);
		else
		{
			if(group->m_First.Usable())
				pool.append(&group->m_First);
			if(group->m_Male.Usable())
				pool.append(&group->m_Male);
			if(group->m_Female.Usable())
				pool.append(&group->m_Female);
		}
		if(pool.size() == 1)
			first = Pick(*pool.first(), dice);
		else
		{
			int total = 0;
			for(QList<const Section*>::const_iterator si = pool.cbegin(); si != pool.cend(); si++)
				total += (*si)->m_Names.size() + ((*si)->m_Generated ? 1 : 0);
			int roll = dice.Roll(1, total, -1);
			for(QList<const Section*>::const_iterator si = pool.cbegin(); si != pool.cend(); si++)
			{
				const Section* s = *si;
				int listed = s->m_Names.size();
				if(roll < listed)
				{
					first = s->m_Names[roll];
					break;
				}
				roll -= listed;
				if(s->m_Generated)
				{
					if(roll == 0)
					{
						first = Capitalized(Word(dice));
						break;
					}
					roll--;
				}
			}
		}
	}

	const Section* last = group->m_Last.Usable() ? &group->m_Last : m_SharedLast.Usable() ? &m_SharedLast : 0;
	if(!last)
		return first;
	return first + " " + Pick(*last, dice);
}

QString AuNameList::CityName(AuDice& dice) const
{
	const Section& section = m_Places[KIND_City];
	int listed = section.m_Names.size();
	int pick = !section.m_Generated ? dice.Roll(1, listed, -1) : listed ? dice.Roll(1, listed + 1, -1) : 0;
	QString base0 = pick < listed ? section.m_Names[pick] : Word(dice);
	QString base(base0);

	if(m_CityPrefix.isEmpty() && m_CitySuffix.isEmpty())
		return Capitalized(base);

	int roll = dice.Roll(1, 100, -1);
	QString prefix, suffix;
	if(roll < m_BothChance)
	{
		if(!m_CityPrefix.isEmpty())
			prefix = m_CityPrefix[dice.Roll(1, m_CityPrefix.size(), -1)];
		if(!m_CitySuffix.isEmpty())
			suffix = m_CitySuffix[dice.Roll(1, m_CitySuffix.size(), -1)];
	}
	else if(roll < m_BothChance + m_PrefixChance)
	{
		if(!m_CityPrefix.isEmpty())
			prefix = m_CityPrefix[dice.Roll(1, m_CityPrefix.size(), -1)];
	}
	else if(roll < m_BothChance + m_PrefixChance + m_SuffixChance)
	{
		if(!m_CitySuffix.isEmpty())
			suffix = m_CitySuffix[dice.Roll(1, m_CitySuffix.size(), -1)];
	}

	if(!prefix.isEmpty() && !prefix.endsWith(' '))
	{
		base[0] = base[0].toLower();
		return prefix + base + suffix;
	}
	return prefix + Capitalized(base) + suffix;
}

QString AuNameList::Affixed(KIND kind, const QString& base, AuDice& dice) const
{
	const Affixes& own = m_Affixes[kind];
	const QStringList prefixes = own.m_Prefix + m_SharedAffixes.m_Prefix;
	const QStringList suffixes = own.m_Suffix + m_SharedAffixes.m_Suffix;
	if(base.isEmpty() || (prefixes.isEmpty() && suffixes.isEmpty()))
		return base;
	int prefixChance = own.m_PrefixChance >= 0 ? own.m_PrefixChance : m_SharedAffixes.m_PrefixChance >= 0
			? m_SharedAffixes.m_PrefixChance : 10;
	int suffixChance = own.m_SuffixChance >= 0 ? own.m_SuffixChance : m_SharedAffixes.m_SuffixChance >= 0
			? m_SharedAffixes.m_SuffixChance : 15;
	int bothChance = own.m_BothChance >= 0 ? own.m_BothChance : m_SharedAffixes.m_BothChance >= 0
			? m_SharedAffixes.m_BothChance : 5;

	int roll = dice.Roll(1, 100, -1);
	bool wantPrefix = roll < bothChance || (roll >= bothChance && roll < bothChance + prefixChance);
	bool wantSuffix = roll < bothChance || (roll >= bothChance + prefixChance && roll < bothChance + prefixChance
			+ suffixChance);
	QString prefix, suffix;
	if(wantPrefix && !prefixes.isEmpty())
		prefix = prefixes[dice.Roll(1, prefixes.size(), -1)];
	if(wantSuffix && !suffixes.isEmpty())
		suffix = suffixes[dice.Roll(1, suffixes.size(), -1)];
	if(prefix.isEmpty() && suffix.isEmpty())
		return base;

	QString stem(base);
	if(!prefix.isEmpty() && !prefix.endsWith(' '))
		stem[0] = stem[0].toLower();
	else
		stem = Capitalized(stem);
	QString name = prefix + stem + suffix;
	if(name.size() > MaxNameLength)
		return base;
	return name;
}

QString AuNameList::Name(KIND kind, AuDice& dice, SEX sex) const
{
	if(!Has(kind))
	{
		QString base;
		if(this != &Classic())
			base = Classic().Name(kind, dice, sex);
		else
			base = kind == KIND_City ? dice.RandomCityName() : dice.RandomName();
		return TakesAffixes(kind) ? Affixed(kind, base, dice) : base;
	}
	switch(kind)
	{
	case KIND_Person:
		return PersonName(dice, sex);
	case KIND_City:
		return CityName(dice);
	default:
		return TakesAffixes(kind) ? Affixed(kind, Pick(m_Places[kind], dice), dice) : Pick(m_Places[kind], dice);
	}
}

QString AuNameList::ClassicText()
{
	QFile file(":/data/namelists/classic.txt");
	if(!file.open(QIODevice::ReadOnly))
		return QString();
	return QString::fromUtf8(file.readAll());
}

static AuNameList LoadClassic()
{
	AuNameList list;
	list.Parse(AuNameList::ClassicText());
	return list;
}

const AuNameList& AuNameList::Classic()
{
	static const AuNameList classic = LoadClassic();
	return classic;
}

const AuNameList& AuNameList::Shared(const QString& text)
{
	static QMutex mutex;
	static QHash<QString, AuNameList*> lists;
	if(text.isEmpty())
		return Classic();
	QMutexLocker lock(&mutex);
	AuNameList* list = lists.value(text);
	if(!list)
	{
		list = new AuNameList;
		list->Parse(text);
		lists.insert(text, list);
	}
	return list->IsValid() ? *list : Classic();
}

static QStringList ListBuiltinIds()
{
	QStringList list;
	const QStringList files = QDir(":/data/namelists/builtin").entryList(QStringList() << "*.txt", QDir::Files, QDir::Name);
	for(QStringList::const_iterator fi = files.cbegin(); fi != files.cend(); fi++)
		list << QFileInfo(*fi).completeBaseName();
	return list;
}

const QStringList& AuNameList::BuiltinIds()
{
	static const QStringList ids = ListBuiltinIds();
	return ids;
}

QString AuNameList::BuiltinTitle(const QString& id)
{
	if(!BuiltinIds().contains(id))
		return QString();
	QFile file(":/data/namelists/builtin/" + id + ".txt");
	if(!file.open(QIODevice::ReadOnly))
		return id;
	for(int i=0; i<20 && !file.atEnd(); i++)
	{
		QString line = QString::fromUtf8(file.readLine()).trimmed();
		if(line.startsWith("title"))
		{
			int a = line.indexOf('"');
			int b = line.lastIndexOf('"');
			if(a >= 0 && b > a)
				return line.mid(a + 1, b - a - 1);
		}
	}
	return id;
}

const AuNameList* AuNameList::Builtin(const QString& id)
{
	if(id.isEmpty() || !BuiltinIds().contains(id))
		return 0;
	static QMutex mutex;
	static QHash<QString, AuNameList*> lists;
	QMutexLocker lock(&mutex);
	AuNameList* list = lists.value(id);
	if(!list)
	{
		list = new AuNameList;
		QFile file(":/data/namelists/builtin/" + id + ".txt");
		if(file.open(QIODevice::ReadOnly))
			list->Parse(QString::fromUtf8(file.readAll()), 0, true);
		lists.insert(id, list);
	}
	return list->IsValid() ? list : 0;
}

QString AuNameListRef::DisplayName() const
{
	if(IsCustom())
		return m_Title.isEmpty() ? QString("Custom") : QString("Custom: %1").arg(m_Title);
	if(m_Builtin == "classic")
		return QString("Classic");
	QString title = AuNameList::BuiltinTitle(m_Builtin);
	return title.isEmpty() ? m_Builtin : title;
}

const AuNameList& AuNameListRef::List() const
{
	if(IsCustom())
		return AuNameList::Shared(m_Text);
	if(!m_Builtin.isEmpty() && m_Builtin != "classic")
	{
		const AuNameList* list = AuNameList::Builtin(m_Builtin);
		if(list)
			return *list;
	}
	return AuNameList::Classic();
}

AuNameListRef AuNameListRef::Classic()
{
	AuNameListRef r;
	r.m_Builtin = "classic";
	return r;
}

AuNameListRef AuNameListRef::Custom(const AuNameList& list, const QString& fallbackTitle)
{
	AuNameListRef r;
	r.m_Title = list.Title().isEmpty() ? fallbackTitle : list.Title();
	r.m_Text = list.Source();
	return r;
}

QByteArray AuNameListRef::ToBytes() const
{
	if(IsInherit())
		return QByteArray();
	QByteArray bytes;
	QDataStream s(&bytes, QIODevice::WriteOnly);
	s << *this;
	return bytes;
}

AuNameListRef AuNameListRef::FromBytes(const QByteArray& bytes)
{
	AuNameListRef r;
	if(bytes.isEmpty())
		return r;
	QDataStream s(bytes);
	s >> r;
	if(s.status() != QDataStream::Ok)
		return AuNameListRef();
	return r;
}

QDataStream& operator<<(QDataStream& s, const AuNameListRef& r)
{
	s << (quint8)1 << r.m_Builtin << r.m_Title << r.m_Text;
	return s;
}

QDataStream& operator>>(QDataStream& s, AuNameListRef& r)
{
	quint8 version = 0;
	s >> version;
	if(version != 1)
	{
		s.setStatus(QDataStream::ReadCorruptData);
		r = AuNameListRef();
		return s;
	}
	s >> r.m_Builtin >> r.m_Title >> r.m_Text;
	if(r.m_Text.toUtf8().size() > AuNameList::MaxTextBytes)
	{
		s.setStatus(QDataStream::ReadCorruptData);
		r = AuNameListRef();
	}
	return s;
}

AuNameListRef AuNameListChoices::At(LEVEL level, quint64 placeId) const
{
	switch(level)
	{
	case LEVEL_Empire:
		return m_Empire;
	case LEVEL_Sector:
		return m_Sectors.value(placeId);
	case LEVEL_System:
		return m_Systems.value(placeId);
	case LEVEL_City:
		return m_Cities.value(placeId);
	default:
		return AuNameListRef::Classic();
	}
}

AuNameListRef AuNameListChoices::Resolve(quint64 cityId, quint64 systemId, quint64 sectorId, LEVEL* level) const
{
	LEVEL found = LEVEL_Classic;
	AuNameListRef r;
	if(cityId && m_Cities.contains(cityId))
	{
		found = LEVEL_City;
		r = m_Cities.value(cityId);
	}
	else if(systemId && m_Systems.contains(systemId))
	{
		found = LEVEL_System;
		r = m_Systems.value(systemId);
	}
	else if(sectorId && m_Sectors.contains(sectorId))
	{
		found = LEVEL_Sector;
		r = m_Sectors.value(sectorId);
	}
	else if(!m_Empire.IsInherit())
	{
		found = LEVEL_Empire;
		r = m_Empire;
	}
	else
		r = AuNameListRef::Classic();
	if(level)
		*level = found;
	return r;
}

bool AuNameListChoices::Set(LEVEL level, quint64 placeId, const AuNameListRef& ref)
{
	if(level == LEVEL_Empire)
	{
		m_Empire = ref;
		return true;
	}
	QHash<quint64,AuNameListRef>* places = level == LEVEL_Sector ? &m_Sectors : level == LEVEL_System
			? &m_Systems : level == LEVEL_City ? &m_Cities : 0;
	if(!places || !placeId)
		return false;
	if(ref.IsInherit())
	{
		places->remove(placeId);
		return true;
	}
	if(!places->contains(placeId) && places->size() >= MaxPlaces)
		return false;
	places->insert(placeId, ref);
	return true;
}

QByteArray AuNameListChoices::ToBytes() const
{
	if(IsEmpty())
		return QByteArray();
	QByteArray bytes;
	QDataStream s(&bytes, QIODevice::WriteOnly);
	s << *this;
	return bytes;
}

AuNameListChoices AuNameListChoices::FromBytes(const QByteArray& bytes)
{
	AuNameListChoices c;
	if(bytes.isEmpty())
		return c;
	QDataStream s(bytes);
	s >> c;
	if(s.status() != QDataStream::Ok)
		return AuNameListChoices();
	return c;
}

static void WriteRef(QDataStream& s, const AuNameListRef& r, QStringList& texts)
{
	qint32 index = -1;
	if(r.IsCustom())
	{
		index = texts.indexOf(r.m_Text);
		if(index < 0)
		{
			index = texts.size();
			texts.append(r.m_Text);
		}
	}
	s << r.m_Builtin << r.m_Title << index;
}

static bool ReadRef(QDataStream& s, AuNameListRef& r, const QStringList& texts)
{
	qint32 index = -1;
	s >> r.m_Builtin >> r.m_Title >> index;
	if(index >= texts.size() || index < -1)
		return false;
	r.m_Text = index >= 0 ? texts[index] : QString();
	return true;
}

QDataStream& operator<<(QDataStream& s, const AuNameListChoices& c)
{
	QStringList texts;
	QByteArray body;
	{
		QDataStream b(&body, QIODevice::WriteOnly);
		WriteRef(b, c.m_Empire, texts);
		const QHash<quint64,AuNameListRef>* maps[3] = {&c.m_Sectors, &c.m_Systems, &c.m_Cities};
		for(int mi=0; mi<3; mi++)
		{
			const QHash<quint64,AuNameListRef>* m = maps[mi];
			b << (quint32)m->size();
			for(QHash<quint64,AuNameListRef>::const_iterator it = m->constBegin(); it != m->constEnd(); ++it)
			{
				b << it.key();
				WriteRef(b, it.value(), texts);
			}
		}
	}
	s << (quint8)1 << texts << body;
	return s;
}

QDataStream& operator>>(QDataStream& s, AuNameListChoices& c)
{
	c = AuNameListChoices();
	quint8 version = 0;
	QStringList texts;
	QByteArray body;
	s >> version;
	if(version != 1)
	{
		s.setStatus(QDataStream::ReadCorruptData);
		return s;
	}
	s >> texts >> body;
	if(s.status() != QDataStream::Ok)
		return s;
	for(QStringList::const_iterator ti = texts.cbegin(); ti != texts.cend(); ti++)
		if(ti->toUtf8().size() > AuNameList::MaxTextBytes)
		{
			s.setStatus(QDataStream::ReadCorruptData);
			return s;
		}
	QDataStream b(body);
	bool ok = ReadRef(b, c.m_Empire, texts);
	QHash<quint64,AuNameListRef>* maps[3] = {&c.m_Sectors, &c.m_Systems, &c.m_Cities};
	for(int m=0; ok && m<3; m++)
	{
		quint32 n = 0;
		b >> n;
		if(n > AuNameListChoices::MaxPlaces)
		{
			ok = false;
			break;
		}
		for(quint32 i=0; ok && i<n; i++)
		{
			quint64 id = 0;
			AuNameListRef r;
			b >> id;
			ok = ReadRef(b, r, texts);
			if(ok)
				maps[m]->insert(id, r);
		}
	}
	if(!ok || b.status() != QDataStream::Ok)
	{
		c = AuNameListChoices();
		s.setStatus(QDataStream::ReadCorruptData);
	}
	return s;
}
