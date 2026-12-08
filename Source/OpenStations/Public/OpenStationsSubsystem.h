#pragma once

#include "CoreMinimal.h"
#include "FGSaveInterface.h"
#include "Subsystem/ModSubsystem.h"
#include "Templates/SubclassOf.h"
#include "OpenStationsSubsystem.generated.h"

class AFGRecipeManager;
class UFGRecipe;
class UFGSchematic;

/**
 * Server-side glue for Open Stations (never replicated, never saved).
 *
 * Unlocks: each of our schematics is granted as soon as the vanilla recipe it mirrors is available (see
 * OpenStations::UnlockRules). That follows vanilla progression in any tech tree, including saves that already had
 * trains before the mod was installed and content mods that move trains to another milestone.
 *
 * Modular Stations conversion: after a save loads with the conversion redirects active (OSMigration.h), counts the
 * pieces converted in this load, keeps a copy of the loaded save from before the conversion, and tells the players in
 * chat. The converted pieces' names are saved (only once there are any), so a later load doesn't count them again but
 * a later conversion of more pieces is still reported and backed up.
 */
UCLASS()
class OPENSTATIONS_API AOpenStationsSubsystem : public AModSubsystem, public IFGSaveInterface
{
	GENERATED_BODY()

public:
	AOpenStationsSubsystem();

	/** Returns the subsystem in this world, or null (main menu, clients). */
	static AOpenStationsSubsystem* Get(UWorld* World);

	/** Grants every schematic whose vanilla recipe is available. Returns how many were newly granted. */
	int32 GrantAvailable(const TCHAR* Reason);

	/** Adds any recipe a purchased schematic unlocks that the recipe manager doesn't have yet (schematics that grew). */
	static void TopUpRecipes(TSubclassOf<UFGSchematic> Schematic, AFGRecipeManager* Recipes);

	/** Writes the unlock state to the output device and the log. */
	void DescribeStatus(FOutputDevice& Ar) const;

	// IFGSaveInterface: saved only once a Modular Stations conversion happened.
	virtual void PreSaveGame_Implementation(int32 SaveVersion, int32 GameVersion) override {}
	virtual void PostSaveGame_Implementation(int32 SaveVersion, int32 GameVersion) override {}
	virtual void PreLoadGame_Implementation(int32 SaveVersion, int32 GameVersion) override {}
	virtual void PostLoadGame_Implementation(int32 SaveVersion, int32 GameVersion) override {}
	virtual void GatherDependencies_Implementation(TArray<UObject*>& OutDependentObjects) override {}
	virtual bool NeedTransform_Implementation() override { return false; }
	virtual bool ShouldSave_Implementation() const override { return ConvertedPieces.Num() > 0; }

protected:
	virtual void Init() override;
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

private:
	struct FLoadedRule
	{
		TSubclassOf<UFGSchematic> Schematic;
		TSubclassOf<UFGRecipe> VanillaRecipe;
	};

	void BindDelegates();
	void UnbindDelegates();
	void OnNextTickAfterBeginPlay();
	void OnWatchdog();

	UFUNCTION()
	void OnRecipeAvailable(TSubclassOf<UFGRecipe> Recipe);

	TArray<FLoadedRule> Rules;

	/** Keeps the loaded classes referenced for the world's lifetime. */
	UPROPERTY(Transient)
	TArray<TObjectPtr<UClass>> LoadedClasses;

	/** Server: counts the pieces this load converted, backs up the loaded save and notifies (each new conversion). */
	void HandleModularStationsConversion();

	/** Object names of every piece converted from Modular Stations in this save (they keep those names). */
	UPROPERTY(SaveGame)
	TArray<FName> ConvertedPieces;

	/**
	 * Server, every few seconds: lights on every gantry and span whose station has power, at night.
	 * Empty platforms have no power of their own; they follow the station of their platform chain.
	 */
	void UpdateStationLights();
	/** Whether a base's station has power: its own for stations and cargo platforms, the chain's station otherwise. */
	static bool IsStationPowered(class AFGBuildable* Base);

	TWeakObjectPtr<AFGRecipeManager> BoundRecipeManager;
	FTimerHandle WatchdogTimer;
	FTimerHandle LightsTimer;
	bool bGrantQueued = false;
};
