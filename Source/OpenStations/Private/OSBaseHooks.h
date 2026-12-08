#pragma once

#include "CoreMinimal.h"
#include "OpenStationsConstants.h"

// At global scope: an elaborated "class AFGBuildableTrainPlatform*" inside the namespace below would declare a NEW
// OpenStations::BaseHooks::AFGBuildableTrainPlatform whenever no earlier include had declared the real one (rel010
// failed this way; dev builds only passed through their unity grouping).
class AFGBuildableTrainPlatform;

/**
 * Native hooks on the vanilla train platform class, filtered to Open Stations bases:
 * - GetChildDismantleActors: dismantling a base also dismantles its gantries (and their walkways and spans).
 * - BeginPlay (every machine: gantry slots, hidden name signs; server: a new base adopts orphaned pieces at its mounts).
 * Hooks only exist in the packaged game; the editor never runs them.
 */
namespace OpenStations::BaseHooks
{
	void Install();

	/**
	 * Gives each one-sided base class (OneSidedBases) a clearance box matching its deck instead of the vanilla
	 * parent's 34 m two-sided box, on the class default object, so holograms and placed bases both use it. Runs on
	 * every machine (clients build holograms too). Safe to call more than once.
	 */
	void ApplyBaseFootprints();

	/** The one-sided footprint of this exact class, or null (filled by ApplyBaseFootprints). */
	const FBaseFootprint* FindFootprint(const UClass* Class);

	/**
	 * After a train platform's BeginPlay, from whichever class hook caught it (Via, for the dev log); ignores
	 * non-Open Stations platforms. Idempotent: gantry slots, hiding the vanilla station's name text, adopting orphans.
	 */
	void OnBaseBeganPlay(AFGBuildableTrainPlatform* Self, const TCHAR* Via);
}
