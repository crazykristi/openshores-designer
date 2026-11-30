//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|
// shipgen - what a design is expected to do, and what it is made of.
//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|

#include "stats.h"

#include <QHash>
#include <QMap>
#include <QRegularExpression>

#include "auglobal.h"
#include "aubddesign.h"
#include "aubdreport.h"
#include "auscdesign.h"
#include "auscreport.h"
#include "dbcommodity.h"
#include "deprocesscomponent.h"

const char* kStatsCaveat =
	"These numbers are worked out with the game's own design report code, for the quality chosen. They are only a "
	"guide: the game can change how it works them out from one version to the next, and what you actually build "
	"with decides the real quality. Always check the design in the game's design window before building it.";

namespace
{

const QHash<int, QString>& OurNames()
{
	static QHash<int, QString> names;
	if(names.isEmpty())
	{
		struct Entry { int id; const char* name; };
		static const Entry table[] = {
#include "commoditynames.inc"
		};
		for(const Entry& e : table)
			names.insert(e.id, QString::fromLatin1(e.name));
		// Newer than the game source here: ids seen in blueprints the game
		// saved, named by players.
		static const Entry newer[] = {
			{ 639, "Bicycle" },		// A vehicle spot in a game-saved blueprint (30 Nov 2026).
		};
		for(const Entry& e : newer)
			if(!names.contains(e.id))
				names.insert(e.id, QString::fromLatin1(e.name));
	}
	return names;
}

// The game's report code looks commodities up in the game's list (names,
// costs) and asserts when the id is past its end. Offline the list is empty,
// so while a report is worked out it holds a stand-in for every id: its name
// and no cost. It is emptied again afterwards, so that nothing else sees it.
class StandInCommodities
{
public:
	StandInCommodities()
	{
		if(!gp_AuGlobal || !g_Au.m_CommodityArray.isEmpty())
			return;
		m_filled = true;
		for(int id = 0; id < CID_Count; ++id)
		{
			DbCommodity c;
			c.m_id = COMMODITYID(id);
			c.m_name = OurNames().value(id, QString("commodity %1").arg(id));
			c.SetBaseCost(0);
			g_Au.m_CommodityArray.append(c);
		}
	}
	~StandInCommodities()
	{
		if(m_filled)
			g_Au.m_CommodityArray.clear();
	}
private:
	bool m_filled = false;
};

}

QString CommodityLabel(int cid)
{
	// The game's own name, when its list is loaded.
	if(gp_AuGlobal)
	{
		const QString own = g_Au.CommodityName(COMMODITYID(cid));
		if(!own.isEmpty() && !own.startsWith("Unknown:") && !own.startsWith("commodity "))
			return own;
	}
	return OurNames().value(cid, QString("commodity %1").arg(cid));
}

namespace
{

// The game's html with its unknown commodity names given ours, and without
// the pictures (they come from the game client's resources).
QString TidyHtml(QString html)
{
	html.remove(QRegularExpression("<img[^>]*>"));
	// The game's prices are not known offline (the user wants the materials,
	// not a price).
	html.remove(QRegularExpression("Estimated Cost[^<]*"));
	// The list of every part is long and says nothing about what it can do.
	const int parts = html.indexOf("<hr><b>DESIGN PARTS");
	if(parts >= 0)
		html.truncate(parts);
	QRegularExpression unknown("Unknown:(-?\\d+)");
	QString out;
	int at = 0;
	QRegularExpressionMatchIterator it = unknown.globalMatch(html);
	while(it.hasNext())
	{
		const QRegularExpressionMatch m = it.next();
		out += html.mid(at, m.capturedStart() - at);
		out += CommodityLabel(m.captured(1).toInt()).toHtmlEscaped();
		at = m.capturedEnd();
	}
	out += html.mid(at);
	return out;
}

void ListMaterials(const DeProcessComponentArray& components, DesignStats& stats)
{
	QMap<QString, int> used;
	QMap<QString, bool> tools;
	for(const DeProcessComponent& pc : components)
	{
		const QString name = CommodityLabel(pc.CommodityId());
		if(pc.QtyConsumed() && pc.Effect() == CE_Required)
			used[name] += int(pc.QtyConsumed());
		else
			tools[name] = true;
	}
	for(QMap<QString, int>::const_iterator i = used.cbegin(); i != used.cend(); ++i)
		stats.materials << qMakePair(i.key(), i.value());
	stats.tools = tools.keys();
}

}

DesignStats WorkOutStats(const AuDesign& design, int q)
{
	DesignStats stats;
	stats.quality = qBound(1, q, 255);
	StandInCommodities standIn;

	if(const AuScDesign* sc = dynamic_cast<const AuScDesign*>(&design))
	{
		// The report works out the drive, capacitor, fuel and the rest at the
		// design's minimum quality, so a copy is given the quality asked for.
		// (The minimum quality is the design's own: the game will not build it
		// any lower. The copy leaves the design as it was.)
		AuScDesign copy(*sc);
		copy.SetMinQ(quint8(stats.quality));
		copy.RefreshObstructionsCache();
		AuScReport report;
		copy.ReportDesign(report);
		report.SetQuality(quint8(stats.quality));
		stats.html = TidyHtml(report.ReportAnalysis(AuDesign::Edit));

		ListMaterials(report.ManufacturingProcess().Components(), stats);

		stats.crewStations = report.CrewStationCount();
		stats.crewBerths = report.CrewBerths();
		stats.troopStations = report.Turrets().size() + report.GuardPosts().size();
		stats.troopBerths = report.TroopBerths();
		stats.captBerths = report.CaptBerths();
		stats.officerBerths = report.OfficerBerths();
		stats.passengerBerths = report.PassengerBerths();
		stats.needsCaptainAndOfficer = report.Structure() != SC_Spaceship;
		stats.ftlShort = FtlShortfalls(design, stats.quality, &stats.ftlFine);
	}
	else if(const AuBdDesign* bd = dynamic_cast<const AuBdDesign*>(&design))
	{
		AuBdReport report;
		bd->ReportDesign(report);
		report.SetQuality(quint8(stats.quality));
		stats.html = TidyHtml(report.ReportAnalysis(AuDesign::Edit));

		// As the game's design window shows it: the building's own material
		// in place of the lumber its process is written with.
		DeConstructionProcess cproc(report.ConstructionProcess());
		if(report.Structure() == BD_Fence && !cproc.Components().IsComponent(CID_Lumber))
			cproc.Components().AddRequirement(CID_Lumber, CE_Required, 1);
		cproc.ChangeMaterial(CID_Lumber, report.HullMaterial());
		ListMaterials(cproc.Components(), stats);
		stats.needsCaptainAndOfficer = false;
	}
	return stats;
}

QStringList FtlShortfalls(const AuDesign& design, int q, QStringList* fine)
{
	QStringList shortfalls;
	const AuScDesign* sc = dynamic_cast<const AuScDesign*>(&design);
	if(!sc)
		return shortfalls;
	const quint8 quality = quint8(qBound(1, q, 255));
	AuScDesign copy(*sc);
	copy.SetMinQ(quality);
	copy.RefreshObstructionsCache();
	AuScReport report;
	copy.ReportDesign(report);
	report.SetQuality(quality);
	if(report.FTLDrives().isEmpty())
		return shortfalls;

	const double cuFtPerM3 = CubicFeetPerCubicMeter();
	// What a cubic meter of capacitor holds at this quality (CalcCapacitorMax).
	const double perM3 = cuFtPerM3 / 256. * QualityBoostF(quality);
	const double capacitor = report.CapacitorMax();
	const quint32 capacitorM3 = report.CapacitorVolume();
	const quint32 driveNeeded = quint32(ceil(report.FTLDriveUnitsToEngageCuFt() / cuFtPerM3));
	auto capacitorFor = [&](double terajoules) {
		return quint32(floor(terajoules / perM3)) + 1;
	};
	for(AuScReportSysVolHash::const_iterator fi = report.FTLDrives().cbegin(); fi != report.FTLDrives().cend(); ++fi)
	{
		const COMMODITYID module = COMMODITYID(fi.value().Module());
		const bool warp = DbCommodity::IsWarpFTLDriveModule(module);
		const QString name = QString("FTL drive (part %1, %2)").arg(fi.key()).arg(CommodityLabel(module));
		bool ok = true;
		if(fi.value().Volume() < driveNeeded)
		{
			shortfalls << QString("%1 is %2 m3, but a hull this size needs %3 m3 of FTL drive to engage at all (it grows "
					"with the hull's volume). Give the drive at least %3 m3, or make the hull smaller.")
					.arg(name).arg(fi.value().Volume()).arg(driveNeeded);
			ok = false;
		}
		const double engage1 = report.PowerNeededToEngageFTLDrive(fi.key(), 0);
		const quint8 setting = report.MaxCapacitorFTLSetting(fi.key());
		const int reached = setting == 0xff ? -1 : int(setting);		// -1: cannot engage.
		// The highest setting the module allows: warp N's is N - 1.
		static const COMMODITYID warps[9] = { CID_Warp1FTLDriveModule, CID_Warp2FTLDriveModule, CID_Warp3FTLDriveModule,
				CID_Warp4FTLDriveModule, CID_Warp5FTLDriveModule, CID_Warp6FTLDriveModule, CID_Warp7FTLDriveModule,
				CID_Warp8FTLDriveModule, CID_Warp9FTLDriveModule };
		int top = 0;
		for(int i = 0; i < 9; ++i)
			if(module == warps[i])
				top = i;
		if(reached < 0)
		{
			shortfalls << QString("%1: engaging it takes %2 terajoules%3, and the capacitor holds %4 (%5 m3). Make the "
					"capacitor at least %6 m3 at Q%7, or use a better quality capacitor or drive.")
					.arg(name).arg(engage1, 0, 'f', 1).arg(warp ? " even at warp 1" : "").arg(capacitor, 0, 'f', 1)
					.arg(capacitorM3).arg(capacitorFor(engage1)).arg(quality);
			ok = false;
		}
		else if(warp && reached < top)
		{
			// Warp factor N takes 2N-1 times the power of warp 1 to engage.
			const double engageTop = report.PowerNeededToEngageFTLDrive(fi.key(), quint8(top));
			// More capacitor than the hull holds besides the drive: say what
			// the most capacitor could give. A bigger hull reaches further,
			// as the capacitor grows with the hull's volume and the power to
			// engage only with its cube root.
			const quint32 room = report.HullVolume() > fi.value().Volume() ? report.HullVolume() - fi.value().Volume() : 0;
			QString beyond;
			if(capacitorFor(engageTop) > room)
			{
				const double most = room * perM3;
				const int best = engage1 > 0 && most > engage1 ? qMin(top, int((most / engage1 - 1) / 2)) + 1 : 0;
				beyond = QString(" That is more than the hull holds besides the drive (%1 m3): ").arg(room)
						+ (best > 0 ? QString("even all of it as capacitor reaches warp %1. ").arg(best) : QString())
						+ "A bigger hull reaches further, as the capacitor grows with the hull and the power to engage "
						  "much more slowly.";
			}
			shortfalls << QString("%1 reaches warp %2 of the %3 the module allows: warp %3 takes %4 terajoules to "
					"engage (%5 times warp 1's %6), and the capacitor holds %7 (%8 m3). For warp %3, make the capacitor "
					"at least %9 m3 at Q%10, or use a better quality capacitor or drive.")
					.arg(name).arg(reached + 1).arg(top + 1).arg(engageTop, 0, 'f', 1).arg(2 * top + 1)
					.arg(engage1, 0, 'f', 1).arg(capacitor, 0, 'f', 1).arg(capacitorM3)
					.arg(capacitorFor(engageTop)).arg(quality) + beyond;
			ok = false;
		}
		if(ok && fine)
			*fine << QString("%1 can engage%2 (drive %3 m3 of the %4 needed; capacitor %5 m3, %6 terajoules, at Q%7).")
					.arg(name).arg(warp ? QString(" up to warp %1, all the module allows").arg(top + 1) : QString())
					.arg(fi.value().Volume()).arg(driveNeeded).arg(capacitorM3).arg(capacitor, 0, 'f', 1).arg(quality);
	}
	return shortfalls;
}

QStringList BerthWarnings(const DesignStats& s)
{
	QStringList w;
	const int berths = s.captBerths + s.officerBerths + s.crewBerths + s.passengerBerths + s.troopBerths;
	// The game says nothing when there are no berths at all.
	if(berths == 0)
	{
		if(s.crewStations > 0 || s.troopStations > 0)
			w << QString("No berths at all, for %1 station(s): the game will not warn about this, but no crew "
						 "can live aboard to run them.").arg(s.crewStations + s.troopStations);
		return w;
	}
	if(s.crewStations > s.crewBerths)
		w << QString("%1 crew station(s) but only %2 crew berth(s): the stations without a crew member to sleep "
					 "aboard may stay empty.").arg(s.crewStations).arg(s.crewBerths);
	if(s.troopStations > s.troopBerths)
		w << QString("%1 turret(s) and guard post(s) but only %2 troop berth(s): some may have no one to man them.")
				.arg(s.troopStations).arg(s.troopBerths);
	if(s.needsCaptainAndOfficer)
	{
		if(!s.captBerths)
			w << "No captain berth: your avatar has nowhere to sleep aboard.";
		if(!s.officerBerths)
			w << "No officer berth: there is no room for an NPC officer.";
	}
	return w;
}

QStringList MaterialLines(const DesignStats& stats)
{
	QStringList lines;
	for(const QPair<QString, int>& m : stats.materials)
		lines << QString("%L1 x %2").arg(m.second).arg(m.first);
	if(!stats.tools.isEmpty())
		lines << QString("Tools (not used up): %1").arg(stats.tools.join(", "));
	return lines;
}

QString StatsText(const DesignStats& stats)
{
	QString text = stats.html;
	text.replace(QRegularExpression("<br\\s*/?>|</div>|<hr>"), "\n");
	text.remove(QRegularExpression("<[^>]*>"));
	text.replace("&nbsp;", " ").replace("&amp;", "&").replace("&lt;", "<").replace("&gt;", ">");
	text.replace(QRegularExpression("\n\\s*\n+"), "\n");
	QString out = QString("Expected at Q%1:\n%2\n\n").arg(stats.quality).arg(text.trimmed());
	out += "Berths:\n";
	const QStringList berth = BerthWarnings(stats);
	if(berth.isEmpty())
		out += "  enough for the stations\n";
	for(const QString& w : berth)
		out += "  warning: " + w + "\n";
	if(!stats.ftlShort.isEmpty() || !stats.ftlFine.isEmpty())
	{
		out += "\nFTL drives:\n";
		for(const QString& w : stats.ftlShort)
			out += "  warning: " + w + "\n";
		for(const QString& f : stats.ftlFine)
			out += "  " + f + "\n";
	}
	out += "\nMaterials:\n";
	for(const QString& m : MaterialLines(stats))
		out += "  " + m + "\n";
	out += QString("\n") + kStatsCaveat + "\n";
	return out;
}
