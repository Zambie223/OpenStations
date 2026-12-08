#pragma once

#include "CoreMinimal.h"

class UWorld;

/**
 * Modular Stations -> Open Stations save conversion.
 *
 * How it works:
 * - Only when the Mod Option "Convert Modular Stations saves" is on (default OFF) and the Modular Stations plugin is
 *   NOT enabled, class redirects map each Modular Stations buildable class to its Open Stations counterpart. Loading a
 *   save then creates our classes instead; vanilla state (track link, docked train, inventory, station name) carries
 *   over because both mods build on the same vanilla classes. Players who use both mods are never converted.
 * - The save keeps each actor's original object name (e.g. Build_TrainStationLeft_C_2147...), which is how converted
 *   pieces are recognised after the load: count them, back up the original save once, and tell the players.
 *
 * Known limits (v0.1): Modular Stations 1.x combined pieces become bases without their gantries; pieces with no Open
 * Stations equivalent (Build_BasePlatformDummy, the 1.x side gantries) are dropped by the loader. They are counted
 * while conversion is active and reported with the conversion (convert, and say clearly what was converted).
 */
namespace OpenStations::Migration
{
	/**
	 * Registers or removes the conversion redirects: active only if wanted (the Mod Option) and Modular Stations isn't
	 * enabled. Call before a save loads (game instance startup, and before every map load). When: for the log.
	 */
	void SetConversionWanted(bool bWanted, const TCHAR* When);

	/** Logs the option, whether Modular Stations is installed, and the resulting state. */
	void LogStartupState(bool bWanted);

	/** True if the redirects were registered this session. */
	bool AreRedirectsActive();

	/**
	 * Server, after the world has begun play: counts pieces converted in THIS load (by their saved Modular Stations
	 * object names, skipping AlreadyConverted). Returns the count, adds their names to OutNewNames and fills a summary
	 * ("12 x Station, 4 x Gantry_Freight, ...").
	 */
	int32 CountConverted(UWorld* World, const TSet<FName>& AlreadyConverted, TArray<FName>& OutNewNames, FString& OutSummary);

	/**
	 * Modular Stations pieces dropped by the last load because nothing maps them (counted from the loader's own
	 * warnings while conversion is active). Returns the count, fills a summary ("2 x Build_BasePlatformDummy") and
	 * clears the tally.
	 */
	int32 TakeDroppedPieces(FString& OutSummary);
}
