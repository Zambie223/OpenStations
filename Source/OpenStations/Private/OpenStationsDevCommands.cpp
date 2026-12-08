#include "OpenStationsDevCommands.h"

#if OPENSTATIONS_DEV_COMMANDS

#include "OpenStationsConfiguration.h"
#include "OpenStationsConstants.h"
#include "OpenStationsLog.h"
#include "OpenStationsSubsystem.h"
#include "OSAttachmentPointTypes.h"
#include "OSCargoSlideComponent.h"
#include "OSCraneDrive.h"
#include "OSPieceRegistry.h"
#include "OSStationPiece.h"
#include "FGFactoryColoringTypes.h"

#include "Buildables/FGBuildable.h"
#include "Buildables/FGBuildableRailroadStation.h"
#include "Buildables/FGBuildableTrainPlatform.h"
#include "Buildables/FGBuildableTrainPlatformCargo.h"
#include "OSBaseHooks.h"
#include "OSLayoutModes.h"
#include "FGTextRenderer.h"
#include "FGOutlineComponent.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Components/LightComponent.h"
#include "Configuration/Properties/ConfigPropertyBool.h"
#include "FGFreightWagon.h"
#include "FGGameState.h"
#include "FGLocomotive.h"
#include "FGRailroadVehicle.h"
#include "FGSaveSession.h"
#include "FGTrain.h"
#include "FGTimeSubsystem.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Camera/PlayerCameraManager.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/OverlapResult.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "UObject/UObjectIterator.h"
#include "Equipment/FGBuildGunBuild.h"
#include "Equipment/FGBuildGun.h"
#include "FGBuildableSubsystem.h"
#include "FGCharacterPlayer.h"
#include "FGCircuitConnectionComponent.h"
#include "FGClearanceInterface.h"
#include "FGConstructDisqualifier.h"
#include "FGFactoryConnectionComponent.h"
#include "FGInventoryComponent.h"
#include "FGCharacterMovementComponent.h"
#include "FGLadderComponent.h"
#include "FGPipeConnectionComponent.h"
#include "FGRecipe.h"
#include "FGRecipeManager.h"
#include "FGSchematic.h"
#include "FGSchematicManager.h"
#include "FGTrainPlatformConnection.h"
#include "FGTrainStationIdentifier.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "Hologram/FGBuildableHologram.h"
#include "Hologram/FGHologram.h"
#include "Containers/Ticker.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "IImageWrapper.h"
#include "IImageWrapperModule.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "TimerManager.h"
#include "UnrealClient.h"
#include "Unlocks/FGUnlockRecipe.h"

namespace
{
	void OSDevReport(FOutputDevice& Ar, const FString& Line)
	{
		Ar.Log(Line);
		UE_LOG(LogOpenStations, Log, TEXT("[Dev] %s"), *Line);
	}

	/** Chain D's bases (station first), kept by the showcase for the train test. */
	TArray<TWeakObjectPtr<AFGBuildable>> GOSDevTrainChain;

	/** Loading-only cargo bases (FreightIn*, FluidIn*); the unloading-only ones are FreightOut*, FluidOut*. */
	bool OSDevIsLoadingClass(const UObject* Base)
	{
		const FString Class = Base ? Base->GetClass()->GetName() : FString();
		return Class.StartsWith(TEXT("Build_OS_FreightIn")) || Class.StartsWith(TEXT("Build_OS_FluidIn"));
	}

	bool OSDevIsServer(const UWorld* World, FOutputDevice& Ar)
	{
		if (!World || World->GetNetMode() == NM_Client)
		{
			OSDevReport(Ar, TEXT("Run this on the server, host or in single player."));
			return false;
		}
		return true;
	}

	/** The local player (the host on a listen server), else the first player with a pawn. */
	AFGCharacterPlayer* OSDevFirstPlayer(UWorld* World)
	{
		AFGCharacterPlayer* First = nullptr;
		for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It)
		{
			APlayerController* Controller = It->Get();
			if (AFGCharacterPlayer* Player = Controller ? Cast<AFGCharacterPlayer>(Controller->GetPawn()) : nullptr)
			{
				if (Controller->IsLocalController())
				{
					return Player;
				}
				First = First ? First : Player;
			}
		}
		return First;
	}

	/**
	 * A cargo layout built through the build mode key (e.g. FreightInUp): the menu recipe of its set and the mode. False
	 * for anything else.
	 */
	bool OSDevFindLayoutBuild(const FString& Name, TSubclassOf<UFGRecipe>& OutRecipe, TSubclassOf<UFGHologramBuildModeDescriptor>& OutMode)
	{
		for (const OpenStations::FCargoLayoutSet& Set : OpenStations::CargoLayoutSets)
		{
			for (int32 Layout = 1; Layout < 3; ++Layout)
			{
				if (Name.Equals(Set.Layouts[Layout], ESearchCase::IgnoreCase))
				{
					OutRecipe = LoadClass<UFGRecipe>(nullptr, *FString::Printf(TEXT("/OpenStations/Buildable/Base/Recipe_OS_%s.Recipe_OS_%s_C"), Set.Layouts[0], Set.Layouts[0]));
					OutMode = OpenStations::LayoutModes::ModeFor(Layout);
					return true;
				}
			}
		}
		return false;
	}

	TSubclassOf<UFGRecipe> OSDevFindPieceRecipe(const FString& Name)
	{
		for (const OpenStations::FPieceInfo& Piece : OpenStations::BasePieces)
		{
			if (Name.Equals(Piece.Name, ESearchCase::IgnoreCase))
			{
				return LoadClass<UFGRecipe>(nullptr, Piece.Recipe);
			}
		}
		for (const OpenStations::FPieceInfo& Piece : OpenStations::StationPieces)
		{
			if (Name.Equals(Piece.Name, ESearchCase::IgnoreCase))
			{
				return LoadClass<UFGRecipe>(nullptr, Piece.Recipe);
			}
		}
		return nullptr;
	}

	FString OSDevVec(const FVector& V)
	{
		return FString::Printf(TEXT("(%.0f, %.0f, %.0f)"), V.X, V.Y, V.Z);
	}

	/** Number of elements in a reflected array property of an object, or -1 if it has none by that name. */
	int32 OSDevArrayNum(const UObject* Object, const TCHAR* Name)
	{
		const FArrayProperty* Property = FindFProperty<FArrayProperty>(Object->GetClass(), Name);
		if (!Property)
		{
			return -1;
		}
		FScriptArrayHelper Array(Property, Property->ContainerPtrToValuePtr<void>(Object));
		return Array.Num();
	}

	/**
	 * A cargo base as the game sorted its ports in BeginPlay (the I/O layout's real effect), and its load mode. On the
	 * server, also tries to flip the mode: a locked base must stay as it is, any other must follow (then is set back).
	 * Grep "CARGO <class>:" in the log.
	 */
	void OSDevDescribeCargo(AFGBuildableTrainPlatformCargo* Cargo, FOutputDevice& Ar)
	{
		int32 BeltOutputsWithInventory = 0;
		TInlineComponentArray<UFGFactoryConnectionComponent*> Belts(Cargo);
		for (const UFGFactoryConnectionComponent* Belt : Belts)
		{
			BeltOutputsWithInventory += Belt->GetDirection() == EFactoryConnectionDirection::FCD_OUTPUT && Belt->GetInventory() ? 1 : 0;
		}
		const OpenStations::FBaseFootprint* Base = OpenStations::BaseHooks::FindFootprint(Cargo->GetClass());
		const OpenStations::EOSLoadLock Lock = Base ? Base->LoadLock : OpenStations::EOSLoadLock::None;
		const bool bWasLoading = Cargo->GetIsInLoadMode();
		FString LockTest = TEXT("not run (client)");
		if (Cargo->HasAuthority())
		{
			Cargo->SetIsInLoadMode(!bWasLoading);
			const bool bAfter = Cargo->GetIsInLoadMode();
			const bool bPass = Lock == OpenStations::EOSLoadLock::None ? bAfter != bWasLoading : bAfter == bWasLoading;
			Cargo->SetIsInLoadMode(bWasLoading);
			LockTest = FString::Printf(TEXT("flip %s (%s)"), bAfter == bWasLoading ? TEXT("refused") : TEXT("followed"), bPass ? TEXT("PASS") : TEXT("FAIL"));
		}
		OSDevReport(Ar, FString::Printf(TEXT("    CARGO %s: belt inputs %d, belt outputs fed by the inventory %d, pipe inputs %d, pipe outputs %d; mode %s, lock %s, %s"),
			*Cargo->GetClass()->GetName(), OSDevArrayNum(Cargo, TEXT("mStorageInputConnections")), BeltOutputsWithInventory,
			OSDevArrayNum(Cargo, TEXT("mPipeInputConnections")), OSDevArrayNum(Cargo, TEXT("mPipeOutputConnections")),
			bWasLoading ? TEXT("load") : TEXT("unload"),
			Lock == OpenStations::EOSLoadLock::Load ? TEXT("load") : Lock == OpenStations::EOSLoadLock::Unload ? TEXT("unload") : TEXT("none"), *LockTest));
	}

	/** Every connection-like component of a buildable, relative to the actor, with its facing. */
	void OSDevDescribeBuildable(AFGBuildable* Buildable, FOutputDevice& Ar)
	{
		const FTransform ActorTransform = Buildable->GetActorTransform();
		OSDevReport(Ar, FString::Printf(TEXT("%s [%s] at %s yaw %.1f"), *Buildable->GetName(), *Buildable->GetClass()->GetName(),
			*OSDevVec(Buildable->GetActorLocation()), Buildable->GetActorRotation().Yaw));
		// Footprint in the buildable's own frame (X along the track, Y across), to compare with other layouts.
		const FBox Visual = Buildable->CalculateComponentsBoundingBoxInLocalSpace(true);
		const FBox Colliding = Buildable->CalculateComponentsBoundingBoxInLocalSpace(false);
		OSDevReport(Ar, FString::Printf(TEXT("   bounds: visual %s..%s, collision %s..%s"),
			*OSDevVec(Visual.Min), *OSDevVec(Visual.Max), *OSDevVec(Colliding.Min), *OSDevVec(Colliding.Max)));
		TArray<FFGClearanceData> Clearance;
		IFGClearanceInterface::Execute_GetClearanceData(Buildable, Clearance);
		for (const FFGClearanceData& Box : Clearance)
		{
			const FBox Local = Box.GetTransformedClearanceBox();
			OSDevReport(Ar, FString::Printf(TEXT("   clearance (type %d): %s..%s"), static_cast<int32>(Box.Type), *OSDevVec(Local.Min), *OSDevVec(Local.Max)));
		}
		for (UActorComponent* Component : Buildable->GetComponents())
		{
			const USceneComponent* Scene = Cast<USceneComponent>(Component);
			const TCHAR* Kind = Cast<UFGFactoryConnectionComponent>(Component) ? TEXT("belt")
				: Cast<UFGPipeConnectionComponentBase>(Component) ? TEXT("pipe")
				: Cast<UFGTrainPlatformConnection>(Component) ? TEXT("platform")
				: Cast<UFGCircuitConnectionComponent>(Component) ? TEXT("power")
				: nullptr;
			if (!Scene || !Kind)
			{
				continue;
			}
			FString Extra;
			if (const UFGFactoryConnectionComponent* Belt = Cast<UFGFactoryConnectionComponent>(Component))
			{
				Extra = Belt->GetDirection() == EFactoryConnectionDirection::FCD_INPUT ? TEXT(" in") : TEXT(" out");
			}
			else if (const UFGPipeConnectionComponent* Pipe = Cast<UFGPipeConnectionComponent>(Component))
			{
				const EPipeConnectionType Type = Pipe->GetPipeConnectionType();
				Extra = Type == EPipeConnectionType::PCT_CONSUMER ? TEXT(" in") : Type == EPipeConnectionType::PCT_PRODUCER ? TEXT(" out") : TEXT(" any");
			}
			else if (const UFGTrainPlatformConnection* Platform = Cast<UFGTrainPlatformConnection>(Component))
			{
				const UFGTrainPlatformConnection* Other = Platform->GetConnectedTo();
				Extra = Other ? FString::Printf(TEXT(" connected to %s"), *GetNameSafe(Other->GetOwner())) : TEXT(" free");
			}
			const FVector Local = ActorTransform.InverseTransformPosition(Scene->GetComponentLocation());
			const FVector Facing = ActorTransform.InverseTransformVectorNoScale(Scene->GetForwardVector());
			OSDevReport(Ar, FString::Printf(TEXT("    %-8s %-26s local %s facing %s%s"), Kind, *Component->GetName(), *OSDevVec(Local), *OSDevVec(Facing * 100.0), *Extra));
		}
		if (AOSStationPiece* Piece = Cast<AOSStationPiece>(Buildable))
		{
			const AFGBuildable* Base = Piece->GetBase();
			OSDevReport(Ar, FString::Printf(TEXT("    piece kind %d, base %s (kind %d), parent %s, useable via base %s"),
				static_cast<int32>(Piece->GetKind()), *GetNameSafe(Base), static_cast<int32>(AOSStationPiece::GetBaseKind(Base)),
				*GetNameSafe(Piece->GetParentPiece()), IFGUseableInterface::Execute_IsUseable(Piece) ? TEXT("yes") : TEXT("no")));
		}
		TInlineComponentArray<UFGCircuitConnectionComponent*> Circuits(Buildable);
		for (const UFGCircuitConnectionComponent* Circuit : Circuits)
		{
			OSDevReport(Ar, FString::Printf(TEXT("    circuit %-24s id %d%s"), *Circuit->GetName(), Circuit->GetCircuitID(), Circuit->IsHidden() ? TEXT(" (hidden)") : TEXT("")));
		}
		if (AFGBuildableTrainPlatformCargo* Cargo = Cast<AFGBuildableTrainPlatformCargo>(Buildable))
		{
			OSDevDescribeCargo(Cargo, Ar);
		}
		if (const AFGBuildableTrainPlatform* Platform = Cast<AFGBuildableTrainPlatform>(Buildable))
		{
			OSDevReport(Ar, FString::Printf(TEXT("    track graph %d, orientation reversed %s"), Platform->GetTrackGraphID(), Platform->IsOrientationReversed() ? TEXT("yes") : TEXT("no")));
			// Where the platform's own track runs, in the platform's frame: (x, 0, 0) unless something moved the base without
			// its track (the back-to-back snap moves the hologram's root only).
			int32 ShownSigns = 0, Signs = 0;
			TInlineComponentArray<UFGTextRenderer*> Billboards(Platform);
			for (const UFGTextRenderer* Billboard : Billboards)
			{
				++Signs;
				ShownSigns += Billboard->IsRegistered() && Billboard->IsVisible() && !Billboard->bHiddenInGame ? 1 : 0;
			}
			OSDevReport(Ar, FString::Printf(TEXT("    name billboards %d, shown %d"), Signs, ShownSigns));
			FVector TrackAt = FVector::ZeroVector, TrackDirection = FVector::ZeroVector;
			const FRailroadTrackPosition TrackPosition = Platform->GetTrackPosition();
			if (TrackPosition.IsValid())
			{
				TrackPosition.GetWorldLocationAndDirection(TrackAt, TrackDirection);
				OSDevReport(Ar, FString::Printf(TEXT("    track at local %s"), *OSDevVec(Platform->GetActorTransform().InverseTransformPosition(TrackAt))));
			}
			else
			{
				OSDevReport(Ar, TEXT("    track position invalid"));
			}
		}
	}

	void OSDevStatus(UWorld* World, FOutputDevice& Ar)
	{
		if (AOpenStationsSubsystem* Subsystem = AOpenStationsSubsystem::Get(World))
		{
			Subsystem->DescribeStatus(Ar);
		}
		else
		{
			OSDevReport(Ar, TEXT("Open Stations subsystem: MISSING"));
		}
		const AFGRecipeManager* Recipes = AFGRecipeManager::Get(World);
		for (const OpenStations::FPieceInfo& Piece : OpenStations::BasePieces)
		{
			const TSubclassOf<UFGRecipe> Recipe = LoadClass<UFGRecipe>(nullptr, Piece.Recipe);
			OSDevReport(Ar, FString::Printf(TEXT("  piece %-12s recipe %s, available %s"), Piece.Name, Recipe ? TEXT("loaded") : TEXT("MISSING"),
				Recipe && Recipes && Recipes->IsRecipeAvailable(Recipe) ? TEXT("yes") : TEXT("no")));
		}
		int32 Count = 0;
		for (TActorIterator<AFGBuildable> It(World); It; ++It)
		{
			if (OpenStations::IsOurs(*It))
			{
				OSDevDescribeBuildable(*It, Ar);
				++Count;
			}
		}
		OSDevReport(Ar, FString::Printf(TEXT("%d Open Stations buildable(s) in the world"), Count));
	}

	void OSDevUnlockTrains(UWorld* World, FOutputDevice& Ar)
	{
		AFGSchematicManager* Schematics = AFGSchematicManager::Get(World);
		if (!Schematics)
		{
			OSDevReport(Ar, TEXT("No schematic manager"));
			return;
		}
		TSet<UClass*> Wanted;
		for (const OpenStations::FUnlockRule& Rule : OpenStations::UnlockRules)
		{
			if (UClass* Recipe = LoadClass<UFGRecipe>(nullptr, Rule.VanillaRecipe))
			{
				Wanted.Add(Recipe);
			}
		}
		TArray<TSubclassOf<UFGSchematic>> All;
		Schematics->GetAllSchematics(All);
		for (const TSubclassOf<UFGSchematic>& Schematic : All)
		{
			bool bUnlocksTrains = false;
			for (const UFGUnlock* Unlock : UFGSchematic::GetUnlocks(Schematic))
			{
				if (const UFGUnlockRecipe* RecipeUnlock = Cast<UFGUnlockRecipe>(Unlock))
				{
					for (const TSubclassOf<UFGRecipe>& Recipe : RecipeUnlock->GetRecipesToUnlock())
					{
						bUnlocksTrains |= Wanted.Contains(Recipe.Get());
					}
				}
			}
			if (bUnlocksTrains)
			{
				const bool bAlready = Schematics->IsSchematicPurchased(Schematic);
				if (!bAlready)
				{
					Schematics->GiveAccessToSchematic(Schematic, nullptr);
				}
				OSDevReport(Ar, FString::Printf(TEXT("Vanilla schematic %s: %s"), *Schematic->GetName(), bAlready ? TEXT("already purchased") : TEXT("purchased now")));
			}
		}
	}

	using FOSDevBuilt = TFunction<void(AFGBuildable*)>;
	/** Where to aim the build gun, and what the aim must hit for the build to mean anything. */
	struct FOSDevTarget
	{
		FVector Point = FVector::ZeroVector;
		/** The build gun's hit must be on this actor, or the try isn't fired (null: anything goes). */
		TWeakObjectPtr<AActor> Expected;
		/** Preferred direction from Point toward where the player stands (zero: the default stand points). */
		FVector Approach = FVector::ZeroVector;
		/**
		 * Stand nearly above Point (3 m out along Approach, 12 m up) on every try. For track vehicles: from 12 m out and
		 * 3 m up the ray met the track's collision top at a grazing angle, so a few cm of camera height moved the hit
		 * by metres (dev40: the locomotive landed 1.4 m off, try 0 off the track's end, try 1's side view turned it
		 * around, and the train never docked).
		 */
		bool bFromAbove = false;
		/**
		 * Track vehicles: added to the hologram's scroll value once, at the first aim (a rebuild of a vehicle that came out
		 * the wrong way round). A vehicle's direction follows the build gun's player-relative rotation carried over from
		 * the previous hologram (the crane film's trains came out reversed after its gantry builds); the hologram's own yaw
		 * doesn't show it (dev68: it read the same for trains built either way).
		 */
		int32 ExtraScroll = 0;
	};
	/** Fills the aim target; false if the target isn't there. */
	using FOSDevAim = TFunction<bool(FOSDevTarget&)>;

	FString OSDevDisqualifiers(AFGHologram* Hologram)
	{
		if (!Hologram)
		{
			return TEXT("no hologram");
		}
		TArray<TSubclassOf<UFGConstructDisqualifier>> Reasons;
		Hologram->GetConstructDisqualifiers(Reasons);
		for (AFGHologram* Child : Hologram->GetHologramChildren())
		{
			if (Child)
			{
				Child->GetConstructDisqualifiers(Reasons);
			}
		}
		FString Joined;
		for (const TSubclassOf<UFGConstructDisqualifier>& Reason : Reasons)
		{
			Joined += (Joined.IsEmpty() ? TEXT("") : TEXT(", ")) + GetNameSafe(Reason.Get());
		}
		return Joined;
	}

	/**
	 * A flat pad of 8 m x 8 m foundations (Build_Foundation_8x1_01), spawned directly (no hologram), with its top near
	 * Centre.Z, so the build gun has real floor everywhere in the test area. Tiles are aligned to world X/Y.
	 */
	void OSDevSpawnPad(UWorld* World, const FVector& Centre, const int32 TilesX, const int32 TilesY)
	{
		UClass* Foundation = LoadClass<AFGBuildable>(nullptr, TEXT("/Game/FactoryGame/Buildable/Building/Foundation/Build_Foundation_8x1_01.Build_Foundation_8x1_01_C"));
		AFGBuildableSubsystem* Buildables = AFGBuildableSubsystem::Get(World);
		if (!Foundation || !Buildables)
		{
			OSDevReport(*GLog, TEXT("Pad: foundation class or buildable subsystem missing"));
			return;
		}
		int32 Spawned = 0;
		for (int32 X = 0; X < TilesX; ++X)
		{
			for (int32 Y = 0; Y < TilesY; ++Y)
			{
				const FVector At = Centre + FVector((X - (TilesX - 1) * 0.5) * 800.0, (Y - (TilesY - 1) * 0.5) * 800.0, 0.0);
				const FTransform Transform(FRotator::ZeroRotator, At);
				if (AFGBuildable* Tile = Buildables->BeginSpawnBuildable(Foundation, Transform))
				{
					Tile->FinishSpawning(Transform);
					++Spawned;
				}
			}
		}
		OSDevReport(*GLog, FString::Printf(TEXT("Pad: %d foundations around %s"), Spawned, *OSDevVec(Centre)));
	}

	/** One build with the player's real build gun (the same path as a player's click). */
	struct FOSDevGunJob
	{
		TSubclassOf<UFGRecipe> Recipe;
		/** Build mode to select first (the loading-only and unloading-only cargo layouts), or null for the default. */
		TSubclassOf<UFGHologramBuildModeDescriptor> BuildMode;
		FString Label;
		FOSDevAim Aim;
		FOSDevBuilt Done;
		/** Railroad vehicles (locomotive, freight car): not buildables, so they report here instead of Done. */
		TFunction<void(AFGRailroadVehicle*)> DoneVehicle;
		int32 Try = 0;
		/** FOSDevTarget::ExtraScroll applied (once per job). */
		bool bScrollApplied = false;
	};

	void OSDevGunTry(UWorld* World, TSharedRef<FOSDevGunJob> Job);

	/**
	 * Where the player stands for a try: 25 m from the target, from the -Y side first (looking across the chain, away
	 * from chain B, which is 50 m to +Y: showcase #5 aimed from +Y and hit chain B first), then -X, then +Y.
	 */
	FVector OSDevStandPoint(const FOSDevTarget& Target, const int32 Try)
	{
		// 12 m away and 3 m above: close enough that terrain or the placeholder station building (20 m tall) doesn't
		// get in the line of sight (showcase #6). The player flies during the harness, so the height holds.
		// With an approach direction, the first try stands along it (e.g. along the track for a locomotive).
		const FVector Approach = Target.Approach.GetSafeNormal2D();
		if (Target.bFromAbove && !Approach.IsZero())
		{
			return Target.Point + Approach * 300.0 + FVector(0.0, 0.0, 1200.0);
		}
		if (!Approach.IsZero() && Try == 0)
		{
			return Target.Point + Approach * 1200.0 + FVector(0.0, 0.0, 300.0);
		}
		static const FVector2D Offsets[] = { { 0.0, -1200.0 }, { -1200.0, 0.0 }, { 0.0, 1200.0 } };
		const FVector2D& O = Offsets[(Approach.IsZero() ? Try : Try - 1) % UE_ARRAY_COUNT(Offsets)];
		return FVector(Target.Point.X + O.X, Target.Point.Y + O.Y, Target.Point.Z + 300.0);
	}

	void OSDevGunBuild(UWorld* World, const TSubclassOf<UFGRecipe> Recipe, const FString& Label, FOSDevAim Aim, FOSDevBuilt Done,
		const TSubclassOf<UFGHologramBuildModeDescriptor> BuildMode = nullptr, TFunction<void(AFGRailroadVehicle*)> DoneVehicle = nullptr)
	{
		APlayerController* Controller = World->GetFirstPlayerController();
		AFGCharacterPlayer* Player = Controller ? Cast<AFGCharacterPlayer>(Controller->GetPawn()) : nullptr;
		if (!Player || !Player->GetBuildGun() || !Recipe)
		{
			OSDevReport(*GLog, FString::Printf(TEXT("Build %s: no player, build gun or recipe"), *Label));
			Done(nullptr);
			return;
		}
		// Pay for it the way a player would; the build gun takes the cost from the inventory.
		if (UFGInventoryComponent* Inventory = Player->GetInventory())
		{
			for (const FItemAmount& Ingredient : UFGRecipe::GetIngredients(World, Recipe))
			{
				Inventory->AddStack(FInventoryStack(Ingredient.Amount, Ingredient.ItemClass), true);
			}
		}
		if (!Player->IsBuildGunEquipped())
		{
			Player->ToggleBuildGun();
		}
		TSharedRef<FOSDevGunJob> Job = MakeShared<FOSDevGunJob>();
		Job->Recipe = Recipe;
		Job->BuildMode = BuildMode;
		Job->Label = Label;
		Job->Aim = MoveTemp(Aim);
		Job->Done = MoveTemp(Done);
		Job->DoneVehicle = MoveTemp(DoneVehicle);
		FTimerHandle Handle;
		World->GetTimerManager().SetTimer(Handle, FTimerDelegate::CreateWeakLambda(World, [World, Job]()
		{
			APlayerController* C = World->GetFirstPlayerController();
			AFGCharacterPlayer* P = C ? Cast<AFGCharacterPlayer>(C->GetPawn()) : nullptr;
			if (P && P->GetBuildGun())
			{
				P->GetBuildGun()->GotoBuildState(Job->Recipe);
			}
			OSDevGunTry(World, Job);
		}), 1.0f, false);
	}

	void OSDevAimAt(UWorld* World, const FVector& Target)
	{
		APlayerController* C = World->GetFirstPlayerController();
		if (C && C->PlayerCameraManager)
		{
			C->SetControlRotation((Target - C->PlayerCameraManager->GetCameraLocation()).Rotation());
		}
	}

	void OSDevGunTry(UWorld* World, TSharedRef<FOSDevGunJob> Job)
	{
		FOSDevTarget Aim;
		APlayerController* Controller = World->GetFirstPlayerController();
		AFGCharacterPlayer* Player = Controller ? Cast<AFGCharacterPlayer>(Controller->GetPawn()) : nullptr;
		if (!Player || !Job->Aim(Aim))
		{
			OSDevReport(*GLog, FString::Printf(TEXT("Build %s: no player or no aim target"), *Job->Label));
			Job->Done(nullptr);
			return;
		}
		const FVector Target = Aim.Point;
		const FVector Stand = OSDevStandPoint(Aim, Job->Try);
		if (UCharacterMovementComponent* Movement = Player->GetCharacterMovement())
		{
			Movement->SetMovementMode(MOVE_Flying); // dev harness only: hold the stand point in the air
		}
		Player->TeleportTo(Stand, (Target - Stand).Rotation());
		// Each step is its own one-shot timer, so no callback ever clears the timer it is running in.
		FTimerHandle AimHandle;
		World->GetTimerManager().SetTimer(AimHandle, FTimerDelegate::CreateWeakLambda(World, [World, Job, Target, Aim]()
		{
			OSDevAimAt(World, Target);
			if (Aim.ExtraScroll != 0 && !Job->bScrollApplied)
			{
				APlayerController* C = World->GetFirstPlayerController();
				AFGCharacterPlayer* P = C ? Cast<AFGCharacterPlayer>(C->GetPawn()) : nullptr;
				UFGBuildGunStateBuild* State = P && P->GetBuildGun() ? Cast<UFGBuildGunStateBuild>(P->GetBuildGun()->GetCurrentState()) : nullptr;
				if (AFGHologram* Hologram = State ? State->GetHologram() : nullptr)
				{
					const int32 Before = Hologram->GetScrollRotateValue();
					Hologram->SetScrollRotateValue(Before + Aim.ExtraScroll);
					Job->bScrollApplied = true;
					OSDevReport(*GLog, FString::Printf(TEXT("Build %s try %d: scroll %d -> %d"), *Job->Label, Job->Try, Before, Hologram->GetScrollRotateValue()));
				}
			}
			FTimerHandle FireHandle;
			World->GetTimerManager().SetTimer(FireHandle, FTimerDelegate::CreateWeakLambda(World, [World, Job, Target, Aim]()
			{
				OSDevAimAt(World, Target); // again, in case the camera moved while the player settled
				APlayerController* C = World->GetFirstPlayerController();
				AFGCharacterPlayer* P = C ? Cast<AFGCharacterPlayer>(C->GetPawn()) : nullptr;
				AFGBuildGun* Gun = P ? P->GetBuildGun() : nullptr;
				if (!Gun)
				{
					Job->Done(nullptr);
					return;
				}
				UFGBuildGunStateBuild* BuildState = Cast<UFGBuildGunStateBuild>(Gun->GetCurrentState());
				AFGHologram* Hologram = BuildState ? BuildState->GetHologram() : nullptr;
				// The build mode key, as a player would press it: select the mode and check the hologram took it.
				if (Job->BuildMode && Hologram)
				{
					Gun->SetCurrentBuildGunMode(Job->BuildMode);
					OSDevReport(*GLog, FString::Printf(TEXT("Build %s try %d: build mode %s %s"), *Job->Label, Job->Try, *GetNameSafe(Job->BuildMode.Get()),
						Hologram->IsCurrentBuildMode(Job->BuildMode) ? TEXT("selected") : TEXT("NOT SELECTED")));
				}
				const FHitResult& Hit = Gun->GetHitResult();
				OSDevReport(*GLog, FString::Printf(TEXT("Build %s try %d: aiming at %s, hit %s (%s at %s), hologram %s at %s, disqualifiers [%s]"),
					*Job->Label, Job->Try, *OSDevVec(Target), *GetNameSafe(Hit.GetActor()), *GetNameSafe(Hit.GetComponent()),
					Hit.bBlockingHit ? *OSDevVec(Hit.ImpactPoint) : TEXT("-"), *GetNameSafe(Hologram),
					Hologram ? *OSDevVec(Hologram->GetActorLocation()) : TEXT("-"), *OSDevDisqualifiers(Hologram)));
				// Don't fire at the wrong thing: a build there would say nothing about the piece under test.
				if (Aim.Expected.IsValid() && Hit.GetActor() != Aim.Expected.Get())
				{
					OSDevReport(*GLog, FString::Printf(TEXT("Build %s try %d: AIM MISS, hit %s, expected %s; not fired"),
						*Job->Label, Job->Try, *GetNameSafe(Hit.GetActor()), *GetNameSafe(Aim.Expected.Get())));
					if (++Job->Try < 3)
					{
						OSDevGunTry(World, Job);
						return;
					}
					OSDevReport(*GLog, FString::Printf(TEXT("Build %s: NOTHING BUILT, the aim never hit %s"), *Job->Label, *GetNameSafe(Aim.Expected.Get())));
					Job->Done(nullptr);
					return;
				}
				TSet<AActor*> Before;
				for (TActorIterator<AFGBuildable> It(World); It; ++It)
				{
					if (OpenStations::IsOurs(*It))
					{
						Before.Add(*It);
					}
				}
				for (TActorIterator<AFGRailroadVehicle> It(World); It; ++It)
				{
					Before.Add(*It);
				}
				Gun->OnPrimaryFirePressed();
				FTimerHandle ReleaseHandle;
				World->GetTimerManager().SetTimer(ReleaseHandle, FTimerDelegate::CreateWeakLambda(World, [World]()
				{
					APlayerController* C2 = World->GetFirstPlayerController();
					AFGCharacterPlayer* P2 = C2 ? Cast<AFGCharacterPlayer>(C2->GetPawn()) : nullptr;
					if (P2 && P2->GetBuildGun())
					{
						P2->GetBuildGun()->OnPrimaryFireReleased();
					}
				}), 0.2f, false);
				FTimerHandle CheckHandle;
				World->GetTimerManager().SetTimer(CheckHandle, FTimerDelegate::CreateWeakLambda(World, [World, Job, Before]()
				{
					if (Job->DoneVehicle)
					{
						for (TActorIterator<AFGRailroadVehicle> It(World); It; ++It)
						{
							if (!Before.Contains(*It))
							{
								OSDevReport(*GLog, FString::Printf(TEXT("Build %s: built %s at %s yaw %.0f (try %d)"), *Job->Label, *It->GetName(),
									*OSDevVec(It->GetActorLocation()), It->GetActorRotation().Yaw, Job->Try));
								Job->DoneVehicle(*It);
								return;
							}
						}
					}
					// What the shot built: the new actor of the label's class if there is one, else any new one. Not simply the
					// first new one: a base built behind a gantry gets its partner gantry 1 s later, before this check (dev38
					// took that gantry for the base).
					const FString Wanted = FString::Printf(TEXT("Build_OS_%s_C"), *Job->Label);
					AFGBuildable* Made = nullptr;
					for (TActorIterator<AFGBuildable> It(World); It; ++It)
					{
						if (OpenStations::IsOurs(*It) && !Before.Contains(*It) && (!Made || It->GetClass()->GetName() == Wanted))
						{
							Made = *It;
						}
					}
					if (Made)
					{
						OSDevReport(*GLog, FString::Printf(TEXT("Build %s: built %s at %s (try %d)"), *Job->Label, *Made->GetName(), *OSDevVec(Made->GetActorLocation()), Job->Try));
						// A base built through a build mode must be that layout's class (OSLayoutModes.cpp swaps it in), and
						// keep the menu entry's recipe (refunds, sampling).
						if (Job->BuildMode)
						{
							OSDevReport(*GLog, FString::Printf(TEXT("Build %s: LAYOUT %s, class %s, built with %s"), *Job->Label,
								Made->GetClass()->GetName() == Wanted ? TEXT("PASS") : TEXT("WRONG CLASS"), *Made->GetClass()->GetName(),
								*GetNameSafe(Made->GetBuiltWithRecipe().Get())));
						}
						else if (Made->GetClass()->GetName() != Wanted)
						{
							// Every label is the piece's name, so anything else is wrong (dev29: menu-picked "FreightUp" came out
							// as FreightOutUp, the gun still in the previous build's unloading-only mode).
							OSDevReport(*GLog, FString::Printf(TEXT("Build %s: WRONG CLASS %s, expected %s"), *Job->Label, *Made->GetClass()->GetName(), *Wanted));
						}
						Job->Done(Made);
						return;
					}
					if (++Job->Try < 3)
					{
						OSDevGunTry(World, Job);
						return;
					}
					OSDevReport(*GLog, FString::Printf(TEXT("Build %s: NOTHING BUILT after 3 tries"), *Job->Label));
					if (Job->DoneVehicle)
					{
						Job->DoneVehicle(nullptr);
						return;
					}
					Job->Done(nullptr);
				}), 1.5f, false);
			}), 2.0f, false);
		}), 0.6f, false);
	}

	/** Aim at a fixed world point (a spot on the pad). */
	FOSDevAim OSDevPointAimAt(const FVector& Point)
	{
		return [Point](FOSDevTarget& Out) { Out.Point = Point; return true; };
	}

	/** The free platform connection of a built platform that points along +X of the piece (toward the next piece). */
	UFGTrainPlatformConnection* OSDevFreeEnd(AFGBuildable* Buildable)
	{
		UFGTrainPlatformConnection* Best = nullptr;
		if (!Buildable)
		{
			return nullptr;
		}
		for (UActorComponent* Component : Buildable->GetComponents())
		{
			UFGTrainPlatformConnection* Connection = Cast<UFGTrainPlatformConnection>(Component);
			if (Connection && !Connection->GetConnectedTo())
			{
				const float Along = FVector::DotProduct(Connection->GetComponentLocation() - Buildable->GetActorLocation(), Buildable->GetActorForwardVector());
				if (!Best || Along > FVector::DotProduct(Best->GetComponentLocation() - Buildable->GetActorLocation(), Buildable->GetActorForwardVector()))
				{
					Best = Connection;
				}
			}
		}
		return Best;
	}

	/** Aim just past the free end of a built platform, on its deck side, where a player would aim to extend it. */
	FOSDevAim OSDevAfterAim(TFunction<AFGBuildable*()> Previous)
	{
		return [Previous](FOSDevTarget& Out)
		{
			AFGBuildable* Target = Previous();
			UFGTrainPlatformConnection* End = OSDevFreeEnd(Target);
			if (!End)
			{
				return false;
			}
			const FVector Outward = (End->GetComponentLocation() - Target->GetActorLocation()).GetSafeNormal2D();
			Out.Point = End->GetComponentLocation() + Outward * 800.0; // the middle of where the next piece goes
			return true;
		};
	}

	/**
	 * Aim at one of a built buildable's attachment points of SlotType. Index picks among several; Index -1 picks the one
	 * with the lowest world X and -2 the highest (a chain's outer ends, along +X).
	 */
	FOSDevAim OSDevSlotAim(TFunction<AFGBuildable*()> TargetGetter, const TSubclassOf<UFGAttachmentPointType> SlotType, const int32 Index)
	{
		return [TargetGetter, SlotType, Index](FOSDevTarget& Out)
		{
			AFGBuildable* Target = TargetGetter();
			if (!Target)
			{
				return false;
			}
			TArray<const FFGAttachmentPoint*> Points;
			Target->GetAttachmentPoints(Points);
			int32 Seen = 0;
			bool bFound = false;
			FVector Slot = FVector::ZeroVector;
			const AOSStationPiece* Piece = Cast<AOSStationPiece>(Target);
			for (const FFGAttachmentPoint* Point : Points)
			{
				// A gantry has the slots of both kit sets; only its base kind's set is offered to holograms.
				if (!Point || Point->Type != SlotType || (Piece && !Piece->IsPointActive(*Point)))
				{
					continue;
				}
				const FVector At = (Point->RelativeTransform * Target->GetActorTransform()).GetLocation();
				if (Index >= 0 ? Seen++ == Index : (!bFound || (Index == -1 ? At.X < Slot.X : At.X > Slot.X)))
				{
					Slot = At;
					bFound = true;
					if (Index >= 0)
					{
						break;
					}
				}
			}
			if (bFound)
			{
				// A slot can sit inside another piece (a walkway slot is on the base's deck) or in the air (an end slot
				// is above the rail), so aim at the target's own mesh where it's nearest the slot: the hit must be on
				// the target for the hologram to snap to its points (showcase #9).
				Out.Point = Slot;
				Out.Expected = Target;
				Out.Approach = Slot - Target->GetActorLocation();
				// Nearest to a point 5 m above the slot: a walkway slot is at the gantry's foot, which is 1 m below the
				// Station deck's surface, so the nearest point to the slot itself is hidden by the deck (showcase #10).
				FVector Probe = Slot + FVector(0.0, 0.0, 500.0);
				// A walkway slot is at the gantry's foot, but the walkway goes on top: aim at the top. Since dev24 a gantry
				// on a station base rises 18.4 m, and 5 m above its foot is empty space inside the frame (the aim then hit
				// the track and the decks around it).
				if (SlotType == UOSAttach_GantryTopSlot::StaticClass())
				{
					Probe.Z = Target->GetComponentsBoundingBox(false).Max.Z - 50.0;
				}
				float Best = -1.0f;
				TInlineComponentArray<UStaticMeshComponent*> Meshes(Target);
				for (UStaticMeshComponent* Mesh : Meshes)
				{
					// Not the station's name sign or outlet: nearer to the probe than the deck, and off the deck (dev59 AIM MISS).
					const FString MeshName = Mesh ? Mesh->GetName() : FString();
					if (MeshName.StartsWith(TEXT("NameSign")) || MeshName.StartsWith(TEXT("PowerOutlet")))
					{
						continue;
					}
					FVector Closest = FVector::ZeroVector;
					const float Distance = Mesh && Mesh->IsCollisionEnabled() ? Mesh->GetClosestPointOnCollision(Probe, Closest) : -1.0f;
					if (Distance >= 0.0f && (Best < 0.0f || Distance < Best))
					{
						Best = Distance;
						Out.Point = Closest;
					}
				}
				return true;
			}
			OSDevReport(*GLog, FString::Printf(TEXT("%s has no %s point #%d (%d points)"), *Target->GetName(), *SlotType->GetName(), Index, Points.Num()));
			return false;
		};
	}

	/** A list of build steps run one after another (each step calls Next when its build finished). */
	/** One screenshot: the camera sits at Target + EyeOffset, looking at Target. */
	struct FOSDevShot
	{
		FVector Target;
		FVector EyeOffset = FVector(-3500.0, -3500.0, 2800.0);
	};

	struct FOSDevPlan
	{
		TArray<TFunction<void(TFunction<void()>)>> Steps;
		int32 NextStep = 0;
		TArray<AFGBuildable*> Chain;
		TArray<AFGBuildable*> Gantries;
		TArray<FOSDevShot> Focus;
		TFunction<void(const TArray<FOSDevShot>&)> OnFinished;
	};

	void OSDevRunPlan(UWorld* World, TSharedRef<FOSDevPlan> Plan)
	{
		if (Plan->NextStep >= Plan->Steps.Num())
		{
			if (Plan->OnFinished)
			{
				Plan->OnFinished(Plan->Focus);
			}
			return;
		}
		TFunction<void(TFunction<void()>)> Step = Plan->Steps[Plan->NextStep++];
		Step([World, Plan]() { OSDevRunPlan(World, Plan); });
	}

	/** Paints a built piece through the game's own customization (the swatch SwatchDesc_<Slot>), for the paint check. */
	void OSDevPaint(AFGBuildable* Buildable, const TCHAR* Swatch)
	{
		const FString Path = FString::Printf(TEXT("/Game/FactoryGame/Buildable/-Shared/Customization/Swatches/%s.%s_C"), Swatch, Swatch);
		UClass* SwatchClass = LoadClass<UObject>(nullptr, *Path);
		if (!Buildable || !SwatchClass)
		{
			UE_LOG(LogOpenStations, Warning, TEXT("[Dev] Paint %s: %s"), Swatch, Buildable ? TEXT("swatch class missing") : TEXT("no buildable"));
			return;
		}
		FFactoryCustomizationData Data = Buildable->GetCustomizationData_Native();
		Data.SwatchDesc = SwatchClass;
		Buildable->SetCustomizationData_Native(Data);
		UE_LOG(LogOpenStations, Log, TEXT("[Dev] Painted %s with %s"), *Buildable->GetName(), Swatch);
	}

	/**
	 * Every up-facing port on our cargo bases: would a lift or pipe coming down onto it hit anything? A box the size of a
	 * lift's end (SM_ConveyorLift_Bottom_01: extent 107 x 112 cm, reaching 65 cm below its connection) or of a pipe
	 * (SM_Pipe: 150 cm across), 8.5 m up, is overlap-tested against everything with collision (gantries, decks, posts,
	 * roofs). 8.5 m: the ports sit under a cargo gantry's top rail (base Z 1810, ports at 940),
	 * so that is all the room a lift has on a base with a gantry. The footprint must also stay on the deck (base Y
	 * 290..1314). Logs "UPPORT <base>.<port>: clear" or what it hits, then "UPPORT CHECK: <n> ports, <m> clear". Collision
	 * only, not clearance boxes. Afterwards a thin marker post goes along every cargo port's facing, for the screenshots
	 * (ports have no mesh of their own). Dev builds only.
	 */
	void OSDevCheckUpPorts(UWorld* World, FOutputDevice& Ar)
	{
		struct FPort
		{
			AFGBuildable* Base;
			USceneComponent* Port;
		};
		TArray<FPort> CargoPorts;
		for (TActorIterator<AFGBuildableTrainPlatformCargo> It(World); It; ++It)
		{
			if (!OpenStations::IsOurs(*It))
			{
				continue;
			}
			TInlineComponentArray<USceneComponent*> Scenes(*It);
			for (USceneComponent* Scene : Scenes)
			{
				if (Cast<UFGFactoryConnectionComponent>(Scene) || Cast<UFGPipeConnectionComponentBase>(Scene))
				{
					CargoPorts.Add({ *It, Scene });
				}
			}
		}
		int32 Ports = 0, Clear = 0;
		for (const FPort& Entry : CargoPorts)
		{
			if (Entry.Port->GetForwardVector().Z < 0.9)
			{
				continue;
			}
			++Ports;
			const bool bBelt = Cast<UFGFactoryConnectionComponent>(Entry.Port) != nullptr;
			// Lift: 65 cm below the port to 850 above; pipe: the port to 850 above.
			const FVector Half = bBelt ? FVector(108.0, 112.0, 457.5) : FVector(75.0, 75.0, 425.0);
			const FVector Centre = Entry.Port->GetComponentLocation() + FVector(0.0, 0.0, bBelt ? 392.5 : 425.0);
			const FVector Local = Entry.Base->GetActorTransform().InverseTransformPosition(Entry.Port->GetComponentLocation());
			// The one-sided deck runs from the track's edge (base Y 290) out to Y 1314.
			const bool bOnDeck = Local.Y - Half.Y >= 290.0 - 0.5 && Local.Y + Half.Y <= 1314.0 + 0.5;
			TArray<FOverlapResult> Hits;
			World->OverlapMultiByObjectType(Hits, Centre, Entry.Base->GetActorQuat(), FCollisionObjectQueryParams(FCollisionObjectQueryParams::AllObjects),
				FCollisionShape::MakeBox(Half), FCollisionQueryParams(TEXT("OSDevUpPort"), false));
			TSet<FString> Names;
			for (const FOverlapResult& Hit : Hits)
			{
				const UPrimitiveComponent* Component = Hit.GetComponent();
				// Not pawns, and not build gun holograms (dev27: a gantry hologram's clearance detector was still out there).
				if (Component && !Cast<APawn>(Component->GetOwner()) && !Cast<AFGHologram>(Component->GetOwner()))
				{
					Names.Add(FString::Printf(TEXT("%s.%s"), *GetNameSafe(Component->GetOwner()), *Component->GetName()));
				}
			}
			if (!bOnDeck)
			{
				Names.Add(FString::Printf(TEXT("the deck edge (spans base Y %.0f..%.0f, deck 290..1314)"), Local.Y - Half.Y, Local.Y + Half.Y));
			}
			Clear += Names.Num() == 0 ? 1 : 0;
			OSDevReport(Ar, FString::Printf(TEXT("UPPORT %s.%s (%s): %s"), *Entry.Base->GetName(), *Entry.Port->GetName(), bBelt ? TEXT("lift") : TEXT("pipe"),
				Names.Num() == 0 ? TEXT("clear") : *FString::Printf(TEXT("hits %s"), *FString::Join(Names.Array(), TEXT(", ")))));
		}
		OSDevReport(Ar, FString::Printf(TEXT("UPPORT CHECK: %d ports, %d clear"), Ports, Clear));

		UStaticMesh* Post = LoadObject<UStaticMesh>(nullptr, TEXT("/Game/FactoryGame/Buildable/Building/Pillars/Mesh/SM_Beam_01.SM_Beam_01"));
		if (!Post)
		{
			OSDevReport(Ar, TEXT("Port markers: SM_Beam_01 missing"));
			return;
		}
		for (const FPort& Entry : CargoPorts)
		{
			// SM_Beam_01's pivot is at its bottom centre, its height along +Z: turn +Z onto the port's facing.
			const FTransform Transform(FRotationMatrix::MakeFromZ(Entry.Port->GetForwardVector()).ToQuat(), Entry.Port->GetComponentLocation(), FVector(0.3, 0.3, 4.0));
			if (AStaticMeshActor* Marker = World->SpawnActor<AStaticMeshActor>(AStaticMeshActor::StaticClass(), Transform))
			{
				Marker->GetStaticMeshComponent()->SetMobility(EComponentMobility::Movable);
				Marker->GetStaticMeshComponent()->SetStaticMesh(Post);
				Marker->GetStaticMeshComponent()->SetCollisionEnabled(ECollisionEnabled::NoCollision);
				Marker->SetActorTransform(Transform);
			}
		}
		OSDevReport(Ar, FString::Printf(TEXT("Port markers: %d"), CargoPorts.Num()));
	}

	/**
	 * Chains C and D hold the other cargo layouts (C: every base with ports facing up, two with gantries, then the up-port
	 * check). Every base side by side, then a docked chain Station+Freight+FluidBelow+Empty with a gantry on each base, a
	 * walkway on the first gantry, back-to-back pairs (gantries added by the mod, beam ends): all with the real build gun, on a foundation
	 * pad 20 m above the player's position. Pieces are built looking along +X, so their track runs along X.
	 */
	/** The local player's count of an item (inventory only; the test world has no Dimensional Depot). */
	int32 OSDevPlayerItems(UWorld* World, const TSubclassOf<UFGItemDescriptor> Item)
	{
		const AFGCharacterPlayer* Player = OSDevFirstPlayer(World);
		const UFGInventoryComponent* Inventory = Player ? Player->GetInventory() : nullptr;
		return Inventory && Item ? Inventory->GetNumItems(Item) : -1;
	}

	/** Adds (bGive) or removes every one of (otherwise) a piece's cost items from the local player's inventory. */
	void OSDevSetPieceCost(UWorld* World, const TCHAR* Piece, const bool bGive)
	{
		AFGCharacterPlayer* Player = OSDevFirstPlayer(World);
		UFGInventoryComponent* Inventory = Player ? Player->GetInventory() : nullptr;
		const TSubclassOf<UFGRecipe> Recipe = OSDevFindPieceRecipe(Piece);
		if (!Inventory || !Recipe)
		{
			return;
		}
		for (const FItemAmount& Ingredient : UFGRecipe::GetIngredients(World, Recipe))
		{
			if (bGive)
			{
				Inventory->AddStack(FInventoryStack(Ingredient.Amount, Ingredient.ItemClass), true);
			}
			else
			{
				Inventory->Remove(Ingredient.ItemClass, Inventory->GetNumItems(Ingredient.ItemClass));
			}
		}
	}

	/** PAIR check: the free partner gantry the mod should have added to Base: the wanted class, marked free, no refund,
	 * and the player's steel beams untouched (the builds themselves use up what the test gives for them). */
	void OSDevCheckPair(UWorld* World, const TCHAR* Label, AFGBuildable* Base, const TCHAR* WantedClass, const int32 BeamsBefore)
	{
		TArray<AOSStationPiece*> Gantries;
		if (const UOSPieceRegistry* Registry = UOSPieceRegistry::Get(World); Registry && Base)
		{
			Registry->GetGantriesOn(Base, Gantries);
		}
		const TSubclassOf<UFGItemDescriptor> Beam = LoadClass<UFGItemDescriptor>(nullptr, TEXT("/Game/FactoryGame/Resource/Parts/SteelPlate/Desc_SteelPlate.Desc_SteelPlate_C"));
		const int32 BeamsNow = OSDevPlayerItems(World, Beam);
		const AOSStationPiece* Gantry = Gantries.Num() > 0 ? Gantries[0] : nullptr;
		const FString Got = Gantry ? Gantry->GetClass()->GetName() : TEXT("none");
		TArray<FInventoryStack> Refund;
		if (Gantry)
		{
			IFGDismantleInterface::Execute_GetDismantleRefund(Gantry, Refund, false);
		}
		const bool bPass = Base && Gantries.Num() == 1 && Got == WantedClass && Gantry->IsFreePartner() && Refund.Num() == 0 && BeamsNow == BeamsBefore;
		OSDevReport(*GLog, FString::Printf(TEXT("PAIR %s %s: on %s got %s (wanted %s), free %d, refund stacks %d, steel beams %d -> %d"), Label,
			bPass ? TEXT("PASS") : TEXT("FAIL"), *GetNameSafe(Base), *Got, WantedClass, Gantry ? (int32)Gantry->IsFreePartner() : -1, Refund.Num(),
			BeamsBefore, BeamsNow));
	}

	/**
	 * LADDER: the player climbs Piece's tallest active ladder the way a player does: stands at its foot facing it and pushes
	 * forward for Seconds, looking up. Passes when vanilla's ladder took the player (CMM_Ladder) and they rose MinRise.
	 */
	void OSDevClimbTest(UWorld* World, AFGBuildable* Piece, const double MinRise, const float Seconds, TFunction<void()> Done)
	{
		APlayerController* Controller = World->GetFirstPlayerController();
		AFGCharacterPlayer* Player = Controller ? Cast<AFGCharacterPlayer>(Controller->GetPawn()) : nullptr;
		UFGCharacterMovementComponent* Movement = Player ? Cast<UFGCharacterMovementComponent>(Player->GetCharacterMovement()) : nullptr;
		UFGLadderComponent* Ladder = nullptr;
		int32 Ladders = 0;
		if (Piece)
		{
			TInlineComponentArray<UFGLadderComponent*> Found(Piece);
			for (UFGLadderComponent* Candidate : Found)
			{
				++Ladders;
				if (Candidate->GetCollisionEnabled() != ECollisionEnabled::NoCollision
					&& (!Ladder || Candidate->GetScaledBoxExtent().Z > Ladder->GetScaledBoxExtent().Z))
				{
					Ladder = Candidate;
				}
			}
		}
		if (!Movement || !Ladder)
		{
			OSDevReport(*GLog, FString::Printf(TEXT("LADDER %s FAIL: %s (ladders %d, none active)"), *GetNameSafe(Piece),
				Movement ? TEXT("no active ladder") : TEXT("no player"), Ladders));
			Done();
			return;
		}
		// The wall the player faces while climbing (set by the ladder at BeginPlay); the box's X axis if it isn't set.
		FVector Wall = Ladder->mWallDirection.GetSafeNormal2D();
		if (Wall.IsNearlyZero())
		{
			Wall = Ladder->GetForwardVector().GetSafeNormal2D();
		}
		const FVector Extent = Ladder->GetScaledBoxExtent();
		const FVector Foot = Ladder->GetComponentLocation() - FVector(0.0, 0.0, Extent.Z);
		const FVector Stand = Foot - Wall * (Extent.X + 70.0) + FVector(0.0, 0.0, Player->GetSimpleCollisionHalfHeight() + 10.0);
		// Pitch 0 on the way in: vanilla grabs only while the look is within mClimbableLookAngle (20) of the ladder (dev68:
		// pitch 30, walked into the box, never grabbed); 15 up once on it, to climb up.
		FRotator Look = Wall.Rotation();
		Look.Pitch = 0.0;
		Player->TeleportTo(Stand, Look);
		Controller->SetControlRotation(Look);
		// The build steps hold the player flying; a ladder only takes a walking or falling player.
		Movement->SetMovementMode(MOVE_Falling);
		struct FClimb { double StartZ = 0.0; double MaxZ = -1e9; bool bOnLadder = false; bool bOurs = false; int32 Ticks = 0; };
		TSharedRef<FClimb> Climb = MakeShared<FClimb>();
		TSharedRef<FTimerHandle> Handle = MakeShared<FTimerHandle>();
		// 1 s for the teleport to settle, then Seconds of input at 50 Hz.
		FTimerHandle Settle;
		World->GetTimerManager().SetTimer(Settle, FTimerDelegate::CreateWeakLambda(World, [World, Piece, MinRise, Seconds, Done, Controller, Player, Movement, Ladder, Wall, Look, Stand, Climb, Handle]()
		{
			Climb->StartZ = Player->GetActorLocation().Z;
			World->GetTimerManager().SetTimer(*Handle, FTimerDelegate::CreateWeakLambda(World, [World, Piece, MinRise, Seconds, Done, Controller, Player, Movement, Ladder, Wall, Look, Stand, Climb, Handle]()
			{
				// Clearing this timer destroys this lambda and everything it captured: copy what's needed first.
				if (!IsValid(Player) || !IsValid(Controller) || !IsValid(Movement) || !IsValid(Ladder))
				{
					const TFunction<void()> Finish = Done;
					World->GetTimerManager().ClearTimer(*Handle);
					OSDevReport(*GLog, TEXT("LADDER FAIL: the player or the ladder went away mid-climb"));
					Finish();
					return;
				}
				FRotator Now = Look;
				Now.Pitch = Movement->IsClimbingOnLadder() ? 15.0 : 0.0;
				Controller->SetControlRotation(Now);
				Player->AddMovementInput(Wall, 1.0f);
				Climb->bOnLadder |= Movement->IsClimbingOnLadder();
				Climb->bOurs |= Movement->GetOnLadder() == Ladder;
				Climb->MaxZ = FMath::Max(Climb->MaxZ, Player->GetActorLocation().Z);
				if (++Climb->Ticks < FMath::RoundToInt(Seconds * 50.f))
				{
					return;
				}
				const double Rise = Climb->MaxZ - Climb->StartZ;
				const bool bPass = Climb->bOnLadder && Climb->bOurs && Rise >= MinRise;
				const FString Line = FString::Printf(TEXT("LADDER %s %s: %s, climbing %d (our ladder %d), rose %.0f cm (wanted %.0f), stood at %s, now %s; box at %s, extent %s, wall %s, collision %d; kit %s"),
					*GetNameSafe(Piece), bPass ? TEXT("PASS") : TEXT("FAIL"), *Ladder->GetName(), Climb->bOnLadder ? 1 : 0, Climb->bOurs ? 1 : 0,
					Rise, MinRise, *Stand.ToCompactString(), *Player->GetActorLocation().ToCompactString(),
					*Ladder->GetComponentLocation().ToCompactString(), *Ladder->GetScaledBoxExtent().ToCompactString(), *Wall.ToCompactString(),
					static_cast<int32>(Ladder->GetCollisionEnabled()),
					Cast<AOSStationPiece>(Piece) ? *Cast<AOSStationPiece>(Piece)->GetAppliedKitTag().ToString() : TEXT("-"));
				const TFunction<void()> Finish = Done;
				World->GetTimerManager().ClearTimer(*Handle);
				OSDevReport(*GLog, Line);
				Finish();
			}), 0.02f, true);
		}), 1.0f, false);
	}

	void OSDevPlaceAll(UWorld* World, TFunction<void(const TArray<FOSDevShot>&)> OnFinished, const bool bFixedSpot = false)
	{
		AFGCharacterPlayer* Player = OSDevFirstPlayer(World);
		if (!Player)
		{
			OSDevReport(*GLog, TEXT("PlaceAll: no player"));
			OnFinished(TArray<FOSDevShot>());
			return;
		}
		TSharedRef<FOSDevPlan> Plan = MakeShared<FOSDevPlan>();
		Plan->OnFinished = OnFinished;
		// The pad: 22 x 21 tiles of 8 m, X from about -48 m to +128 m and Y from -44 m to +124 m around the origin (chains C
		// and D reach X +104 m and Y +119 m), 100 m above the player so terrain doesn't poke through (showcases #4 and #6:
		// a cliff pillar above 40 m). The showcase uses a fixed spot instead, so runs compare: a fresh session spawns the
		// player at a random start, and dev39's desert spawn put chain D's first station 1 m above the pad and its last
		// base on FGCDInvalidFloor. The fixed spot is dev38's (100 m over its spawn), where every base built. The player
		// stands on the pad from the start, so the area streams in around it.
		const FVector Origin = bFixedSpot ? FVector(-81600.0, 217477.0, 11492.0) : Player->GetActorLocation() + FVector(0.0, 0.0, 10000.0);
		OSDevSpawnPad(World, Origin + FVector(4000.0, 4000.0, 0.0), 22, 21);
		if (bFixedSpot)
		{
			Player->TeleportTo(Origin + FVector(4000.0, 4000.0, 300.0), FRotator::ZeroRotator);
		}
		auto Build = [World, Plan](const FString& Piece, FOSDevAim Aim, TFunction<void(AFGBuildable*)> Store)
		{
			Plan->Steps.Add([World, Piece, Aim, Store](TFunction<void()> Next)
			{
				TSubclassOf<UFGRecipe> Recipe = OSDevFindPieceRecipe(Piece);
				TSubclassOf<UFGHologramBuildModeDescriptor> Mode;
				if (!Recipe)
				{
					OSDevFindLayoutBuild(Piece, Recipe, Mode);
				}
				OSDevGunBuild(World, Recipe, Piece, Aim, [Store, Next](AFGBuildable* Built)
				{
					Store(Built);
					Next();
				}, Mode);
			});
		};
		auto Ignore = [](AFGBuildable*) {};

		// Cargo and empty platforms must join a station's chain (vanilla rule), so every base is built in a chain
		// along +X, each piece aimed past the previous one's free end.
		// Chain A: Station, Freight, FluidBelow, Empty (gets the pieces below). Chain B, 50 m to +Y: Station, FreightBelow, Fluid.
		const FVector ChainAt = Origin + FVector(0.0, 0.0, 60.0);
		const FVector ChainBAt = Origin + FVector(0.0, 5000.0, 60.0);
		Plan->Focus.Add({ ChainAt + FVector(2400.0, 0.0, 0.0) });
		Plan->Focus.Add({ ChainBAt + FVector(1600.0, 0.0, 0.0) });
		auto LastInChain = [Plan]() { return Plan->Chain.Num() > 0 ? Plan->Chain.Last() : nullptr; };
		auto AddToChain = [Plan](AFGBuildable* Built) { Plan->Chain.Add(Built); };
		Build(TEXT("Station"), OSDevPointAimAt(ChainAt), AddToChain);
		for (const TCHAR* Next : { TEXT("Freight"), TEXT("FluidBelow"), TEXT("Empty") })
		{
			Build(Next, OSDevAfterAim(LastInChain), AddToChain);
		}
		TSharedRef<TArray<AFGBuildable*>> ChainB = MakeShared<TArray<AFGBuildable*>>();
		auto LastInChainB = [ChainB]() { return ChainB->Num() > 0 ? ChainB->Last() : nullptr; };
		auto AddToChainB = [ChainB](AFGBuildable* Built) { ChainB->Add(Built); };
		Build(TEXT("Station"), OSDevPointAimAt(ChainBAt), AddToChainB);
		for (const TCHAR* Next : { TEXT("FreightBelow"), TEXT("Fluid"), TEXT("FluidOut"), TEXT("FluidOutBelow") })
		{
			Build(Next, OSDevAfterAim(LastInChainB), AddToChainB);
		}
		// Chains C and D, 28 m apart: a base spans Y -2.9..+13.1 m, and the build gun stands 12 m to -Y of its target first,
		// which must be past the previous chain's deck (dev27, 17 m apart: it stood inside chain B's cargo block, hit it,
		// and chain D's station chained onto C's and ran off the pad). C has every base with ports facing up (they take no
		// gantry, so the ports are checked bare). The loading-only and unloading-only
		// bases are built with the menu recipe and the build mode, as a player builds them.
		const FVector ChainCAt = Origin + FVector(0.0, 7800.0, 60.0);
		const FVector ChainDAt = Origin + FVector(0.0, 10600.0, 60.0);
		auto BuildChain = [&Build](const FVector& At, std::initializer_list<const TCHAR*> Bases)
		{
			TSharedRef<TArray<AFGBuildable*>> Chain = MakeShared<TArray<AFGBuildable*>>();
			Build(TEXT("Station"), OSDevPointAimAt(At), [Chain](AFGBuildable* Built) { Chain->Add(Built); });
			for (const TCHAR* Next : Bases)
			{
				Build(Next, OSDevAfterAim([Chain]() { return Chain->Num() > 0 ? Chain->Last() : nullptr; }),
					[Chain](AFGBuildable* Built) { Chain->Add(Built); });
			}
			return Chain;
		};
		TSharedRef<TArray<AFGBuildable*>> ChainC = BuildChain(ChainCAt,
			{ TEXT("FreightUp"), TEXT("FreightInUp"), TEXT("FreightOutUp"), TEXT("FluidUp"), TEXT("FluidInUp"), TEXT("FluidOutUp") });
		TSharedRef<TArray<AFGBuildable*>> ChainD = BuildChain(ChainDAt,
			{ TEXT("FreightIn"), TEXT("FreightInBelow"), TEXT("FreightOut"), TEXT("FreightOutBelow"), TEXT("FluidIn"), TEXT("FluidInBelow") });
		// Crane gantries on chain D's FreightOut (freight unloading) and FluidIn (fluid loading): the train test checks their
		// cranes; the other bases keep the side loader.
		for (const TPair<int32, const TCHAR*>& Crane : { TPair<int32, const TCHAR*>(3, TEXT("Gantry_Freight")), TPair<int32, const TCHAR*>(5, TEXT("Gantry_Fluid")) })
		{
			const int32 Index = Crane.Key;
			Build(Crane.Value, OSDevSlotAim([ChainD, Index]() { return ChainD->IsValidIndex(Index) ? (*ChainD)[Index] : nullptr; },
				UOSAttach_BaseGantrySlot::StaticClass(), 0), Ignore);
		}
		// The train test (after the day shots) runs a train on chain D: loading-only and unloading-only, freight and fluid.
		Plan->Steps.Add([ChainD](TFunction<void()> Next)
		{
			GOSDevTrainChain.Reset();
			for (AFGBuildable* Base : *ChainD)
			{
				GOSDevTrainChain.Add(Base);
			}
			Next();
		});
		// Bases with ports above take no gantry (no slot; verify_assets checks the classes): the up ports are checked bare.
		Plan->Steps.Add([World](TFunction<void()> Next)
		{
			OSDevCheckUpPorts(World, *GLog);
			Next();
		});
		// Build gun sampling (middle click) of a loading-only base, through the real input path: aim at its deck, press and
		// release the sample input. The menu recipe and the loading-only mode should be selected (OSLayoutModes.cpp).
		// dev29 called AFGBuildGun::OnActorSampled instead: our hook ran, but the recipe stayed the gantry's.
		Plan->Steps.Add([World, ChainC](TFunction<void()> Next)
		{
			APlayerController* C = World->GetFirstPlayerController();
			AFGCharacterPlayer* P = C ? Cast<AFGCharacterPlayer>(C->GetPawn()) : nullptr;
			AFGBuildGun* Gun = P ? P->GetBuildGun() : nullptr;
			AFGBuildable* Sampled = ChainC->IsValidIndex(2) ? (*ChainC)[2] : nullptr;  // FreightInUp
			if (!Gun || !Sampled)
			{
				OSDevReport(*GLog, TEXT("SAMPLE: no build gun or no base to sample"));
				Next();
				return;
			}
			// The deck by the track (base Y 700, deck top about Z 300), from 12 m to -Y and 3 m up, as the builds stand.
			const FVector Target = Sampled->GetActorTransform().TransformPosition(FVector(0.0, 700.0, 300.0));
			P->TeleportTo(Target + FVector(0.0, -1200.0, 300.0), (Target - (Target + FVector(0.0, -1200.0, 300.0))).Rotation());
			FTimerHandle AimHandle;
			World->GetTimerManager().SetTimer(AimHandle, FTimerDelegate::CreateWeakLambda(World, [World, Gun, Sampled, Target, Next]()
			{
				OSDevAimAt(World, Target);
				FTimerHandle PressHandle;
				World->GetTimerManager().SetTimer(PressHandle, FTimerDelegate::CreateWeakLambda(World, [World, Gun, Sampled, Target, Next]()
				{
					OSDevAimAt(World, Target);
					OSDevReport(*GLog, FString::Printf(TEXT("SAMPLE aiming at %s, hit %s"), *OSDevVec(Target), *GetNameSafe(Gun->GetHitResult().GetActor())));
					Gun->OnBuildSamplePressed();
					Gun->OnBuildSampleReleased();
					FTimerHandle CheckHandle;
					World->GetTimerManager().SetTimer(CheckHandle, FTimerDelegate::CreateWeakLambda(World, [Gun, Sampled, Next]()
					{
						const UFGBuildGunStateBuild* Build = Cast<UFGBuildGunStateBuild>(Gun->GetCurrentState());
						const TSubclassOf<UFGRecipe> Recipe = Build ? Build->GetActiveRecipe() : nullptr;
						const bool bMode = Gun->IsCurrentBuildGunMode(UOSBuildMode_LoadingOnly::StaticClass());
						OSDevReport(*GLog, FString::Printf(TEXT("SAMPLE %s: recipe %s, loading-only mode %s (%s)"), *Sampled->GetClass()->GetName(),
							*GetNameSafe(Recipe.Get()), bMode ? TEXT("selected") : TEXT("not selected"),
							Recipe == Sampled->GetBuiltWithRecipe() && bMode ? TEXT("PASS") : TEXT("FAIL")));
						Next();
					}), 1.5f, false);
				}), 0.6f, false);
			}), 0.6f, false);
		});
		Plan->Focus.Add({ ChainCAt + FVector(4000.0, 1300.0, 900.0), FVector(-2500.0, 4500.0, 2500.0) });
		Plan->Focus.Add({ ChainCAt + FVector(1600.0, 1200.0, 1200.0), FVector(-1200.0, 2400.0, 1400.0) });
		// Pieces on the chain: a gantry on the +Y slot of every base, a walkway on the first.
		const TCHAR* GantryStyles[] = { TEXT("Gantry_Station"), TEXT("Gantry_Freight"), TEXT("Gantry_Fluid"), TEXT("Gantry_Freight") };
		for (int32 ChainIndex = 0; ChainIndex < 4; ++ChainIndex)
		{
			Build(GantryStyles[ChainIndex],
				OSDevSlotAim([Plan, ChainIndex]() { return Plan->Chain.IsValidIndex(ChainIndex) ? Plan->Chain[ChainIndex] : nullptr; }, UOSAttach_BaseGantrySlot::StaticClass(), 0),
				[Plan](AFGBuildable* Built) { Plan->Gantries.Add(Built); });
		}
		// Pairs. A mirrored station back to back with chain A's station (tracks 8 m apart,
		// Modular Stations' pair layout), built AFTER chain A's station got its gantry: the mod must add the matching gantry
		// on it by itself, for free. The player gets one gantry's cost first, so a charge would
		// show; the check wants the count unchanged.
		TSharedRef<AFGBuildable*> Mirrored = MakeShared<AFGBuildable*>(nullptr);
		TSharedRef<AFGBuildable*> Lone = MakeShared<AFGBuildable*>(nullptr);
		TSharedRef<int32> BeamsBefore = MakeShared<int32>(0);
		const TSubclassOf<UFGItemDescriptor> SteelBeam = LoadClass<UFGItemDescriptor>(nullptr, TEXT("/Game/FactoryGame/Resource/Parts/SteelPlate/Desc_SteelPlate.Desc_SteelPlate_C"));
		auto GiveGantryCost = [Plan, World, BeamsBefore, SteelBeam](const TCHAR* Piece)
		{
			Plan->Steps.Add([World, BeamsBefore, SteelBeam, Piece](TFunction<void()> Next)
			{
				OSDevSetPieceCost(World, Piece, true);
				*BeamsBefore = OSDevPlayerItems(World, SteelBeam);
				Next();
			});
		};
		// Checked 2.5 s later: the pair is completed 1 s after a build.
		auto CheckPair = [Plan, World, BeamsBefore](const TCHAR* Label, TFunction<AFGBuildable*()> Base, const TCHAR* WantedClass)
		{
			Plan->Steps.Add([World, BeamsBefore, Label, Base, WantedClass](TFunction<void()> Next)
			{
				FTimerHandle Handle;
				World->GetTimerManager().SetTimer(Handle, FTimerDelegate::CreateWeakLambda(World, [World, BeamsBefore, Label, Base, WantedClass, Next]()
				{
					OSDevCheckPair(World, Label, Base(), WantedClass, *BeamsBefore);
					Next();
				}), 2.5f, false);
			});
		};
		// A lone mirrored station far from everything first (plain vanilla placement on the pad), then the pair.
		// Past chain A's end and inside the pad (Y -3600..+10000 from Origin): at Y -3000 (#13) the platform hung off the
		// pad's edge and every try was FGCDInvalidFloor.
		Build(TEXT("StationRight"), OSDevPointAimAt(ChainAt + FVector(8000.0, -1500.0, 0.0)), [Lone](AFGBuildable* Built) { *Lone = Built; });
		GiveGantryCost(TEXT("Gantry_Station"));
		Build(TEXT("StationRight"), [Plan](FOSDevTarget& Out)
		{
			if (!Plan->Chain.IsValidIndex(0) || !Plan->Chain[0])
			{
				return false;
			}
			// Aim at the station's own deck, as a player would: the back-to-back snap puts the mirrored one 8 m behind
			// its track (the pad-aimed placements drifted to 10 m and 6 m in showcases #11 and #12).
			Out.Point = Plan->Chain[0]->GetActorTransform().TransformPosition(FVector(0.0, 700.0, 101.0));
			Out.Expected = Plan->Chain[0];
			return true;
		}, [Mirrored](AFGBuildable* Built) { *Mirrored = Built; });
		CheckPair(TEXT("base built behind a gantry"), [Mirrored]() { return *Mirrored; }, TEXT("Build_OS_Gantry_Station_C"));
		Plan->Focus.Add({ ChainAt });
		// Same-handed back to back: a plain station aimed at chain B's station's deck goes 8 m
		// behind its track, turned around. Then a gantry on chain B's station: the mod adds the matching one behind.
		TSharedRef<AFGBuildable*> Behind = MakeShared<AFGBuildable*>(nullptr);
		Build(TEXT("Station"), [ChainB](FOSDevTarget& Out)
		{
			if (!ChainB->IsValidIndex(0) || !(*ChainB)[0])
			{
				return false;
			}
			Out.Point = (*ChainB)[0]->GetActorTransform().TransformPosition(FVector(0.0, 600.0, 101.0));
			Out.Expected = (*ChainB)[0];
			return true;
		}, [Behind](AFGBuildable* Built) { *Behind = Built; });
		Plan->Steps.Add([ChainB, Behind](TFunction<void()> Next)
		{
			const AFGBuildable* Target = ChainB->IsValidIndex(0) ? (*ChainB)[0] : nullptr;
			const AFGBuildable* Made = *Behind;
			if (Target && Made)
			{
				const FVector Local = Target->GetActorTransform().InverseTransformPosition(Made->GetActorLocation());
				const double Turn = FMath::Abs(FRotator::NormalizeAxis(Made->GetActorRotation().Yaw - Target->GetActorRotation().Yaw));
				const bool bPass = FMath::Abs(Local.X) < 5.0 && FMath::Abs(Local.Y + 800.0) < 5.0 && FMath::Abs(Local.Z) < 5.0 && FMath::Abs(Turn - 180.0) < 1.0;
				OSDevReport(*GLog, FString::Printf(TEXT("B2B same-handed station %s: %s at %s from %s, turned %.1f"), bPass ? TEXT("PASS") : TEXT("FAIL"),
					*Made->GetName(), *OSDevVec(Local), *Target->GetName(), Turn));
			}
			else
			{
				OSDevReport(*GLog, TEXT("B2B same-handed station FAIL: not built"));
			}
			Next();
		});
		GiveGantryCost(TEXT("Gantry_Freight"));
		Build(TEXT("Gantry_Freight"), OSDevSlotAim([ChainB]() { return ChainB->IsValidIndex(0) ? (*ChainB)[0] : nullptr; }, UOSAttach_BaseGantrySlot::StaticClass(), 0), Ignore);
		CheckPair(TEXT("gantry built in front of a base"), [Behind]() { return *Behind; }, TEXT("Build_OS_Gantry_Freight_C"));
		Plan->Focus.Add({ ChainBAt + FVector(0.0, -400.0, 1850.0), FVector(-2500.0, -3500.0, 1200.0) });
		// No steel: a station back to back with the lone mirrored one, then a gantry on the lone one with no extra steel in
		// the inventory (the build itself uses up what the test gives for it): the partner is free, so it's built anyway.
		TSharedRef<AFGBuildable*> LoneBehind = MakeShared<AFGBuildable*>(nullptr);
		Build(TEXT("Station"), [Lone](FOSDevTarget& Out)
		{
			if (!*Lone)
			{
				return false;
			}
			Out.Point = (*Lone)->GetActorTransform().TransformPosition(FVector(0.0, -700.0, 101.0));
			Out.Expected = *Lone;
			return true;
		}, [LoneBehind](AFGBuildable* Built) { *LoneBehind = Built; });
		Plan->Steps.Add([World, BeamsBefore, SteelBeam](TFunction<void()> Next)
		{
			OSDevSetPieceCost(World, TEXT("Gantry_Station"), false);
			*BeamsBefore = OSDevPlayerItems(World, SteelBeam);
			Next();
		});
		Build(TEXT("Gantry_Station"), OSDevSlotAim([Lone]() { return *Lone; }, UOSAttach_BaseGantrySlot::StaticClass(), 0), Ignore);
		CheckPair(TEXT("builder has no steel"), [LoneBehind]() { return *LoneBehind; }, TEXT("Build_OS_Gantry_Station_C"));
		// Rename chain A's station: the vanilla name text must stay hidden after a rename too (it came back in #11/#12).
		Plan->Steps.Add([Plan](TFunction<void()> Next)
		{
			AFGBuildableRailroadStation* Station = Plan->Chain.IsValidIndex(0) ? Cast<AFGBuildableRailroadStation>(Plan->Chain[0]) : nullptr;
			if (AFGTrainStationIdentifier* Identifier = Station ? Station->GetStationIdentifier() : nullptr)
			{
				Identifier->SetStationName(FText::FromString(TEXT("Renamed In Test")));
				OSDevReport(*GLog, FString::Printf(TEXT("Renamed %s"), *Station->GetName()));
			}
			Next();
		});
		auto FirstGantry = [Plan]() { return Plan->Gantries.Num() > 0 ? Plan->Gantries[0] : nullptr; };
		TSharedRef<AFGBuildable*> Walkway = MakeShared<AFGBuildable*>(nullptr);
		Build(TEXT("Walkway"), OSDevSlotAim(FirstGantry, UOSAttach_GantryTopSlot::StaticClass(), 0), [Walkway](AFGBuildable* Built) { *Walkway = Built; });
		// Middle spans on chain A's gantries, over where a through track would run behind the row (chain A's station has the
		// mirrored pair behind it, so none there): on the freight (cargo kit set) and empty (station kit set) gantries.
		// The fluid one keeps its beam end.
		auto GantryAt = [Plan](int32 Index) { return [Plan, Index]() { return Plan->Gantries.IsValidIndex(Index) ? Plan->Gantries[Index] : nullptr; }; };
		Build(TEXT("Span_Freight"), OSDevSlotAim(GantryAt(1), UOSAttach_GantryMiddleSlot::StaticClass(), 0), Ignore);
		Build(TEXT("Span_Fluid"), OSDevSlotAim(GantryAt(3), UOSAttach_GantryMiddleSlot::StaticClass(), 0), Ignore);
		// Climb chain A's walkway's ladder (station kit): from the deck (Z ~100) to its catwalk (floor top ~790).
		Plan->Steps.Add([World, Walkway](TFunction<void()> Next) { OSDevClimbTest(World, *Walkway, 550.0, 6.0f, Next); });
		// A walkway on chain A's freight gantry (a crane gantry on a freight base): the narrow catwalk, kit set OSKit_K.
		TSharedRef<AFGBuildable*> CraneWalkway = MakeShared<AFGBuildable*>(nullptr);
		Build(TEXT("Walkway"), OSDevSlotAim(GantryAt(1), UOSAttach_GantryTopSlot::StaticClass(), 0), [CraneWalkway](AFGBuildable* Built) { *CraneWalkway = Built; });
		Plan->Steps.Add([CraneWalkway](TFunction<void()> Next)
		{
			const AOSStationPiece* Piece = Cast<AOSStationPiece>(*CraneWalkway);
			const FName Kit = Piece ? Piece->GetAppliedKitTag() : NAME_None;
			OSDevReport(*GLog, FString::Printf(TEXT("CATWALK %s: walkway %s on a crane gantry, kit set %s"),
				Kit == FName(TEXT("OSKit_K")) ? TEXT("PASS") : TEXT("FAIL"), *GetNameSafe(Piece), *Kit.ToString()));
			Next();
		});
		// Climb the narrow catwalk's ladder from the ground behind the base, up its back wall to the floor (base Z 1400).
		Plan->Steps.Add([World, CraneWalkway](TFunction<void()> Next) { OSDevClimbTest(World, *CraneWalkway, 1150.0, 10.0f, Next); });
		// Beam ends: hidden where a partner's beam meets (chain A's station) or a span continues it (freight, empty), shown on
		// the lone fluid gantry only. The lone mirrored station's meets its free partner now (when partners were charged, the partner
		// wasn't built when the player had no steel, and its beam end showed).
		Plan->Steps.Add([World, Plan, Lone](TFunction<void()> Next)
		{
			FTimerHandle Handle;
			World->GetTimerManager().SetTimer(Handle, FTimerDelegate::CreateWeakLambda(World, [World, Plan, Lone, Next]()
			{
				TArray<TPair<AFGBuildable*, bool>> Expected;
				for (const TPair<int32, bool>& Want : { TPair<int32, bool>(0, false), TPair<int32, bool>(1, false), TPair<int32, bool>(2, true), TPair<int32, bool>(3, false) })
				{
					Expected.Emplace(Plan->Gantries.IsValidIndex(Want.Key) ? Plan->Gantries[Want.Key] : nullptr, Want.Value);
				}
				TArray<AOSStationPiece*> OnLone;
				if (const UOSPieceRegistry* Registry = UOSPieceRegistry::Get(World); Registry && *Lone)
				{
					Registry->GetGantriesOn(*Lone, OnLone);
				}
				Expected.Emplace(OnLone.Num() > 0 ? OnLone[0] : nullptr, false);
				for (const TPair<AFGBuildable*, bool>& Want : Expected)
				{
					const AOSStationPiece* Gantry = Cast<AOSStationPiece>(Want.Key);
					OSDevReport(*GLog, FString::Printf(TEXT("BEAMEND %s %s: shown %d, expected %d"), *GetNameSafe(Gantry),
						Gantry && Gantry->IsBeamEndShown() == Want.Value ? TEXT("PASS") : TEXT("FAIL"), Gantry ? Gantry->IsBeamEndShown() : -1, Want.Value));
				}
				Next();
			}), 1.0f, false);
		});
		// Paint on the add-on pieces (they share their cut meshes' vanilla materials with the decks).
		Plan->Steps.Add([Plan, Walkway](TFunction<void()> Next)
		{
			OSDevPaint(Plan->Gantries.IsValidIndex(1) ? Plan->Gantries[1] : nullptr, TEXT("SwatchDesc_Slot5"));
			OSDevPaint(*Walkway, TEXT("SwatchDesc_Slot7"));
			Next();
		});
		// Paint check: chain A's station and freight base in two different swatches (the decks are cut at runtime).
		Plan->Steps.Add([Plan](TFunction<void()> Next)
		{
			OSDevPaint(Plan->Chain.IsValidIndex(0) ? Plan->Chain[0] : nullptr, TEXT("SwatchDesc_Slot3"));
			OSDevPaint(Plan->Chain.IsValidIndex(1) ? Plan->Chain[1] : nullptr, TEXT("SwatchDesc_Slot9"));
			Next();
		});
		// Close-ups of the runtime-cut decks: station, freight, fluid (chain A), and the lone mirrored station.
		Plan->Focus.Add({ ChainAt + FVector(0.0, 700.0, 100.0), FVector(-900.0, -1600.0, 900.0) });
		Plan->Focus.Add({ ChainAt + FVector(1600.0, 700.0, 300.0), FVector(-900.0, -2000.0, 1200.0) });
		Plan->Focus.Add({ ChainAt + FVector(3200.0, 700.0, 300.0), FVector(-900.0, -2000.0, 1200.0) });
		Plan->Focus.Add({ ChainAt + FVector(8000.0, -1500.0, 100.0), FVector(-900.0, 1600.0, 900.0) });
		// The middle pieces from the track side (behind the row, -Y) and from above: gantry tips, spans and the beam end at
		// one height across station and cargo bases, and the lone pair with its beam end.
		Plan->Focus.Add({ ChainAt + FVector(3200.0, -800.0, 1850.0), FVector(-2500.0, -4000.0, 600.0) });
		Plan->Focus.Add({ ChainAt + FVector(2400.0, 0.0, 1850.0), FVector(-1500.0, -1500.0, 4500.0) });
		Plan->Focus.Add({ ChainAt + FVector(8000.0, -1900.0, 1500.0), FVector(-2500.0, 3500.0, 1500.0) });
		// From behind chain A's freight base: the ladder up its back wall to the narrow catwalk (last, so the others keep
		// their numbers).
		Plan->Focus.Add({ ChainAt + FVector(1260.0, 1320.0, 700.0), FVector(1000.0, 1900.0, 400.0) });
		OSDevRunPlan(World, Plan);
	}

	/**
	 * Logs every visible component drawing an outline (custom depth) and what the local player's use trace rests on.
	 * dev38-42 shots kept a white silhouette outline on the base under the screenshot camera's centre (dev42 zoom:
	 * silhouettes, plus small U shapes along the chain), and none was found in the frame the camera was placed; so this
	 * runs right before each screenshot.
	 */
	void OSDevLogOutlines(UWorld* World, const FString& Label)
	{
		int32 Drawing = 0;
		for (TObjectIterator<UPrimitiveComponent> It; It; ++It)
		{
			const UPrimitiveComponent* Part = *It;
			if (Part->GetWorld() != World || !Part->bRenderCustomDepth || !Part->IsRegistered() || !Part->IsVisible())
			{
				continue;
			}
			if (++Drawing <= 15)
			{
				const UStaticMeshComponent* Mesh = Cast<UStaticMeshComponent>(Part);
				const UInstancedStaticMeshComponent* Instanced = Cast<UInstancedStaticMeshComponent>(Part);
				OSDevReport(*GLog, FString::Printf(TEXT("OUTLINE %s: %s.%s [%s] mesh %s instances %d stencil %d main pass %d at %s"), *Label,
					*GetNameSafe(Part->GetOwner()), *Part->GetName(), *Part->GetClass()->GetName(), Mesh ? *GetNameSafe(Mesh->GetStaticMesh()) : TEXT("-"),
					Instanced ? Instanced->GetInstanceCount() : -1, Part->CustomDepthStencilValue, Part->bRenderInMainPass ? 1 : 0, *OSDevVec(Part->Bounds.Origin)));
			}
		}
		AFGCharacterPlayer* Player = OSDevFirstPlayer(World);
		const FUseState* Use = Player ? Player->GetCachedUseState() : nullptr;
		OSDevReport(*GLog, FString::Printf(TEXT("OUTLINE %s: %d drawing; use trace %s, from %s to %s"), *Label, Drawing,
			Use ? *GetNameSafe(Use->UseHitResult.GetActor()) : TEXT("-"), Use ? *OSDevVec(Use->UseHitResult.TraceStart) : TEXT("-"),
			Use ? *OSDevVec(Use->UseHitResult.TraceEnd) : TEXT("-")));
	}

	/** Clears the look-at outline on whatever sits under the camera, and any other on our buildings and on rail vehicles. */
	void OSDevHideOutlines(UWorld* World)
	{
		AFGCharacterPlayer* Player = OSDevFirstPlayer(World);
		UFGOutlineComponent* Outline = Player ? Player->GetOutline() : nullptr;
		if (!Outline)
		{
			return;
		}
		TArray<AActor*> Outlined;
		if (const FUseState* Use = Player->GetCachedUseState(); Use && Use->UseHitResult.GetActor())
		{
			Outlined.Add(Use->UseHitResult.GetActor());
		}
		for (TActorIterator<AFGBuildable> It(World); It; ++It)
		{
			if (OpenStations::IsOurs(*It) && Outline->GetImmutableOutlineStateForActor(*It))
			{
				Outlined.AddUnique(*It);
			}
		}
		for (TActorIterator<AFGRailroadVehicle> It(World); It; ++It)
		{
			if (Outline->GetImmutableOutlineStateForActor(*It))
			{
				Outlined.AddUnique(*It);
			}
		}
		for (AActor* Actor : Outlined)
		{
			Outline->HideOutline(Actor);
		}
	}

	/** Screenshots, one after another, each from a camera above and to the side of a focus point. The build gun is put
	 * away first: while it is out, the game draws every building's clearance outline (the white boxes in dev37's shots).
	 * The look-at outline on whatever sits under the camera's centre is cleared before each shot (OUTLINE lines: before
	 * hiding, then at the shot). Settle: seconds from placing the camera to clearing the outline; the shot is 0.5 s later. */
	void OSDevShoot(UWorld* World, const TArray<FOSDevShot>& Focus, const FString& Directory, int32 Index, TFunction<void()> Done,
		const FString& Prefix = TEXT("OpenStations_"), float Settle = 2.5f)
	{
		APlayerController* Controller = World->GetFirstPlayerController();
		if (!Controller || !Controller->IsLocalController() || Index >= Focus.Num())
		{
			Done();
			return;
		}
		if (AFGCharacterPlayer* Player = Cast<AFGCharacterPlayer>(Controller->GetPawn()); Player && Player->IsBuildGunEquipped())
		{
			Player->ToggleBuildGun();
		}
		const FVector Target = Focus[Index].Target;
		const FVector Eye = Target + Focus[Index].EyeOffset;
		ACameraActor* Camera = World->SpawnActor<ACameraActor>(Eye, (Target - Eye).Rotation());
		Controller->SetViewTargetWithBlend(Camera, 0.0f);
		FTimerHandle Handle;
		World->GetTimerManager().SetTimer(Handle, FTimerDelegate::CreateWeakLambda(World, [World, Focus, Directory, Index, Done, Camera, Prefix, Settle]()
		{
			// The player's use trace follows the view target, so whatever sits under the camera's centre gets the
			// look-at outline (dev43: the trace starts at each shot's camera). Clear it; the use system only outlines
			// again when the looked-at actor changes.
			OSDevLogOutlines(World, FString::Printf(TEXT("%s%02d before hiding"), *Prefix, Index));
			OSDevHideOutlines(World);
			FTimerHandle ShotHandle;
			World->GetTimerManager().SetTimer(ShotHandle, FTimerDelegate::CreateWeakLambda(World, [World, Focus, Directory, Index, Done, Camera, Prefix, Settle]()
			{
				const FString File = FPaths::Combine(Directory, FString::Printf(TEXT("%s%02d.png"), *Prefix, Index));
				OSDevLogOutlines(World, FString::Printf(TEXT("%s%02d"), *Prefix, Index));
				FScreenshotRequest::RequestScreenshot(File, false, false);
				UE_LOG(LogOpenStations, Log, TEXT("[Dev] Screenshot requested: %s"), *File);
				FTimerHandle Next;
				World->GetTimerManager().SetTimer(Next, FTimerDelegate::CreateWeakLambda(World, [World, Focus, Directory, Index, Done, Camera, Prefix, Settle]()
				{
					if (Camera)
					{
						Camera->Destroy();
					}
					OSDevShoot(World, Focus, Directory, Index + 1, Done, Prefix, Settle);
				}), 2.0f, false);
			}), 0.5f, false);
		}), Settle, false);
	}

	/**
	 * Layout survey of a loaded save (-OpenStationsShotAt=x/y/z;x/y/z...): for each point, fly the player above it so
	 * the area streams in, log every buildable within 40 m (class, location, yaw, visual and collision bounds in its own
	 * frame), then take an angled and a top-down screenshot. Used to measure another mod's layouts (e.g. track pitch).
	 */
	void OSDevSurvey(UWorld* World, TArray<FVector> Points, const FString& Directory, int32 Index, TFunction<void()> Done)
	{
		APlayerController* Controller = World->GetFirstPlayerController();
		AFGCharacterPlayer* Player = Controller ? Cast<AFGCharacterPlayer>(Controller->GetPawn()) : nullptr;
		if (!Player || Index >= Points.Num())
		{
			Done();
			return;
		}
		const FVector Target = Points[Index];
		if (UCharacterMovementComponent* Movement = Player->GetCharacterMovement())
		{
			Movement->SetMovementMode(MOVE_Flying);
		}
		Player->TeleportTo(Target + FVector(0.0, 0.0, 6000.0), FRotator::ZeroRotator);
		FTimerHandle Handle;
		World->GetTimerManager().SetTimer(Handle, FTimerDelegate::CreateWeakLambda(World, [World, Points, Directory, Index, Done, Target]()
		{
			int32 Listed = 0;
			for (TActorIterator<AFGBuildable> It(World); It && Listed < 80; ++It)
			{
				if (FVector::Dist(It->GetActorLocation(), Target) > 4000.0)
				{
					continue;
				}
				const FBox Visual = It->CalculateComponentsBoundingBoxInLocalSpace(true);
				const FBox Colliding = It->CalculateComponentsBoundingBoxInLocalSpace(false);
				UE_LOG(LogOpenStations, Log, TEXT("[Dev] Survey %d: %s [%s] at %s yaw %.0f, visual %s..%s, collision %s..%s"),
					Index, *It->GetName(), *It->GetClass()->GetPathName(), *OSDevVec(It->GetActorLocation()), It->GetActorRotation().Yaw,
					*OSDevVec(Visual.Min), *OSDevVec(Visual.Max), *OSDevVec(Colliding.Min), *OSDevVec(Colliding.Max));
				++Listed;
			}
			UE_LOG(LogOpenStations, Log, TEXT("[Dev] Survey %d at %s: %d buildables listed"), Index, *OSDevVec(Target), Listed);
			APlayerController* C = World->GetFirstPlayerController();
			if (!C)
			{
				Done();
				return;
			}
			const FVector Eyes[] = { Target + FVector(-3500.0, -3500.0, 2800.0), Target + FVector(0.0, 0.0, 9000.0) }; // top: high enough to see both tracks (s2 at 45 m saw one roof)
			const FRotator Looks[] = { (Target - Eyes[0]).Rotation(), FRotator(-90.0, 0.0, 0.0) };
			TSharedRef<TArray<ACameraActor*>> Cameras = MakeShared<TArray<ACameraActor*>>();
			for (int32 View = 0; View < 2; ++View)
			{
				Cameras->Add(World->SpawnActor<ACameraActor>(Eyes[View], Looks[View]));
			}
			C->SetViewTargetWithBlend((*Cameras)[0], 0.0f);
			auto Shot = [Directory, Index](int32 View)
			{
				const FString File = FPaths::Combine(Directory, FString::Printf(TEXT("OpenStations_survey%02d_%s.png"), Index, View == 0 ? TEXT("angled") : TEXT("top")));
				FScreenshotRequest::RequestScreenshot(File, false, false);
				UE_LOG(LogOpenStations, Log, TEXT("[Dev] Screenshot requested: %s"), *File);
			};
			FTimerHandle First;
			World->GetTimerManager().SetTimer(First, FTimerDelegate::CreateWeakLambda(World, [World, Points, Directory, Index, Done, Cameras, Shot]()
			{
				Shot(0);
				FTimerHandle Switch;
				World->GetTimerManager().SetTimer(Switch, FTimerDelegate::CreateWeakLambda(World, [World, Points, Directory, Index, Done, Cameras, Shot]()
				{
					if (APlayerController* C2 = World->GetFirstPlayerController())
					{
						C2->SetViewTargetWithBlend((*Cameras)[1], 0.0f);
					}
					FTimerHandle Second;
					World->GetTimerManager().SetTimer(Second, FTimerDelegate::CreateWeakLambda(World, [World, Points, Directory, Index, Done, Cameras, Shot]()
					{
						Shot(1);
						FTimerHandle Next;
						World->GetTimerManager().SetTimer(Next, FTimerDelegate::CreateWeakLambda(World, [World, Points, Directory, Index, Done, Cameras]()
						{
							for (ACameraActor* Camera : *Cameras)
							{
								if (Camera)
								{
									Camera->Destroy();
								}
							}
							OSDevSurvey(World, Points, Directory, Index + 1, Done);
						}), 2.0f, false);
					}), 3.0f, false);
				}), 2.0f, false);
			}), 3.0f, false);
		}), 20.0f, false); // streaming time after the teleport
	}

	/** Parses -OpenStationsShotAt=x/y/z;x/y/z (no commas: the command-line parser stops at them). */
	TArray<FVector> OSDevSurveyPoints()
	{
		TArray<FVector> Points;
		FString Value;
		if (!FParse::Value(FCommandLine::Get(), TEXT("-OpenStationsShotAt="), Value, false))
		{
			return Points;
		}
		TArray<FString> Entries;
		Value.ParseIntoArray(Entries, TEXT(";"));
		for (const FString& Entry : Entries)
		{
			TArray<FString> Parts;
			Entry.ParseIntoArray(Parts, TEXT("/"));
			if (Parts.Num() == 3)
			{
				Points.Add(FVector(FCString::Atod(*Parts[0]), FCString::Atod(*Parts[1]), FCString::Atod(*Parts[2])));
			}
		}
		return Points;
	}

	/** The state of every lit-capable piece's lights: server flag, shown spot lights, glowing fixtures. */
	struct FOSDevLightCount
	{
		int32 Pieces = 0, Lit = 0, LitOnEmpty = 0, SpotsOn = 0, FixturesGlowing = 0;
		FString Describe() const
		{
			return FString::Printf(TEXT("%d pieces, %d lit (%d on empty bases), %d spot lights shown, %d fixtures glowing"), Pieces, Lit, LitOnEmpty,
				SpotsOn, FixturesGlowing);
		}
	};

	FOSDevLightCount OSDevCountLights(UWorld* World)
	{
		FOSDevLightCount Count;
		UOSPieceRegistry* Registry = UOSPieceRegistry::Get(World);
		TArray<AOSStationPiece*> Pieces;
		if (Registry)
		{
			Registry->GetAll(Pieces);
		}
		const FName LightTag(TEXT("OSLight"));
		for (AOSStationPiece* Piece : Pieces)
		{
			if (!Piece || !Piece->HasLights())
			{
				continue;
			}
			++Count.Pieces;
			if (Piece->AreLightsLit())
			{
				++Count.Lit;
				Count.LitOnEmpty += AOSStationPiece::GetBaseKind(Piece->GetBase()) == EOSBaseKind::Empty ? 1 : 0;
			}
			TInlineComponentArray<USceneComponent*> Scenes(Piece);
			for (USceneComponent* Scene : Scenes)
			{
				if (!Scene || !Scene->ComponentHasTag(LightTag) || !Scene->IsVisible())
				{
					continue;
				}
				if (Cast<ULightComponent>(Scene))
				{
					++Count.SpotsOn;
				}
				else if (const UStaticMeshComponent* Fixture = Cast<UStaticMeshComponent>(Scene))
				{
					const UMaterialInstanceDynamic* Material = Cast<UMaterialInstanceDynamic>(Fixture->GetMaterial(0));
					float Glow = 0.0f;
					Count.FixturesGlowing += Material && Material->GetScalarParameterValue(FName(TEXT("Emissive Strenght")), Glow) && Glow > 0.0f ? 1 : 0;
				}
			}
		}
		return Count;
	}

	/**
	 * Station lights test (after the day shots): midnight with every station unpowered (the pad has no power): all off.
	 * Then the no-power cheat (every building powered): every gantry and span lit, two spot lights and two glowing
	 * fixtures each, gantries on empty bases too (they follow the station of their chain). Then the "Station lights"
	 * Mod Option off: lit stays set, nothing shown. Night shots with the lights on, then time, cheat and option restored.
	 * Logs "LIGHTS <step> PASS|FAIL: <counts>".
	 */
	void OSDevLightsTest(UWorld* World, const TArray<FOSDevShot>& Focus, const FString& Directory, TFunction<void()> Done)
	{
		AFGTimeOfDaySubsystem* Time = AFGTimeOfDaySubsystem::Get(World);
		AFGGameState* GameState = World->GetGameState<AFGGameState>();
		UConfigPropertyBool* Option = UOpenStationsModConfiguration::GetStationLightsProperty(World->GetGameInstance());
		if (!Time || !GameState || !Option)
		{
			OSDevReport(*GLog, FString::Printf(TEXT("LIGHTS FAIL: missing time %d, game state %d, option %d"), Time != nullptr, GameState != nullptr, Option != nullptr));
			Done();
			return;
		}
		const float DaySeconds = Time->GetDaySeconds();
		const bool bCheat = GameState->GetCheatNoPower();
		Time->SetDaySeconds(0.0f);
		OSDevReport(*GLog, FString::Printf(TEXT("LIGHTS time set to midnight: night %d"), Time->IsNight()));
		auto After = [World](const float Seconds, TFunction<void()> Then)
		{
			FTimerHandle Handle;
			World->GetTimerManager().SetTimer(Handle, FTimerDelegate::CreateWeakLambda(World, [Then]() { Then(); }), Seconds, false);
		};
		// The server re-decides every 2 s; buildings pick up the cheat on their next factory tick.
		After(4.5f, [=]()
		{
			const FOSDevLightCount Unpowered = OSDevCountLights(World);
			const bool bOff = Unpowered.Pieces > 0 && Unpowered.Lit == 0 && Unpowered.SpotsOn == 0 && Unpowered.FixturesGlowing == 0;
			OSDevReport(*GLog, FString::Printf(TEXT("LIGHTS unpowered night %s: %s"), bOff ? TEXT("PASS") : TEXT("FAIL"), *Unpowered.Describe()));
			GameState->SetCheatNoPower(true);
			After(4.5f, [=]()
			{
				const FOSDevLightCount Powered = OSDevCountLights(World);
				const bool bOn = Powered.Pieces > 0 && Powered.Lit == Powered.Pieces && Powered.SpotsOn == 2 * Powered.Pieces
					&& Powered.FixturesGlowing == 2 * Powered.Pieces && Powered.LitOnEmpty > 0;
				OSDevReport(*GLog, FString::Printf(TEXT("LIGHTS powered night %s: %s"), bOn ? TEXT("PASS") : TEXT("FAIL"), *Powered.Describe()));
				Option->Value = false;
				Option->MarkDirty();
				const FOSDevLightCount Disabled = OSDevCountLights(World);
				const bool bHidden = Disabled.Lit == Powered.Lit && Disabled.SpotsOn == 0 && Disabled.FixturesGlowing == 0;
				OSDevReport(*GLog, FString::Printf(TEXT("LIGHTS option off %s: %s"), bHidden ? TEXT("PASS") : TEXT("FAIL"), *Disabled.Describe()));
				Option->Value = true;
				Option->MarkDirty();
				OSDevReport(*GLog, FString::Printf(TEXT("LIGHTS option back on: %s"), *OSDevCountLights(World).Describe()));
				// Night shots: chain A, the up-port bases (chain C) and the middle pieces from the track side.
				TArray<FOSDevShot> Night;
				for (const int32 Index : { 0, 3, Focus.Num() - 2 })
				{
					if (Focus.IsValidIndex(Index))
					{
						Night.Add(Focus[Index]);
					}
				}
				OSDevShoot(World, Night, Directory, 0, [=]()
				{
					GameState->SetCheatNoPower(bCheat);
					Time->SetDaySeconds(DaySeconds);
					OSDevReport(*GLog, TEXT("LIGHTS restored the time of day and the no-power cheat"));
					Done();
				}, TEXT("OpenStations_Night_"));
			});
		});
	}

	/**
	 * Train test (after the day shots): a locomotive on chain D's station and a freight car over each of its first five bases (the sixth keeps the track slack),
	 * built with the build gun like a player (standing on the +X side, looking back along the track). With every
	 * building powered (no-power cheat), the loading-only bases get 200 Iron Plate / 20 m3 Water in their inventory, the
	 * cars over the unloading-only bases get 200 Iron Plate, and the train docks (AFGTrain::Dock; if the train isn't ready
	 * to dock, the station's StartDocking, logged). Then per base "TRAIN <label> PASS|FAIL": loading moved cargo from the
	 * base into its car, unloading from the car into the base. Logs "TRAIN DONE" and restores the cheat.
	 */
	struct FOSDevTrainJob
	{
		/** Mid-slide screenshots taken: Transfer_00 a slide in, Transfer_01 a slide out (one each). */
		bool bShotSlideIn = false;
		bool bShotSlideOut = false;
		TArray<TWeakObjectPtr<AFGBuildable>> Chain;
		TArray<TWeakObjectPtr<AFGRailroadVehicle>> Vehicles;
		/** The vehicle being built: rebuilds after it came out the wrong way round, and the scroll to add for the next. */
		int32 Rebuilds = 0;
		int32 ExtraScroll = 0;
		TFunction<void()> Done;
		/** The loader film: called with the cargo in place instead of docking; it docks by calling what it is given. No
		 * mid-slide screenshots then. */
		TFunction<void(TFunction<void()>)> BeforeDock;
		/** The no-power cheat when the test started, and whether the test changed it (restored only then). */
		bool bCheatBefore = false;
		bool bCheatSet = false;
		bool bDocked = false;
		double Started = 0.0;
		double LastLogged = 0.0;
		FString LastState;
		/** Per base (index into Chain, 1..): base and car item counts when the cargo was put in. */
		TMap<int32, TPair<int32, int32>> Before;
		/** Bases 1 .. TestedEnd - 1 get a car: the train must not fill the chain's track exactly (dev36: seven 16 m
		 * vehicles on seven 16 m track pieces left no slack, and the last car never fit), so the last base has none. */
		int32 TestedEnd() const { return FMath::Min(Chain.Num() - 1, 6); }
	};

	TSubclassOf<UFGItemDescriptor> OSDevTrainItem(const AFGBuildable* Base)
	{
		const bool bFluid = Base && Base->GetClass()->GetName().StartsWith(TEXT("Build_OS_Fluid"));
		return LoadClass<UFGItemDescriptor>(nullptr, bFluid ? TEXT("/Game/FactoryGame/Resource/RawResources/Water/Desc_Water.Desc_Water_C")
			: TEXT("/Game/FactoryGame/Resource/Parts/IronPlate/Desc_IronPlate.Desc_IronPlate_C"));
	}

	/** The freight car nearest a base (the car over it). */
	AFGFreightWagon* OSDevCarOver(const FOSDevTrainJob& Job, const AFGBuildable* Base)
	{
		AFGFreightWagon* Best = nullptr;
		double BestDistance = 1000.0;  // within 10 m along the track
		for (const TWeakObjectPtr<AFGRailroadVehicle>& Weak : Job.Vehicles)
		{
			AFGFreightWagon* Car = Cast<AFGFreightWagon>(Weak.Get());
			const double Distance = Car && Base ? FVector::Dist2D(Car->GetActorLocation(), Base->GetActorLocation()) : 1e9;
			if (Distance < BestDistance)
			{
				Best = Car;
				BestDistance = Distance;
			}
		}
		return Best;
	}

	FString OSDevTrainCounts(const FOSDevTrainJob& Job)
	{
		TArray<FString> Parts;
		for (int32 Index = 1; Index < Job.TestedEnd(); ++Index)
		{
			const AFGBuildableTrainPlatformCargo* Cargo = Cast<AFGBuildableTrainPlatformCargo>(Job.Chain[Index].Get());
			const AFGFreightWagon* Car = OSDevCarOver(Job, Cargo);
			const TSubclassOf<UFGItemDescriptor> Item = OSDevTrainItem(Cargo);
			// The car's container as vanilla has it (Visible; the slide hides it with bHiddenInGame).
			const UStaticMeshComponent* CarCargo = nullptr;
			if (Car)
			{
				TInlineComponentArray<UStaticMeshComponent*> Meshes(Car);
				for (const UStaticMeshComponent* Mesh : Meshes)
				{
					CarCargo = Mesh && Mesh->GetFName() == AFGFreightWagon::CargoMeshComponentName ? Mesh : CarCargo;
				}
			}
			Parts.Add(FString::Printf(TEXT("%s base %d car %d%s%s"), Cargo ? *Cargo->GetClass()->GetName().Mid(9).LeftChop(2) : TEXT("?"),
				Cargo && Cargo->GetInventory() ? Cargo->GetInventory()->GetNumItems(Item) : -1,
				Car && Car->GetFreightInventory() ? Car->GetFreightInventory()->GetNumItems(Item) : -1,
				CarCargo ? (CarCargo->GetVisibleFlag() ? (CarCargo->bHiddenInGame ? TEXT(" container slid") : TEXT(" container")) : TEXT(" no container")) : TEXT(""),
				Cargo && Cargo->IsLoadUnloading() ? TEXT(" (moving)") : TEXT("")));
		}
		return FString::Join(Parts, TEXT(", "));
	}

	void OSDevTrainFinish(UWorld* World, TSharedRef<FOSDevTrainJob> Job)
	{
		int32 Passed = 0, Checked = 0;
		for (int32 Index = 1; Index < Job->TestedEnd(); ++Index)
		{
			const AFGBuildableTrainPlatformCargo* Cargo = Cast<AFGBuildableTrainPlatformCargo>(Job->Chain[Index].Get());
			const AFGFreightWagon* Car = OSDevCarOver(*Job, Cargo);
			const TPair<int32, int32>* Start = Job->Before.Find(Index);
			if (!Cargo || !Car || !Start)
			{
				OSDevReport(*GLog, FString::Printf(TEXT("TRAIN base %d FAIL: base %s, car %s, start counts %s"), Index, *GetNameSafe(Cargo), *GetNameSafe(Car),
					Start ? TEXT("yes") : TEXT("no")));
				++Checked;
				continue;
			}
			const TSubclassOf<UFGItemDescriptor> Item = OSDevTrainItem(Cargo);
			const int32 BaseNow = Cargo->GetInventory()->GetNumItems(Item);
			const int32 CarNow = Car->GetFreightInventory()->GetNumItems(Item);
			const bool bLoading = OSDevIsLoadingClass(Cargo);
			// Loading: cargo left the base for the car. Unloading: cargo left the car for the base.
			const bool bPass = bLoading ? (CarNow > Start->Value && BaseNow < Start->Key) : (BaseNow > Start->Key && CarNow < Start->Value);
			OSDevReport(*GLog, FString::Printf(TEXT("TRAIN %s %s: %s, base %d -> %d, car %d -> %d"), *Cargo->GetClass()->GetName(), bPass ? TEXT("PASS") : TEXT("FAIL"),
				bLoading ? TEXT("loading") : TEXT("unloading"), Start->Key, BaseNow, Start->Value, CarNow));
			Passed += bPass ? 1 : 0;
			++Checked;
		}
		// The container slide (freight and fluid bases): a full load slides out only, a full unload slides in only. Bases with a
		// crane gantry: the crane is on, the slide never ran, the crane's container met the car's (the hand-over) and the
		// trolley ran from over the track (base Y 0) to over the box (704).
		UOSCargoSlideComponent::DevOnSlideStart = nullptr;
		int32 SlidePassed = 0, SlideChecked = 0, CranePassed = 0, CraneChecked = 0;
		for (int32 Index = 1; Index < Job->TestedEnd(); ++Index)
		{
			const AFGBuildableTrainPlatformCargo* Cargo = Cast<AFGBuildableTrainPlatformCargo>(Job->Chain[Index].Get());
			const UOSCargoSlideComponent* Slide = Cargo ? Cargo->FindComponentByClass<UOSCargoSlideComponent>() : nullptr;
			if (!Cargo)
			{
				continue;
			}
			const bool bLoading = OSDevIsLoadingClass(Cargo);
			const UOSCargoSlideComponent::FDevStats Stats = Slide ? Slide->GetDevStats() : UOSCargoSlideComponent::FDevStats();
			const UOSCraneDrive* Drive = Cargo->FindComponentByClass<UOSCraneDrive>();
			TArray<AOSStationPiece*> Gantries;
			if (const UOSPieceRegistry* Registry = UOSPieceRegistry::Get(World))
			{
				Registry->GetGantriesOn(Cargo, Gantries);
			}
			if (Gantries.ContainsByPredicate([](const AOSStationPiece* Gantry) { return Gantry && Gantry->CarriesCrane(); }))
			{
				const UOSCraneDrive::FDevStats Crane = Drive ? Drive->GetDevStats() : UOSCraneDrive::FDevStats();
				const bool bCranePass = Drive && Drive->IsCraneOn() && Stats.Cycles == 0 && Crane.Samples > 0 && Crane.Closest >= 0.0 && Crane.Closest < 30.0
					&& Crane.RailMinY > -50.0 && Crane.RailMinY < 50.0 && Crane.RailMaxY > 650.0 && Crane.RailMaxY < 760.0;
				OSDevReport(*GLog, FString::Printf(TEXT("CRANE %s %s: %s, crane %d, slide cycles %d, samples %d, closest to the car's container %.1f cm, trolley base Y %.0f..%.0f"),
					*Cargo->GetClass()->GetName(), bCranePass ? TEXT("PASS") : TEXT("FAIL"), bLoading ? TEXT("loading") : TEXT("unloading"),
					Drive && Drive->IsCraneOn() ? 1 : 0, Stats.Cycles, Crane.Samples, Crane.Closest, Crane.RailMinY, Crane.RailMaxY));
				CranePassed += bCranePass ? 1 : 0;
				++CraneChecked;
				continue;
			}
			const bool bPass = Slide && Stats.Cycles >= 1 && Stats.EndMismatches == 0 && Stats.CutShort == 0 && Stats.bLoader && Stats.bCarCopy
				&& (bLoading ? (Stats.SlidesOut >= 1 && Stats.SlidesIn == 0) : (Stats.SlidesIn >= 1 && Stats.SlidesOut == 0));
			OSDevReport(*GLog, FString::Printf(TEXT("SLIDE %s %s: %s, %d cycle(s), in %d, out %d, end mismatches %d, cut short %d, loader %d, car copy %d%s"), *Cargo->GetClass()->GetName(),
				bPass ? TEXT("PASS") : TEXT("FAIL"), bLoading ? TEXT("full load") : TEXT("full unload"), Stats.Cycles, Stats.SlidesIn, Stats.SlidesOut,
				Stats.EndMismatches, Stats.CutShort, Stats.bLoader ? 1 : 0, Stats.bCarCopy ? 1 : 0, Slide ? TEXT("") : TEXT(" (no slide component)")));
			SlidePassed += bPass ? 1 : 0;
			++SlideChecked;
		}
		OSDevReport(*GLog, FString::Printf(TEXT("SLIDE DONE: %d of %d bases passed; shots in %d, out %d"), SlidePassed, SlideChecked,
			Job->bShotSlideIn, Job->bShotSlideOut));
		OSDevReport(*GLog, FString::Printf(TEXT("CRANE DONE: %d of %d bases passed"), CranePassed, CraneChecked));
		AFGGameState* GameState = World->GetGameState<AFGGameState>();
		if (GameState && Job->bCheatSet)
		{
			GameState->SetCheatNoPower(Job->bCheatBefore);
		}
		OSDevReport(*GLog, FString::Printf(TEXT("TRAIN DONE: %d of %d bases passed (docked %d)"), Passed, Checked, Job->bDocked));
		Job->Done();
	}

	/** Every 3 s: logs changes; finishes once the train has docked and undocked again, or after 4 minutes. */
	void OSDevTrainWatch(UWorld* World, TSharedRef<FOSDevTrainJob> Job)
	{
		const AFGLocomotive* Locomotive = Job->Vehicles.Num() > 0 ? Cast<AFGLocomotive>(Job->Vehicles[0].Get()) : nullptr;
		AFGTrain* Train = Locomotive ? Locomotive->GetTrain() : nullptr;
		const int32 State = Train ? static_cast<int32>(Train->GetDockingState()) : -1;
		Job->bDocked |= Train && Train->IsDocked();
		const FString Now = FString::Printf(TEXT("train docking state %d | %s"), State, *OSDevTrainCounts(*Job));
		// Also every 30 s, so the test scripts' stall check (no log change for 180 s) never fires during a slow transfer.
		if (Now != Job->LastState || FPlatformTime::Seconds() - Job->LastLogged > 30.0)
		{
			Job->LastState = Now;
			Job->LastLogged = FPlatformTime::Seconds();
			OSDevReport(*GLog, FString::Printf(TEXT("TRAIN %s"), *Now));
		}
		const bool bFinished = Job->bDocked && Train && !Train->IsDocked();
		if (bFinished || FPlatformTime::Seconds() - Job->Started > 240.0)
		{
			// The slides finish their handover up to 1 s after the transfer ends (UOSCargoSlideComponent); count after it.
			FTimerHandle FinishHandle;
			World->GetTimerManager().SetTimer(FinishHandle, FTimerDelegate::CreateWeakLambda(World, [World, Job]() { OSDevTrainFinish(World, Job); }), 1.5f, false);
			return;
		}
		FTimerHandle Handle;
		World->GetTimerManager().SetTimer(Handle, FTimerDelegate::CreateWeakLambda(World, [World, Job]() { OSDevTrainWatch(World, Job); }), 3.0f, false);
	}

	void OSDevTrainRun(UWorld* World, TSharedRef<FOSDevTrainJob> Job)
	{
		if (AFGGameState* GameState = World->GetGameState<AFGGameState>())
		{
			Job->bCheatBefore = GameState->GetCheatNoPower();
			Job->bCheatSet = true;
			GameState->SetCheatNoPower(true);
		}
		// One picture of the first slide in and one of the first slide out, with the loader holding the container between the
		// car and the base (8.4 s each way, the pull from 4.6 to 7.0 s; the shot lands ~0.5 s after its delay), from above the
		// track's far side, looking across along the base.
		UOSCargoSlideComponent::DevOnSlideStart = [World, WeakJob = TWeakPtr<FOSDevTrainJob>(Job)](UOSCargoSlideComponent* Slide, bool bOut)
		{
			const TSharedPtr<FOSDevTrainJob> Pinned = WeakJob.Pin();
			const AActor* Base = Slide ? Slide->GetOwner() : nullptr;
			if (!Pinned || !Base || Pinned->BeforeDock || (bOut ? Pinned->bShotSlideOut : Pinned->bShotSlideIn))
			{
				return;
			}
			(bOut ? Pinned->bShotSlideOut : Pinned->bShotSlideIn) = true;
			FString Directory;
			if (!FParse::Value(FCommandLine::Get(), TEXT("-OpenStationsShotDir="), Directory))
			{
				Directory = FPaths::ProjectSavedDir() / TEXT("OpenStations");
			}
			const FTransform Frame = Base->GetActorTransform();
			OSDevReport(*GLog, FString::Printf(TEXT("SLIDE shot of %s sliding %s"), *Base->GetName(), bOut ? TEXT("out") : TEXT("in")));
			// Shot index 0 = in, 1 = out: OSDevShoot takes the one at Index and stops at the end of the list.
			const FOSDevShot Shot = { Frame.TransformPosition(FVector(0.0, 560.0, 500.0)), Frame.TransformVector(FVector(-2400.0, -1600.0, 1500.0)) };
			const TArray<FOSDevShot> Shots = bOut ? TArray<FOSDevShot>{ Shot, Shot } : TArray<FOSDevShot>{ Shot };
			OSDevShoot(World, Shots, Directory, bOut ? 1 : 0, []() {}, TEXT("OpenStations_Transfer_"), bOut ? 2.2f : 5.0f);
		};
		// Cargo in: the loading-only bases' inventories, and the cars over the unloading-only bases.
		for (int32 Index = 1; Index < Job->TestedEnd(); ++Index)
		{
			AFGBuildableTrainPlatformCargo* Cargo = Cast<AFGBuildableTrainPlatformCargo>(Job->Chain[Index].Get());
			AFGFreightWagon* Car = OSDevCarOver(*Job, Cargo);
			const TSubclassOf<UFGItemDescriptor> Item = OSDevTrainItem(Cargo);
			if (!Cargo || !Car || !Item)
			{
				continue;
			}
			const bool bFluid = Cargo->GetClass()->GetName().StartsWith(TEXT("Build_OS_Fluid"));
			const int32 Amount = bFluid ? 20000 : 200;
			if (OSDevIsLoadingClass(Cargo))
			{
				Cargo->GetInventory()->AddStack(FInventoryStack(Amount, Item), true);
			}
			else
			{
				Car->GetFreightInventory()->AddStack(FInventoryStack(Amount, Item), true);
				if (Job->BeforeDock)
				{
					Car->SetCargoMeshVisibility(true);   // cargo put in by hand shows no container until the car docks
				}
			}
			Job->Before.Add(Index, { Cargo->GetInventory()->GetNumItems(Item), Car->GetFreightInventory()->GetNumItems(Item) });
		}
		OSDevReport(*GLog, FString::Printf(TEXT("TRAIN cargo in: %s"), *OSDevTrainCounts(*Job)));
		TFunction<void()> Dock = [World, Job]()
		{
			AFGLocomotive* Locomotive = Job->Vehicles.Num() > 0 ? Cast<AFGLocomotive>(Job->Vehicles[0].Get()) : nullptr;
			AFGTrain* Train = Locomotive ? Locomotive->GetTrain() : nullptr;
			AFGBuildableRailroadStation* Station = Cast<AFGBuildableRailroadStation>(Job->Chain.Num() > 0 ? Job->Chain[0].Get() : nullptr);
			if (!Train || !Station)
			{
				OSDevReport(*GLog, FString::Printf(TEXT("TRAIN DOCK FAIL: train %s, station %s"), *GetNameSafe(Train), *GetNameSafe(Station)));
				OSDevTrainFinish(World, Job);
				return;
			}
			const int32 StateBefore = static_cast<int32>(Train->GetDockingState());
			Train->Dock();
			const bool bViaDock = Train->IsDocked();
			bool bStarted = bViaDock;
			if (!bViaDock)
			{
				const bool bCanDock = Station->CanDock(Locomotive);
				bStarted = bCanDock && Station->StartDocking(Locomotive, 0.0f);
				OSDevReport(*GLog, FString::Printf(TEXT("TRAIN Dock() didn't dock (state before %d); station CanDock %d, StartDocking %d"), StateBefore,
					bCanDock, bStarted));
				if (!bStarted)
				{
					// Vanilla pairs cars with platforms by walking the platform connections from the station's output
					// connection (DockVehiclesToPlatforms); no pair = no docking. Where does the walk stop?
					FString Chain;
					UFGTrainPlatformConnection* From = Station->GetStationOutputConnection();
					Chain += FString::Printf(TEXT("station out %s"), *GetNameSafe(From));
					for (int32 Step = 0; From && Step < 12; ++Step)
					{
						UFGTrainPlatformConnection* To = From->GetConnectedTo();
						AFGBuildableTrainPlatform* Next = To ? Cast<AFGBuildableTrainPlatform>(To->GetOwner()) : nullptr;
						Chain += FString::Printf(TEXT(" -> %s of %s"), To ? *To->GetName() : TEXT("(not connected)"), *GetNameSafe(To ? To->GetOwner() : nullptr));
						From = Next ? Next->GetConnectionInOppositeDirection(To) : nullptr;
					}
					OSDevReport(*GLog, FString::Printf(TEXT("TRAIN platform chain: %s"), *Chain));
					// Every base's own ends, both directions: what each is linked to (even past where the walk stopped).
					for (const TWeakObjectPtr<AFGBuildable>& Weak : Job->Chain)
					{
						AFGBuildable* Base = Weak.Get();
						if (!Base)
						{
							continue;
						}
						FString Ends;
						TInlineComponentArray<UFGTrainPlatformConnection*> Connections(Base);
						for (const UFGTrainPlatformConnection* End : Connections)
						{
							const UFGTrainPlatformConnection* To = End ? End->GetConnectedTo() : nullptr;
							const AActor* Owner = To ? To->GetOwner() : nullptr;
							Ends += FString::Printf(TEXT(" [%s -> %s%s]"), *GetNameSafe(End), To ? *FString::Printf(TEXT("%s of %s"), *To->GetName(), *GetNameSafe(Owner)) : TEXT("(not connected)"),
								To && !Cast<AFGBuildableTrainPlatform>(Owner) ? TEXT(", NOT a platform") : TEXT(""));
						}
						OSDevReport(*GLog, FString::Printf(TEXT("TRAIN ends of %s:%s"), *Base->GetName(), *Ends));
					}
				}
			}
			else
			{
				OSDevReport(*GLog, TEXT("TRAIN docked through AFGTrain::Dock()"));
			}
			Job->Started = FPlatformTime::Seconds();
			OSDevTrainWatch(World, Job);
		};
		FTimerHandle Handle;
		World->GetTimerManager().SetTimer(Handle, FTimerDelegate::CreateWeakLambda(World, [Job, Dock]()
		{
			if (Job->BeforeDock)
			{
				Job->BeforeDock(Dock);
			}
			else
			{
				Dock();
			}
		}), 3.0f, false);
	}

	void OSDevTrainBuildNext(UWorld* World, TSharedRef<FOSDevTrainJob> Job)
	{
		const int32 Index = Job->Vehicles.Num();
		if (Index >= Job->TestedEnd())
		{
			OSDevTrainRun(World, Job);
			return;
		}
		AFGBuildable* Base = Job->Chain[Index].Get();
		const TCHAR* RecipePath = Index == 0 ? TEXT("/Game/FactoryGame/Recipes/Vehicle/Train/Recipe_Locomotive.Recipe_Locomotive_C")
			: TEXT("/Game/FactoryGame/Recipes/Vehicle/Train/Recipe_FreightWagon.Recipe_FreightWagon_C");
		TSubclassOf<UFGRecipe> Recipe = LoadClass<UFGRecipe>(nullptr, RecipePath);
		if (!Base || !Recipe)
		{
			OSDevReport(*GLog, FString::Printf(TEXT("TRAIN BUILD FAIL: base %d %s, recipe %s"), Index, *GetNameSafe(Base), RecipePath));
			OSDevTrainFinish(World, Job);
			return;
		}
		// Aim at the top of the track's collision box (135 cm above the platform's origin), from nearly above (see
		// bFromAbove; dev35's lower aim hit the box ~3.4 m early and every vehicle landed 2.9 m along +X). The locomotive
		// 1 m toward the platforms, so its back stays on the station's end of the track (dev36, dev40). The cars snap
		// to the coupler before them.
		const FVector Track = Base->GetActorLocation() + FVector(0.0, 0.0, 136.0) + (Index == 0 ? Base->GetActorForwardVector() * 100.0 : FVector::ZeroVector);
		const int32 ExtraScroll = Job->ExtraScroll;
		FOSDevAim Aim = [Track, Base, ExtraScroll](FOSDevTarget& Out)
		{
			Out.Point = Track;
			Out.Approach = Base->GetActorForwardVector();  // stand on the +X side, looking back along the track
			Out.bFromAbove = true;
			Out.ExtraScroll = ExtraScroll;
			return true;
		};
		auto OnVehicle = [World, Job, Index](AFGRailroadVehicle* Vehicle)
		{
			if (!Vehicle)
			{
				OSDevReport(*GLog, FString::Printf(TEXT("TRAIN BUILD FAIL: no vehicle over base %d"), Index));
				OSDevTrainFinish(World, Job);
				return;
			}
			// Every train that docked stood turned 180 from the station (locomotive facing away from the platforms): the
			// station collects the cars from the locomotive's rear coupling. Judged on the built vehicle; a wrong one is
			// dismantled and built again with the gun's rotation turned 180 (at most twice).
			const AFGBuildable* Station = Job->Chain.Num() > 0 ? Job->Chain[0].Get() : nullptr;
			const double Turn = Station ? FMath::Abs(FRotator::NormalizeAxis(Vehicle->GetActorRotation().Yaw - Station->GetActorRotation().Yaw)) : -1.0;
			const bool bRight = FMath::Abs(Turn - 180.0) < 1.0;
			OSDevReport(*GLog, FString::Printf(TEXT("TRAIN vehicle %d %s: turned %.0f from the station (extra scroll %d, rebuild %d)%s"), Index, *Vehicle->GetName(),
				Turn, Job->ExtraScroll, Job->Rebuilds, bRight ? TEXT("") : TEXT(" NOT the docking way round")));
			if (!bRight && Job->Rebuilds < 2)
			{
				++Job->Rebuilds;
				Job->ExtraScroll = 180;
				IFGDismantleInterface::Execute_Dismantle(Vehicle);
				OSDevTrainBuildNext(World, Job);
				return;
			}
			Job->Rebuilds = 0;
			Job->ExtraScroll = 0;
			Job->Vehicles.Add(Vehicle);
			OSDevTrainBuildNext(World, Job);
		};
		OSDevGunBuild(World, Recipe, Index == 0 ? TEXT("Locomotive") : TEXT("FreightCar"), Aim, [OnVehicle](AFGBuildable*) { OnVehicle(nullptr); }, nullptr, OnVehicle);
	}

	void OSDevTrainTest(UWorld* World, TFunction<void()> Done, const int32 MinBases = 7, TFunction<void(TFunction<void()>)> BeforeDock = nullptr)
	{
		TSharedRef<FOSDevTrainJob> Job = MakeShared<FOSDevTrainJob>();
		Job->Done = MoveTemp(Done);
		Job->BeforeDock = MoveTemp(BeforeDock);
		for (const TWeakObjectPtr<AFGBuildable>& Weak : GOSDevTrainChain)
		{
			if (Weak.IsValid())
			{
				Job->Chain.Add(Weak);
			}
		}
		if (Job->Chain.Num() < MinBases)
		{
			OSDevReport(*GLog, FString::Printf(TEXT("TRAIN SKIPPED: the chain has %d of %d bases"), Job->Chain.Num(), MinBases));
			Job->Done();
			return;
		}
		OSDevReport(*GLog, FString::Printf(TEXT("TRAIN building a locomotive and %d freight cars on chain D (its last base has none: track slack)"),
			Job->TestedEnd() - 1));
		OSDevTrainBuildNext(World, Job);
	}

	/** One line of what this machine sees (used by the client watch): pieces, links, kit sets, lights, bases, layouts. */
	FString OSDevViewState(UWorld* World)
	{
		const AGameStateBase* State = World->GetGameState();
		int32 Pieces = 0, Linked = 0, KitC = 0, KitS = 0, KitK = 0;
		TArray<AOSStationPiece*> All;
		if (UOSPieceRegistry* Registry = UOSPieceRegistry::Get(World))
		{
			Registry->GetAll(All);
		}
		for (const AOSStationPiece* Piece : All)
		{
			if (!Piece)
			{
				continue;
			}
			++Pieces;
			Linked += Piece->GetBase() ? 1 : 0;
			KitC += Piece->GetAppliedKitTag() == FName(TEXT("OSKit_C")) ? 1 : 0;
			KitS += Piece->GetAppliedKitTag() == FName(TEXT("OSKit_S")) ? 1 : 0;
			KitK += Piece->GetAppliedKitTag() == FName(TEXT("OSKit_K")) ? 1 : 0;
		}
		int32 Bases = 0, Loading = 0, Unloading = 0, LockWrong = 0;
		for (TActorIterator<AFGBuildableTrainPlatform> It(World); It; ++It)
		{
			if (!OpenStations::IsOurs(*It))
			{
				continue;
			}
			++Bases;
			const FString Class = It->GetClass()->GetName();
			const bool bLoading = Class.StartsWith(TEXT("Build_OS_FreightIn")) || Class.StartsWith(TEXT("Build_OS_FluidIn"));
			const bool bUnloading = Class.StartsWith(TEXT("Build_OS_FreightOut")) || Class.StartsWith(TEXT("Build_OS_FluidOut"));
			Loading += bLoading ? 1 : 0;
			Unloading += bUnloading ? 1 : 0;
			if (const AFGBuildableTrainPlatformCargo* Cargo = Cast<AFGBuildableTrainPlatformCargo>(*It); Cargo && (bLoading || bUnloading))
			{
				LockWrong += Cargo->GetIsInLoadMode() != bLoading ? 1 : 0;
			}
		}
		return FString::Printf(TEXT("players %d | pieces %d linked %d kitC %d kitS %d kitK %d | lights %s | bases %d loading %d unloading %d lockWrong %d"),
			State ? State->PlayerArray.Num() : 0, Pieces, Linked, KitC, KitS, KitK, *OSDevCountLights(World).Describe(), Bases, Loading, Unloading, LockWrong);
	}

	/** -OpenStationsClientWatch: every 5 s, logs the view when it changed (and every 60 s anyway). */
	void OSDevClientWatch(UWorld* World)
	{
		TSharedRef<TPair<FString, double>> Last = MakeShared<TPair<FString, double>>(FString(), 0.0);
		FTimerHandle Handle;
		World->GetTimerManager().SetTimer(Handle, FTimerDelegate::CreateWeakLambda(World, [World, Last]()
		{
			const FString Now = OSDevViewState(World);
			const double Time = FPlatformTime::Seconds();
			if (Now != Last->Key || Time - Last->Value > 60.0)
			{
				Last->Key = Now;
				Last->Value = Time;
				UE_LOG(LogOpenStations, Log, TEXT("[OSClient] %s"), *Now);
			}
		}), 5.0f, true, 5.0f);
		UE_LOG(LogOpenStations, Log, TEXT("[OSClient] watch started (net mode %d)"), static_cast<int32>(World->GetNetMode()));
	}

	/** Multiplayer tests: moves every non-local player onto the pad near a point, so the whole showcase is relevant to them. */
	void OSDevBringPlayers(UWorld* World, const FVector& Near)
	{
		int32 Moved = 0;
		for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It)
		{
			APlayerController* Controller = It->Get();
			APawn* Pawn = Controller && !Controller->IsLocalController() ? Controller->GetPawn() : nullptr;
			if (Pawn && Pawn->TeleportTo(Near + FVector(0.0, 300.0 * (Moved + 1), 0.0), Pawn->GetActorRotation()))
			{
				++Moved;
			}
		}
		if (Moved > 0)
		{
			OSDevReport(*GLog, FString::Printf(TEXT("Showcase: moved %d joined player(s) onto the pad"), Moved));
		}
	}

	/** -OpenStationsShowcaseSave=<name>: saves the world, then calls Done (whether or not the save worked). */
	void OSDevSaveIfAsked(UWorld* World, TFunction<void()> Done)
	{
		FString SaveName;
		UFGSaveSession* Session = UFGSaveSession::Get(World);
		if (!FParse::Value(FCommandLine::Get(), TEXT("-OpenStationsShowcaseSave="), SaveName) || SaveName.IsEmpty() || !Session)
		{
			Done();
			return;
		}
		OSDevReport(*GLog, FString::Printf(TEXT("Showcase: saving as %s"), *SaveName));
		Session->SaveGame(SaveName, FOnSaveGameComplete::CreateLambda([SaveName, Done](bool bSuccess, const FText& Error, void*)
		{
			OSDevReport(*GLog, FString::Printf(TEXT("SHOWCASE SAVED %s: %s %s"), *SaveName, bSuccess ? TEXT("OK") : TEXT("FAILED"), *Error.ToString()));
			Done();
		}), nullptr);
	}

	/**
	 * DISMANTLE: asks every train platform for its dismantle children the way the dismantle gun does (Execute_ ->
	 * ProcessEvent -> execGetChildDismantleActors -> our hook), which crashed rel010 on any platform. Our bases must list
	 * exactly their gantries and those gantries' children; vanilla platforms get none of our pieces.
	 */
	void OSDevDismantleCheck(UWorld* World)
	{
		const UOSPieceRegistry* Registry = UOSPieceRegistry::Get(World);
		int32 Checked = 0;
		int32 Passed = 0;
		for (TActorIterator<AFGBuildableTrainPlatform> It(World); It; ++It)
		{
			AFGBuildableTrainPlatform* Base = *It;
			TArray<AActor*> Children;
			IFGDismantleInterface::Execute_GetChildDismantleActors(Base, Children);
			TSet<AActor*> Want;
			if (OpenStations::IsOurs(Base) && Registry)
			{
				TArray<AOSStationPiece*> Gantries;
				Registry->GetGantriesOn(Base, Gantries);
				for (AOSStationPiece* Gantry : Gantries)
				{
					Want.Add(Gantry);
					TArray<AOSStationPiece*> Pieces;
					Registry->GetChildrenOf(Gantry, Pieces);
					for (AOSStationPiece* Piece : Pieces)
					{
						Want.Add(Piece);
					}
				}
			}
			TSet<AActor*> Got;
			for (AActor* Child : Children)
			{
				if (Cast<AOSStationPiece>(Child))
				{
					Got.Add(Child);
				}
			}
			const bool bPass = Got.Num() == Want.Num() && Got.Includes(Want);
			++Checked;
			Passed += bPass ? 1 : 0;
			OSDevReport(*GLog, FString::Printf(TEXT("DISMANTLE %s %s at %p: %d child actor(s), %d of ours (wanted %d)"),
				*Base->GetName(), bPass ? TEXT("PASS") : TEXT("FAIL"), Base, Children.Num(), Got.Num(), Want.Num()));
		}
		OSDevReport(*GLog, FString::Printf(TEXT("DISMANTLE DONE: %d of %d platforms passed"), Passed, Checked));
	}

	/**
	 * PARTS: every visible primitive of one base per class (ours), with its box in base space and whether the player's
	 * capsule collides with it. Finds visible parts with no collision, which players walk into (as on the
	 * inner and outer sides of freight and fluid bases).
	 */
	void OSDevPartsCheck(UWorld* World)
	{
		TSet<const UClass*> Seen;
		TArray<FString> ControlDrawn;   // hidden parts the outline draws without our tag
		for (TActorIterator<AFGBuildableTrainPlatform> It(World); It; ++It)
		{
			AFGBuildableTrainPlatform* Base = *It;
			if (!OpenStations::IsOurs(Base) || Seen.Contains(Base->GetClass()))
			{
				continue;
			}
			Seen.Add(Base->GetClass());
			const FTransform BaseTransform = Base->GetActorTransform();
			TInlineComponentArray<UPrimitiveComponent*> Parts(Base);
			for (const UPrimitiveComponent* Part : Parts)
			{
				// Hidden mesh components too (marked HIDDEN): the dismantle outline draws some hidden parts of a station
				// base (pieces floating beside the track, one per base).
				const bool bShown = Part && Part->GetVisibleFlag() && !Part->bHiddenInGame;
				if (!Part || !Part->IsRegistered() || (!bShown && !Part->IsA<UMeshComponent>()))
				{
					continue;
				}
				FBox Local(ForceInit);
				const FBox Own = Part->CalcBounds(FTransform::Identity).GetBox();
				FVector Corners[8];
				Own.GetVertices(Corners);
				for (const FVector& Corner : Corners)
				{
					Local += BaseTransform.InverseTransformPosition(Part->GetComponentTransform().TransformPosition(Corner));
				}
				const UStaticMeshComponent* Mesh = Cast<UStaticMeshComponent>(Part);
				OSDevReport(*GLog, FString::Printf(TEXT("PARTS %s %s%s (%s, %s): collision %d, pawn %d, attached to %s, X %.0f..%.0f Y %.0f..%.0f Z %.0f..%.0f"),
					*Base->GetClass()->GetName(), bShown ? TEXT("") : TEXT("HIDDEN "), *Part->GetName(), *Part->GetClass()->GetName(),
					Mesh ? *GetNameSafe(Mesh->GetStaticMesh()) : TEXT("-"),
					(int32)Part->GetCollisionEnabled(), (int32)Part->GetCollisionResponseToChannel(ECC_Pawn), *GetNameSafe(Part->GetAttachParent()),
					Local.Min.X, Local.Max.X, Local.Min.Y, Local.Max.Y, Local.Min.Z, Local.Max.Z));
			}
			// What the dismantle outline really draws: open it the way the dismantle gun does, look, close it. Visible parts
			// are highlighted directly (custom depth); proxies, named after the components they copy, must not copy hidden
			// parts (KeepHiddenPartsOutOfOutline). Then once more without our tag, as the control: if no hidden part shows up
			// on any class that way either, the first look proves nothing (dev55: 0 proxies everywhere).
			if (UFGOutlineComponent* Outline = UFGOutlineComponent::Get(World))
			{
				bool bState = false;
				TArray<FString> Lit;
				TArray<FString> HiddenDrawn;
				auto Look = [&]()
				{
					Lit.Reset();
					HiddenDrawn.Reset();
					Outline->ShowOutline(Base, EOutlineColor::OC_DISMANTLE);
					const FActorOutlineState* State = Outline->GetImmutableOutlineStateForActor(Base);
					bState = State != nullptr;
					for (const UPrimitiveComponent* Part : Parts)
					{
						if (!Part)
						{
							continue;
						}
						const bool bShown = Part->GetVisibleFlag() && !Part->bHiddenInGame;
						if (bShown && Part->bRenderCustomDepth)
						{
							Lit.Add(Part->GetName());
						}
						if (!bShown && State && State->OutlineProxies.Contains(Part->GetFName()))
						{
							HiddenDrawn.Add(Part->GetName());
						}
					}
					Outline->HideOutline(Base);
				};
				Look();
				OSDevReport(*GLog, FString::Printf(TEXT("PARTS %s outline: %s, lit: %s; hidden parts drawn: %s"), *Base->GetClass()->GetName(),
					!bState ? TEXT("FAIL (no outline state)") : HiddenDrawn.Num() > 0 ? TEXT("FAIL (hidden parts)") : !Lit.Contains(TEXT("Deck")) ? TEXT("FAIL (deck not lit)") : TEXT("OK"),
					*FString::Join(Lit, TEXT(", ")), *FString::Join(HiddenDrawn, TEXT(", "))));

				static const FName OutlineIgnore(TEXT("OutlineIgnore"));
				TArray<UPrimitiveComponent*> Untagged;
				for (UPrimitiveComponent* Part : Parts)
				{
					if (Part && Part->ComponentTags.Remove(OutlineIgnore) > 0)
					{
						Untagged.Add(Part);
					}
				}
				Look();
				for (UPrimitiveComponent* Part : Untagged)
				{
					Part->ComponentTags.Add(OutlineIgnore);
				}
				for (const FString& Name : HiddenDrawn)
				{
					ControlDrawn.Add(FString::Printf(TEXT("%s.%s"), *Base->GetClass()->GetName(), *Name));
				}
			}
			else
			{
				OSDevReport(*GLog, FString::Printf(TEXT("PARTS %s outline: no outline component"), *Base->GetClass()->GetName()));
			}
			// The building's own meshes as lightweight instances (not components); the dismantle outline may draw these.
			// Read through reflection: FInstanceHandleArray and FInstanceData live in the AbstractInstance module, which this
			// module doesn't link (dev54 failed to link on GetLightweightInstanceHandles' temporary), so nothing here may own
			// a copy of either.
			const UObject* InstanceData = Base->GetLightweightInstanceData();
			const FArrayProperty* InstancesProp = InstanceData ? FindFProperty<FArrayProperty>(InstanceData->GetClass(), TEXT("Instances")) : nullptr;
			const FStructProperty* EntryProp = InstancesProp ? CastField<FStructProperty>(InstancesProp->Inner) : nullptr;
			const FObjectPropertyBase* MeshProp = EntryProp ? FindFProperty<FObjectPropertyBase>(EntryProp->Struct, TEXT("StaticMesh")) : nullptr;
			const FStructProperty* TransformProp = EntryProp ? FindFProperty<FStructProperty>(EntryProp->Struct, TEXT("RelativeTransform")) : nullptr;
			if (!MeshProp || !TransformProp || TransformProp->Struct != TBaseStructure<FTransform>::Get())
			{
				OSDevReport(*GLog, FString::Printf(TEXT("PARTS %s instances: instance data %s (not readable)"), *Base->GetClass()->GetName(),
					*GetNameSafe(InstanceData)));
				continue;
			}
			FScriptArrayHelper Entries(InstancesProp, InstancesProp->ContainerPtrToValuePtr<void>(InstanceData));
			OSDevReport(*GLog, FString::Printf(TEXT("PARTS %s instances: %d in %s"), *Base->GetClass()->GetName(), Entries.Num(), *GetNameSafe(InstanceData)));
			for (int32 Index = 0; Index < Entries.Num(); ++Index)
			{
				const uint8* Entry = Entries.GetRawPtr(Index);
				const UStaticMesh* InstanceMesh = Cast<UStaticMesh>(MeshProp->GetObjectPropertyValue_InContainer(Entry));
				const FTransform& Relative = *TransformProp->ContainerPtrToValuePtr<FTransform>(Entry);
				const FBox Box = InstanceMesh ? InstanceMesh->GetBoundingBox().TransformBy(Relative) : FBox(ForceInit);
				OSDevReport(*GLog, FString::Printf(TEXT("PARTS %s instance %d (%s): X %.0f..%.0f Y %.0f..%.0f Z %.0f..%.0f"), *Base->GetClass()->GetName(),
					Index, *GetNameSafe(InstanceMesh), Box.Min.X, Box.Max.X, Box.Min.Y, Box.Max.Y, Box.Min.Z, Box.Max.Z));
			}
		}
		OSDevReport(*GLog, FString::Printf(TEXT("PARTS outline control: %s, drawn without the tag: %s"),
			ControlDrawn.Num() > 0 ? TEXT("OK") : TEXT("FAIL (the outline check proves nothing)"), *FString::Join(ControlDrawn, TEXT(", "))));
		OSDevReport(*GLog, FString::Printf(TEXT("PARTS DONE: %d base classes"), Seen.Num()));
	}

	void OSDevShowcase(UWorld* World)
	{
		// Multiplayer tests: wait for the other players first, so they see every piece being built.
		int32 Wanted = 1;
		FParse::Value(FCommandLine::Get(), TEXT("-OpenStationsShowcasePlayers="), Wanted);
		const AGameStateBase* State = World->GetGameState();
		const int32 Have = State ? State->PlayerArray.Num() : 0;
		static double WaitStarted = 0.0;
		if (WaitStarted == 0.0)
		{
			WaitStarted = FPlatformTime::Seconds();
		}
		if (Have < Wanted && FPlatformTime::Seconds() - WaitStarted < 300.0)
		{
			UE_LOG(LogOpenStations, Log, TEXT("[Dev] Showcase: waiting for %d players (have %d)"), Wanted, Have);
			FTimerHandle Wait;
			World->GetTimerManager().SetTimer(Wait, FTimerDelegate::CreateWeakLambda(World, [World]() { OSDevShowcase(World); }), 2.0f, false);
			return;
		}
		OSDevReport(*GLog, FString::Printf(TEXT("Showcase: starting with %d player(s) (%d wanted)"), Have, Wanted));
		FOutputDevice& Ar = *GLog;
		OSDevReport(Ar, TEXT("Showcase: unlocking vanilla trains"));
		OSDevUnlockTrains(World, Ar);
		FTimerHandle Handle;
		World->GetTimerManager().SetTimer(Handle, FTimerDelegate::CreateWeakLambda(World, [World]()
		{
			OSDevStatus(World, *GLog); // Unlocks should have been granted by now (next-tick grant after the recipe broadcast).
			OSDevPlaceAll(World, [World](const TArray<FOSDevShot>& Focus)
			{
				// Let the new pieces resolve their links (next tick) before the status dump.
				FTimerHandle After;
				World->GetTimerManager().SetTimer(After, FTimerDelegate::CreateWeakLambda(World, [World, Focus]()
				{
					OSDevStatus(World, *GLog);
					if (Focus.Num() > 0)
					{
						OSDevBringPlayers(World, Focus[0].Target + FVector(0.0, 0.0, 300.0));
					}
					FString Directory;
					if (!FParse::Value(FCommandLine::Get(), TEXT("-OpenStationsShotDir="), Directory))
					{
						Directory = FPaths::ProjectSavedDir() / TEXT("OpenStations");
					}
					OSDevShoot(World, Focus, Directory, 0, [World, Focus, Directory]()
					{
						OSDevDismantleCheck(World);
						OSDevPartsCheck(World);
						OSDevTrainTest(World, [World, Focus, Directory]()
						{
							OSDevLightsTest(World, Focus, Directory, [World]()
							{
								OSDevSaveIfAsked(World, []()
								{
									UE_LOG(LogOpenStations, Log, TEXT("OPENSTATIONS SHOWCASE DONE"));
								});
							});
						});
					});
				}), 3.0f, false);
			}, true);
		}), 3.0f, false);
	}

	// ---- The loader film (-OpenStationsDevFilm): JPG frames of the cargo loader at work, for a video ----

	constexpr int32 OSDevFilmRate = 30;

	/** One clip being recorded. */
	struct FOSDevFilmClip
	{
		FString Directory;
		int32 Wanted = 0;
		int32 Saved = 0;
		int32 Failed = 0;
		FDelegateHandle Captured;
		bool bFixedBefore = false;
		float RateBefore = 0.0f;
		FDelegateHandle Ticked;
		double Started = 0.0;
	};

	/**
	 * Records Seconds of game time, one frame per game frame with the clock stepping 1/30 s per frame however long a frame
	 * takes to save, into <Directory>/frame_0000.jpg... Engine screenshots without UI (they work off-screen), taken over
	 * before they become PNG files. Then puts the clock back, logs "FILM <clip>" and calls Done.
	 */
	void OSDevFilmRecord(UWorld* World, const FString& Directory, const double Seconds, TFunction<void()> Done)
	{
		TSharedRef<FOSDevFilmClip> Clip = MakeShared<FOSDevFilmClip>();
		Clip->Directory = Directory;
		Clip->Wanted = FMath::RoundToInt(Seconds * OSDevFilmRate);
		Clip->Started = FPlatformTime::Seconds();
		Clip->bFixedBefore = GEngine->bUseFixedFrameRate;
		Clip->RateBefore = GEngine->FixedFrameRate;
		// The use trace follows the camera. After the actors' tick (which may show an outline again) and before the frame is drawn.
		Clip->Ticked = FWorldDelegates::OnWorldPostActorTick.AddLambda([WeakWorld = TWeakObjectPtr<UWorld>(World)](UWorld* Ticked, ELevelTick, float)
		{
			if (Ticked == WeakWorld.Get())
			{
				OSDevHideOutlines(Ticked);
			}
		});
		GEngine->bUseFixedFrameRate = true;
		GEngine->FixedFrameRate = OSDevFilmRate;
		Clip->Captured = UGameViewportClient::OnScreenshotCaptured().AddLambda([Clip](int32 Width, int32 Height, const TArray<FColor>& Colors)
		{
			if (Clip->Saved + Clip->Failed >= Clip->Wanted)
			{
				return;
			}
			IImageWrapperModule* Module = FModuleManager::LoadModulePtr<IImageWrapperModule>(TEXT("ImageWrapper"));
			const TSharedPtr<IImageWrapper> Image = Module ? Module->CreateImageWrapper(EImageFormat::JPEG) : nullptr;
			const FString File = FPaths::Combine(Clip->Directory, FString::Printf(TEXT("frame_%04d.jpg"), Clip->Saved));
			const bool bSaved = Image && Image->SetRaw(Colors.GetData(), int64(Colors.Num()) * sizeof(FColor), Width, Height, ERGBFormat::BGRA, 8)
				&& FFileHelper::SaveArrayToFile(Image->GetCompressed(92), *File);
			++(bSaved ? Clip->Saved : Clip->Failed);
		});
		FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([WeakWorld = TWeakObjectPtr<UWorld>(World), Clip, Done](float)
		{
			UWorld* Here = WeakWorld.Get();
			if (Here && Clip->Saved + Clip->Failed < Clip->Wanted && FPlatformTime::Seconds() - Clip->Started < 180.0)
			{
				if (!FScreenshotRequest::IsScreenshotRequested())
				{
					FScreenshotRequest::RequestScreenshot(FPaths::Combine(Clip->Directory, TEXT("unused.png")), false, false);
				}
				return true;
			}
			UGameViewportClient::OnScreenshotCaptured().Remove(Clip->Captured);
			FWorldDelegates::OnWorldPostActorTick.Remove(Clip->Ticked);
			GEngine->bUseFixedFrameRate = Clip->bFixedBefore;
			GEngine->FixedFrameRate = Clip->RateBefore;
			OSDevReport(*GLog, FString::Printf(TEXT("FILM %s %s: %d of %d frames (%d failed) in %.0f s"), *FPaths::GetCleanFilename(Clip->Directory),
				Clip->Saved == Clip->Wanted ? TEXT("PASS") : TEXT("FAIL"), Clip->Saved, Clip->Wanted, Clip->Failed, FPlatformTime::Seconds() - Clip->Started));
			if (Here)
			{
				Done();
			}
			return false;
		}));
	}

	/** A steady view of one cargo base from over the far side of its track: the box with its shutter, the car, its stakes. */
	/** Points the film camera at Base (with Also: at the middle between the two, for the crane film). */
	void OSDevFilmLookAt(UWorld* World, const AFGBuildable* Base, TSharedRef<TWeakObjectPtr<ACameraActor>> Camera, const AFGBuildable* Also = nullptr)
	{
		APlayerController* Controller = World->GetFirstPlayerController();
		if (ACameraActor* Old = Camera->Get())
		{
			if (Controller && Controller->GetPawn())
			{
				Controller->SetViewTargetWithBlend(Controller->GetPawn(), 0.0f);
			}
			Old->Destroy();
		}
		if (!Controller || !Base)
		{
			return;
		}
		FTransform Frame = Base->GetActorTransform();
		if (Also)
		{
			Frame.SetLocation((Base->GetActorLocation() + Also->GetActorLocation()) / 2.0);
		}
		// -OpenStationsFilmHeadOn: from across the track, straight at the base's middle, just over the car's container (top
		// Z 740) so the arms show; else the angled view from the side. The crane film: from further across the track, both
		// bases and the whole crane (container on the car at Z ~150 to the trolley at ~1900) in the picture.
		const bool bHeadOn = FParse::Param(FCommandLine::Get(), TEXT("OpenStationsFilmHeadOn"));
		const bool bCrane = FParse::Param(FCommandLine::Get(), TEXT("OpenStationsFilmCrane"));
		const FVector Eye = Frame.TransformPosition(bCrane ? FVector(0.0, -2900.0, 1150.0) : bHeadOn ? FVector(0.0, -1400.0, 950.0) : FVector(1000.0, -950.0, 1050.0));
		const FVector Target = Frame.TransformPosition(bCrane ? FVector(0.0, 300.0, 1000.0) : bHeadOn ? FVector(0.0, 400.0, 650.0) : FVector(30.0, 220.0, 460.0));
		ACameraActor* New = World->SpawnActor<ACameraActor>(Eye, (Target - Eye).Rotation());
		if (New)
		{
			New->GetCameraComponent()->SetFieldOfView(74.0f);
			Controller->SetViewTargetWithBlend(New, 0.0f);
			*Camera = New;
		}
	}

	/** One train over Chain (a station, an unloading base, a loading base and one more for track slack), two clips:
	 * <Prefix>-unload and <Prefix>-load. */
	void OSDevFilmTrain(UWorld* World, const TArray<AFGBuildable*>& Chain, const FString& Directory, const FString& Prefix, TFunction<void()> Next)
	{
		GOSDevTrainChain.Reset();
		for (AFGBuildable* Base : Chain)
		{
			GOSDevTrainChain.Add(Base);
		}
		// 0: not started, 1: filming, 2: both clips done.
		TSharedRef<int32> Stage = MakeShared<int32>(0);
		TSharedRef<TWeakObjectPtr<ACameraActor>> Camera = MakeShared<TWeakObjectPtr<ACameraActor>>();
		const auto After = [World](float Delay, TFunction<void()> What)
		{
			FTimerHandle Handle;
			World->GetTimerManager().SetTimer(Handle, FTimerDelegate::CreateWeakLambda(World, [What]() { What(); }), Delay, false);
		};
		auto BeforeDock = [World, Chain, Directory, Prefix, Stage, Camera, After](TFunction<void()> Dock)
		{
			*Stage = 1;
			if (AFGCharacterPlayer* Player = OSDevFirstPlayer(World))
			{
				if (Player->IsBuildGunEquipped())
				{
					Player->ToggleBuildGun();
				}
				// Out of the picture: behind the camera, further along the track's far side.
				Player->TeleportTo(Chain[1]->GetActorTransform().TransformPosition(FVector(5500.0, -1500.0, 300.0)), FRotator::ZeroRotator);
			}
			if (FParse::Param(FCommandLine::Get(), TEXT("OpenStationsFilmCrane")))
			{
				// Both bases' cranes at once (they run together): one clip of the whole 27 s transfer and the way home.
				OSDevFilmLookAt(World, Chain[1], Camera, Chain[2]);
				After(5.0f, [World, Directory, Prefix, Stage, Camera, After, Dock]()
				{
					OSDevFilmRecord(World, FPaths::Combine(Directory, Prefix + TEXT("-crane")), 31.0, [World, Stage, Camera]()
					{
						OSDevFilmLookAt(World, nullptr, Camera);
						*Stage = 2;
					});
					After(1.0f, [Dock]() { Dock(); });
				});
				return;
			}
			OSDevFilmLookAt(World, Chain[1], Camera);
			// 5 s for the new view to settle; then film, and dock 1 s into it. The way in takes the first 8.4 s of the 27 s
			// transfer and the way out the last 8.4 s.
			After(5.0f, [World, Chain, Directory, Prefix, Stage, Camera, After, Dock]()
			{
				OSDevFilmRecord(World, FPaths::Combine(Directory, Prefix + TEXT("-unload")), 10.6, [World, Chain, Camera]() { OSDevFilmLookAt(World, Chain[2], Camera); });
				After(1.0f, [World, Directory, Prefix, Stage, Camera, After, Dock]()
				{
					Dock();
					After(17.6f, [World, Directory, Prefix, Stage, Camera]()
					{
						OSDevFilmRecord(World, FPaths::Combine(Directory, Prefix + TEXT("-load")), 10.8, [World, Stage, Camera]()
						{
							OSDevFilmLookAt(World, nullptr, Camera);
							*Stage = 2;
						});
					});
				});
			});
		};
		// The train test ends once the train has undocked; the last clip may still be running then.
		OSDevTrainTest(World, [World, Prefix, Stage, Next]()
		{
			if (*Stage == 0)
			{
				OSDevReport(*GLog, FString::Printf(TEXT("FILM %s FAIL: the train never got to docking"), *Prefix));
				Next();
				return;
			}
			TSharedRef<FTimerHandle> Poll = MakeShared<FTimerHandle>();
			World->GetTimerManager().SetTimer(*Poll, FTimerDelegate::CreateWeakLambda(World, [World, Stage, Next, Poll]()
			{
				if (*Stage == 2)
				{
					const TFunction<void()> Go = Next;   // clearing the timer destroys this lambda
					World->GetTimerManager().ClearTimer(*Poll);
					Go();
				}
			}), 0.5f, true);
		}, 4, BeforeDock);
	}

	void OSDevFilm(UWorld* World)
	{
		FString Directory;
		if (!FParse::Value(FCommandLine::Get(), TEXT("-OpenStationsFilmDir="), Directory))
		{
			Directory = FPaths::ProjectSavedDir() / TEXT("OpenStationsFilm");
		}
		OSDevReport(*GLog, FString::Printf(TEXT("FILM into %s"), *Directory));
		OSDevUnlockTrains(World, *GLog);
		FTimerHandle Handle;
		World->GetTimerManager().SetTimer(Handle, FTimerDelegate::CreateWeakLambda(World, [World, Directory]()
		{
			AFGCharacterPlayer* Player = OSDevFirstPlayer(World);
			if (!Player)
			{
				OSDevReport(*GLog, TEXT("FILM FAIL: no player"));
				UE_LOG(LogOpenStations, Log, TEXT("OPENSTATIONS FILM DONE"));
				return;
			}
			// Late morning, on the showcase's pad (OSDevPlaceAll); the two chains where it has A and B.
			if (AFGTimeOfDaySubsystem* Time = AFGTimeOfDaySubsystem::Get(World))
			{
				Time->SetDaySeconds(39600.0f);
			}
			const FVector Origin(-81600.0, 217477.0, 11492.0);
			OSDevSpawnPad(World, Origin + FVector(4000.0, 4000.0, 0.0), 22, 21);
			Player->TeleportTo(Origin + FVector(4000.0, 4000.0, 300.0), FRotator::ZeroRotator);
			TSharedRef<FOSDevPlan> Plan = MakeShared<FOSDevPlan>();
			const auto BuildChain = [World, Plan](const FVector& At, std::initializer_list<const TCHAR*> Pieces)
			{
				TSharedRef<TArray<AFGBuildable*>> Chain = MakeShared<TArray<AFGBuildable*>>();
				for (const TCHAR* Piece : Pieces)
				{
					const FOSDevAim Aim = Chain->Num() == 0 && Piece == *Pieces.begin() ? OSDevPointAimAt(At)
						: OSDevAfterAim([Chain]() { return Chain->Num() > 0 ? Chain->Last() : nullptr; });
					Plan->Steps.Add([World, Chain, Aim, Name = FString(Piece)](TFunction<void()> Next)
					{
						TSubclassOf<UFGRecipe> Recipe = OSDevFindPieceRecipe(Name);
						TSubclassOf<UFGHologramBuildModeDescriptor> Mode;
						if (!Recipe)
						{
							OSDevFindLayoutBuild(Name, Recipe, Mode);
						}
						OSDevGunBuild(World, Recipe, Name, Aim, [Chain, Next](AFGBuildable* Built)
						{
							if (Built)
							{
								Chain->Add(Built);
							}
							Next();
						}, Mode);
					});
				}
				return Chain;
			};
			const TSharedRef<TArray<AFGBuildable*>> Freight = BuildChain(Origin + FVector(0.0, 0.0, 60.0),
				{ TEXT("Station"), TEXT("FreightOut"), TEXT("FreightIn"), TEXT("FreightInBelow") });
			const TSharedRef<TArray<AFGBuildable*>> Fluid = BuildChain(Origin + FVector(0.0, 5000.0, 60.0),
				{ TEXT("Station"), TEXT("FluidOut"), TEXT("FluidIn"), TEXT("FluidInBelow") });
			// -OpenStationsFilmCrane: crane gantries on both filmed bases of each chain.
			if (FParse::Param(FCommandLine::Get(), TEXT("OpenStationsFilmCrane")))
			{
				for (const TPair<TSharedRef<TArray<AFGBuildable*>>, const TCHAR*>& Entry :
					{ TPair<TSharedRef<TArray<AFGBuildable*>>, const TCHAR*>(Freight, TEXT("Gantry_Freight")), TPair<TSharedRef<TArray<AFGBuildable*>>, const TCHAR*>(Fluid, TEXT("Gantry_Fluid")) })
				{
					for (const int32 Index : { 1, 2 })
					{
						Plan->Steps.Add([World, Chain = Entry.Key, Name = FString(Entry.Value), Index](TFunction<void()> Next)
						{
							const FOSDevAim Aim = OSDevSlotAim([Chain, Index]() { return Chain->IsValidIndex(Index) ? (*Chain)[Index] : nullptr; },
								UOSAttach_BaseGantrySlot::StaticClass(), 0);
							OSDevGunBuild(World, OSDevFindPieceRecipe(Name), Name, Aim, [Next](AFGBuildable*) { Next(); });
						});
					}
				}
			}
			Plan->OnFinished = [World, Directory, Freight, Fluid](const TArray<FOSDevShot>&)
			{
				OSDevFilmTrain(World, *Freight, Directory, TEXT("freight"), [World, Directory, Fluid]()
				{
					OSDevFilmTrain(World, *Fluid, Directory, TEXT("fluid"), []()
					{
						UE_LOG(LogOpenStations, Log, TEXT("OPENSTATIONS FILM DONE"));
					});
				});
			};
			OSDevRunPlan(World, Plan);
		}), 3.0f, false);
	}

	TArray<IConsoleObject*> GOSDevCommands;
}

void OpenStations::Dev::Install()
{
	IConsoleManager& Console = IConsoleManager::Get();
	GOSDevCommands.Add(Console.RegisterConsoleCommand(TEXT("OpenStations.Dev.Status"), TEXT("Open Stations: unlock state and every buildable with its connections"),
		FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateLambda([](const TArray<FString>&, UWorld* World, FOutputDevice& Ar)
		{
			if (OSDevIsServer(World, Ar)) { OSDevStatus(World, Ar); }
		})));
	GOSDevCommands.Add(Console.RegisterConsoleCommand(TEXT("OpenStations.Dev.UnlockTrains"), TEXT("Open Stations: purchase the vanilla train schematics"),
		FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateLambda([](const TArray<FString>&, UWorld* World, FOutputDevice& Ar)
		{
			if (OSDevIsServer(World, Ar)) { OSDevUnlockTrains(World, Ar); }
		})));
	GOSDevCommands.Add(Console.RegisterConsoleCommand(TEXT("OpenStations.Dev.Place"), TEXT("Open Stations: OpenStations.Dev.Place <base, e.g. Station, FreightInUp, FluidOutBelow (OpenStations::BasePieces)>"),
		FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World, FOutputDevice& Ar)
		{
			if (Args.Num() != 1 || !OSDevIsServer(World, Ar)) { OSDevReport(Ar, TEXT("Usage: OpenStations.Dev.Place <Piece> (bases only; pieces are placed by PlaceAll)")); return; }
			AFGCharacterPlayer* Player = OSDevFirstPlayer(World);
			if (!Player) { OSDevReport(Ar, TEXT("No player")); return; }
			const FVector Forward = FRotator(0, Player->GetActorRotation().Yaw, 0).Vector();
			TSubclassOf<UFGRecipe> Recipe = OSDevFindPieceRecipe(Args[0]);
			TSubclassOf<UFGHologramBuildModeDescriptor> Mode;
			if (!Recipe)
			{
				OSDevFindLayoutBuild(Args[0], Recipe, Mode);  // a loading-only or unloading-only layout: menu recipe + build mode
			}
			OSDevGunBuild(World, Recipe, Args[0], OSDevPointAimAt(Player->GetActorLocation() + Forward * 4000.0), [](AFGBuildable* Built)
			{
				if (Built)
				{
					OSDevDescribeBuildable(Built, *GLog);
				}
			}, Mode);
		})));
	GOSDevCommands.Add(Console.RegisterConsoleCommand(TEXT("OpenStations.Dev.PlaceAll"), TEXT("Open Stations: every base side by side plus a docked chain with pieces"),
		FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateLambda([](const TArray<FString>&, UWorld* World, FOutputDevice& Ar)
		{
			if (!OSDevIsServer(World, Ar)) { return; }
			OSDevPlaceAll(World, [World](const TArray<FOSDevShot>&) { OSDevStatus(World, *GLog); });
		})));
	GOSDevCommands.Add(Console.RegisterConsoleCommand(TEXT("OpenStations.Dev.Dismantle"), TEXT("Open Stations: DISMANTLE check on every train platform (the dismantle gun's child list)"),
		FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateLambda([](const TArray<FString>&, UWorld* World, FOutputDevice& Ar)
		{
			if (OSDevIsServer(World, Ar)) { OSDevDismantleCheck(World); }
		})));
	GOSDevCommands.Add(Console.RegisterConsoleCommand(TEXT("OpenStations.Dev.Parts"), TEXT("Open Stations: PARTS list (visible parts, base-space boxes, collision) of one base per class"),
		FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateLambda([](const TArray<FString>&, UWorld* World, FOutputDevice& Ar)
		{
			OSDevPartsCheck(World);
		})));
	GOSDevCommands.Add(Console.RegisterConsoleCommand(TEXT("OpenStations.Dev.Lights"), TEXT("Open Stations: OpenStations.Dev.Lights [night 0|1] [nopower 0|1], then logs LIGHTS server: <counts>"),
		FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World, FOutputDevice& Ar)
		{
			if (!OSDevIsServer(World, Ar)) { return; }
			AFGTimeOfDaySubsystem* Time = AFGTimeOfDaySubsystem::Get(World);
			AFGGameState* GameState = World->GetGameState<AFGGameState>();
			if (Args.Num() >= 1 && Time)
			{
				Time->SetDaySeconds(FCString::Atoi(*Args[0]) != 0 ? 0.0f : 43200.0f);  // midnight or noon
			}
			if (Args.Num() >= 2 && GameState)
			{
				GameState->SetCheatNoPower(FCString::Atoi(*Args[1]) != 0);
			}
			OSDevReport(Ar, FString::Printf(TEXT("LIGHTS server set: night %d, no-power cheat %d; counting in 4.5 s"), Time && Time->IsNight(),
				GameState && GameState->GetCheatNoPower()));
			FTimerHandle Handle;
			World->GetTimerManager().SetTimer(Handle, FTimerDelegate::CreateWeakLambda(World, [World]()
			{
				OSDevReport(*GLog, FString::Printf(TEXT("LIGHTS server: %s"), *OSDevViewState(World)));
			}), 4.5f, false);
		})));
	UE_LOG(LogOpenStations, Log, TEXT("Development commands installed (OpenStations.Dev.*)"));
}

void OpenStations::Dev::OnClientWorldReady(UWorld* World)
{
	if (World && World->GetNetMode() == NM_Client && FParse::Param(FCommandLine::Get(), TEXT("OpenStationsClientWatch")))
	{
		OSDevClientWatch(World);
	}
}

void OpenStations::Dev::OnWorldReady(UWorld* World)
{
	if (World && World->GetNetMode() != NM_Client && FParse::Param(FCommandLine::Get(), TEXT("OpenStationsDevStatusAfterLoad")))
	{
		// Converter tests: once the loaded save has settled, dump every Open Stations buildable and take one
		// screenshot from the player's own view.
		FTimerHandle StatusHandle;
		World->GetTimerManager().SetTimer(StatusHandle, FTimerDelegate::CreateWeakLambda(World, [World]()
		{
			OSDevStatus(World, *GLog);
			FString Directory;
			if (!FParse::Value(FCommandLine::Get(), TEXT("-OpenStationsShotDir="), Directory))
			{
				Directory = FPaths::ProjectSavedDir() / TEXT("OpenStations");
			}
			FScreenshotRequest::RequestScreenshot(FPaths::Combine(Directory, TEXT("OpenStations_after_load.png")), false, false);
			FTimerHandle DoneHandle;
			World->GetTimerManager().SetTimer(DoneHandle, FTimerDelegate::CreateWeakLambda(World, [World, Directory]()
			{
				// Optional layout survey; the test waits for STATUS DONE, so it comes after the survey.
				OSDevSurvey(World, OSDevSurveyPoints(), Directory, 0, []()
				{
					UE_LOG(LogOpenStations, Log, TEXT("OPENSTATIONS STATUS DONE"));
				});
			}), 5.0f, false);
		}), 40.0f, false);
		UE_LOG(LogOpenStations, Log, TEXT("[Dev] Status after load scheduled in 40 s"));
	}
	const bool bFilm = FParse::Param(FCommandLine::Get(), TEXT("OpenStationsDevFilm"));
	if (!World || World->GetNetMode() == NM_Client || (!bFilm && !FParse::Param(FCommandLine::Get(), TEXT("OpenStationsDevShowcase"))))
	{
		return;
	}
	static bool bRan = false;
	if (bRan)
	{
		return;
	}
	bRan = true;
	// Give the save time to settle (players spawn, managers finish loading) before building.
	FTimerHandle Handle;
	World->GetTimerManager().SetTimer(Handle, FTimerDelegate::CreateWeakLambda(World, [World, bFilm]() { bFilm ? OSDevFilm(World) : OSDevShowcase(World); }), 15.0f, false);
	UE_LOG(LogOpenStations, Log, TEXT("[Dev] %s scheduled in 15 s"), bFilm ? TEXT("Film") : TEXT("Showcase"));
}

#else

void OpenStations::Dev::Install() {}
void OpenStations::Dev::OnWorldReady(UWorld*) {}
void OpenStations::Dev::OnClientWorldReady(UWorld*) {}

#endif
