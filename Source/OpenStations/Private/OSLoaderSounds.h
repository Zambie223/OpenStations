#pragma once

#include "CoreMinimal.h"

class UObject;

/**
 * The cargo loaders' sounds: short vanilla sounds from the truck station's arm, played at the loader's own steps (the
 * crane keeps vanilla's train station sound, which its hidden skeleton plays). Wwise is called through reflection:
 * this module doesn't link AkAudio (FactoryGame's public dependency brings its headers, not its import library).
 * Nothing plays on dedicated servers.
 */
namespace OpenStations::LoaderSounds
{
	enum class ECue : uint8
	{
		HatchOpen,
		HatchClose,
		Grip,
		Release,
		Pickup,
		SetDown,
		TraverseIn,
		TraverseOut,
		EndStop,
		Count
	};

	/**
	 * Plays Cue at Location (world), stopped after StopAfter seconds (0: the 4 s cap, which every sound has, so a
	 * looping event can't play on). Quietly nothing when the world has no sound or the event can't be used.
	 * Returns whether it was posted.
	 */
	bool Play(const UObject* WorldContext, ECue Cue, const FVector& Location, float StopAfter = 0.0f);

	/** The cue's name, for logs. */
	const TCHAR* CueName(ECue Cue);

#if OPENSTATIONS_DEV_COMMANDS
	/** How many events were found before and have been unloaded by the game since. */
	int32 DevUnloadedEvents();
#endif
}
