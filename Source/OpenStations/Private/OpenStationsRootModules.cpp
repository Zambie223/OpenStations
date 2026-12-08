#include "OpenStationsRootModules.h"

#include "FGSchematic.h"
#include "OpenStationsConfiguration.h"
#include "OpenStationsConstants.h"
#include "OpenStationsLog.h"
#include "OpenStationsSubsystem.h"
#include "OSBaseHooks.h"
#include "OSLayoutModes.h"
#include "OSMigration.h"
#include "UObject/UObjectGlobals.h"

UOpenStationsGameInstanceModule::UOpenStationsGameInstanceModule()
{
	bRootModule = true;
	ModConfigurations.Add(UOpenStationsModConfiguration::StaticClass());
}

void UOpenStationsGameInstanceModule::DispatchLifecycleEvent(const ELifecyclePhase Phase)
{
	Super::DispatchLifecycleEvent(Phase);
	// SML loads the configurations during INITIALIZATION; any save loads later than this.
	if (Phase == ELifecyclePhase::POST_INITIALIZATION && !HasAnyFlags(RF_ClassDefaultObject))
	{
		SyncConversion(TEXT("startup"));
		OpenStations::Migration::LogStartupState(UOpenStationsModConfiguration::ShouldConvertModularStations(GetGameInstance()));
		PreLoadMapHandle = FCoreUObjectDelegates::PreLoadMap.AddWeakLambda(this, [this](const FString& MapName)
		{
			SyncConversion(*FString::Printf(TEXT("before loading %s"), *MapName));
		});
	}
}

void UOpenStationsGameInstanceModule::BeginDestroy()
{
	FCoreUObjectDelegates::PreLoadMap.Remove(PreLoadMapHandle);
	Super::BeginDestroy();
}

void UOpenStationsGameInstanceModule::SyncConversion(const TCHAR* When)
{
#if !WITH_EDITOR
	OpenStations::Migration::SetConversionWanted(UOpenStationsModConfiguration::ShouldConvertModularStations(GetGameInstance()), When);
#else
	(void)When;
#endif
}

UOpenStationsGameWorldModule::UOpenStationsGameWorldModule()
{
	bRootModule = true;
	ModSubsystems.Add(AOpenStationsSubsystem::StaticClass());
}

void UOpenStationsGameWorldModule::DispatchLifecycleEvent(const ELifecyclePhase Phase)
{
	// SML registers mSchematics during INITIALIZATION, so add ours during CONSTRUCTION.
	// Loaded here rather than in the constructor so the mod's content is guaranteed to be mounted.
	if (Phase == ELifecyclePhase::CONSTRUCTION)
	{
		for (const OpenStations::FUnlockRule& Rule : OpenStations::UnlockRules)
		{
			const TSoftClassPtr<UFGSchematic> SchematicClass{FSoftObjectPath(Rule.Schematic)};
			if (UClass* Loaded = SchematicClass.LoadSynchronous())
			{
				mSchematics.AddUnique(Loaded);
			}
			else
			{
				UE_LOG(LogOpenStations, Error, TEXT("Could not load the schematic %s; its pieces can't be unlocked"), Rule.Schematic);
			}
		}
		OpenStations::BaseHooks::ApplyBaseFootprints();
		OpenStations::LayoutModes::ResolveClasses();
	}
	Super::DispatchLifecycleEvent(Phase);
}
