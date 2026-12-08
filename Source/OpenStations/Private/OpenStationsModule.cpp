#include "OpenStationsModule.h"

#include "OSBaseHooks.h"
#include "OSLayoutModes.h"
#include "OSRuntimeSlice.h"
#include "OpenStationsDevCommands.h"
#include "OpenStationsLog.h"

DEFINE_LOG_CATEGORY(LogOpenStations);

void FOpenStationsModule::StartupModule()
{
	OpenStations::BaseHooks::Install();
	OpenStations::LayoutModes::Install();
	// At engine start: cuts the deck visuals and collision from the player's own vanilla meshes.
	OpenStations::RuntimeSlice::Install();
	OpenStations::Dev::Install();
}

void FOpenStationsModule::ShutdownModule()
{
}

IMPLEMENT_MODULE(FOpenStationsModule, OpenStations)
