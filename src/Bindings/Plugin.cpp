
#include "Globals.h"  // NOTE: MSVC stupidness requires this to be the same across all modules

#include "Plugin.h"





cPlugin::cPlugin(const AString & a_FolderName) :
	m_Status(cPluginManager::psDisabled),
	m_Name(a_FolderName),
	m_Version(0),
	m_FolderName(a_FolderName)
{
}





cPlugin::~cPlugin()
{
	LOGD("Destroying plugin \"%s\".", GetName().c_str());
}





void cPlugin::Unload(void)
{
	auto pm = cPluginManager::Get();
	pm->RemovePluginCommands(this);
	pm->RemovePluginConsoleCommands(this);
	pm->RemoveHooks(this);
	OnDisable();
	{
		cCSLock Lock(m_CSMeta);
		m_LoadError.clear();
	}
	m_Status.store(cPluginManager::psUnloaded, std::memory_order_release);
}





AString cPlugin::GetName(void) const
{
	cCSLock Lock(m_CSMeta);
	return m_Name;
}





void cPlugin::SetName(const AString & a_Name)
{
	cCSLock Lock(m_CSMeta);
	m_Name = a_Name;
}





AString cPlugin::GetLocalFolder(void) const
{
	return "Plugins" + cFile::GetPathSeparator() + m_FolderName;
}





AString cPlugin::GetLoadError(void) const
{
	cCSLock Lock(m_CSMeta);
	return m_LoadError;
}





void cPlugin::SetLoadError(const AString & a_LoadError)
{
	{
		cCSLock Lock(m_CSMeta);
		m_LoadError = a_LoadError;
	}
	m_Status.store(cPluginManager::psError, std::memory_order_release);
}




