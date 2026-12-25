
// StatisticsSerializer.cpp


#include "Globals.h"
#include "StatisticsManager.h"
#include "StatisticsSerializer.h"
#include "NamespaceSerializer.h"

#include <json/json.h>





static auto MakeStatisticsDirectory(const std::string & WorldPath, std::string && FileName)
{
	// Even though stats are shared between worlds, they are (usually) saved
	// inside the folder of the default world.

	// Path to the world's statistics folder.
	const auto Path = WorldPath + cFile::GetPathSeparator() + "stats";

	// Ensure that the directory exists.
	cFile::CreateFolder(Path);

	return Path + cFile::GetPathSeparator() + std::move(FileName) + ".json";
}





static void SaveStatToJSON(const StatisticsManager & Manager, Json::Value & a_Out)
{
	if (Manager.Custom.empty())
	{
		// Avoid saving "custom": null to disk:
		return;
	}

	auto & Custom = a_Out["custom"];
	for (const auto & [Statistic, Value] : Manager.Custom)
	{
		Custom[NamespaceSerializer::From(Statistic).data()] = Value;
	}
}





static void LoadCustomStatFromJSON(StatisticsManager & Manager, const Json::Value & a_In)
{
	if (!a_In.isObject())
	{
		return;
	}

	for (auto it = a_In.begin(); it != a_In.end(); ++it)
	{
		if (!it->isUInt())
		{
			continue;
		}

		const auto & Key = it.key().asString();
		const auto & [Namespace, Name] = NamespaceSerializer::SplitNamespacedID(Key);

		if (Namespace == NamespaceSerializer::Namespace::Unknown)
		{
			// Ignore non-Vanilla, non-Cuberite namespaces for now:
			continue;
		}

		try
		{
			Manager.Custom[NamespaceSerializer::ToCustomStatistic(Name)] = it->asUInt();
		}
		catch (const std::out_of_range &)
		{
			// Ignore unknown statistic names gracefully
		}
	}
}





void StatisticsSerializer::Load(StatisticsManager & Manager, const std::string & WorldPath, std::string && FileName)
{
	Json::Value Root;
	try
	{
		InputFileStream(MakeStatisticsDirectory(WorldPath, std::move(FileName))) >> Root;
	}
	catch (const Json::Exception & Oops)
	{
		LOGWARNING("Failed to parse player statistics JSON: %s", Oops.what());
		return;
	}

	if (!Root.isObject())
	{
		return;
	}
	const auto & Stats = Root["stats"];
	if (!Stats.isObject())
	{
		return;
	}
	LoadCustomStatFromJSON(Manager, Stats["custom"]);
}





void StatisticsSerializer::Save(const StatisticsManager & Manager, const std::string & WorldPath, std::string && FileName)
{
	Json::Value Root;

	SaveStatToJSON(Manager, Root["stats"]);
	Root["DataVersion"] = NamespaceSerializer::DataVersion();

	OutputFileStream(MakeStatisticsDirectory(WorldPath, std::move(FileName))) << Root;
}
