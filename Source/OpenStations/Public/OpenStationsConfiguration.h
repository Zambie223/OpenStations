#pragma once

#include "CoreMinimal.h"
#include "Configuration/ModConfiguration.h"
#include "OpenStationsConfiguration.generated.h"

class UGameInstance;

/**
 * Open Stations' Mod Options (SML; the file is Configs/OpenStations.cfg). Built in C++ so the generated content
 * needs no configuration asset.
 *
 * ConvertModularStations (default OFF): convert Modular Stations pieces in a loaded save to
 * Open Stations pieces. Off by default so players who use both mods never lose Modular Stations pieces to a load
 * while that mod happens to be missing; never active while Modular Stations itself is loaded.
 *
 * StationLights (default ON): the gantry and span lights. Per player (each machine reads its
 * own), so one player can turn them off for performance in a large rail yard without changing anyone else's.
 */
UCLASS()
class OPENSTATIONS_API UOpenStationsModConfiguration : public UModConfiguration
{
	GENERATED_BODY()

public:
	UOpenStationsModConfiguration(const FObjectInitializer& ObjectInitializer);

	/** Key of the conversion option in the configuration file. */
	static const TCHAR* const ConvertModularStationsKey;

	/** The conversion option's current value; false (the default) if the configuration isn't registered. */
	static bool ShouldConvertModularStations(const UGameInstance* GameInstance);

	/** Key of the station lights option in the configuration file. */
	static const TCHAR* const StationLightsKey;

	/** The station lights option's current value; true (the default) if the configuration isn't registered. */
	static bool AreStationLightsEnabled(const UGameInstance* GameInstance);

	/** The live station lights option, to listen for changes (OnPropertyValueChanged); null if not registered. */
	static class UConfigPropertyBool* GetStationLightsProperty(const UGameInstance* GameInstance);
};
