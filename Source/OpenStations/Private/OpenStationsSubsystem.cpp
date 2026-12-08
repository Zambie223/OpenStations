#include "OpenStationsSubsystem.h"

#include "OpenStationsConstants.h"
#include "OpenStationsDevCommands.h"
#include "OSMigration.h"
#include "OpenStationsLog.h"

#include "OSPieceRegistry.h"
#include "OSStationPiece.h"

#include "Buildables/FGBuildableRailroadStation.h"
#include "Buildables/FGBuildableTrainPlatform.h"
#include "Buildables/FGBuildableTrainPlatformCargo.h"
#include "Engine/World.h"
#include "FGChatManager.h"
#include "FGTimeSubsystem.h"
#include "FGTrainPlatformConnection.h"
#include "FGGameMode.h"
#include "FGSaveSystem.h"
#include "HAL/FileManager.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/Paths.h"
#include "FGRecipe.h"
#include "FGRecipeManager.h"
#include "FGSchematic.h"
#include "FGSchematicManager.h"
#include "Unlocks/FGUnlockRecipe.h"
#include "Subsystem/SubsystemActorManager.h"
#include "TimerManager.h"

namespace
{
	/** How often the server re-checks the recipe manager binding and the unlock state, in case something changed. */
	constexpr float OSWatchdogIntervalSeconds = 10.0f;
	/** How often the server re-decides the station lights (power and time of day). */
	constexpr float OSLightsIntervalSeconds = 2.0f;
	/** An empty platform looks at most this many platforms along its chain for the station. */
	constexpr int32 OSMaxChainPlatforms = 64;
}

AOpenStationsSubsystem::AOpenStationsSubsystem()
{
	ReplicationPolicy = ESubsystemReplicationPolicy::SpawnOnServer;
	PrimaryActorTick.bCanEverTick = false;
	PrimaryActorTick.bStartWithTickEnabled = false;
}

AOpenStationsSubsystem* AOpenStationsSubsystem::Get(UWorld* World)
{
	if (!World)
	{
		return nullptr;
	}
	USubsystemActorManager* Manager = World->GetSubsystem<USubsystemActorManager>();
	return Manager ? Manager->GetSubsystemActor<AOpenStationsSubsystem>() : nullptr;
}

void AOpenStationsSubsystem::Init()
{
	Super::Init();
	if (!HasAuthority())
	{
		return;
	}
	for (const OpenStations::FUnlockRule& Rule : OpenStations::UnlockRules)
	{
		FLoadedRule Loaded;
		Loaded.Schematic = LoadClass<UFGSchematic>(nullptr, Rule.Schematic);
		Loaded.VanillaRecipe = LoadClass<UFGRecipe>(nullptr, Rule.VanillaRecipe);
		if (!Loaded.Schematic || !Loaded.VanillaRecipe)
		{
			UE_LOG(LogOpenStations, Error, TEXT("Unlock rule skipped: schematic %s %s, vanilla recipe %s %s"),
				Rule.Schematic, Loaded.Schematic ? TEXT("ok") : TEXT("MISSING"), Rule.VanillaRecipe, Loaded.VanillaRecipe ? TEXT("ok") : TEXT("MISSING"));
			continue;
		}
		LoadedClasses.Add(Loaded.Schematic.Get());
		LoadedClasses.Add(Loaded.VanillaRecipe.Get());
		Rules.Add(Loaded);
	}
	UE_LOG(LogOpenStations, Log, TEXT("Loaded %d of %d unlock rules"), Rules.Num(), static_cast<int32>(UE_ARRAY_COUNT(OpenStations::UnlockRules)));
}

void AOpenStationsSubsystem::BeginPlay()
{
	Super::BeginPlay();
	if (!HasAuthority())
	{
		return;
	}
	FTimerManager& Timers = GetWorldTimerManager();
	Timers.SetTimerForNextTick(this, &AOpenStationsSubsystem::OnNextTickAfterBeginPlay);
	Timers.SetTimer(WatchdogTimer, this, &AOpenStationsSubsystem::OnWatchdog, OSWatchdogIntervalSeconds, true);
	Timers.SetTimer(LightsTimer, this, &AOpenStationsSubsystem::UpdateStationLights, OSLightsIntervalSeconds, true, 1.0f);
	OpenStations::Dev::OnWorldReady(GetWorld());
}

bool AOpenStationsSubsystem::IsStationPowered(AFGBuildable* Base)
{
	if (Cast<AFGBuildableRailroadStation>(Base) || Cast<AFGBuildableTrainPlatformCargo>(Base))
	{
		return Cast<AFGBuildableFactory>(Base)->HasPower();
	}
	AFGBuildableTrainPlatform* Start = Cast<AFGBuildableTrainPlatform>(Base);
	if (!Start)
	{
		return false;
	}
	// Walk the platform chain both ways (platform connections are server data) to its station.
	TArray<AFGBuildableTrainPlatform*, TInlineAllocator<16>> Open{ Start };
	TSet<AFGBuildableTrainPlatform*> Seen{ Start };
	while (Open.Num() > 0 && Seen.Num() <= OSMaxChainPlatforms)
	{
		AFGBuildableTrainPlatform* Platform = Open.Pop(EAllowShrinking::No);
		if (AFGBuildableRailroadStation* Station = Cast<AFGBuildableRailroadStation>(Platform))
		{
			return Station->HasPower();
		}
		TInlineComponentArray<UFGTrainPlatformConnection*> Connections(Platform);
		for (UFGTrainPlatformConnection* Connection : Connections)
		{
			UFGTrainPlatformConnection* Other = Connection ? Connection->GetConnectedTo() : nullptr;
			AFGBuildableTrainPlatform* Next = Other ? Other->GetPlatformOwner() : nullptr;
			if (Next && !Seen.Contains(Next))
			{
				Seen.Add(Next);
				Open.Add(Next);
			}
		}
	}
	return false;
}

void AOpenStationsSubsystem::UpdateStationLights()
{
	UOSPieceRegistry* Registry = UOSPieceRegistry::Get(GetWorld());
	const AFGTimeOfDaySubsystem* Time = AFGTimeOfDaySubsystem::Get(GetWorld());
	if (!Registry || !Time)
	{
		return;
	}
	const bool bNight = Time->IsNight();
	TArray<AOSStationPiece*> Pieces;
	Registry->GetAll(Pieces);
	TMap<AFGBuildable*, bool> Powered;  // one answer per base this round
	int32 Lit = 0, WithLights = 0;
	for (AOSStationPiece* Piece : Pieces)
	{
		if (!Piece || !Piece->HasLights())
		{
			continue;
		}
		++WithLights;
		bool bLit = false;
		if (bNight)
		{
			AFGBuildable* Base = Piece->GetBase();
			const bool* Known = Base ? Powered.Find(Base) : nullptr;
			bLit = Known ? *Known : Base && Powered.Add(Base, IsStationPowered(Base));
		}
		Piece->SetLightsLit(bLit);
		Lit += bLit ? 1 : 0;
	}
	// Dev builds: one line whenever the totals change (night falls, a station loses power, pieces are built).
#if OPENSTATIONS_DEV_COMMANDS
	static TPair<int32, int32> Last(-1, -1);
	if (Last.Key != Lit || Last.Value != WithLights)
	{
		Last = { Lit, WithLights };
		UE_LOG(LogOpenStations, Log, TEXT("Station lights: %d of %d pieces lit (%s)"), Lit, WithLights, bNight ? TEXT("night") : TEXT("day"));
	}
#endif
}

void AOpenStationsSubsystem::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	if (UWorld* World = GetWorld())
	{
		World->GetTimerManager().ClearAllTimersForObject(this);
	}
	UnbindDelegates();
	Super::EndPlay(EndPlayReason);
}

void AOpenStationsSubsystem::OnNextTickAfterBeginPlay()
{
	// Everything has begun play now, so the game's managers exist and a loaded save's recipes are in place.
	BindDelegates();
	GrantAvailable(TEXT("PostBeginPlay"));
	HandleModularStationsConversion();
}

void AOpenStationsSubsystem::HandleModularStationsConversion()
{
	UWorld* World = GetWorld();
	if (!HasAuthority() || !OpenStations::Migration::AreRedirectsActive())
	{
		return;
	}
	FString Summary;
	TArray<FName> NewNames;
	const int32 Converted = OpenStations::Migration::CountConverted(World, TSet<FName>(ConvertedPieces), NewNames, Summary);
	FString DroppedSummary;
	const int32 Dropped = OpenStations::Migration::TakeDroppedPieces(DroppedSummary);
	if (Converted == 0 && Dropped == 0)
	{
		return;
	}
	ConvertedPieces.Append(NewNames);
	UE_LOG(LogOpenStations, Log, TEXT("Converted %d Modular Stations pieces in this save: %s"), Converted, *Summary);
	FString DroppedNote;
	if (Dropped > 0)
	{
		UE_LOG(LogOpenStations, Warning, TEXT("%d Modular Stations pieces have no Open Stations counterpart and were left out: %s"), Dropped, *DroppedSummary);
		DroppedNote = FString::Printf(TEXT(" %d piece%s with no Open Stations counterpart %s left out (%s); saving makes that permanent."),
			Dropped, Dropped == 1 ? TEXT("") : TEXT("s"), Dropped == 1 ? TEXT("was") : TEXT("were"), *DroppedSummary);
	}

	// Keep the loaded save as it was before the conversion (the file on disk is untouched until the next save).
	FString BackupNote = TEXT("No backup copy could be made: keep your own copy of the save from before.");
	const AGameModeBase* GameMode = World->GetAuthGameMode();
	const FString LoadName = GameMode ? UGameplayStatics::ParseOption(GameMode->OptionsString, AFGGameMode::LoadGameOption) : FString();
	FString Source;
	if (!LoadName.IsEmpty() && UFGSaveSystem::GetAbsolutePathForSaveGame(World, LoadName, Source))
	{
		// A new name every time: an older file with the same name is some earlier save, not this one (autosave names rotate).
		const FString BackupName = FString::Printf(TEXT("%s_before_OpenStations_%s"), *FPaths::GetBaseFilename(Source), *FDateTime::Now().ToString(TEXT("%Y%m%d-%H%M%S")));
		const FString Backup = FPaths::Combine(FPaths::GetPath(Source), BackupName + FPaths::GetExtension(Source, true));
		const bool bCopied = !IFileManager::Get().FileExists(*Backup) && IFileManager::Get().Copy(*Backup, *Source, false) == COPY_OK;
		UE_LOG(LogOpenStations, Log, TEXT("Pre-conversion backup %s: %s"), *Backup, bCopied ? TEXT("written") : TEXT("FAILED"));
		if (bCopied)
		{
			BackupNote = FString::Printf(TEXT("The save from before the conversion was kept as \"%s\"."), *BackupName);
		}
	}
	else
	{
		UE_LOG(LogOpenStations, Warning, TEXT("Could not find the loaded save file ('%s'); no pre-conversion backup"), *LoadName);
	}

	// Tell everyone once players are in.
	const FString Message = FString::Printf(TEXT("Open Stations converted %d Modular Stations piece%s in this save (%s).%s %s"),
		Converted, Converted == 1 ? TEXT("") : TEXT("s"), Summary.IsEmpty() ? TEXT("none") : *Summary, *DroppedNote, *BackupNote);
	FTimerHandle Handle;
	GetWorldTimerManager().SetTimer(Handle, FTimerDelegate::CreateWeakLambda(this, [this, Message]()
	{
		if (AFGChatManager* Chat = AFGChatManager::Get(GetWorld()))
		{
			FChatMessageStruct Chat_;
			Chat_.MessageType = EFGChatMessageType::CMT_SystemMessage;
			Chat_.MessageText = FText::FromString(Message);
			Chat->BroadcastChatMessage(Chat_);
		}
	}), 20.0f, false);
}

void AOpenStationsSubsystem::OnWatchdog()
{
	BindDelegates();
	GrantAvailable(TEXT("Watchdog"));
}

void AOpenStationsSubsystem::BindDelegates()
{
	AFGRecipeManager* Recipes = AFGRecipeManager::Get(GetWorld());
	if (Recipes && BoundRecipeManager.Get() != Recipes)
	{
		if (AFGRecipeManager* Old = BoundRecipeManager.Get())
		{
			Old->mOnRecipeAvailable.RemoveDynamic(this, &AOpenStationsSubsystem::OnRecipeAvailable);
		}
		Recipes->mOnRecipeAvailable.AddUniqueDynamic(this, &AOpenStationsSubsystem::OnRecipeAvailable);
		BoundRecipeManager = Recipes;
	}
}

void AOpenStationsSubsystem::UnbindDelegates()
{
	if (AFGRecipeManager* Recipes = BoundRecipeManager.Get())
	{
		Recipes->mOnRecipeAvailable.RemoveDynamic(this, &AOpenStationsSubsystem::OnRecipeAvailable);
	}
	BoundRecipeManager.Reset();
}

void AOpenStationsSubsystem::OnRecipeAvailable(const TSubclassOf<UFGRecipe> Recipe)
{
	bool bRelevant = false;
	for (const FLoadedRule& Rule : Rules)
	{
		bRelevant |= Rule.VanillaRecipe == Recipe;
	}
	if (!bRelevant || bGrantQueued)
	{
		return;
	}
	// Don't grant from inside the recipe/schematic managers' own broadcast; do it on the next tick.
	bGrantQueued = true;
	GetWorldTimerManager().SetTimerForNextTick(FTimerDelegate::CreateWeakLambda(this, [this]()
	{
		bGrantQueued = false;
		GrantAvailable(TEXT("Vanilla recipe became available"));
	}));
}

void AOpenStationsSubsystem::TopUpRecipes(TSubclassOf<UFGSchematic> Schematic, AFGRecipeManager* Recipes)
{
	// A schematic granted by an older build may unlock fewer recipes than it does now (the cargo layouts added the Ports Above bases
	// to the freight and fluid schematics). Add the missing ones, so such saves get them whether or not the game
	// re-applies a purchased schematic's unlocks on load. Nothing to do (and nothing logged) once they are there.
	for (const UFGUnlock* Unlock : UFGSchematic::GetUnlocks(Schematic))
	{
		const UFGUnlockRecipe* RecipeUnlock = Cast<UFGUnlockRecipe>(Unlock);
		if (!RecipeUnlock)
		{
			continue;
		}
		for (const TSubclassOf<UFGRecipe>& Recipe : RecipeUnlock->GetRecipesToUnlock())
		{
			if (Recipe && !Recipes->IsRecipeAvailable(Recipe))
			{
				Recipes->AddAvailableRecipe(Recipe);
				UE_LOG(LogOpenStations, Log, TEXT("%s: added %s, which it unlocks now"), *Schematic->GetName(), *Recipe->GetName());
			}
		}
	}
}

int32 AOpenStationsSubsystem::GrantAvailable(const TCHAR* Reason)
{
	AFGSchematicManager* Schematics = AFGSchematicManager::Get(GetWorld());
	AFGRecipeManager* Recipes = AFGRecipeManager::Get(GetWorld());
	if (!HasAuthority() || !Schematics || !Recipes)
	{
		return 0;
	}
	int32 Granted = 0;
	for (const FLoadedRule& Rule : Rules)
	{
		if (Schematics->IsSchematicPurchased(Rule.Schematic))
		{
			TopUpRecipes(Rule.Schematic, Recipes);
			continue;
		}
		if (!Recipes->IsRecipeAvailable(Rule.VanillaRecipe))
		{
			continue;
		}
		Schematics->GiveAccessToSchematic(Rule.Schematic, nullptr, ESchematicUnlockFlags::BlockTelemetry);
		const bool bNowUnlocked = Schematics->IsSchematicPurchased(Rule.Schematic);
		UE_LOG(LogOpenStations, Log, TEXT("Granted %s (%s): %s"), *Rule.Schematic->GetName(), Reason, bNowUnlocked ? TEXT("unlocked") : TEXT("FAILED"));
		Granted += bNowUnlocked ? 1 : 0;
	}
	return Granted;
}

void AOpenStationsSubsystem::DescribeStatus(FOutputDevice& Ar) const
{
	const AFGSchematicManager* Schematics = AFGSchematicManager::Get(GetWorld());
	const AFGRecipeManager* Recipes = AFGRecipeManager::Get(GetWorld());
	auto Emit = [&Ar](const FString& Line)
	{
		Ar.Log(Line);
		UE_LOG(LogOpenStations, Log, TEXT("%s"), *Line);
	};
	Emit(FString::Printf(TEXT("Open Stations unlocks: %d rules loaded, recipe manager %s"), Rules.Num(), BoundRecipeManager.IsValid() ? TEXT("bound") : TEXT("NOT bound")));
	for (const FLoadedRule& Rule : Rules)
	{
		Emit(FString::Printf(TEXT("  %s: vanilla %s available=%s, ours unlocked=%s"), *Rule.Schematic->GetName(), *Rule.VanillaRecipe->GetName(),
			Recipes && Recipes->IsRecipeAvailable(Rule.VanillaRecipe) ? TEXT("yes") : TEXT("no"),
			Schematics && Schematics->IsSchematicPurchased(Rule.Schematic) ? TEXT("yes") : TEXT("no")));
	}
}
