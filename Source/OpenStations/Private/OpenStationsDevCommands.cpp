#include "OpenStationsDevCommands.h"

#if OPENSTATIONS_DEV_COMMANDS

#include "OpenStationsConfiguration.h"
#include "OpenStationsConstants.h"
#include "OpenStationsLog.h"
#include "OpenStationsSubsystem.h"
#include "OSAttachmentPointTypes.h"
#include "OSCargoSlideComponent.h"
#include "OSCraneDrive.h"
#include "OSLoaderSounds.h"
#include "OSPieceRegistry.h"
#include "OSPortHole.h"
#include "OSStationPiece.h"
#include "OSStationPieceHologram.h"
#include "OSStatusScreen.h"
#include "FGFactoryColoringTypes.h"

#include "Buildables/FGBuildable.h"
#include "Buildables/FGBuildableRailroadStation.h"
#include "Buildables/FGBuildableTrainPlatform.h"
#include "Buildables/FGBuildableTrainPlatformCargo.h"
#include "Buildables/FGBuildableConveyorLift.h"
#include "OSBaseHooks.h"
#include "OSLayoutModes.h"
#include "FGTextRenderer.h"
#include "FGOutlineComponent.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Components/LightComponent.h"
#include "Configuration/Properties/ConfigPropertyBool.h"
#include "Containers/Ticker.h"
#include "FGBlueprintFunctionLibrary.h"
#include "FGFreightWagon.h"
#include "FGGameInstance.h"
#include "FGGameMode.h"
#include "FGGameState.h"
#include "FGLocomotive.h"
#include "FGRailroadVehicle.h"
#include "FGSaveSession.h"
#include "FGTrain.h"
#include "FGTimeSubsystem.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Camera/PlayerCameraManager.h"
#include "Components/CapsuleComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Engine/SceneCapture2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "TextureResource.h"
#include "HAL/FileManager.h"
#include "UObject/StrongObjectPtr.h"
#include "AbstractInstanceInterface.h"
#include "AbstractInstanceManager.h"
#include "InstanceData.h"
#include "Engine/OverlapResult.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "UObject/UObjectIterator.h"
#include "FGAnimNotify_AutoAkEvent.h"
#include "Buildables/Animation/FGFAnimInstanceFactory.h"
#include "Patching/NativeHookManager.h"
#include "Equipment/FGBuildGunBuild.h"
#include "Equipment/FGBuildGun.h"
#include "FGBuildableSubsystem.h"
#include "FGLightweightBuildableSubsystem.h"
#include "FGCharacterPlayer.h"
#include "FGCircuitConnectionComponent.h"
#include "FGClearanceInterface.h"
#include "FGConstructDisqualifier.h"
#include "FGFactoryConnectionComponent.h"
#include "FGInventoryComponent.h"
#include "FGInventoryLibrary.h"
#include "FGCharacterMovementComponent.h"
#include "FGLadderComponent.h"
#include "FGPipeConnectionComponent.h"
#include "FGPipeNetwork.h"
#include "FGPipeSubsystem.h"
#include "FGRailroadTimeTable.h"
#include "Buildables/FGBuildableConveyorBase.h"
#include "Buildables/FGBuildablePipeline.h"
#include "Buildables/FGBuildablePipeReservoir.h"
#include "Buildables/FGBuildableStorage.h"
#include "FGRecipe.h"
#include "FGBlueprintFunctionLibrary.h"
#include "FGBuildCategory.h"
#include "FGQuickSwitchGroup.h"
#include "Engine/LocalPlayer.h"
#include "Subsystems/LocalPlayerSubsystem.h"
#include "FGRecipeManager.h"
#include "FGSchematic.h"
#include "FGSchematicManager.h"
#include "FGTrainPlatformConnection.h"
#include "FGTrainStationIdentifier.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "FGGameUserSettings.h"
#include "Misc/Variant.h"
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

	/** PIECEVIEW: one line per piece as this machine shows it, by class and place (names differ between server and client): the
	 * models shown, railings open, what it sits on. Tools/tests/compare_pieceviews.py compares a server's with a client's. */
	TArray<FString> OSDevPieceViews(UWorld* World)
	{
		TArray<AOSStationPiece*> All;
		if (const UOSPieceRegistry* Registry = UOSPieceRegistry::Get(World))
		{
			Registry->GetAll(All);
		}
		auto Where = [](const AActor* Actor)
		{
			return Actor ? FString::Printf(TEXT("%s %s"), *Actor->GetClass()->GetName(), *OSDevVec(Actor->GetActorLocation())) : FString(TEXT("nothing"));
		};
		TArray<FString> Lines;
		for (const AOSStationPiece* Piece : All)
		{
			if (!IsValid(Piece))
			{
				continue;
			}
			TArray<FString> Shown;
			TInlineComponentArray<UStaticMeshComponent*> Parts;
			Piece->GetComponents(Parts);
			for (const UStaticMeshComponent* Part : Parts)
			{
				if (Part && Part->GetVisibleFlag() && Part->GetStaticMesh())
				{
					Shown.Add(Part->GetStaticMesh()->GetName());
				}
			}
			Shown.Sort();
			// A status screen: what it says, without the flow, which may change between two looks.
			const AOSStatusScreen* Screen = Cast<AOSStatusScreen>(Piece);
			FString Says = Screen ? Screen->Describe() : FString();
			Says.Split(TEXT(", in "), &Says, nullptr, ESearchCase::CaseSensitive, ESearchDir::FromEnd);
			Lines.Add(FString::Printf(TEXT("%s: shows %s; bridge open %d, back open %d; on %s; base %s%s%s"), *Where(Piece), *FString::Join(Shown, TEXT("+")),
				Piece->IsBridgeOpen(), Piece->IsBackOpen(), *Where(Piece->GetParentPiece()), *Where(Piece->GetBase()), Screen ? TEXT("; says ") : TEXT(""), *Says));
		}
		Lines.Sort();
		return Lines;
	}

	void OSDevReportPieceViews(UWorld* World, const TCHAR* When = TEXT(""))
	{
		const TArray<FString> Lines = OSDevPieceViews(World);
		for (const FString& Line : Lines)
		{
			UE_LOG(LogOpenStations, Log, TEXT("[Dev] PIECEVIEW %s"), *Line);
		}
		UE_LOG(LogOpenStations, Log, TEXT("[Dev] PIECEVIEW DONE: %d piece(s)%s"), Lines.Num(), When);
	}

	void OSDevStatus(UWorld* World, FOutputDevice& Ar)
	{
		OSDevReportPieceViews(World);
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
		/** bFromAbove: how high above Point to stand. Over the 15.8 m over-track lane when building one, or the player
		 * stands inside the new base's clearance (dev75: StationOver failed with FGCDEncroachingPlayer on every try). */
		double AboveHeight = 1200.0;
		/** bFromAbove: how far out along Approach to stand. */
		double AboveOut = 300.0;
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
		/** Shots that slipped through a seam of the floor (no hit at all): not counted as tries, each moves the aim 13 cm. */
		int32 FloorMisses = 0;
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
			return Target.Point + Approach * Target.AboveOut + FVector(0.0, 0.0, Target.AboveHeight);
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
		const FVector Target = Aim.Point + FVector(13.0, 13.0, 0.0) * Job->FloorMisses;
		const FVector Stand = OSDevStandPoint(Aim, Job->Try) + (Target - Aim.Point);
		if (UCharacterMovementComponent* Movement = Player->GetCharacterMovement())
		{
			Movement->SetMovementMode(MOVE_Flying); // dev harness only: hold the stand point in the air
		}
		if (!Player->TeleportTo(Stand, (Target - Stand).Rotation()))
		{
			// dev102: the mirrored station's stand above chain A's deck end missed in the full showcase only; say so.
			OSDevReport(*GLog, FString::Printf(TEXT("Build %s try %d: TELEPORT REFUSED at %s (player stays at %s)"), *Job->Label, Job->Try,
				*OSDevVec(Stand), *OSDevVec(Player->GetActorLocation())));
		}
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
					// Through ScrollRotate, as the player's scroll input: a track vehicle hologram turns its track direction
					// there (FGRailroadVehicleHologram::mScrollTrackDirection); the plain scroll value never reaches it
					// (dev70: values 0..1440 set, every rebuilt vehicle still turned 0).
					const int32 Before = Hologram->GetScrollRotateValue();
					Hologram->ScrollRotate(1, Aim.ExtraScroll);
					Job->bScrollApplied = true;
					OSDevReport(*GLog, FString::Printf(TEXT("Build %s try %d: ScrollRotate(1, %d), scroll value %d -> %d"), *Job->Label, Job->Try,
						Aim.ExtraScroll, Before, Hologram->GetScrollRotateValue()));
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
				// Nothing hit at all, on a floor that is there: the shot runs along the seam between two foundation tiles and
				// slips through (dev148, dev166, dev169: three tries, PITCH not built; the straight-down ray finds nothing
				// either). A ball dropped there says whether a player would stand; the next shot aims beside the seam (the
				// hologram snaps to 1 m, so it lands in the same place).
				if (!Hit.bBlockingHit && Job->FloorMisses < 3)
				{
					++Job->FloorMisses;
					const FVector Up(0.0, 0.0, 300.0);
					const FCollisionQueryParams Params(FName(TEXT("OSDevFloor")), false, P);
					FHitResult Ray, Ball;
					const bool bRay = World->LineTraceSingleByChannel(Ray, Target + Up, Target - Up, ECC_Visibility, Params);
					const bool bBall = World->SweepSingleByChannel(Ball, Target + Up, Target - Up, FQuat::Identity, ECC_Pawn, FCollisionShape::MakeSphere(10.0f), Params);
					FString Tiles;
					if (AFGLightweightBuildableSubsystem* Lightweights = AFGLightweightBuildableSubsystem::Get(World))
					{
						for (const auto& Class : Lightweights->GetAllLightweightBuildableInstances())
						{
							for (const FRuntimeBuildableInstanceData& Instance : Class.Value)
							{
								const FVector Off = Instance.Transform.GetLocation() - Target;
								if (Instance.Handles.Num() > 0 && FMath::Abs(Off.X) < 401.0 && FMath::Abs(Off.Y) < 401.0 && FMath::Abs(Off.Z) < 300.0)
								{
									Tiles += FString::Printf(TEXT(" %s"), *OSDevVec(Off));
								}
							}
						}
					}
					OSDevReport(*GLog, FString::Printf(TEXT("Build %s: floor miss %d; straight down: ray %s, 10 cm ball %s; tiles there (centre from the target):%s"),
						*Job->Label, Job->FloorMisses, bRay ? TEXT("hits") : TEXT("nothing"),
						bBall ? *FString::Printf(TEXT("lands on %s at Z %.1f"), *GetNameSafe(Ball.GetActor()), Ball.ImpactPoint.Z) : TEXT("nothing"),
						Tiles.IsEmpty() ? TEXT(" none") : *Tiles));
					OSDevGunTry(World, Job);
					return;
				}
				// Don't fire at the wrong thing: a build there would say nothing about the piece under test.
				if (Aim.Expected.IsValid() && Hit.GetActor() != Aim.Expected.Get())
				{
					OSDevReport(*GLog, FString::Printf(TEXT("Build %s try %d: AIM MISS, hit %s at %s from camera %s, expected %s; not fired"),
						*Job->Label, Job->Try, *GetNameSafe(Hit.GetActor()), Hit.bBlockingHit ? *OSDevVec(Hit.ImpactPoint) : TEXT("-"),
						C && C->PlayerCameraManager ? *OSDevVec(C->PlayerCameraManager->GetCameraLocation()) : TEXT("-"), *GetNameSafe(Aim.Expected.Get())));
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
				// Stairs on a station walkway: their slots are behind or beside the tower, and the nearest solid point is a railing
				// or an edge the tower hides (dev189). Any part of the walkway will do: look down at its floor, from over it.
				const bool bLink = SlotType == UOSAttach_WalkwayLinkSlot::StaticClass();
				if (bLink || SlotType == UOSAttach_WalkwayStairsSlot::StaticClass())
				{
					const FTransform Frame = Target->GetActorTransform();
					const FVector Local = Frame.InverseTransformPosition(Slot);
					const double Side = Local.X < 0.0 ? -1.0 : 1.0;
					Out.Point = Frame.TransformPosition(FVector(bLink ? Side * 200.0 : Local.X, 30.0, Local.Z));
					Out.Approach = Frame.TransformVectorNoScale(FVector(-Side, 0.0, 0.0));
					Out.bFromAbove = true;
					Out.AboveOut = 700.0;   // not steeper: the camera swings forward with the pitch and the shot goes a metre wide (dev190)
					Out.AboveHeight = 300.0;
					return true;
				}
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
				// An under-track base's rim is level with the ground and can lie under the foundation beside it (dev197, dev198), and
				// tracks stand around it: look for the part of the base nearest the slot that the camera can see from above.
				if (SlotType == UOSAttach_BaseScreenSlot::StaticClass() && Target->GetClass()->GetName().Contains(TEXT("Under")))
				{
					const FTransform Frame = Target->GetActorTransform();
					const FVector Local = Frame.InverseTransformPosition(Slot);
					double Nearest = -1.0;
					FString Above;
					// The camera's line of sight: it ended up 138 cm out and 1115 cm over the point (dev198).
					const FVector ToCamera = Out.Approach.GetSafeNormal2D() * 138.0 + FVector(0.0, 0.0, 1115.0);
					for (double Y = Local.Y; Y >= -Local.Y; Y -= 20.0)
					{
						for (double X = -700.0; X <= 700.0; X += 50.0)
						{
							const FVector At = Frame.TransformPosition(FVector(X, Y, 0.0));
							FHitResult Hit;
							const bool bHit = Target->GetWorld()->LineTraceSingleByChannel(Hit, At + ToCamera, At - ToCamera, ECC_Visibility);
							const double Away = FVector::Dist2D(At, Slot);
							if (bHit && Hit.GetActor() == Target && (Nearest < 0.0 || Away < Nearest))
							{
								Nearest = Away;
								Above = GetNameSafe(Hit.GetComponent());
								Out.Point = Hit.ImpactPoint;
							}
						}
					}
					OSDevReport(*GLog, FString::Printf(TEXT("SCREENAIM %s: nearest part seen from above %s, %.0f cm from the slot, at local %s"), *Target->GetName(),
						Nearest >= 0.0 ? *Above : TEXT("NONE"), Nearest, *OSDevVec(Frame.InverseTransformPosition(Out.Point))));
					Out.bFromAbove = true;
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
		bool bSkip = false;  // a showcase group left out (-OpenStationsShowcaseOnly): no shot, but the others keep their numbers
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
			// The one-sided deck runs from the track's edge (base Y 290) out to Y 1314. Over-track bases have no deck (their
			// ports are over the track, base Y 0): the rule is for deck ports only (dev87: it failed all 8 over ports).
			const bool bDeckPort = Local.Y > 290.0;
			const bool bOnDeck = !bDeckPort || (Local.Y - Half.Y >= 290.0 - 0.5 && Local.Y + Half.Y <= 1314.0 + 0.5);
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

	void OSDevShoot(UWorld* World, const TArray<FOSDevShot>& Focus, const FString& Directory, int32 Index, TFunction<void()> Done,
		const FString& Prefix, float Settle);

	/**
	 * HALVES: in every back-to-back pair of station gantries (beam tips together) exactly one shows the vanilla gantry's
	 * other half, no other gantry does, and a walkway has that half's catwalk exactly when its gantry shows it (on
	 * station/empty bases).
	 */
	void OSDevReportHalves(UWorld* World)
	{
		TArray<AOSStationPiece*> All;
		if (const UOSPieceRegistry* Registry = UOSPieceRegistry::Get(World))
		{
			Registry->GetAll(All);
		}
		int32 Pairs = 0;
		for (int32 Index = 0; Index < All.Num(); ++Index)
		{
			const AOSStationPiece* Piece = All[Index];
			if (!Piece)
			{
				continue;
			}
			if (const AOSStationPiece* Gantry = Piece->GetParentPiece(); Gantry && Piece->GetKind() == EOSPieceKind::Walkway)
			{
				const EOSBaseKind Kind = AOSStationPiece::GetBaseKind(Piece->GetBase());
				const bool bCargo = Kind == EOSBaseKind::Freight || Kind == EOSBaseKind::Fluid;
				const bool bFarCatwalk = Piece->GetAppliedKitTag() == FName(TEXT("OSKit_F"));
				OSDevReport(*GLog, FString::Printf(TEXT("HALVES walkway %s %s: kit %s, gantry other half %d, cargo base %d"), *Piece->GetName(),
					bFarCatwalk == (Gantry->IsFarHalf() && !bCargo) ? TEXT("PASS") : TEXT("FAIL"), *Piece->GetAppliedKitTag().ToString(), Gantry->IsFarHalf(), bCargo));
			}
			FVector Tip;
			if (!Piece->GetBeamTip(Tip))
			{
				continue;
			}
			const AOSStationPiece* Mate = nullptr;
			for (const AOSStationPiece* Other : All)
			{
				FVector Theirs;
				if (Other && Other != Piece && Other->GetClass() == Piece->GetClass() && Other->GetBeamTip(Theirs) && FVector::Dist(Tip, Theirs) < 100.0)
				{
					Mate = Other;
				}
			}
			const bool bStation = Piece->GetClass()->GetName().StartsWith(TEXT("Build_OS_Gantry_Station"));
			const bool bWantOne = bStation && Mate;
			if (bWantOne ? All.Find(const_cast<AOSStationPiece*>(Mate)) < Index : !Piece->IsFarHalf())
			{
				continue;   // the pair was reported with its first gantry; a lone one that shows its own half is as it should be
			}
			Pairs += bWantOne ? 1 : 0;
			OSDevReport(*GLog, FString::Printf(TEXT("HALVES %s %s: %s other half %d, mate %s other half %d"), *Piece->GetName(),
				bWantOne && Piece->IsFarHalf() != Mate->IsFarHalf() ? TEXT("PASS") : TEXT("FAIL"), bWantOne ? TEXT("pair,") : TEXT("no pair, but"),
				Piece->IsFarHalf(), *GetNameSafe(Mate), Mate ? Mate->IsFarHalf() : -1));
		}
		OSDevReport(*GLog, FString::Printf(TEXT("HALVES DONE: %d station pair(s)"), Pairs));
	}

	/**
	 * LADDER: the player climbs Piece's tallest active ladder the way a player does: stands at its foot facing it and pushes
	 * forward for Seconds, looking up. Passes when vanilla's ladder took the player (CMM_Ladder), they rose MinRise and got
	 * off at the top: past the ladder, with their feet above its end.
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
					&& (!Ladder || Candidate->GetScaledBoxExtent().Z >= Ladder->GetScaledBoxExtent().Z))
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
		// pitch 30, walked into the box, never grabbed); 60 up once on it, to climb up.
		FRotator Look = Wall.Rotation();
		Look.Pitch = 0.0;
		Player->TeleportTo(Stand, Look);
		Controller->SetControlRotation(Look);
		// The build steps hold the player flying; a ladder only takes a walking or falling player.
		Movement->SetMovementMode(MOVE_Falling);
		// Trace axes: W into the wall, U up the ladder, S across it (as vanilla's PhysLadder: it centres the climber along
		// S only and relies on what's behind the ladder to stop them along W).
		const FVector ClimbAxis = Ladder->mClimbDirection.IsNearlyZero() ? FVector::UpVector : Ladder->mClimbDirection.GetSafeNormal();
		const FVector SideAxis = FVector::CrossProduct(ClimbAxis, Wall).GetSafeNormal();
		const FVector BoxCentre = Ladder->GetComponentLocation();
		auto Rel = [BoxCentre, Wall, SideAxis, ClimbAxis](const FVector& At)
		{
			const FVector D = At - BoxCentre;
			return FString::Printf(TEXT("W %+.0f S %+.0f U %+.0f"), D | Wall, D | SideAxis, D | ClimbAxis);
		};
		{
			// What stops a climber along W: the first blocking hit of the player's capsule swept from the stand spot into the
			// wall, at three heights on the ladder.
			const float Radius = Player->GetCapsuleComponent()->GetScaledCapsuleRadius();
			const float HalfHeight = Player->GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
			FCollisionQueryParams Params(TEXT("OSDevLadderBehind"), false, Player);
			TArray<FString> Behind;
			for (const double Up : { -Extent.Z + HalfHeight + 20.0, 0.0, Extent.Z - HalfHeight - 20.0 })
			{
				const FVector From = BoxCentre - Wall * (Extent.X + Radius + 60.0) + ClimbAxis * Up;
				FHitResult Hit;
				const bool bHit = World->SweepSingleByChannel(Hit, From, From + Wall * (Extent.X * 2.0 + Radius * 2.0 + 300.0), FQuat::Identity,
					ECC_Pawn, FCollisionShape::MakeCapsule(Radius, HalfHeight), Params);
				Behind.Add(bHit ? FString::Printf(TEXT("U %+.0f: %s/%s at %s"), Up, *GetNameSafe(Hit.GetActor()), *GetNameSafe(Hit.GetComponent()), *Rel(Hit.Location))
					: FString::Printf(TEXT("U %+.0f: nothing within %.0f"), Up, Extent.X * 2.0 + Radius * 2.0 + 300.0));
			}
			UE_LOG(LogOpenStations, Log, TEXT("[Dev] LADDER %s %s: climb %s, wall %s, look %.0f / end %.0f, extent %s, capsule r %.0f hh %.0f; behind: %s"),
				*GetNameSafe(Piece), *Ladder->GetName(), *Ladder->mClimbDirection.ToCompactString(), *Ladder->mWallDirection.ToCompactString(),
				Ladder->mClimbableLookAngle, Ladder->mEndClimbingLookAngle, *Extent.ToCompactString(), Radius, HalfHeight, *FString::Join(Behind, TEXT("; ")));
		}
		struct FClimb { double StartZ = 0.0; double MaxZ = -1e9; bool bOnLadder = false; bool bOurs = false; bool bOff = false; bool bWasClimbing = false; int32 Ticks = 0; FDelegateHandle Input; };
		TSharedRef<FClimb> Climb = MakeShared<FClimb>();
		TSharedRef<FTimerHandle> Handle = MakeShared<FTimerHandle>();
		// 1 s for the teleport to settle, then Seconds of input on every frame, with the bookkeeping at 50 Hz.
		FTimerHandle Settle;
		World->GetTimerManager().SetTimer(Settle, FTimerDelegate::CreateWeakLambda(World, [World, Piece, MinRise, Seconds, Done, Controller, Player, Movement, Ladder, Wall, Look, Stand, Climb, Handle, Rel]()
		{
			Climb->StartZ = Player->GetActorLocation().Z;
			// As a player: forward (into the wall) on EVERY frame, before the actors tick, looking up once on. Vanilla's
			// PhysLadder climbs only on frames with input (into the climb + wall half-space) and brakes on the others: input
			// from the 50 Hz timer reached ~30% of the ~170 frames a second the off-screen game runs, and the climber crept
			// up 8 cm/s (dev87 trace; dev70-86 pushed straight up, also from the timer).
			Climb->Input = FWorldDelegates::OnWorldPreActorTick.AddWeakLambda(World, [World, Controller, Player, Movement, Wall, Look](UWorld* Ticking, ELevelTick, float)
			{
				if (Ticking != World || !IsValid(Player) || !IsValid(Controller) || !IsValid(Movement))
				{
					return;
				}
				FRotator Now = Look;
				Now.Pitch = Movement->IsClimbingOnLadder() ? 30.0 : 0.0;
				Controller->SetControlRotation(Now);
				Player->AddMovementInput(Wall, 1.0f);
			});
			World->GetTimerManager().SetTimer(*Handle, FTimerDelegate::CreateWeakLambda(World, [World, Piece, MinRise, Seconds, Done, Controller, Player, Movement, Ladder, Wall, Look, Stand, Climb, Handle, Rel]()
			{
				// Clearing this timer destroys this lambda and everything it captured: copy what's needed first.
				if (!IsValid(Player) || !IsValid(Controller) || !IsValid(Movement) || !IsValid(Ladder))
				{
					const TFunction<void()> Finish = Done;
					FWorldDelegates::OnWorldPreActorTick.Remove(Climb->Input);
					World->GetTimerManager().ClearTimer(*Handle);
					OSDevReport(*GLog, TEXT("LADDER FAIL: the player or the ladder went away mid-climb"));
					Finish();
					return;
				}
				const bool bClimbing = Movement->IsClimbingOnLadder();
				// Trace: every change of the climbing state, and every 0.5 s.
				if (bClimbing != Climb->bWasClimbing || Climb->Ticks % 25 == 0)
				{
					UE_LOG(LogOpenStations, Log, TEXT("[Dev] LADDER trace %s t %.2f: climbing %d (mode %d/%d, ladder %s), at %s, velocity %s, accel %s"),
						*Ladder->GetName(), Climb->Ticks * 0.02f, bClimbing ? 1 : 0, (int32)Movement->MovementMode, (int32)Movement->CustomMovementMode,
						*GetNameSafe(Movement->GetOnLadder()), *Rel(Player->GetActorLocation()), *Movement->Velocity.ToCompactString(),
						*Movement->GetCurrentAcceleration().ToCompactString());
				}
				Climb->bWasClimbing = bClimbing;
				Climb->bOnLadder |= bClimbing;
				Climb->bOurs |= Movement->GetOnLadder() == Ladder;
				Climb->MaxZ = FMath::Max(Climb->MaxZ, Player->GetActorLocation().Z);
				// The box ends ~20 cm above the floor it leads to; past it by two capsule radii. Not more: with the back railing
				// closed, a walkway stops the player 98 cm past the ladder (dev196).
				const FVector Past = Player->GetActorLocation() - Ladder->GetComponentLocation();
				Climb->bOff |= !bClimbing && (Past | Wall) >= 85.0
					&& Past.Z - Player->GetSimpleCollisionHalfHeight() >= Ladder->GetScaledBoxExtent().Z - 40.0;
				if (++Climb->Ticks < FMath::RoundToInt(Seconds * 50.f))
				{
					return;
				}
				const double Rise = Climb->MaxZ - Climb->StartZ;
				const bool bPass = Climb->bOnLadder && Climb->bOurs && Climb->bOff && Rise >= MinRise;
				const FString Line = FString::Printf(TEXT("LADDER %s %s: %s, climbing %d (our ladder %d), rose %.0f cm (wanted %.0f), got off at the top %d, stood at %s, now %s; box at %s, extent %s, wall %s, collision %d; kit %s"),
					*GetNameSafe(Piece), bPass ? TEXT("PASS") : TEXT("FAIL"), *Ladder->GetName(), Climb->bOnLadder ? 1 : 0, Climb->bOurs ? 1 : 0,
					Rise, MinRise, Climb->bOff ? 1 : 0, *Stand.ToCompactString(), *Player->GetActorLocation().ToCompactString(),
					*Ladder->GetComponentLocation().ToCompactString(), *Ladder->GetScaledBoxExtent().ToCompactString(), *Wall.ToCompactString(),
					static_cast<int32>(Ladder->GetCollisionEnabled()),
					Cast<AOSStationPiece>(Piece) ? *Cast<AOSStationPiece>(Piece)->GetAppliedKitTag().ToString() : TEXT("-"));
				const TFunction<void()> Finish = Done;
				FWorldDelegates::OnWorldPreActorTick.Remove(Climb->Input);
				// A look down at the ladder's top (Ladder_<ladder>_00.png): the floor opening it climbs through, if any.
				FOSDevShot Top;
				Top.Target = Ladder->GetComponentLocation() + Ladder->GetUpVector() * Ladder->GetScaledBoxExtent().Z;
				Top.EyeOffset = -Wall * 250.0 + FVector(0.0, 0.0, 350.0) + FVector::CrossProduct(FVector::UpVector, Wall) * 120.0;
				const FString Prefix = FString::Printf(TEXT("Ladder_%s_"), *Ladder->GetName());
				TWeakObjectPtr<APlayerController> WeakController = Controller;
				TWeakObjectPtr<AFGCharacterPlayer> WeakPlayer = Player;
				World->GetTimerManager().ClearTimer(*Handle);
				OSDevReport(*GLog, Line);
				FString Directory;
				if (!FParse::Value(FCommandLine::Get(), TEXT("-OpenStationsShotDir="), Directory))
				{
					Directory = FPaths::ProjectSavedDir() / TEXT("OpenStations");
				}
				OSDevShoot(World, { Top }, Directory, 0, [Finish, WeakController, WeakPlayer]()
				{
					// Back to the player's own view: the build steps after this aim from the player's camera.
					if (WeakController.IsValid() && WeakPlayer.IsValid())
					{
						WeakController->SetViewTarget(WeakPlayer.Get());
					}
					Finish();
				}, Prefix, 1.5f);
			}), 0.02f, true);
		}), 1.0f, false);
	}

	/**
	 * WALK: the player walks from one place to another as a player does (forward on every frame), feet starting at From. With
	 * bArrive they must pass To's distance with their feet within 30 cm of its height; without, something must stop them
	 * within 80 cm of To, still at that height. Fails too if they fall 1.5 m below the lower end or drift 1 m sideways.
	 */
	void OSDevWalkTest(UWorld* World, const FString& Label, const FVector& From, const FVector& To, const bool bArrive, const float Seconds, TFunction<void()> Done)
	{
		APlayerController* Controller = World->GetFirstPlayerController();
		AFGCharacterPlayer* Player = Controller ? Cast<AFGCharacterPlayer>(Controller->GetPawn()) : nullptr;
		UFGCharacterMovementComponent* Movement = Player ? Cast<UFGCharacterMovementComponent>(Player->GetCharacterMovement()) : nullptr;
		if (!Movement)
		{
			OSDevReport(*GLog, FString::Printf(TEXT("WALK %s FAIL: no player"), *Label));
			Done();
			return;
		}
		const FVector Way = (To - From).GetSafeNormal2D();
		const double Distance = (To - From) | Way;
		const double HalfHeight = Player->GetSimpleCollisionHalfHeight();
		Player->TeleportTo(From + FVector(0.0, 0.0, HalfHeight + 5.0), Way.Rotation());
		Controller->SetControlRotation(Way.Rotation());
		Movement->SetMovementMode(MOVE_Falling);
		struct FWalk { double Best = -1e9, FeetThere = 0.0, MinFeet = 1e9, MaxFeet = -1e9, MaxSide = 0.0; int32 Ticks = 0; FDelegateHandle Input; };
		TSharedRef<FWalk> Walk = MakeShared<FWalk>();
		TSharedRef<FTimerHandle> Handle = MakeShared<FTimerHandle>();
		FTimerHandle Settle;
		World->GetTimerManager().SetTimer(Settle, FTimerDelegate::CreateWeakLambda(World, [=]()
		{
			Walk->Input = FWorldDelegates::OnWorldPreActorTick.AddWeakLambda(World, [World, Player, Way](UWorld* Ticking, ELevelTick, float)
			{
				if (Ticking == World && IsValid(Player))
				{
					Player->AddMovementInput(Way, 1.0f);
				}
			});
			World->GetTimerManager().SetTimer(*Handle, FTimerDelegate::CreateWeakLambda(World, [=]()
			{
				const bool bGone = !IsValid(Player);
				if (!bGone)
				{
					const FVector Feet = Player->GetActorLocation() - FVector(0.0, 0.0, HalfHeight);
					const FVector Moved = Feet - From;
					const double Along = Moved | Way;
					// Only the way there counts: past To they may walk on, off whatever comes next.
					if (Walk->Best < Distance)
					{
						Walk->MinFeet = FMath::Min(Walk->MinFeet, Feet.Z);
						Walk->MaxFeet = FMath::Max(Walk->MaxFeet, Feet.Z);
						Walk->MaxSide = FMath::Max(Walk->MaxSide, (Moved - Way * Along).Size2D());
						if (Along > Walk->Best)
						{
							Walk->Best = Along;
							Walk->FeetThere = Feet.Z;
						}
					}
				}
				if (!bGone && ++Walk->Ticks < FMath::RoundToInt(Seconds * 50.f) && Walk->Best < Distance)
				{
					return;
				}
				// Clearing this timer destroys this lambda and everything it captured: copy what's needed first.
				const TFunction<void()> Finish = Done;
				UWorld* const Here = World;
				const bool bReached = Walk->Best >= Distance;
				const bool bThere = bArrive ? bReached : !bReached && Walk->Best >= Distance - 80.0;
				const bool bLevel = FMath::Abs(Walk->FeetThere - To.Z) <= 30.0;
				const bool bOn = Walk->MinFeet >= FMath::Min(From.Z, To.Z) - 150.0 && Walk->MaxSide <= 100.0;
				const FString Line = FString::Printf(TEXT("WALK %s %s: %s %.0f of %.0f cm in %.1f s, feet there at %.0f (wanted %.0f), on the way %.0f..%.0f, up to %.0f cm sideways%s"),
					*Label, !bGone && bThere && bLevel && bOn ? TEXT("PASS") : TEXT("FAIL"), bArrive ? TEXT("arrive") : TEXT("be stopped"), Walk->Best, Distance,
					Walk->Ticks * 0.02f, Walk->FeetThere, To.Z, Walk->MinFeet, Walk->MaxFeet, Walk->MaxSide, bGone ? TEXT("; the player went away") : TEXT(""));
				FWorldDelegates::OnWorldPreActorTick.Remove(Walk->Input);
				Here->GetTimerManager().ClearTimer(*Handle);
				OSDevReport(*GLog, Line);
				Finish();
			}), 0.02f, true);
		}), 1.0f, false);
	}

	/** BRIDGE: a footbridge's kit set, whether its end railing shows, and that its walkway's railing is open. */
	void OSDevReportBridge(const TCHAR* Label, const AFGBuildable* Built, const TCHAR* WantedKit, const bool bWantEnd)
	{
		const AOSStationPiece* Bridge = Cast<AOSStationPiece>(Built);
		const AOSStationPiece* Walkway = Bridge ? Bridge->GetParentPiece() : nullptr;
		FVector Tip = FVector::ZeroVector;
		const bool bPass = Walkway && Walkway->GetKind() == EOSPieceKind::Walkway && Walkway->IsBridgeOpen() && Bridge->GetBridgeTip(Tip)
			&& Bridge->GetAppliedKitTag() == FName(WantedKit) && Bridge->IsBeamEndShown() == bWantEnd;
		OSDevReport(*GLog, FString::Printf(TEXT("BRIDGE %s %s: %s on %s, kit set %s (wanted %s), end railing %d (wanted %d), walkway open %d, ends at %s"), Label,
			bPass ? TEXT("PASS") : TEXT("FAIL"), *GetNameSafe(Bridge), *GetNameSafe(Walkway), Bridge ? *Bridge->GetAppliedKitTag().ToString() : TEXT("-"), WantedKit,
			Bridge ? Bridge->IsBeamEndShown() : -1, bWantEnd, Walkway ? Walkway->IsBridgeOpen() : -1, *OSDevVec(Tip)));
	}

	/** PIECESTATE: one line per gantry, walkway, footbridge, flight of stairs and span, the same before a save and after loading it
	 * (reload_test.ps1 -Pieces compares them): kit set, half, end shown, railing open, what it sits on. */
	void OSDevReportPieceStates(UWorld* World)
	{
		TArray<AOSStationPiece*> All;
		if (const UOSPieceRegistry* Registry = UOSPieceRegistry::Get(World))
		{
			Registry->GetAll(All);
		}
		All.RemoveAll([](const AOSStationPiece* Piece) { return !IsValid(Piece); });
		for (const AOSStationPiece* Piece : All)
		{
			OSDevReport(*GLog, FString::Printf(TEXT("PIECESTATE %s: %s, other half %d, end %d, open %d, back open %d, on %s, base %s"), *Piece->GetName(),
				*Piece->GetAppliedKitTag().ToString(), Piece->IsFarHalf(), Piece->IsBeamEndShown(), Piece->IsBridgeOpen(), Piece->IsBackOpen(), *GetNameSafe(Piece->GetParentPiece()),
				*GetNameSafe(Piece->GetBase())));
		}
		OSDevReport(*GLog, FString::Printf(TEXT("PIECESTATE DONE: %d piece(s)"), All.Num()));
	}

	/** TRAINHEIGHT: how high the game's rail vehicles stand over the track, for the room under a footbridge (base Z 906). */
	void OSDevReportTrainHeights()
	{
		for (const TCHAR* Path : { TEXT("/Game/FactoryGame/Buildable/Vehicle/Train/Locomotive/BP_Locomotive.BP_Locomotive_C"),
			TEXT("/Game/FactoryGame/Buildable/Vehicle/Train/Wagon/BP_FreightWagon.BP_FreightWagon_C") })
		{
			UClass* Class = LoadClass<AActor>(nullptr, Path);
			const AActor* Default = Class ? GetDefault<AActor>(Class) : nullptr;
			OSDevReport(*GLog, FString::Printf(TEXT("TRAINHEIGHT %s: %s"), Path, Default ? TEXT("found") : TEXT("missing")));
			if (!Default)
			{
				continue;
			}
			TInlineComponentArray<UMeshComponent*> Meshes(Default);
			for (const UMeshComponent* Mesh : Meshes)
			{
				const FBox Box = Mesh->CalcBounds(Mesh->GetRelativeTransform()).GetBox();
				OSDevReport(*GLog, FString::Printf(TEXT("TRAINHEIGHT %s: Z %.0f..%.0f, X %.0f..%.0f, Y %.0f..%.0f"), *Mesh->GetName(), Box.Min.Z, Box.Max.Z,
					Box.Min.X, Box.Max.X, Box.Min.Y, Box.Max.Y));
			}
		}
	}

	/**
	 * The showcase's groups, from -OpenStationsShowcaseOnly=<list> (comma or plus separated; none given: everything).
	 * Build groups: gantry (chain A and its gantries, walkways, spans, ladders, paint), pair (chain B, the back-to-back
	 * pairs and the beam ends; builds gantry too, it needs chain A's gantries), upports (chain C, the up-port check and
	 * the sampling), vertical (chains E, G and F), train (chain D with its cranes, and the train test), screen (status screens
	 * on two of chain A's bases, and on chain C's and E's where those are built; builds gantry too). Check stages:
	 * shots, dismantle, parts, lights. With groups but no stage named, shots, dismantle and parts run, and lights when
	 * gantry is built (its counts need chain A's lit gantries).
	 */
	struct FOSDevShowcaseOnly
	{
		TSet<FString> Tokens;
		bool All() const { return Tokens.Num() == 0; }
		bool Has(const TCHAR* Token) const { return All() || Tokens.Contains(Token); }
		bool Pair() const { return Has(TEXT("pair")); }
		bool Screen() const { return Has(TEXT("screen")); }
		bool Gantry() const { return Pair() || Screen() || Has(TEXT("gantry")); }
		bool Stage(const TCHAR* Name) const
		{
			if (All() || Tokens.Contains(Name))
			{
				return true;
			}
			for (const TCHAR* Named : { TEXT("shots"), TEXT("dismantle"), TEXT("parts"), TEXT("lights") })
			{
				if (Tokens.Contains(Named))
				{
					return false;
				}
			}
			return FCString::Strcmp(Name, TEXT("lights")) != 0 || Gantry();
		}
		static FOSDevShowcaseOnly FromCommandLine(FOutputDevice& Ar)
		{
			FOSDevShowcaseOnly Only;
			FString List;
			if (!FParse::Value(FCommandLine::Get(), TEXT("-OpenStationsShowcaseOnly="), List, false))
			{
				return Only;
			}
			List.ReplaceInline(TEXT("+"), TEXT(","));
			TArray<FString> Parts;
			List.ParseIntoArray(Parts, TEXT(","), true);
			static const TSet<FString> Known = { TEXT("gantry"), TEXT("pair"), TEXT("upports"), TEXT("vertical"), TEXT("train"), TEXT("screen"),
				TEXT("shots"), TEXT("dismantle"), TEXT("parts"), TEXT("lights") };
			for (FString Part : Parts)
			{
				Part = Part.TrimStartAndEnd().ToLower();
				if (Known.Contains(Part))
				{
					Only.Tokens.Add(Part);
				}
				else
				{
					OSDevReport(Ar, FString::Printf(TEXT("SHOWCASE GROUPS FAIL: unknown group '%s' (known: gantry, pair, upports, vertical, train, screen, shots, dismantle, parts, lights)"), *Part));
				}
			}
			return Only;
		}
		FString Describe() const
		{
			if (All())
			{
				return TEXT("all");
			}
			TArray<FString> Built;
			for (const TCHAR* Group : { TEXT("gantry"), TEXT("pair"), TEXT("upports"), TEXT("vertical"), TEXT("train"), TEXT("screen") })
			{
				if (FCString::Strcmp(Group, TEXT("gantry")) == 0 ? Gantry() : Has(Group))
				{
					Built.Add(Group);
				}
			}
			TArray<FString> Stages;
			for (const TCHAR* Name : { TEXT("shots"), TEXT("dismantle"), TEXT("parts"), TEXT("lights") })
			{
				if (Stage(Name))
				{
					Stages.Add(Name);
				}
			}
			return FString::Printf(TEXT("build %s; checks %s"), Built.Num() ? *FString::Join(Built, TEXT(",")) : TEXT("none"),
				Stages.Num() ? *FString::Join(Stages, TEXT(",")) : TEXT("none"));
		}
	};

	/**
	 * A back-to-back aim at a station's deck: stand 5 m past the station's -X end and 9 m above the deck, on every try.
	 * Clear of the new station's footprint behind the track and of the station's own gantry tower (deck middle).
	 */
	void OSDevPairAimFromAbove(FOSDevTarget& Out, const AActor* Station)
	{
		Out.Approach = -Station->GetActorForwardVector();
		Out.bFromAbove = true;
		Out.AboveOut = 500.0;
		Out.AboveHeight = 900.0;
	}

	/** The status screens: something in their bases to show. More kinds than a screen has lines for on one, a fluid, and one empty. */
	void OSDevFillScreenBases(UWorld* World)
	{
		auto Item = [](const TCHAR* Path) { return TSubclassOf<UFGItemDescriptor>(LoadClass<UFGItemDescriptor>(nullptr, Path)); };
		const TPair<TSubclassOf<UFGItemDescriptor>, int32> Solids[] = {
			{ Item(TEXT("/Game/FactoryGame/Resource/Parts/IronPlate/Desc_IronPlate.Desc_IronPlate_C")), 3200 },
			{ Item(TEXT("/Game/FactoryGame/Resource/Parts/IronScrew/Desc_IronScrew.Desc_IronScrew_C")), 2500 },
			{ Item(TEXT("/Game/FactoryGame/Resource/Parts/CopperSheet/Desc_CopperSheet.Desc_CopperSheet_C")), 800 },
			{ Item(TEXT("/Game/FactoryGame/Resource/Parts/Cable/Desc_Cable.Desc_Cable_C")), 90 },
			{ Item(TEXT("/Game/FactoryGame/Resource/Parts/IronRod/Desc_IronRod.Desc_IronRod_C")), 40 },
		};
		const TSubclassOf<UFGItemDescriptor> Water = Item(TEXT("/Game/FactoryGame/Resource/RawResources/Water/Desc_Water.Desc_Water_C"));
		int32 Freight = 0;
		for (TActorIterator<AOSStatusScreen> It(World); It; ++It)
		{
			const AFGBuildableTrainPlatformCargo* Base = Cast<AFGBuildableTrainPlatformCargo>(It->GetBase());
			UFGInventoryComponent* Inventory = Base ? Base->GetInventory() : nullptr;
			if (!Inventory || Inventory->GetNumItems(nullptr) > 0)
			{
				continue;
			}
			if (AOSStationPiece::GetBaseKind(Base) == EOSBaseKind::Fluid)
			{
				Inventory->AddStack(FInventoryStack(608000, Water), true);
			}
			else if (Base->GetClass()->GetName() != TEXT("Build_OS_FreightOver_C"))   // the empty one
			{
				const int32 Kinds = Freight++ == 0 ? UE_ARRAY_COUNT(Solids) : 2;
				for (int32 Index = 0; Index < Kinds; ++Index)
				{
					for (int32 Left = Solids[Index].Value; Left > 0; Left -= 100)
					{
						Inventory->AddStack(FInventoryStack(FMath::Min(Left, 100), Solids[Index].Key), true);
					}
				}
			}
		}
	}

	/** SCREEN lines: every status screen's base, legs and summary, checked against the base's own inventory; and its painted state. */
	void OSDevCheckScreens(UWorld* World)
	{
		int32 Count = 0;
		for (TActorIterator<AOSStatusScreen> It(World); It; ++It)
		{
			++Count;
			const AFGBuildableTrainPlatformCargo* Base = Cast<AFGBuildableTrainPlatformCargo>(It->GetBase());
			const UFGInventoryComponent* Inventory = Base ? Base->GetInventory() : nullptr;
			const FOSScreenData& Data = It->GetData();
			bool bPass = Inventory && Data.bValid && Data.bLoadsTrains == Base->GetIsInLoadMode();
			TSet<UClass*> Kinds;
			for (int32 Index = 0; Inventory && Index < Inventory->GetSizeLinear(); ++Index)
			{
				FInventoryStack Stack;
				if (Inventory->GetStackFromIndex(Index, Stack) && Stack.HasItems())
				{
					Kinds.Add(Stack.Item.GetItemClass());
				}
			}
			bPass &= Data.Items.Num() == FMath::Min(Kinds.Num(), AOSStatusScreen::MaxItems) && Data.Items.Num() + Data.MoreKinds == Kinds.Num();
			for (int32 Index = 0; bPass && Index < Data.Items.Num(); ++Index)
			{
				bPass &= Inventory->GetNumItems(Data.Items[Index].Item) == Data.Items[Index].Amount && (Index == 0 || Data.Items[Index].Amount <= Data.Items[Index - 1].Amount);
			}
			const bool bOnFrame = Base && (Base->GetClass()->GetName().Contains(TEXT("Over")) || Base->GetClass()->GetName().Contains(TEXT("Under")));
			bPass &= It->GetAppliedKitTag() == FName(bOnFrame ? TEXT("OSKit_T") : TEXT("OSKit_W"));
			const APlayerController* Player = World->GetFirstPlayerController();
			const double Away = Player && Player->PlayerCameraManager ? FVector::Dist(Player->PlayerCameraManager->GetCameraLocation(), It->GetActorLocation()) : -1.0;
			bPass &= IsRunningDedicatedServer() ? !It->IsPainted() : Away > 7500.0 || It->IsPainted();
			OSDevReport(*GLog, FString::Printf(TEXT("SCREEN %s: %s on %s (%s): %s; %d kinds in the base; painted %d, camera %.0f m away"), bPass ? TEXT("PASS") : TEXT("FAIL"),
				*It->GetName(), *GetNameSafe(Base), *It->GetAppliedKitTag().ToString(), *It->Describe(), Kinds.Num(), It->IsPainted(), Away / 100.0));
		}
		OSDevReport(*GLog, FString::Printf(TEXT("SCREEN %s: %d status screen(s)"), Count > 0 ? TEXT("DONE") : TEXT("FAIL"), Count));
	}

	void OSDevPlaceAll(UWorld* World, TFunction<void(const TArray<FOSDevShot>&)> OnFinished, const bool bFixedSpot = false,
		const FOSDevShowcaseOnly& Only = FOSDevShowcaseOnly())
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
		// The pad: 22 x 22 tiles of 8 m, X from about -48 m to +128 m and Y from -52 m to +124 m around the origin (chains C
		// and D reach X +104 m and Y +119 m), 100 m above the player so terrain doesn't poke through (showcases #4 and #6:
		// a cliff pillar above 40 m). The showcase uses a fixed spot instead, so runs compare: a fresh session spawns the
		// player at a random start, and dev39's desert spawn put chain D's first station 1 m above the pad and its last
		// base on FGCDInvalidFloor. The fixed spot is dev38's (100 m over its spawn), where every base built. The player
		// stands on the pad from the start, so the area streams in around it.
		const FVector Origin = bFixedSpot ? FVector(-81600.0, 217477.0, 11492.0) : Player->GetActorLocation() + FVector(0.0, 0.0, 10000.0);
		// One row more on -Y than the other tests' pads (dev103): chains E, G and F moved 8 m to -Y, off the mirrored pair's spot.
		OSDevSpawnPad(World, Origin + FVector(4000.0, 3600.0, 0.0), 22, 22);
		if (bFixedSpot)
		{
			Player->TeleportTo(Origin + FVector(4000.0, 4000.0, 300.0), FRotator::ZeroRotator);
		}
		// Groups (FOSDevShowcaseOnly): bOn is the current block's group; the steps and builds added while it's off are
		// left out. Each block below sets it. Shots keep their numbers (a left-out group's are marked bSkip).
		const bool bGantry = Only.Gantry();
		const bool bPair = Only.Pair();
		const bool bUpPorts = Only.Has(TEXT("upports"));
		const bool bVertical = Only.Has(TEXT("vertical"));
		const bool bTrain = Only.Has(TEXT("train"));
		const bool bScreen = Only.Screen();
		bool bOn = true;
		auto Step = [Plan, &bOn](TFunction<void(TFunction<void()>)> Added)
		{
			if (bOn)
			{
				Plan->Steps.Add(MoveTemp(Added));
			}
		};
		auto Shot = [Plan](const bool bWanted, FOSDevShot Wanted)
		{
			Wanted.bSkip = !bWanted;
			Plan->Focus.Add(Wanted);
		};
		auto Build = [World, &Step](const FString& Piece, FOSDevAim Aim, TFunction<void(AFGBuildable*)> Store)
		{
			Step([World, Piece, Aim, Store](TFunction<void()> Next)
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
		Shot(bGantry, { ChainAt + FVector(2400.0, 0.0, 0.0) });
		Shot(bPair, { ChainBAt + FVector(1600.0, 0.0, 0.0) });
		auto LastInChain = [Plan]() { return Plan->Chain.Num() > 0 ? Plan->Chain.Last() : nullptr; };
		auto AddToChain = [Plan](AFGBuildable* Built) { Plan->Chain.Add(Built); };
		bOn = bGantry;
		Build(TEXT("Station"), OSDevPointAimAt(ChainAt), AddToChain);
		for (const TCHAR* Next : { TEXT("Freight"), TEXT("FluidBelow"), TEXT("Empty") })
		{
			Build(Next, OSDevAfterAim(LastInChain), AddToChain);
		}
		bOn = bPair;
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
		auto BuildChain = [&Build](FOSDevAim HeadAim, std::initializer_list<const TCHAR*> Bases, const TCHAR* Head = TEXT("Station"))
		{
			TSharedRef<TArray<AFGBuildable*>> Chain = MakeShared<TArray<AFGBuildable*>>();
			Build(Head, MoveTemp(HeadAim), [Chain](AFGBuildable* Built) { Chain->Add(Built); });
			for (const TCHAR* Next : Bases)
			{
				Build(Next, OSDevAfterAim([Chain]() { return Chain->Num() > 0 ? Chain->Last() : nullptr; }),
					[Chain](AFGBuildable* Built) { Chain->Add(Built); });
			}
			return Chain;
		};
		bOn = bUpPorts;
		TSharedRef<TArray<AFGBuildable*>> ChainC = BuildChain(OSDevPointAimAt(ChainCAt),
			{ TEXT("FreightUp"), TEXT("FreightInUp"), TEXT("FreightOutUp"), TEXT("FluidUp"), TEXT("FluidInUp"), TEXT("FluidOutUp") });
		// Chain E: the over/under spike (8 m bases): a station, then freight and fluid bases over and under the track. On
		// the pad's -Y side, clear of chain A and its lone mirrored station (X 7200..8800, Y -1500).
		bOn = bVertical;
		// Y -4600 (was -3800 to dev103): chain F, two lanes to +Y, then ended at Y -1800, inside the clearance of the mirrored
		// station behind chain A's (its deck reaches Y -1910, or -2010 when chain A snaps 1 m lower): FGCDEncroachingClearance,
		// so PAIR behind a gantry and BEAMEND Station failed in full runs and passed in the pair-only run.
		const FVector ChainEAt = Origin + FVector(-1600.0, -4600.0, 60.0);
		TSharedRef<TArray<AFGBuildable*>> ChainE = BuildChain(OSDevPointAimAt(ChainEAt),
			{ TEXT("FreightOver"), TEXT("FreightUnder"), TEXT("FluidOver"), TEXT("FluidUnder") });
		// Chain G: the frame-only under-track station and empty base and the under-track side-port bases, 8 m beside
		// chain E (side by side at the 8 m pitch), starting level with E's FreightUnder. The build gun stands 12 m to -Y,
		// so its aim crosses chain E low: over E's under bases and under E's over-track boxes. Side ports face +Y, away
		// from E (into chain F's lane: only a placement test). Chain F: the over-track ones, 8 m beside G (over next to
		// under), X -800..5600: clear of chain A's lone mirrored station (X 7200..8800, deck to Y -2814) and inside the
		// pad (its X ends at +128 m: dev73 put F at X 96..160 m and its last base found no floor).
		// Each head is aimed 8 m to +Y of the base actually built beside it, from nearly above: dev74 aimed G at a fixed
		// pad point from 12 m out and 3 m up, the grazing ray hit 1.2 m long, G snapped to 9 m from E, and F (aimed 8 m
		// from G's planned line) then overlapped G's lane on every try.
		auto BesideAim = [](TFunction<AFGBuildable*()> Neighbour)
		{
			return FOSDevAim([Neighbour](FOSDevTarget& Out)
			{
				AFGBuildable* Base = Neighbour();
				if (!Base)
				{
					return false;
				}
				Out.Point = Base->GetActorLocation() + FVector(0.0, OpenStations::PairTrackPitch, 10.0);
				Out.Approach = FVector(0.0, -1.0, 0.0);
				Out.bFromAbove = true;
				Out.AboveHeight = OpenStations::OverFrameTop + 420.0;  // capsule bottom ~2 m over the over-track lane's top
				return true;
			});
		};
		TSharedRef<TArray<AFGBuildable*>> ChainG = BuildChain(BesideAim([ChainE]() { return ChainE->IsValidIndex(1) ? (*ChainE)[1] : nullptr; }),
			{ TEXT("EmptyUnder"), TEXT("FreightUnderSide"), TEXT("FluidUnderSide") }, TEXT("StationUnder"));
		TSharedRef<TArray<AFGBuildable*>> ChainF = BuildChain(BesideAim([ChainG]() { return ChainG->IsValidIndex(0) ? (*ChainG)[0] : nullptr; }),
			{ TEXT("EmptyOver"), TEXT("FreightOverSide"), TEXT("FluidOverSide") }, TEXT("StationOver"));
		// Side by side: report each G/F head's distance from its neighbour (8 m expected; the lanes leave 10 cm).
		Step([ChainE, ChainG, ChainF](TFunction<void()> Next)
		{
			auto Pitch = [](const TCHAR* Label, AFGBuildable* A, AFGBuildable* B)
			{
				OSDevReport(*GLog, A && B ? FString::Printf(TEXT("PITCH %s: %.0f cm (X offset %.0f)"), Label,
					B->GetActorLocation().Y - A->GetActorLocation().Y, B->GetActorLocation().X - A->GetActorLocation().X)
					: FString::Printf(TEXT("PITCH %s: FAIL (not built)"), Label));
			};
			Pitch(TEXT("E->G"), ChainE->IsValidIndex(1) ? (*ChainE)[1] : nullptr, ChainG->IsValidIndex(0) ? (*ChainG)[0] : nullptr);
			Pitch(TEXT("G->F"), ChainG->IsValidIndex(0) ? (*ChainG)[0] : nullptr, ChainF->IsValidIndex(0) ? (*ChainF)[0] : nullptr);
			Next();
		});
		bOn = bTrain;
		TSharedRef<TArray<AFGBuildable*>> ChainD = BuildChain(OSDevPointAimAt(ChainDAt),
			{ TEXT("FreightIn"), TEXT("FreightInBelow"), TEXT("FreightOut"), TEXT("FreightOutBelow"), TEXT("FluidIn"), TEXT("FluidInBelow") });
		// Crane gantries on chain D's FreightOut (freight unloading) and FluidIn (fluid loading): the train test checks their
		// cranes; the other bases keep the side loader.
		for (const TPair<int32, const TCHAR*>& Crane : { TPair<int32, const TCHAR*>(3, TEXT("Gantry_Freight")), TPair<int32, const TCHAR*>(5, TEXT("Gantry_Fluid")) })
		{
			const int32 Index = Crane.Key;
			Build(Crane.Value, OSDevSlotAim([ChainD, Index]() { return ChainD->IsValidIndex(Index) ? (*ChainD)[Index] : nullptr; },
				UOSAttach_BaseGantrySlot::StaticClass(), 0), Ignore);
		}
		// Status screens on three of them: what the train moves must not count as the belts' (below, after the train).
		bOn = bTrain && Only.Screen();
		for (const int32 Index : { 1, 3, 5 })
		{
			Build(TEXT("Screen"), OSDevSlotAim([ChainD, Index]() { return ChainD->IsValidIndex(Index) ? (*ChainD)[Index] : nullptr; },
				UOSAttach_BaseScreenSlot::StaticClass(), 0), Ignore);
		}
		bOn = bTrain;
		// The train test (after the day shots) runs a train on chain D: loading-only and unloading-only, freight and fluid.
		Step([ChainD](TFunction<void()> Next)
		{
			GOSDevTrainChain.Reset();
			for (AFGBuildable* Base : *ChainD)
			{
				GOSDevTrainChain.Add(Base);
			}
			Next();
		});
		// Bases with ports above take no gantry (no slot; verify_assets checks the classes): the up ports are checked bare.
		bOn = bUpPorts;
		Step([World](TFunction<void()> Next)
		{
			OSDevCheckUpPorts(World, *GLog);
			Next();
		});
		// Build gun sampling (middle click) of a loading-only base, through the real input path: aim at its deck, press and
		// release the sample input. The menu recipe and the loading-only mode should be selected (OSLayoutModes.cpp).
		// dev29 called AFGBuildGun::OnActorSampled instead: our hook ran, but the recipe stayed the gantry's.
		Step([World, ChainC](TFunction<void()> Next)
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
		Shot(bUpPorts, { ChainCAt + FVector(4000.0, 1300.0, 900.0), FVector(-2500.0, 4500.0, 2500.0) });
		Shot(bUpPorts, { ChainCAt + FVector(1600.0, 1200.0, 1200.0), FVector(-1200.0, 2400.0, 1400.0) });
		// Status screens: on chain A's fluid base before it gets its gantry, on its freight base after (below), and on a base with
		// ports above, an over-track and an under-track one.
		auto Screen = [&Build, Ignore](TFunction<AFGBuildable*()> Base)
		{
			Build(TEXT("Screen"), OSDevSlotAim(MoveTemp(Base), UOSAttach_BaseScreenSlot::StaticClass(), 0), Ignore);
		};
		bOn = bScreen;
		Screen([Plan]() { return Plan->Chain.IsValidIndex(2) ? Plan->Chain[2] : nullptr; });
		bOn = bScreen && bUpPorts;
		Screen([ChainC]() { return ChainC->IsValidIndex(1) ? (*ChainC)[1] : nullptr; });
		bOn = bScreen && bVertical;
		Screen([ChainE]() { return ChainE->IsValidIndex(1) ? (*ChainE)[1] : nullptr; });
		// An under-track base's by aiming at the middle of its own track, which must count as the base; the next one's by its rim.
		Build(TEXT("Screen"), FOSDevAim([ChainE](FOSDevTarget& Out)
		{
			const AFGBuildable* Under = ChainE->IsValidIndex(2) ? (*ChainE)[2] : nullptr;
			AActor* Track = AOSStationPieceHologram::FindTrackOf(Under);
			OSDevReport(*GLog, FString::Printf(TEXT("SCREENAIM %s: at its track %s, whose base is %s"), *GetNameSafe(Under), *GetNameSafe(Track),
				*GetNameSafe(AOSStationPieceHologram::FindBaseOfTrack(Track))));
			if (!Under || !Track)
			{
				return false;
			}
			Out.Point = Under->GetActorTransform().TransformPosition(FVector(0.0, 0.0, 20.0));
			Out.Expected = Track;
			Out.Approach = Under->GetActorTransform().TransformVectorNoScale(FVector(0.0, 1.0, 0.0));
			Out.bFromAbove = true;
			return true;
		}), Ignore);
		Screen([ChainE]() { return ChainE->IsValidIndex(4) ? (*ChainE)[4] : nullptr; });
		// Pieces on the chain: a gantry on the +Y slot of every base, a walkway on the first.
		bOn = bGantry;
		const TCHAR* GantryStyles[] = { TEXT("Gantry_Station"), TEXT("Gantry_Freight"), TEXT("Gantry_Fluid"), TEXT("Gantry_Freight") };
		for (int32 ChainIndex = 0; ChainIndex < 4; ++ChainIndex)
		{
			Build(GantryStyles[ChainIndex],
				OSDevSlotAim([Plan, ChainIndex]() { return Plan->Chain.IsValidIndex(ChainIndex) ? Plan->Chain[ChainIndex] : nullptr; }, UOSAttach_BaseGantrySlot::StaticClass(), 0),
				[Plan](AFGBuildable* Built) { Plan->Gantries.Add(Built); });
		}
		bOn = bScreen;
		Screen([Plan]() { return Plan->Chain.IsValidIndex(1) ? Plan->Chain[1] : nullptr; });
		Step([World](TFunction<void()> Next)
		{
			OSDevFillScreenBases(World);
			FTimerHandle Handle;
			World->GetTimerManager().SetTimer(Handle, FTimerDelegate::CreateWeakLambda(World, [World, Next]()
			{
				OSDevCheckScreens(World);
				Next();
			}), 5.0f, false);
		});
		// Pairs. A mirrored station back to back with chain A's station (tracks 8 m apart,
		// Modular Stations' pair layout), built AFTER chain A's station got its gantry: the mod must add the matching gantry
		// on it by itself, for free. The player gets one gantry's cost first, so a charge would
		// show; the check wants the count unchanged.
		bOn = bPair;
		TSharedRef<AFGBuildable*> Mirrored = MakeShared<AFGBuildable*>(nullptr);
		TSharedRef<AFGBuildable*> Lone = MakeShared<AFGBuildable*>(nullptr);
		TSharedRef<int32> BeamsBefore = MakeShared<int32>(0);
		const TSubclassOf<UFGItemDescriptor> SteelBeam = LoadClass<UFGItemDescriptor>(nullptr, TEXT("/Game/FactoryGame/Resource/Parts/SteelPlate/Desc_SteelPlate.Desc_SteelPlate_C"));
		auto GiveGantryCost = [&Step, World, BeamsBefore, SteelBeam](const TCHAR* Piece)
		{
			Step([World, BeamsBefore, SteelBeam, Piece](TFunction<void()> Next)
			{
				OSDevSetPieceCost(World, Piece, true);
				*BeamsBefore = OSDevPlayerItems(World, SteelBeam);
				Next();
			});
		};
		// Checked 2.5 s later: the pair is completed 1 s after a build.
		auto CheckPair = [&Step, World, BeamsBefore](const TCHAR* Label, TFunction<AFGBuildable*()> Base, const TCHAR* WantedClass)
		{
			Step([World, BeamsBefore, Label, Base, WantedClass](TFunction<void()> Next)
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
			// Off the deck's middle and from above its -X end (OSDevPairAimFromAbove): the default stand, 12 m to -Y,
			// is where the new station goes (FGCDEncroachingPlayer on try 0 in every run), and the other stands looked
			// through or past chain A's gantry tower at deck X 0 (AIM MISS on the gantry: the PAIR/B2B/BEAMEND fails
			// of dev76-dev93).
			Out.Point = Plan->Chain[0]->GetActorTransform().TransformPosition(FVector(-400.0, 600.0, 101.0));
			Out.Expected = Plan->Chain[0];
			OSDevPairAimFromAbove(Out, Plan->Chain[0]);
			return true;
		}, [Mirrored](AFGBuildable* Built) { *Mirrored = Built; });
		CheckPair(TEXT("base built behind a gantry"), [Mirrored]() { return *Mirrored; }, TEXT("Build_OS_Gantry_Station_C"));
		Shot(bPair, { ChainAt });
		// The station roof where the pair's two halves meet (base Y -400): close, from above; then the whole pair from its end.
		Shot(bPair, { ChainAt + FVector(0.0, -400.0, 1900.0), FVector(-1150.0, -650.0, 800.0) });
		Shot(bPair, { ChainAt + FVector(0.0, -400.0, 1200.0), FVector(-3300.0, -500.0, 500.0) });
		// Same-handed back to back: a plain station aimed at chain B's station's deck goes 8 m
		// behind its track, turned around. Then a gantry on chain B's station: the mod adds the matching one behind.
		TSharedRef<AFGBuildable*> Behind = MakeShared<AFGBuildable*>(nullptr);
		Build(TEXT("Station"), [ChainB](FOSDevTarget& Out)
		{
			if (!ChainB->IsValidIndex(0) || !(*ChainB)[0])
			{
				return false;
			}
			// Inside the same-hand snap's window (deck Y <= 700, |X| <= 600: OSBaseHooks), from above (as above: the
			// default stand encroached, and the -X retry's grazing hit chained the station at the end instead).
			Out.Point = (*ChainB)[0]->GetActorTransform().TransformPosition(FVector(-400.0, 600.0, 101.0));
			Out.Expected = (*ChainB)[0];
			OSDevPairAimFromAbove(Out, (*ChainB)[0]);
			return true;
		}, [Behind](AFGBuildable* Built) { *Behind = Built; });
		Step([ChainB, Behind](TFunction<void()> Next)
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
		Shot(bPair, { ChainBAt + FVector(0.0, -400.0, 1850.0), FVector(-2500.0, -3500.0, 1200.0) });
		// Station Gantries back to back on cargo bases: a station aimed at chain B's freight base's deck, then at its fluid
		// base's, goes 8 m behind each, turned around; then a Station Gantry on the cargo base: the mod adds the matching
		// one on the station. The cargo base's gantry faces +Y, so it shows the other half (the crane-kit far half,
		// Gantry_Station_C_Far); HALVES below checks the halves, the shots show the join.
		// The third pair is Fluid-style, on chain B's unloading fluid base.
		for (const int32 CargoIndex : { 1, 2, 3 })
		{
			const TCHAR* const Style = CargoIndex == 3 ? TEXT("Gantry_Fluid") : TEXT("Gantry_Station");
			TSharedRef<AFGBuildable*> CargoPartner = MakeShared<AFGBuildable*>(nullptr);
			Build(TEXT("Station"), [ChainB, CargoIndex](FOSDevTarget& Out)
			{
				if (!ChainB->IsValidIndex(CargoIndex) || !(*ChainB)[CargoIndex])
				{
					return false;
				}
				// Nearer the middle than the station pairs' aim: from above, the ray meets the cargo block's roof (~7.6 m over
				// the deck) first, ~3 m toward the stand (-X) and ~0.6 m to +Y; dev155 aimed at X -400 and hit X -700, outside
				// the same-hand snap window (|X| <= 600, deck Y <= 700), so vanilla chaining took over and encroached.
				Out.Point = (*ChainB)[CargoIndex]->GetActorTransform().TransformPosition(FVector(200.0, 500.0, 101.0));
				Out.Expected = (*ChainB)[CargoIndex];
				OSDevPairAimFromAbove(Out, (*ChainB)[CargoIndex]);
				return true;
			}, [CargoPartner](AFGBuildable* Built) { *CargoPartner = Built; });
			Step([ChainB, CargoIndex, CargoPartner](TFunction<void()> Next)
			{
				const AFGBuildable* Target = ChainB->IsValidIndex(CargoIndex) ? (*ChainB)[CargoIndex] : nullptr;
				const AFGBuildable* Made = *CargoPartner;
				if (Target && Made)
				{
					const FVector Local = Target->GetActorTransform().InverseTransformPosition(Made->GetActorLocation());
					const double Turn = FMath::Abs(FRotator::NormalizeAxis(Made->GetActorRotation().Yaw - Target->GetActorRotation().Yaw));
					const bool bPass = FMath::Abs(Local.X) < 5.0 && FMath::Abs(Local.Y + 800.0) < 5.0 && FMath::Abs(Local.Z) < 5.0 && FMath::Abs(Turn - 180.0) < 1.0;
					OSDevReport(*GLog, FString::Printf(TEXT("B2B station behind %s %s: %s at %s, turned %.1f"), *Target->GetName(), bPass ? TEXT("PASS") : TEXT("FAIL"),
						*Made->GetName(), *OSDevVec(Local), Turn));
				}
				else
				{
					OSDevReport(*GLog, FString::Printf(TEXT("B2B station behind chain B base %d FAIL: not built"), CargoIndex));
				}
				Next();
			});
			GiveGantryCost(Style);
			Build(Style, OSDevSlotAim([ChainB, CargoIndex]() { return ChainB->IsValidIndex(CargoIndex) ? (*ChainB)[CargoIndex] : nullptr; },
				UOSAttach_BaseGantrySlot::StaticClass(), 0), Ignore);
			CheckPair(CargoIndex == 1 ? TEXT("station gantry on a freight base") : CargoIndex == 2 ? TEXT("station gantry on a fluid base") : TEXT("fluid gantry on a fluid base"),
				[CargoPartner]() { return *CargoPartner; }, CargoIndex == 3 ? TEXT("Build_OS_Gantry_Fluid_C") : TEXT("Build_OS_Gantry_Station_C"));
		}
		// A Station Gantry with nothing behind it, on chain B's last base: it must show its beam end (BEAMEND below).
		TSharedRef<AFGBuildable*> LoneStyle = MakeShared<AFGBuildable*>(nullptr);
		Build(TEXT("Gantry_Station"), OSDevSlotAim([ChainB]() { return ChainB->IsValidIndex(4) ? (*ChainB)[4] : nullptr; }, UOSAttach_BaseGantrySlot::StaticClass(), 0),
			[LoneStyle](AFGBuildable* Built) { *LoneStyle = Built; });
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
		Step([World, BeamsBefore, SteelBeam](TFunction<void()> Next)
		{
			OSDevSetPieceCost(World, TEXT("Gantry_Station"), false);
			*BeamsBefore = OSDevPlayerItems(World, SteelBeam);
			Next();
		});
		Build(TEXT("Gantry_Station"), OSDevSlotAim([Lone]() { return *Lone; }, UOSAttach_BaseGantrySlot::StaticClass(), 0), Ignore);
		CheckPair(TEXT("builder has no steel"), [LoneBehind]() { return *LoneBehind; }, TEXT("Build_OS_Gantry_Station_C"));
		// Rename chain A's station: the vanilla name text must stay hidden after a rename too (it came back in #11/#12).
		bOn = bGantry;
		Step([Plan](TFunction<void()> Next)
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
		Step([World, Walkway](TFunction<void()> Next) { OSDevClimbTest(World, *Walkway, 550.0, 6.0f, Next); });
		// A walkway on chain A's freight gantry (a crane gantry on a freight base): the narrow catwalk, kit set OSKit_K.
		TSharedRef<AFGBuildable*> CraneWalkway = MakeShared<AFGBuildable*>(nullptr);
		Build(TEXT("Walkway"), OSDevSlotAim(GantryAt(1), UOSAttach_GantryTopSlot::StaticClass(), 0), [CraneWalkway](AFGBuildable* Built) { *CraneWalkway = Built; });
		Step([CraneWalkway](TFunction<void()> Next)
		{
			const AOSStationPiece* Piece = Cast<AOSStationPiece>(*CraneWalkway);
			const FName Kit = Piece ? Piece->GetAppliedKitTag() : NAME_None;
			OSDevReport(*GLog, FString::Printf(TEXT("CATWALK %s: walkway %s on a crane gantry, kit set %s"),
				Kit == FName(TEXT("OSKit_K")) ? TEXT("PASS") : TEXT("FAIL"), *GetNameSafe(Piece), *Kit.ToString()));
			Next();
		});
		// Climb the narrow catwalk's ladder from the ground behind the base, up its back wall to the floor (base Z 1400).
		Step([World, CraneWalkway](TFunction<void()> Next) { OSDevClimbTest(World, *CraneWalkway, 1150.0, 10.0f, Next); });
		// And the wide catwalk on a cargo base (kit set OSKit_C), on the lone Station Gantry: its ladder up the base's back.
		TSharedRef<AFGBuildable*> WideWalkway = MakeShared<AFGBuildable*>(nullptr);
		Build(TEXT("Walkway"), OSDevSlotAim([LoneStyle]() { return *LoneStyle; }, UOSAttach_GantryTopSlot::StaticClass(), 0),
			[WideWalkway](AFGBuildable* Built) { *WideWalkway = Built; });
		Step([World, WideWalkway](TFunction<void()> Next)
		{
			const AOSStationPiece* Piece = Cast<AOSStationPiece>(*WideWalkway);
			const FName Kit = Piece ? Piece->GetAppliedKitTag() : NAME_None;
			OSDevReport(*GLog, FString::Printf(TEXT("CATWALK %s: walkway %s on a station gantry over a cargo base, kit set %s"),
				Kit == FName(TEXT("OSKit_C")) ? TEXT("PASS") : TEXT("FAIL"), *GetNameSafe(Piece), *Kit.ToString()));
			OSDevClimbTest(World, *WideWalkway, 550.0, 10.0f, Next);
		});
		// Footbridges: level over the cargo base, stepped over chain A's station. Each is alone at first: end railing shown,
		// and a player walking out over it is stopped there.
		auto BridgeCheck = [&Step, World](const TCHAR* Label, TSharedRef<AFGBuildable*> Bridge, const TCHAR* Kit, const bool bWantEnd)
		{
			Step([World, Label, Bridge, Kit, bWantEnd](TFunction<void()> Next)
			{
				FTimerHandle Handle;
				World->GetTimerManager().SetTimer(Handle, FTimerDelegate::CreateWeakLambda(World, [Label, Bridge, Kit, bWantEnd, Next]()
				{
					OSDevReportBridge(Label, *Bridge, Kit, bWantEnd);
					Next();
				}), 1.0f, false);
			});
		};
		// From the catwalk, 1 m behind the bridge's start, to its end; Beyond: how far past the end the walk goes.
		auto BridgeWalk = [&Step, World](const TCHAR* Label, TSharedRef<AFGBuildable*> Bridge, const double Beyond, const double BeyondZ, const bool bArrive)
		{
			Step([World, Label, Bridge, Beyond, BeyondZ, bArrive](TFunction<void()> Next)
			{
				const AOSStationPiece* Piece = Cast<AOSStationPiece>(*Bridge);
				FVector Tip;
				if (!Piece || !Piece->GetBridgeTip(Tip))
				{
					OSDevReport(*GLog, FString::Printf(TEXT("WALK %s FAIL: no footbridge"), Label));
					Next();
					return;
				}
				const FVector Out = -Piece->GetActorQuat().GetAxisY();
				OSDevWalkTest(World, Label, Piece->GetActorLocation() - Out * 100.0, Tip + Out * Beyond + FVector(0.0, 0.0, BeyondZ), bArrive, 12.0f, Next);
			});
		};
		TSharedRef<AFGBuildable*> LevelBridge = MakeShared<AFGBuildable*>(nullptr);
		TSharedRef<AFGBuildable*> StepBridge = MakeShared<AFGBuildable*>(nullptr);
		Build(TEXT("Bridge"), OSDevSlotAim([WideWalkway]() { return *WideWalkway; }, UOSAttach_WalkwayBridgeSlot::StaticClass(), 0),
			[LevelBridge](AFGBuildable* Built) { *LevelBridge = Built; });
		BridgeCheck(TEXT("over a cargo base"), LevelBridge, TEXT("OSKit_C"), true);
		BridgeWalk(TEXT("out over the level footbridge"), LevelBridge, 0.0, 0.0, false);
		Build(TEXT("Bridge"), OSDevSlotAim([Walkway]() { return *Walkway; }, UOSAttach_WalkwayBridgeSlot::StaticClass(), 0),
			[StepBridge](AFGBuildable* Built) { *StepBridge = Built; });
		BridgeCheck(TEXT("over a station base"), StepBridge, TEXT("OSKit_S"), true);
		BridgeWalk(TEXT("up the steps and out"), StepBridge, 0.0, 0.0, false);
		Step([](TFunction<void()> Next) { OSDevReportTrainHeights(); Next(); });
		// Stairs down to the deck, behind both halves of the pair. The way up is straight, to the landing's far railing; then to
		// the side, onto the catwalk (stairs frame: the flight along +Y, the catwalk's back edge at X -435).
		struct FLeg { const TCHAR* Name; FVector From, To; bool bArrive; };
		auto LegWalks = [&Step, World](const TCHAR* Label, TSharedRef<AFGBuildable*> Stairs, const TArray<FLeg>& Legs)
		{
			for (const FLeg& Leg : Legs)
			{
				Step([World, Label, Stairs, Leg](TFunction<void()> Next)
				{
					const AOSStationPiece* Piece = Cast<AOSStationPiece>(*Stairs);
					const FString Name = FString::Printf(TEXT("%s (%s)"), Leg.Name, Label);
					if (!Piece || !Piece->GetParentPiece())
					{
						OSDevReport(*GLog, FString::Printf(TEXT("WALK %s FAIL: no stairs on a walkway"), *Name));
						Next();
						return;
					}
					const FTransform Frame = Piece->GetActorTransform();
					OSDevWalkTest(World, Name, Frame.TransformPosition(Leg.From), Frame.TransformPosition(Leg.To), Leg.bArrive, 12.0f, Next);
				});
			}
		};
		const TArray<FLeg> DeckLegs = { { TEXT("up the stairs from the deck"), FVector(0.0, 1040.0, -691.0), FVector(0.0, -140.0, 0.0), false },
			{ TEXT("from the landing onto the catwalk"), FVector(0.0, -100.0, 0.0), FVector(-520.0, -100.0, 0.0), true },
			{ TEXT("down the stairs to the deck"), FVector(0.0, -60.0, 0.0), FVector(0.0, 1040.0, -691.0), true } };
		TSharedRef<AFGBuildable*> Stairs = MakeShared<AFGBuildable*>(nullptr);
		Build(TEXT("Stairs"), OSDevSlotAim([Walkway]() { return *Walkway; }, UOSAttach_WalkwayStairsSlot::StaticClass(), 0),
			[Stairs](AFGBuildable* Built) { *Stairs = Built; });
		LegWalks(TEXT("chain A's station"), Stairs, DeckLegs);
		// Connecting stairs. LINK: whether the railing at their top shows; WALK: up to it, or past it onto the next walkway.
		auto LinkCheck = [&Step, World](const TCHAR* Label, TSharedRef<AFGBuildable*> Link, const bool bWantEnd)
		{
			Step([World, Label, Link, bWantEnd](TFunction<void()> Next)
			{
				const AOSStationPiece* Piece = Cast<AOSStationPiece>(*Link);
				const AOSStationPiece* Below = Piece ? Piece->GetParentPiece() : nullptr;
				const bool bPass = Below && Below->GetKind() == EOSPieceKind::Walkway && Piece->IsBeamEndShown() == bWantEnd;
				OSDevReport(*GLog, FString::Printf(TEXT("LINK %s %s: %s on %s, end railing %d (wanted %d)"), Label, bPass ? TEXT("PASS") : TEXT("FAIL"),
					*GetNameSafe(Piece), *GetNameSafe(Below), Piece ? Piece->IsBeamEndShown() : -1, bWantEnd));
				if (!bPass)
				{
					Next();
					return;
				}
				const FTransform Frame = Piece->GetActorTransform();
				OSDevWalkTest(World, FString::Printf(TEXT("up the connecting stairs (%s)"), Label), Frame.TransformPosition(FVector(0.0, 120.0, 0.0)),
					Frame.TransformPosition(bWantEnd ? FVector(0.0, -700.0, 580.0) : FVector(0.0, -800.0, 600.0)), !bWantEnd, 12.0f, [World, Label, Frame, Next]()
				{
					OSDevWalkTest(World, FString::Printf(TEXT("down the connecting stairs (%s)"), Label), Frame.TransformPosition(FVector(0.0, -650.0, 545.0)),
						Frame.TransformPosition(FVector(0.0, 120.0, 0.0)), true, 12.0f, Next);
				});
			});
		};
		// On chain A's station, toward its freight base (+X): that has a crane gantry, whose narrow walkway doesn't reach.
		TSharedRef<AFGBuildable*> LoneLink = MakeShared<AFGBuildable*>(nullptr);
		Build(TEXT("Link"), OSDevSlotAim([Walkway]() { return *Walkway; }, UOSAttach_WalkwayLinkSlot::StaticClass(), -2),
			[LoneLink](AFGBuildable* Built) { *LoneLink = Built; });
		// On an empty base after chain B's last one, back (-X) to that one's wide walkway.
		TSharedRef<AFGBuildable*> LinkBase = MakeShared<AFGBuildable*>(nullptr);
		TSharedRef<AFGBuildable*> LinkGantry = MakeShared<AFGBuildable*>(nullptr);
		TSharedRef<AFGBuildable*> LinkWalkway = MakeShared<AFGBuildable*>(nullptr);
		TSharedRef<AFGBuildable*> Link = MakeShared<AFGBuildable*>(nullptr);
		Build(TEXT("Empty"), OSDevAfterAim([ChainB]() { return ChainB->IsValidIndex(4) ? (*ChainB)[4] : nullptr; }), [LinkBase](AFGBuildable* Built) { *LinkBase = Built; });
		Build(TEXT("Gantry_Station"), OSDevSlotAim([LinkBase]() { return *LinkBase; }, UOSAttach_BaseGantrySlot::StaticClass(), 0),
			[LinkGantry](AFGBuildable* Built) { *LinkGantry = Built; });
		Build(TEXT("Walkway"), OSDevSlotAim([LinkGantry]() { return *LinkGantry; }, UOSAttach_GantryTopSlot::StaticClass(), 0),
			[LinkWalkway](AFGBuildable* Built) { *LinkWalkway = Built; });
		Build(TEXT("Link"), OSDevSlotAim([LinkWalkway]() { return *LinkWalkway; }, UOSAttach_WalkwayLinkSlot::StaticClass(), -1),
			[Link](AFGBuildable* Built) { *Link = Built; });
		LinkCheck(TEXT("beside a crane gantry's walkway"), LoneLink, true);
		LinkCheck(TEXT("to a fluid base's walkway"), Link, false);
		// Ground stairs, behind that fluid base (ports below): up both flights, each to the railing of its landing, then onto the
		// catwalk, whose back railing must be open. A walkway over side ports (chain B's base 2) must not offer them.
		TSharedRef<AFGBuildable*> Ground = MakeShared<AFGBuildable*>(nullptr);
		TSharedRef<AFGBuildable*> SideWalkway = MakeShared<AFGBuildable*>(nullptr);
		Build(TEXT("Ground"), OSDevSlotAim([WideWalkway]() { return *WideWalkway; }, UOSAttach_WalkwayGroundSlot::StaticClass(), 0),
			[Ground](AFGBuildable* Built) { *Ground = Built; });
		Build(TEXT("Walkway"), OSDevSlotAim([World, ChainB]() -> AFGBuildable*
		{
			TArray<AOSStationPiece*> Gantries;
			if (const UOSPieceRegistry* Registry = UOSPieceRegistry::Get(World); Registry && ChainB->IsValidIndex(2))
			{
				Registry->GetGantriesOn((*ChainB)[2], Gantries);
			}
			return Gantries.Num() > 0 ? Gantries[0] : nullptr;
		}, UOSAttach_GantryTopSlot::StaticClass(), 0), [SideWalkway](AFGBuildable* Built) { *SideWalkway = Built; });
		LegWalks(TEXT("behind a fluid base"), Ground, { { TEXT("up the ground stairs' lower flight"), FVector(200.0, -100.0, -1391.0), FVector(200.0, 1075.0, -695.5), false },
			{ TEXT("up the ground stairs' upper flight"), FVector(0.0, 1035.0, -695.5), FVector(0.0, -140.0, 0.0), false },
			{ TEXT("across the ground stairs' landing"), FVector(0.0, 1035.0, -695.5), FVector(250.0, 1035.0, -695.5), false },
			{ TEXT("from the ground stairs onto the catwalk"), FVector(0.0, -100.0, 0.0), FVector(-260.0, -100.0, 0.0), true },
			{ TEXT("down the ground stairs' upper flight"), FVector(0.0, -60.0, 0.0), FVector(0.0, 1035.0, -695.5), true },
			{ TEXT("down the ground stairs' lower flight"), FVector(200.0, 1035.0, -695.5), FVector(200.0, -100.0, -1391.0), true } });
		Step([WideWalkway, SideWalkway](TFunction<void()> Next)
		{
			auto Offered = [](const AOSStationPiece* Piece)
			{
				int32 Count = 0;
				TArray<const FFGAttachmentPoint*> Points;
				if (Piece)
				{
					Piece->GetAttachmentPoints(Points);
				}
				for (const FFGAttachmentPoint* Point : Points)
				{
					Count += Point && Point->Type == UOSAttach_WalkwayGroundSlot::StaticClass() && Piece->IsPointActive(*Point) ? 1 : 0;
				}
				return Count;
			};
			const AOSStationPiece* Wide = Cast<AOSStationPiece>(*WideWalkway);
			const AOSStationPiece* Side = Cast<AOSStationPiece>(*SideWalkway);
			const bool bPass = Wide && Side && Offered(Wide) == 1 && Offered(Side) == 0 && Wide->IsBackOpen() && !Side->IsBackOpen();
			OSDevReport(*GLog, FString::Printf(TEXT("GROUND %s: slots %d over ports below (wanted 1), %d over side ports (wanted 0); back railing open %d and %d"),
				bPass ? TEXT("PASS") : TEXT("FAIL"), Offered(Wide), Offered(Side), Wide ? Wide->IsBackOpen() : -1, Side ? Side->IsBackOpen() : -1));
			Next();
		});
		// The other half, from the mirrored station's walkway: the two meet, no end railings, and one can walk across and down
		// onto the other catwalk (its edge is 8.3 m past the middle, 1.54 m lower than the deck).
		bOn = bPair;
		TSharedRef<AFGBuildable*> PairWalkway = MakeShared<AFGBuildable*>(nullptr);
		TSharedRef<AFGBuildable*> PairBridge = MakeShared<AFGBuildable*>(nullptr);
		Build(TEXT("Walkway"), OSDevSlotAim([World, Mirrored]() -> AFGBuildable*
		{
			TArray<AOSStationPiece*> Gantries;
			if (const UOSPieceRegistry* Registry = UOSPieceRegistry::Get(World); Registry && *Mirrored)
			{
				Registry->GetGantriesOn(*Mirrored, Gantries);
			}
			return Gantries.Num() > 0 ? Gantries[0] : nullptr;
		}, UOSAttach_GantryTopSlot::StaticClass(), 0), [PairWalkway](AFGBuildable* Built) { *PairWalkway = Built; });
		Build(TEXT("Bridge"), OSDevSlotAim([PairWalkway]() { return *PairWalkway; }, UOSAttach_WalkwayBridgeSlot::StaticClass(), 0),
			[PairBridge](AFGBuildable* Built) { *PairBridge = Built; });
		BridgeCheck(TEXT("the pair's first half"), StepBridge, TEXT("OSKit_S"), false);
		BridgeCheck(TEXT("the pair's second half"), PairBridge, TEXT("OSKit_S"), false);
		BridgeWalk(TEXT("across the pair and down the other side"), StepBridge, 930.0, -154.0, true);
		TSharedRef<AFGBuildable*> PairStairs = MakeShared<AFGBuildable*>(nullptr);
		Build(TEXT("Stairs"), OSDevSlotAim([PairWalkway]() { return *PairWalkway; }, UOSAttach_WalkwayStairsSlot::StaticClass(), 0),
			[PairStairs](AFGBuildable* Built) { *PairStairs = Built; });
		LegWalks(TEXT("the mirrored station"), PairStairs, DeckLegs);
		bOn = bGantry;
		// Beam ends: hidden where a partner's beam meets (chain A's station) or a span continues it (freight, empty), shown on
		// the lone fluid gantry only. The lone mirrored station's meets its free partner now (when partners were charged, the partner
		// wasn't built when the player had no steel, and its beam end showed).
		bOn = bPair;
		Step([World, Plan, Lone, LoneStyle](TFunction<void()> Next)
		{
			FTimerHandle Handle;
			World->GetTimerManager().SetTimer(Handle, FTimerDelegate::CreateWeakLambda(World, [World, Plan, Lone, LoneStyle, Next]()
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
				Expected.Emplace(*LoneStyle, true);
				for (const TPair<AFGBuildable*, bool>& Want : Expected)
				{
					const AOSStationPiece* Gantry = Cast<AOSStationPiece>(Want.Key);
					OSDevReport(*GLog, FString::Printf(TEXT("BEAMEND %s %s: shown %d, expected %d"), *GetNameSafe(Gantry),
						Gantry && Gantry->IsBeamEndShown() == Want.Value ? TEXT("PASS") : TEXT("FAIL"), Gantry ? Gantry->IsBeamEndShown() : -1, Want.Value));
				}
				OSDevReportHalves(World);
				Next();
			}), 1.0f, false);
		});
		// Paint on the add-on pieces (they share their cut meshes' vanilla materials with the decks).
		bOn = bGantry;
		Step([Plan, Walkway](TFunction<void()> Next)
		{
			OSDevPaint(Plan->Gantries.IsValidIndex(1) ? Plan->Gantries[1] : nullptr, TEXT("SwatchDesc_Slot5"));
			OSDevPaint(*Walkway, TEXT("SwatchDesc_Slot7"));
			Next();
		});
		// Paint check: chain A's station and freight base in two different swatches (the decks are cut at runtime).
		Step([Plan](TFunction<void()> Next)
		{
			OSDevPaint(Plan->Chain.IsValidIndex(0) ? Plan->Chain[0] : nullptr, TEXT("SwatchDesc_Slot3"));
			OSDevPaint(Plan->Chain.IsValidIndex(1) ? Plan->Chain[1] : nullptr, TEXT("SwatchDesc_Slot9"));
			Next();
		});
		// Close-ups of the runtime-cut decks: station, freight, fluid (chain A), and the lone mirrored station.
		Shot(bGantry, { ChainAt + FVector(0.0, 700.0, 100.0), FVector(-900.0, -1600.0, 900.0) });
		Shot(bGantry, { ChainAt + FVector(1600.0, 700.0, 300.0), FVector(-900.0, -2000.0, 1200.0) });
		Shot(bGantry, { ChainAt + FVector(3200.0, 700.0, 300.0), FVector(-900.0, -2000.0, 1200.0) });
		Shot(bPair, { ChainAt + FVector(8000.0, -1500.0, 100.0), FVector(-900.0, 1600.0, 900.0) });
		// The middle pieces from the track side (behind the row, -Y) and from above: gantry tips, spans and the beam end at
		// one height across station and cargo bases, and the lone pair with its beam end.
		Shot(bGantry, { ChainAt + FVector(3200.0, -800.0, 1850.0), FVector(-2500.0, -4000.0, 600.0) });
		Shot(bGantry, { ChainAt + FVector(2400.0, 0.0, 1850.0), FVector(-1500.0, -1500.0, 4500.0) });
		Shot(bPair, { ChainAt + FVector(8000.0, -1900.0, 1500.0), FVector(-2500.0, 3500.0, 1500.0) });
		// From behind chain A's freight base: the ladder up its back wall to the narrow catwalk (last, so the others keep
		// their numbers).
		Shot(bGantry, { ChainAt + FVector(1260.0, 1320.0, 700.0), FVector(1000.0, 1900.0, 400.0) });
		// Chain E (over/under spike), from across its track: shot 14.
		Shot(bVertical, { Origin + FVector(2400.0, -4600.0, 500.0), FVector(-2600.0, -3200.0, 1600.0) });
		// Chains E, G and F side by side (8 m apart), from high up on the -Y side: shot 15. Chain F (over-track frame-only
		// bases and side ports) from above its +Y side (the ports' side), over chain A's gantries: shot 16.
		Shot(bVertical, { Origin + FVector(2400.0, -3800.0, 0.0), FVector(-1800.0, -2600.0, 3200.0) });
		Shot(bVertical, { Origin + FVector(2400.0, -3000.0, 700.0), FVector(-1800.0, 2000.0, 3000.0) });
		// Station Gantries back to back on chain B's freight and fluid bases (built with the pair group): where each pair's
		// beams meet (base Y -400), close from above, then both pairs from above the partner stations' side (last, so the
		// others keep their numbers).
		Shot(bPair, { ChainBAt + FVector(1600.0, -400.0, 1900.0), FVector(-1150.0, -650.0, 800.0) });
		Shot(bPair, { ChainBAt + FVector(3200.0, -400.0, 1900.0), FVector(-1150.0, -650.0, 800.0) });
		Shot(bPair, { ChainBAt + FVector(2400.0, -400.0, 1500.0), FVector(-1500.0, -3500.0, 1500.0) });
		// The Fluid-style pair's join, and the lone Station Gantry's beam end next to it.
		Shot(bPair, { ChainBAt + FVector(4800.0, -400.0, 1900.0), FVector(-1150.0, -650.0, 800.0) });
		Shot(bPair, { ChainBAt + FVector(6400.0, -300.0, 1800.0), FVector(1000.0, -1100.0, 500.0) });
		// Footbridges: the level one over the cargo base (from the track side, and its end from its other side), the pair over
		// chain A's station (from between the towers along the track, its steps from the catwalk, and from below).
		Shot(bGantry, { ChainBAt + FVector(6400.0, 0.0, 1420.0), FVector(-1300.0, -1300.0, 500.0) });
		Shot(bGantry, { ChainBAt + FVector(6400.0, -300.0, 1420.0), FVector(520.0, -520.0, 200.0) });
		Shot(bGantry, { ChainAt + FVector(0.0, -400.0, 900.0), FVector(-1700.0, -100.0, 350.0) });
		Shot(bGantry, { ChainAt + FVector(0.0, 200.0, 900.0), FVector(330.0, 520.0, 260.0) });
		Shot(bGantry, { ChainAt + FVector(0.0, 100.0, 880.0), FVector(-650.0, -500.0, -420.0) });
		// The stairs behind chain A's station: whole, the foot, the landing from the catwalk's side, its corner from outside, from
		// below; and those behind the mirrored station (its frame: X and Y negated about its track, 8 m behind chain A's).
		Shot(bGantry, { ChainAt + FVector(150.0, 1080.0, 480.0), FVector(-950.0, 1350.0, 450.0) });
		Shot(bGantry, { ChainAt + FVector(-340.0, 1180.0, 190.0), FVector(-330.0, 370.0, 130.0) });
		Shot(bGantry, { ChainAt + FVector(600.0, 1060.0, 820.0), FVector(-380.0, -360.0, 330.0) });
		Shot(bGantry, { ChainAt + FVector(660.0, 1080.0, 790.0), FVector(420.0, 520.0, 250.0) });
		Shot(bGantry, { ChainAt + FVector(480.0, 1120.0, 640.0), FVector(-420.0, 560.0, -420.0) });
		Shot(bPair, { ChainAt + FVector(-150.0, -1880.0, 480.0), FVector(950.0, -1350.0, 450.0) });
		// Connecting stairs: up to the fluid base's walkway (from the track's side, and their top), and the one that ends at a railing.
		Shot(bGantry, { ChainBAt + FVector(7400.0, 700.0, 1080.0), FVector(550.0, -1250.0, 450.0) });
		Shot(bGantry, { ChainBAt + FVector(7180.0, 760.0, 1400.0), FVector(420.0, -330.0, 260.0) });
		Shot(bGantry, { ChainAt + FVector(500.0, 720.0, 1080.0), FVector(-650.0, -1150.0, 450.0) });
		// The wide walkway's floor from behind, either side of the tower (it had holes there).
		Shot(bGantry, { ChainBAt + FVector(6900.0, 900.0, 1391.0), FVector(700.0, 900.0, 900.0) });
		// Ground stairs: whole, from both ends; the landing halfway; the top, from outside.
		Shot(bGantry, { ChainBAt + FVector(6500.0, 1450.0, 680.0), FVector(-1600.0, 1850.0, 1000.0) });
		Shot(bGantry, { ChainBAt + FVector(6550.0, 1450.0, 680.0), FVector(1550.0, 1550.0, 220.0) });
		Shot(bGantry, { ChainBAt + FVector(5980.0, 1520.0, 700.0), FVector(-580.0, 480.0, 300.0) });
		Shot(bGantry, { ChainBAt + FVector(7060.0, 1380.0, 1400.0), FVector(-360.0, 370.0, 400.0) });
		// Status screens: freight (from the front, from the side with its legs, from far off), fluid, ports above, over and under the track.
		Shot(bScreen, { ChainAt + FVector(1600.0, 1221.0, 973.0), FVector(60.0, 420.0, 10.0) });
		Shot(bScreen, { ChainAt + FVector(1600.0, 1221.0, 900.0), FVector(-700.0, 900.0, -150.0) });
		Shot(bScreen, { ChainAt + FVector(1600.0, 1221.0, 900.0), FVector(300.0, 2600.0, -500.0) });
		Shot(bScreen, { ChainAt + FVector(3200.0, 1221.0, 973.0), FVector(60.0, 420.0, 10.0) });
		Shot(bScreen, { ChainAt + FVector(3200.0, 1221.0, 900.0), FVector(700.0, 900.0, 150.0) });
		Shot(bScreen && bUpPorts, { ChainCAt + FVector(1600.0, 1221.0, 950.0), FVector(-500.0, 1000.0, 150.0) });
		Shot(bScreen && bVertical, { ChainEAt + FVector(1600.0, 392.0, 1880.0), FVector(-400.0, 800.0, 100.0) });
		Shot(bScreen && bVertical, { ChainEAt + FVector(6400.0, 392.0, 200.0), FVector(-350.0, 700.0, 120.0) });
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
		if (Focus[Index].bSkip)
		{
			OSDevShoot(World, Focus, Directory, Index + 1, Done, Prefix, Settle);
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
		/** -OpenStationsCarShift=<cm>: how far toward the platforms the train is built from where a train stops (100: 91 off
		 * the middle; the game docks up to 150 off, AFGTrain::UpdateReadyToDock). */
		double CarShift = 100.0;
		/** -OpenStationsSelfDrive: built 7 m back, the train drives itself in by a timetable and docks by itself. */
		bool bSelfDrive = false;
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

	/**
	 * "LANE <base> PASS/FAIL (<When>)": at rest, no part of a cargo base's loader or crane stands where a train drives (the
	 * bases' own train envelope: |Y| up to 290, from the rails to 8 m). On under-track bases also the control: the same
	 * check with the puller masts raised must find them, or it proves nothing.
	 */
	void OSDevCheckLane(const TArray<TWeakObjectPtr<AFGBuildable>>& Bases, const TCHAR* When)
	{
		// 2.5 m past the base's ends too: an under-track pit (and its masts) moves up to 1.5 m with a car that stopped off the
		// middle (dev167: after such a train the control found half the masts).
		const FBox Lane(FVector(-OpenStations::BaseHalfLength - 250.0, -OpenStations::DeckBackEdge, 1.0),
			FVector(OpenStations::BaseHalfLength + 250.0, OpenStations::DeckBackEdge, OpenStations::TrackClearanceHeight - 1.0));
		int32 Checked = 0, Passed = 0;
		for (const TWeakObjectPtr<AFGBuildable>& Weak : Bases)
		{
			const AFGBuildableTrainPlatformCargo* Cargo = Cast<AFGBuildableTrainPlatformCargo>(Weak.Get());
			UOSCargoSlideComponent* Slide = Cargo ? Cargo->FindComponentByClass<UOSCargoSlideComponent>() : nullptr;
			if (!Slide)
			{
				continue;
			}
			TArray<FString> Found = Slide->DevPartsIn(Lane);
			// The crane (vanilla's skeleton) by its bones: its bounds span the whole track.
			TInlineComponentArray<USkeletalMeshComponent*> Skeletons(Cargo);
			for (const USkeletalMeshComponent* Skeleton : Skeletons)
			{
				for (int32 Bone = 0; Skeleton->IsVisible() && Bone < Skeleton->GetNumBones(); ++Bone)
				{
					const FName Name = Skeleton->GetBoneName(Bone);
					const FVector At = Cargo->GetActorTransform().InverseTransformPosition(Skeleton->GetBoneLocation(Name));
					if (Bone > 0 && Lane.IsInside(At))
					{
						Found.Add(FString::Printf(TEXT("crane bone %s at %s"), *Name.ToString(), *OSDevVec(At)));
					}
				}
			}
			const int32 Control = Slide->DevRaisedMastPartsIn(Lane);
			const bool bUnder = Slide->GetKind() == EOSCargoLoaderKind::Under;
			const bool bPass = Found.Num() == 0 && !Slide->IsCycling() && Slide->DevHasLoader() && (!bUnder || Control >= 8);   // 4 parts a mast
			OSDevReport(*GLog, FString::Printf(TEXT("LANE %s %s (%s): %d part(s) in the train's way, loader %d, moving %d%s%s%s"), *Cargo->GetClass()->GetName(),
				bPass ? TEXT("PASS") : TEXT("FAIL"), When, Found.Num(), Slide->DevHasLoader() ? 1 : 0, Slide->IsCycling() ? 1 : 0,
				bUnder ? *FString::Printf(TEXT(", control with masts raised finds %d"), Control) : TEXT(""), Found.Num() > 0 ? TEXT(": ") : TEXT(""),
				*FString::Join(Found, TEXT("; "))));
			++Checked;
			Passed += bPass ? 1 : 0;
		}
		OSDevReport(*GLog, FString::Printf(TEXT("LANE DONE (%s): %d of %d bases passed"), When, Passed, Checked));
	}

	/**
	 * "DOCK <base> PASS/FAIL": how far off the base's middle the docked car stands along the track. The game docks a train
	 * only within 150 cm of the stop (AFGTrain::UpdateReadyToDock), and the cars' pitch is the bases'.
	 */
	void OSDevReportDockOffsets(const FOSDevTrainJob& Job)
	{
		for (int32 Index = 1; Index < Job.TestedEnd(); ++Index)
		{
			const AFGBuildableTrainPlatformCargo* Cargo = Cast<AFGBuildableTrainPlatformCargo>(Job.Chain[Index].Get());
			FVector Centre;
			if (Cargo && UOSCargoSlideComponent::GetCarCargoCentre(OSDevCarOver(Job, Cargo), Centre))
			{
				const double X = Cargo->GetActorTransform().InverseTransformPosition(Centre).X;
				OSDevReport(*GLog, FString::Printf(TEXT("DOCK %s %s: car %+.1f cm off the middle%s"), *Cargo->GetClass()->GetName(),
					FMath::Abs(X) <= 152.0 ? TEXT("PASS") : TEXT("FAIL"), X, Job.bSelfDrive ? TEXT(" (drove in by itself)") : TEXT("")));
			}
		}
	}

	void OSDevTrainFinish(UWorld* World, TSharedRef<FOSDevTrainJob> Job)
	{
		// A dedicated server shows nothing: no loaders there to check (its clients log what they see).
		const bool bShown = !World->IsNetMode(NM_DedicatedServer);
		if (bShown)
		{
			OSDevCheckLane(Job->Chain, TEXT("after the train"));
		}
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
			// Cancelled mid-transfer: the game plays the transfer to its end but moves nothing.
			const bool bCancelled = FCString::Strifind(FCommandLine::Get(), TEXT("-OpenStationsFilmCancel=")) != nullptr;
			const bool bPass = bCancelled ? (BaseNow == Start->Key && CarNow == Start->Value)
				: bLoading ? (CarNow > Start->Value && BaseNow < Start->Key) : (BaseNow > Start->Key && CarNow < Start->Value);
			OSDevReport(*GLog, FString::Printf(TEXT("TRAIN %s %s: %s%s, base %d -> %d, car %d -> %d"), *Cargo->GetClass()->GetName(), bPass ? TEXT("PASS") : TEXT("FAIL"),
				bLoading ? TEXT("loading") : TEXT("unloading"), bCancelled ? TEXT(" (cancelled, nothing may move)") : TEXT(""), Start->Key, BaseNow, Start->Value, CarNow));
			for (TActorIterator<AOSStatusScreen> It(World); It; ++It)
			{
				if (It->GetBase() == Cargo)
				{
					// No belts here: what the train took or brought must not show as Out or In. (In shows the test's own fill.)
					const int32 Shown = bLoading ? It->GetData().OutPerMinute : It->GetData().InPerMinute;
					OSDevReport(*GLog, FString::Printf(TEXT("SCREEN %s: %s after the train %s: %s"), Shown == 0 ? TEXT("PASS") : TEXT("FAIL"), *Cargo->GetName(),
						bLoading ? TEXT("took its cargo") : TEXT("brought cargo"), *It->Describe()));
				}
			}
			Passed += bPass ? 1 : 0;
			++Checked;
		}
		// The container slide (freight and fluid bases): a full load slides out only, a full unload slides in only. Bases with a
		// crane gantry: the crane is on, the slide never ran, the crane's container met the car's (the hand-over) and the
		// trolley ran from over the track (base Y 0) to over the box (704).
		UOSCargoSlideComponent::DevOnSlideStart = nullptr;
		int32 SlidePassed = 0, SlideChecked = 0, CranePassed = 0, CraneChecked = 0;
		for (int32 Index = 1; bShown && Index < Job->TestedEnd(); ++Index)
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
			// The over-track hoist lifts straight up, clear of the car's stakes: no car copy.
			const bool bHoist = Slide && Slide->GetKind() == EOSCargoLoaderKind::Over;
			const bool bPass = Slide && Stats.Cycles >= 1 && Stats.EndMismatches == 0 && Stats.CutShort == 0 && Stats.bLoader && (Stats.bCarCopy || bHoist)
				&& (bLoading ? (Stats.SlidesOut >= 1 && Stats.SlidesIn == 0) : (Stats.SlidesIn >= 1 && Stats.SlidesOut == 0));
			OSDevReport(*GLog, FString::Printf(TEXT("SLIDE %s %s: %s, %d cycle(s), in %d, out %d, end mismatches %d, cut short %d, loader %d, car copy %d%s%s"), *Cargo->GetClass()->GetName(),
				bPass ? TEXT("PASS") : TEXT("FAIL"), bLoading ? TEXT("full load") : TEXT("full unload"), Stats.Cycles, Stats.SlidesIn, Stats.SlidesOut,
				Stats.EndMismatches, Stats.CutShort, Stats.bLoader ? 1 : 0, Stats.bCarCopy ? 1 : 0, bHoist ? TEXT(" (hoist)") : TEXT(""),
				Slide ? TEXT("") : TEXT(" (no slide component)")));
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
		if (!TActorIterator<AOSStatusScreen>(World))
		{
			Job->Done();
			return;
		}
		// The status screens look at their base every 2 s: what they say about the emptied and filled bases, after that.
		FTimerHandle Screens;
		World->GetTimerManager().SetTimer(Screens, FTimerDelegate::CreateWeakLambda(World, [World, Job]()
		{
			OSDevCheckScreens(World);
			Job->Done();
		}), 4.0f, false);
	}

	/** Every 3 s: logs changes; finishes once the train has docked and undocked again, or after 4 minutes. */
	/** A cut transfer (-OpenStationsFilmCut): 1 while the loaders put themselves away (the train test waits), 2 checked. */
	int32 GOSDevTrainCut = 0;

	void OSDevTrainWatch(UWorld* World, TSharedRef<FOSDevTrainJob> Job)
	{
		if (GOSDevTrainCut == 2)   // -OpenStationsFilmCut took the cars away mid-transfer: nothing to count
		{
			GOSDevTrainCut = 0;
			UOSCargoSlideComponent::DevOnSlideStart = nullptr;
			if (AFGGameState* GameState = World->GetGameState<AFGGameState>(); GameState && Job->bCheatSet)
			{
				GameState->SetCheatNoPower(Job->bCheatBefore);
			}
			Job->Done();
			return;
		}
		const AFGLocomotive* Locomotive = Job->Vehicles.Num() > 0 ? Cast<AFGLocomotive>(Job->Vehicles[0].Get()) : nullptr;
		AFGTrain* Train = Locomotive ? Locomotive->GetTrain() : nullptr;
		const int32 State = Train ? static_cast<int32>(Train->GetDockingState()) : -1;
		if (Train && Train->IsDocked() && !Job->bDocked)
		{
			Job->bDocked = true;
			OSDevReportDockOffsets(*Job);
		}
		FString Now = FString::Printf(TEXT("train docking state %d | %s"), State, *OSDevTrainCounts(*Job));
		if (Job->bSelfDrive && Train)
		{
			Now += FString::Printf(TEXT(" | self driving %d, error %d"), Train->IsSelfDrivingEnabled() ? 1 : 0, static_cast<int32>(Train->GetSelfDrivingError()));
		}
		// Also every 30 s, so the test scripts' stall check (no log change for 180 s) never fires during a slow transfer.
		if (Now != Job->LastState || FPlatformTime::Seconds() - Job->LastLogged > 30.0)
		{
			Job->LastState = Now;
			Job->LastLogged = FPlatformTime::Seconds();
			OSDevReport(*GLog, FString::Printf(TEXT("TRAIN %s"), *Now));
		}
		const bool bFinished = GOSDevTrainCut == 0 && Job->bDocked && Train && !Train->IsDocked();
		if (bFinished || FPlatformTime::Seconds() - Job->Started > 240.0)
		{
			if (Job->bSelfDrive && Train)
			{
				Train->SetSelfDrivingEnabled(false);   // its only stop is this station: it would dock again
			}
			// The slides finish their handover up to 1 s after the transfer ends (UOSCargoSlideComponent); count after it.
			FTimerHandle FinishHandle;
			World->GetTimerManager().SetTimer(FinishHandle, FTimerDelegate::CreateWeakLambda(World, [World, Job]() { OSDevTrainFinish(World, Job); }), 1.5f, false);
			return;
		}
		FTimerHandle Handle;
		World->GetTimerManager().SetTimer(Handle, FTimerDelegate::CreateWeakLambda(World, [World, Job]() { OSDevTrainWatch(World, Job); }), Job->bSelfDrive ? 0.2f : 3.0f, false);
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
			if (Job->bSelfDrive)
			{
				AFGRailroadTimeTable* Table = Train->HasTimeTable() ? Train->GetTimeTable() : Train->NewTimeTable();
				FTimeTableStop Stop;
				Stop.Station = Station->GetStationIdentifier();
				const bool bStops = Table && Stop.Station && Table->SetStops({ Stop });
				Train->SetSelfDrivingEnabled(true);
				OSDevReport(*GLog, FString::Printf(TEXT("TRAIN self driving: station identifier %s, timetable set %d, enabled %d, error %d, power %d"),
					*GetNameSafe(Stop.Station), bStops, Train->IsSelfDrivingEnabled() ? 1 : 0, static_cast<int32>(Train->GetSelfDrivingError()),
					Locomotive->HasPower() ? 1 : 0));
				Job->Started = FPlatformTime::Seconds();
				OSDevTrainWatch(World, Job);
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
		World->GetTimerManager().SetTimer(Handle, FTimerDelegate::CreateWeakLambda(World, [World, Job, Dock]()
		{
			if (!World->IsNetMode(NM_DedicatedServer))
			{
				OSDevCheckLane(Job->Chain, TEXT("before docking"));
			}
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
		const FVector Track = Base->GetActorLocation() + FVector(0.0, 0.0, 136.0)
			+ Job->Chain[0]->GetActorForwardVector() * (Index == 0 ? Job->CarShift : Job->CarShift - 100.0);
		const int32 ExtraScroll = Job->ExtraScroll;
		// Over-track bases: from above, the ray meets the raised box (Z 966..1599) first (dev77 film: every car's aim hit
		// it, the hologram stayed at the locomotive). Aim from beside the lane instead, as a player would: 6 m out on -Y
		// (the side ports are on +Y), 6 m up; the ray crosses the lane's edge at ~4.7 m, under the box, between the posts.
		const OpenStations::FBaseFootprint* Footprint = OpenStations::BaseHooks::FindFootprint(Base->GetClass());
		const bool bUnderBox = Footprint && Footprint->Placement == OpenStations::EOSBasePlacement::Over;
		FOSDevAim Aim = [Track, Base, ExtraScroll, bUnderBox](FOSDevTarget& Out)
		{
			Out.Point = Track;
			// Stand on the +X side, looking back along the track; under an over-track box, on the -Y side.
			Out.Approach = bUnderBox ? -Base->GetActorRightVector() : Base->GetActorForwardVector();
			Out.bFromAbove = true;
			Out.AboveHeight = bUnderBox ? 600.0 : Out.AboveHeight;
			Out.AboveOut = bUnderBox ? 600.0 : Out.AboveOut;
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
		FParse::Value(FCommandLine::Get(), TEXT("-OpenStationsCarShift="), Job->CarShift);
		if (FParse::Param(FCommandLine::Get(), TEXT("OpenStationsSelfDrive")))
		{
			Job->bSelfDrive = true;
			Job->CarShift = 700.0;
		}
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

	void OSDevBringPlayers(UWorld* World, const FVector& Near);

	/** Docks the first train of Left (a station and the locomotive standing at it), then the next; "TRAIN AGAIN DONE" after the last. */
	void OSDevTrainAgainNext(UWorld* World, TArray<TPair<TWeakObjectPtr<AFGBuildableRailroadStation>, TWeakObjectPtr<AFGLocomotive>>> Left)
	{
		if (Left.Num() == 0)
		{
			OSDevReport(*GLog, TEXT("TRAIN AGAIN DONE"));
			return;
		}
		AFGBuildableRailroadStation* Station = Left[0].Key.Get();
		AFGLocomotive* Locomotive = Left[0].Value.Get();
		Left.RemoveAt(0);
		if (!Station || !Locomotive)
		{
			OSDevReport(*GLog, TEXT("TRAIN AGAIN FAIL: a station or its locomotive is gone"));
			OSDevTrainAgainNext(World, MoveTemp(Left));
			return;
		}
		TSharedRef<FOSDevTrainJob> Job = MakeShared<FOSDevTrainJob>();
		Job->Chain.Add(Station);
		UFGTrainPlatformConnection* From = Station->GetStationOutputConnection();
		while (From && Job->Chain.Num() < 12)
		{
			UFGTrainPlatformConnection* To = From->GetConnectedTo();
			AFGBuildableTrainPlatform* Platform = To ? Cast<AFGBuildableTrainPlatform>(To->GetOwner()) : nullptr;
			if (!Platform)
			{
				break;
			}
			Job->Chain.Add(Platform);
			From = Platform->GetConnectionInOppositeDirection(To);
		}
		Job->Vehicles.Add(Locomotive);
		for (TActorIterator<AFGFreightWagon> Car(World); Car; ++Car)
		{
			if (Car->GetTrain() == Locomotive->GetTrain())
			{
				Job->Vehicles.Add(*Car);
			}
		}
		OSDevReport(*GLog, FString::Printf(TEXT("TRAIN AGAIN at %s: %d platforms, %d vehicles, %d more train(s) after it"), *Station->GetName(), Job->Chain.Num(),
			Job->Vehicles.Num(), Left.Num()));
		Job->Done = [World, Left]() { OSDevTrainAgainNext(World, Left); };
		Job->BeforeDock = [](TFunction<void()> Dock) { Dock(); };   // no pictures
		// Joined players onto the station's deck, so the train and the bases are near them; 8 s for it to reach them.
		OSDevBringPlayers(World, Station->GetActorTransform().TransformPosition(FVector(0.0, 450.0, 400.0)));
		FTimerHandle Handle;
		World->GetTimerManager().SetTimer(Handle, FTimerDelegate::CreateWeakLambda(World, [World, Job]() { OSDevTrainRun(World, Job); }), 8.0f, false);
	}

	/**
	 * OpenStations.Dev.Train: docks every train already standing at one of our stations, one after the other (a loaded test save,
	 * e.g. on a dedicated server): the chain is the station and the platforms linked behind it. Ends with "TRAIN AGAIN DONE".
	 */
	void OSDevTrainAgain(UWorld* World)
	{
		TArray<TPair<TWeakObjectPtr<AFGBuildableRailroadStation>, TWeakObjectPtr<AFGLocomotive>>> Trains;
		for (TActorIterator<AFGBuildableRailroadStation> It(World); It; ++It)
		{
			for (TActorIterator<AFGLocomotive> Loco(World); OpenStations::IsOurs(*It) && Loco; ++Loco)
			{
				if (FVector::Dist2D(Loco->GetActorLocation(), It->GetActorLocation()) < 500.0)
				{
					Trains.Emplace(*It, *Loco);
					break;
				}
			}
		}
		if (Trains.Num() == 0)
		{
			OSDevReport(*GLog, TEXT("TRAIN AGAIN FAIL: no locomotive at any of our stations"));
			return;
		}
		OSDevTrainAgainNext(World, MoveTemp(Trains));
	}

	/**
	 * "WALL <base> PASS/FAIL": walking into the outer wall of a cargo base's deck (visible at base Y 1168..1204), one base per
	 * class: the player's capsule swept in from outside, over the wall's whole length at three heights (feet on the ground,
	 * 4 m, 7 m), must be stopped by the base everywhere, and above the ramps not before the wall (over 25 cm off it, in the
	 * air), except at the side ports and the fluid platform's tank. What else stands there (lifts, pipes, players) is ignored.
	 */
	void OSDevWallCheck(UWorld* World)
	{
		const AFGCharacterPlayer* Player = OSDevFirstPlayer(World);
		const float Radius = Player ? Player->GetCapsuleComponent()->GetScaledCapsuleRadius() : 34.0f;
		const float HalfHeight = Player ? Player->GetCapsuleComponent()->GetScaledCapsuleHalfHeight() : 88.0f;
		TSet<UClass*> Seen;
		int32 Passed = 0;
		for (TActorIterator<AFGBuildableTrainPlatformCargo> It(World); It; ++It)
		{
			const OpenStations::FBaseFootprint* Footprint = OpenStations::BaseHooks::FindFootprint(It->GetClass());
			if (!OpenStations::IsOurs(*It) || !Footprint || Footprint->Placement != OpenStations::EOSBasePlacement::Side || Seen.Contains(It->GetClass()))
			{
				continue;
			}
			Seen.Add(It->GetClass());
			const FTransform Frame = It->GetActorTransform();
			// The platform's side ports (X +-171..429) and the fluid one's tank (X +-137) stand out from the wall.
			const UStaticMeshComponent* Deck = FindObjectFast<UStaticMeshComponent>(*It, TEXT("Deck"));
			const FString DeckName = Deck && Deck->GetStaticMesh() ? Deck->GetStaticMesh()->GetName() : FString();
			const bool bPorts = !DeckName.EndsWith(TEXT("Blank")), bTank = DeckName.Contains(TEXT("Fluid"));
			int32 Sweeps = 0, Through = 0, Early = 0, Clear = 0;
			double Furthest = 0.0;
			double Deepest = 1e9;
			FString DeepestAt;
			TArray<FString> Open;
			for (const double Z : { HalfHeight + 8.0, 400.0, 700.0 })
			{
				for (double X = -540.0; X <= 540.0; X += 45.0)
				{
					++Sweeps;
					FCollisionQueryParams Params(TEXT("OSDevWall"), false, Player);
					bool bStopped = false;
					double At = 0.0;
					FString By;
					for (int32 Try = 0; Try < 12 && !bStopped; ++Try)
					{
						FHitResult Hit;
						if (!World->SweepSingleByChannel(Hit, Frame.TransformPosition(FVector(X, 1700.0, Z)), Frame.TransformPosition(FVector(X, 700.0, Z)),
							FQuat::Identity, ECC_Pawn, FCollisionShape::MakeCapsule(Radius, HalfHeight), Params))
						{
							break;
						}
						if (Hit.GetActor() == *It)
						{
							bStopped = true;
							At = Frame.InverseTransformPosition(Hit.Location).Y - Radius;
							By = GetNameSafe(Hit.GetComponent());
						}
						else if (Hit.GetActor())
						{
							Params.AddIgnoredActor(Hit.GetActor());
						}
						else
						{
							break;
						}
					}
					if (!bStopped || At < 1050.0)
					{
						++Through;
						Open.Add(bStopped ? FString::Printf(TEXT("X %.0f Z %.0f in to Y %.0f (%s)"), X, Z, At, *By) : FString::Printf(TEXT("X %.0f Z %.0f nothing"), X, Z));
					}
					const double AbsX = FMath::Abs(X);
					if (bStopped && Z > 300.0 && !(bPorts && AbsX > 171.0 - Radius && AbsX < 429.0 + Radius) && !(bTank && AbsX < 137.0 + Radius))
					{
						++Clear;
						Furthest = By == TEXT("Deck") ? FMath::Max(Furthest, At) : Furthest;
						// Only the deck's own collision: the posts under the outer up ports (PortHousing) are real, X +-574..798.
						if (At > 1204.0 + 25.0 && By == TEXT("Deck"))
						{
							++Early;
							Open.Add(FString::Printf(TEXT("X %.0f Z %.0f stopped in the air at Y %.0f (%s)"), X, Z, At, *By));
						}
					}
					if (bStopped && At < Deepest)
					{
						Deepest = At;
						DeepestAt = FString::Printf(TEXT("X %.0f Z %.0f (%s)"), X, Z, *By);
					}
				}
			}
			const bool bPass = Through == 0 && Early == 0 && Clear > 0;
			Passed += bPass ? 1 : 0;
			OSDevReport(*GLog, FString::Printf(TEXT("WALL %s %s: %d of %d sweeps stopped at the wall, deepest Y %.0f at %s; %d on the bare wall (%s), furthest out Y %.0f, %d in the air%s%s"), *It->GetClass()->GetName(),
				bPass ? TEXT("PASS") : TEXT("FAIL"), Sweeps - Through, Sweeps, Deepest, *DeepestAt, Clear, *DeckName, Furthest, Early, Open.Num() > 0 ? TEXT("; open: ") : TEXT(""),
				*FString::Join(TArray<FString>(Open.GetData(), FMath::Min(Open.Num(), 12)), TEXT(", "))));
		}
		OSDevReport(*GLog, FString::Printf(TEXT("WALL DONE: %d of %d base classes passed"), Passed, Seen.Num()));
	}

	/**
	 * SOLID: gantries, spans and walkways are solid where they show, one of each mesh. A player's capsule dropped on a few
	 * points lands on the visible top there (within 45 cm; the vanilla boxes skip 35 cm insets), gets through the opening in a
	 * station-base gantry's foot, and stops at a walkway's front railing. Heights read off the cut meshes (piece frame).
	 */
	void OSDevSolidCheck(UWorld* World)
	{
		struct FSpot { const TCHAR* Mesh; float X, Y, Top; };
		static const FSpot Spots[] = {
			{ TEXT("Gantry_Station_S"), -600.f, -300.f, 2015.f }, { TEXT("Gantry_Station_S"), 0.f, -700.f, 1923.f }, { TEXT("Gantry_Station_S"), 300.f, -900.f, 1884.f },
			{ TEXT("Gantry_Station_C"), -600.f, -300.f, 1275.f }, { TEXT("Gantry_Station_C"), 0.f, -700.f, 1183.f }, { TEXT("Gantry_Station_C"), 300.f, -900.f, 1144.f },
			{ TEXT("Gantry_Freight_S"), 0.f, -700.f, 1913.f }, { TEXT("Gantry_Freight_C"), 0.f, -700.f, 1173.f },
			{ TEXT("Gantry_Fluid_S"), 0.f, -700.f, 1913.f }, { TEXT("Gantry_Fluid_C"), 0.f, -700.f, 1173.f },
			{ TEXT("Span_Station"), -600.f, -300.f, 145.f }, { TEXT("Span_Station"), 0.f, -300.f, 72.f },
			{ TEXT("Span_Freight"), 0.f, -300.f, 75.f }, { TEXT("Span_Fluid"), 0.f, -300.f, 75.f },
			{ TEXT("Walkway_S"), 0.f, 0.f, 791.f }, { TEXT("Walkway_F"), 0.f, 0.f, 791.f }, { TEXT("Walkway_C"), 0.f, 0.f, 651.f }, { TEXT("Walkway_K"), 0.f, 450.f, 651.f },
			{ TEXT("Walkway_S_Open"), 0.f, 0.f, 791.f }, { TEXT("Walkway_F_Open"), 0.f, 0.f, 791.f }, { TEXT("Walkway_C_Open"), 0.f, 0.f, 651.f },
			{ TEXT("Bridge_S"), 0.f, -500.f, 154.f }, { TEXT("Bridge_S"), 0.f, -103.f, 77.f }, { TEXT("Bridge_C"), 0.f, -500.f, 0.f },
			{ TEXT("Stairs"), 0.f, -100.f, 0.f }, { TEXT("Stairs"), -200.f, -100.f, 0.f }, { TEXT("Stairs"), -400.f, -100.f, 0.f }, { TEXT("Stairs"), 0.f, 480.f, -326.f },
			{ TEXT("Link"), 0.f, -360.f, 310.f }, { TEXT("Ground"), 0.f, -100.f, 0.f }, { TEXT("Ground"), 100.f, 1035.f, -696.f },
			{ TEXT("Walkway_C_Back"), 0.f, 0.f, 651.f }, { TEXT("Walkway_C_OpenBack"), 0.f, 0.f, 651.f },
		};
		// A straight walk along Y at this X, feet at Feet; Stop: where the capsule's front must stop (0: it must get through).
		struct FWalk { const TCHAR* Mesh; float X, FromY, ToY, Feet, Stop; };
		static const FWalk Walks[] = {
			{ TEXT("Gantry_Station_S"), -270.f, 350.f, -350.f, 130.f, 0.f }, { TEXT("Gantry_Freight_S"), 0.f, 350.f, -350.f, 130.f, 0.f },
			{ TEXT("Gantry_Fluid_S"), 0.f, 350.f, -350.f, 130.f, 0.f },
			{ TEXT("Walkway_S"), 0.f, 60.f, -300.f, 795.f, -127.f }, { TEXT("Walkway_F"), 0.f, 60.f, -300.f, 795.f, -127.f },
			{ TEXT("Walkway_C"), 0.f, 60.f, -300.f, 655.f, -127.f }, { TEXT("Walkway_K"), 0.f, 450.f, 150.f, 655.f, 338.f },
			{ TEXT("Walkway_S_Open"), 0.f, 60.f, -300.f, 795.f, 0.f }, { TEXT("Walkway_F_Open"), 0.f, 60.f, -300.f, 795.f, 0.f },
			{ TEXT("Walkway_C_Open"), 0.f, 60.f, -300.f, 655.f, 0.f }, { TEXT("Walkway_S_Open"), 300.f, 60.f, -300.f, 795.f, -127.f },
			{ TEXT("Stairs"), 0.f, -60.f, -300.f, 5.f, -156.f },
		};
		constexpr float Radius = 40.f, HalfHeight = 88.f;
		const FCollisionShape Capsule = FCollisionShape::MakeCapsule(Radius, HalfHeight);
		TSet<FString> Seen;
		int32 Checks = 0, Failed = 0;
		for (TActorIterator<AOSStationPiece> It(World); It; ++It)
		{
			TInlineComponentArray<UStaticMeshComponent*> Parts(*It);
			for (UStaticMeshComponent* Part : Parts)
			{
				FString Name = Part->GetStaticMesh() ? Part->GetStaticMesh()->GetName() : FString();
				if (!Name.RemoveFromStart(TEXT("SM_OS_")) || !Part->IsQueryCollisionEnabled() || Seen.Contains(Name))
				{
					continue;
				}
				const FTransform& Frame = Part->GetComponentTransform();
				auto Sweep = [&](const FVector& From, const FVector& To, FHitResult& Hit)
				{
					return Part->SweepComponent(Hit, Frame.TransformPosition(From), Frame.TransformPosition(To), FQuat::Identity, Capsule);
				};
				for (const FSpot& Spot : Spots)
				{
					if (Name != Spot.Mesh)
					{
						continue;
					}
					Seen.Add(Name);
					FHitResult Hit;
					const bool bHit = Sweep(FVector(Spot.X, Spot.Y, Spot.Top + 600.f), FVector(Spot.X, Spot.Y, Spot.Top - 600.f), Hit);
					const double Feet = bHit ? Frame.InverseTransformPosition(Hit.Location).Z - HalfHeight : 0.0;
					const bool bOK = bHit && FMath::Abs(Feet - Spot.Top) <= 45.0;
					++Checks;
					Failed += bOK ? 0 : 1;
					OSDevReport(*GLog, FString::Printf(TEXT("SOLID %s %s: at (%.0f, %.0f) %s, visible top %.0f"), Spot.Mesh, bOK ? TEXT("PASS") : TEXT("FAIL"),
						Spot.X, Spot.Y, bHit ? *FString::Printf(TEXT("stands at %.0f"), Feet) : TEXT("falls through"), Spot.Top));
				}
				for (const FWalk& Walk : Walks)
				{
					if (Name != Walk.Mesh)
					{
						continue;
					}
					FHitResult Hit;
					const double Z = Walk.Feet + HalfHeight;
					const bool bHit = Sweep(FVector(Walk.X, Walk.FromY, Z), FVector(Walk.X, Walk.ToY, Z), Hit);
					const double Front = bHit ? Frame.InverseTransformPosition(Hit.Location).Y - Radius : 0.0;
					const bool bOK = Walk.Stop == 0.f ? !bHit : bHit && FMath::Abs(Front - Walk.Stop) <= 15.0;
					++Checks;
					Failed += bOK ? 0 : 1;
					OSDevReport(*GLog, FString::Printf(TEXT("SOLID %s %s: walk at X %.0f from Y %.0f %s, %s"), Walk.Mesh, bOK ? TEXT("PASS") : TEXT("FAIL"), Walk.X, Walk.FromY,
						bHit ? *FString::Printf(TEXT("stopped at Y %.0f"), Front) : TEXT("got through"),
						Walk.Stop == 0.f ? TEXT("the opening should be free") : *FString::Printf(TEXT("the railing is at Y %.0f"), Walk.Stop)));
				}
			}
		}
		OSDevReport(*GLog, FString::Printf(TEXT("SOLID DONE: %d checks on %d meshes, %d failed"), Checks, Seen.Num(), Failed));
	}

	/**
	 * "CRANESLOT": a crane gantry over a base with ports above (converted Modular Stations saves can hold one; such a base has
	 * no gantry slot) must not switch the base to the crane. Spawned as a load would, linked to the base. The control: the
	 * same gantry over a base with a slot does switch it. Both are removed again; then Done.
	 */
	void OSDevCraneSlotCheck(UWorld* World, TFunction<void()> Done)
	{
		UClass* GantryClass = nullptr;
		for (TActorIterator<AOSStationPiece> It(World); It && !GantryClass; ++It)
		{
			GantryClass = It->CarriesCrane() ? It->GetClass() : nullptr;
		}
		AFGBuildableTrainPlatformCargo* NoSlot = nullptr;
		AFGBuildableTrainPlatformCargo* Slot = nullptr;
		const UOSPieceRegistry* Registry = UOSPieceRegistry::Get(World);
		for (TActorIterator<AFGBuildableTrainPlatformCargo> It(World); It && Registry; ++It)
		{
			TArray<AOSStationPiece*> Gantries;
			Registry->GetGantriesOn(*It, Gantries, true);
			const OpenStations::FBaseFootprint* Footprint = OpenStations::BaseHooks::FindFootprint(It->GetClass());
			if (OpenStations::IsOurs(*It) && Gantries.Num() == 0 && Footprint && Footprint->Placement == OpenStations::EOSBasePlacement::Side
				&& It->FindComponentByClass<UOSCraneDrive>())
			{
				(AOSStationPiece::HasGantrySlot(*It) ? Slot : NoSlot) = *It;
			}
		}
		AFGBuildableSubsystem* Buildables = AFGBuildableSubsystem::Get(World);
		if (!GantryClass || !NoSlot || !Slot || !Buildables)
		{
			OSDevReport(*GLog, FString::Printf(TEXT("CRANESLOT SKIPPED: gantry class %s, base without a slot %s, with one %s"), *GetNameSafe(GantryClass),
				*GetNameSafe(NoSlot), *GetNameSafe(Slot)));
			Done();
			return;
		}
		TArray<TWeakObjectPtr<AOSStationPiece>> Spawned;
		for (AFGBuildableTrainPlatformCargo* Base : { NoSlot, Slot })
		{
			AOSStationPiece* Gantry = Cast<AOSStationPiece>(Buildables->BeginSpawnBuildable(GantryClass, Base->GetActorTransform()));
			if (Gantry)
			{
				Gantry->SetPendingTarget(Base);
				Gantry->FinishSpawning(Base->GetActorTransform());
			}
			Spawned.Add(Gantry);
		}
		FTimerHandle Handle;
		World->GetTimerManager().SetTimer(Handle, FTimerDelegate::CreateWeakLambda(World, [Spawned, NoSlot, Slot, Done]()
		{
			int32 Index = 0;
			for (const AFGBuildableTrainPlatformCargo* Base : { NoSlot, Slot })
			{
				const AOSStationPiece* Gantry = Spawned[Index].Get();
				const UOSCraneDrive* Drive = Base->FindComponentByClass<UOSCraneDrive>();
				const bool bWant = Index == 1;
				const bool bLinked = Gantry && Gantry->GetBase() == Base;
				OSDevReport(*GLog, FString::Printf(TEXT("CRANESLOT %s %s: %s, gantry linked %d, crane on %d, expected %d"), bWant ? TEXT("control") : TEXT("no slot"),
					bLinked && Drive && Drive->IsCraneOn() == bWant ? TEXT("PASS") : TEXT("FAIL"), *Base->GetClass()->GetName(), bLinked ? 1 : 0,
					Drive && Drive->IsCraneOn() ? 1 : 0, bWant ? 1 : 0));
				++Index;
			}
			for (const TWeakObjectPtr<AOSStationPiece>& Gantry : Spawned)
			{
				if (Gantry.IsValid())
				{
					Gantry->Destroy();
				}
			}
			Done();
		}), 4.0f, false);
	}

	/**
	 * "BUILDFX": the loader of a base that was just built waits for the base's build animation. One of every cargo base class
	 * is spawned the way the build gun does (with its builder set), 60 m above a standing one, and watched every 0.1 s: PASS
	 * when the animation ran, no loader showed during it, and one did after it. The spawned bases are removed; then Done.
	 */
	void OSDevBuildEffectCheck(UWorld* World, TFunction<void()> Done)
	{
		struct FWatched
		{
			TWeakObjectPtr<AFGBuildable> Base;
			double EffectSeen = 0.0;  // the last sample with the animation running
			double LoaderSeen = 0.0;  // the first sample with a loader
			bool bEarly = false;      // both in one sample
		};
		AFGBuildableSubsystem* Buildables = AFGBuildableSubsystem::Get(World);
		AFGCharacterPlayer* Builder = OSDevFirstPlayer(World);
		TMap<UClass*, FTransform> Classes;
		for (TActorIterator<AFGBuildableTrainPlatformCargo> It(World); It; ++It)
		{
			if (It->FindComponentByClass<UOSCargoSlideComponent>() && !Classes.Contains(It->GetClass()))
			{
				FTransform Above = It->GetActorTransform();
				Above.AddToTranslation(FVector(0.0, 0.0, 6000.0));
				Classes.Add(It->GetClass(), Above);
			}
		}
		if (!Buildables || !Builder || Classes.Num() == 0)
		{
			OSDevReport(*GLog, FString::Printf(TEXT("BUILDFX SKIPPED: builder %s, %d base classes"), *GetNameSafe(Builder), Classes.Num()));
			Done();
			return;
		}
		TSharedRef<TArray<FWatched>> Watched = MakeShared<TArray<FWatched>>();
		for (const TPair<UClass*, FTransform>& Class : Classes)
		{
			if (AFGBuildable* Base = Buildables->BeginSpawnBuildable(Class.Key, Class.Value))
			{
				Base->SetBuildEffectInstigator(Builder);
				Base->FinishSpawning(Class.Value);
				Watched->AddDefaulted_GetRef().Base = Base;
			}
		}
		const double Start = World->GetTimeSeconds();
		TSharedRef<FTimerHandle> Handle = MakeShared<FTimerHandle>();
		World->GetTimerManager().SetTimer(*Handle, FTimerDelegate::CreateWeakLambda(World, [World, Watched, Start, Handle, Done]()
		{
			const double Now = World->GetTimeSeconds() - Start;
			bool bAll = true;
			for (FWatched& Entry : *Watched)
			{
				const AFGBuildable* Base = Entry.Base.Get();
				const UOSCargoSlideComponent* Slide = Base ? Base->FindComponentByClass<UOSCargoSlideComponent>() : nullptr;
				const bool bEffect = Base && Base->IsPlayingBuildEffect();
				const bool bLoader = Slide && Slide->DevHasLoader();
				Entry.EffectSeen = bEffect ? Now : Entry.EffectSeen;
				Entry.LoaderSeen = bLoader && Entry.LoaderSeen == 0.0 ? Now : Entry.LoaderSeen;
				Entry.bEarly |= bEffect && bLoader;
				bAll &= bLoader && !bEffect;
			}
			if (!bAll && Now < 40.0)
			{
				return;
			}
			for (const FWatched& Entry : *Watched)
			{
				const bool bPass = Entry.EffectSeen > 0.0 && Entry.LoaderSeen > 0.0 && !Entry.bEarly;
				OSDevReport(*GLog, FString::Printf(TEXT("BUILDFX %s %s: animation until %.1f s, loader from %.1f s%s"), bPass ? TEXT("PASS") : TEXT("FAIL"),
					Entry.Base.IsValid() ? *Entry.Base->GetClass()->GetName() : TEXT("(gone)"), Entry.EffectSeen, Entry.LoaderSeen,
					Entry.bEarly ? TEXT(", loader during the animation") : TEXT("")));
				if (Entry.Base.IsValid())
				{
					Entry.Base->Destroy();
				}
			}
			const TFunction<void()> Next = Done;  // copies: clearing the timer frees this lambda and what it holds
			const TSharedRef<FTimerHandle> Timer = Handle;
			World->GetTimerManager().ClearTimer(*Timer);
			Next();
		}), 0.1f, true);
	}

	/**
	 * -OpenStationsFilmCancel=<s>: that long after docking, the docking is cancelled as from the train menu. The game lets a
	 * running transfer play to its end (FGTrain.h) but moves no cargo, and leaves the car's container as the transfer would
	 * have (a full car looks empty until it docks again); the loaders must end the same way. Then the train undocks.
	 */
	void OSDevCancelDocking(AFGBuildable* Base)
	{
		const AFGBuildableTrainPlatformCargo* Cargo = Cast<AFGBuildableTrainPlatformCargo>(Base);
		const AFGFreightWagon* Car = Cargo ? Cast<AFGFreightWagon>(Cargo->GetDockedActor()) : nullptr;
		AFGTrain* Train = Car ? Car->GetTrain() : nullptr;
		if (Train)
		{
			Train->CancelDockingSequence();
		}
		OSDevReport(*GLog, FString::Printf(TEXT("TRAIN docking cancelled mid-transfer: train %s, requested %d"), *GetNameSafe(Train),
			Train && Train->IsDockingCancelRequested() ? 1 : 0));
	}

	/**
	 * -OpenStationsFilmCut=<s>: that long after docking, the cars over the filmed bases are taken away mid-transfer. No
	 * player can do that: the game refuses to dismantle a docked car (AFGRailroadVehicle::CanDismantle), and its own docking
	 * sequence crashes on the missing car at its next step (UpdateDockingSequence, dev169); the bases' timers are therefore
	 * cleared after the check. It stands for whatever else (another mod, an admin tool) might remove one. The
	 * loaders must put themselves away: 10 s later "CUT <base> PASS/FAIL" (the cycle was cut short, nothing moves) and the
	 * LANE check (nothing left where a train drives). Then the train test ends.
	 */
	void OSDevCutTransfer(UWorld* World, const TArray<AFGBuildable*>& Bases)
	{
		GOSDevTrainCut = 1;
		int32 Cars = 0;
		TArray<TWeakObjectPtr<AFGBuildable>> Weak;
		for (AFGBuildable* Base : Bases)
		{
			Weak.Add(Base);
			const AFGBuildableTrainPlatformCargo* Cargo = Cast<AFGBuildableTrainPlatformCargo>(Base);
			if (AFGFreightWagon* Car = Cargo ? Cast<AFGFreightWagon>(Cargo->GetDockedActor()) : nullptr)
			{
				IFGDismantleInterface::Execute_Dismantle(Car);
				++Cars;
			}
		}
		OSDevReport(*GLog, FString::Printf(TEXT("CUT: %d of %d cars dismantled mid-transfer"), Cars, Bases.Num()));
		FTimerHandle Handle;
		World->GetTimerManager().SetTimer(Handle, FTimerDelegate::CreateWeakLambda(World, [Weak]()
		{
			for (const TWeakObjectPtr<AFGBuildable>& Base : Weak)
			{
				const UOSCargoSlideComponent* Slide = Base.IsValid() ? Base->FindComponentByClass<UOSCargoSlideComponent>() : nullptr;
				const int32 Cut = Slide ? Slide->GetDevStats().CutShort : -1;
				OSDevReport(*GLog, FString::Printf(TEXT("CUT %s %s: cut short %d, still moving %d (%s)"), *GetNameSafe(Base.IsValid() ? Base->GetClass() : nullptr),
					Slide && Cut == 1 && !Slide->IsCycling() ? TEXT("PASS") : TEXT("FAIL"), Cut, Slide && Slide->IsCycling() ? 1 : 0,
					Slide ? *Slide->DevVisualState() : TEXT("no slide")));
			}
			OSDevCheckLane(Weak, TEXT("after a cut transfer"));
			for (const TWeakObjectPtr<AFGBuildable>& Base : Weak)
			{
				if (Base.IsValid() && Base->GetWorld())
				{
					Base->GetWorld()->GetTimerManager().ClearAllTimersForObject(Base.Get());
				}
			}
			GOSDevTrainCut = 2;
		}), 10.0f, false);
	}

	/**
	 * -OpenStationsFilmPaint: paints the film's cargo bases, and 2 s later "PAINT <base> PASS/FAIL": painting changed the
	 * base's own paint, and every loader part carries the same (the film shows the colours).
	 */
	void OSDevPaintBases(UWorld* World, const TArray<AFGBuildable*>& Chain)
	{
		TArray<TPair<TWeakObjectPtr<AFGBuildable>, TArray<float>>> Before;
		for (AFGBuildable* Base : Chain)
		{
			const UOSCargoSlideComponent* Slide = Base ? Base->FindComponentByClass<UOSCargoSlideComponent>() : nullptr;
			TArray<float> Paint;
			int32 Parts = 0;
			if (Slide)
			{
				Slide->DevPaintMismatches(Paint, Parts);
				Before.Emplace(Base, Paint);
			}
			OSDevPaint(Base, TEXT("SwatchDesc_Slot5"));
		}
		FTimerHandle Handle;
		World->GetTimerManager().SetTimer(Handle, FTimerDelegate::CreateWeakLambda(World, [Before]()
		{
			for (const TPair<TWeakObjectPtr<AFGBuildable>, TArray<float>>& Entry : Before)
			{
				const UOSCargoSlideComponent* Slide = Entry.Key.IsValid() ? Entry.Key->FindComponentByClass<UOSCargoSlideComponent>() : nullptr;
				TArray<float> Paint;
				int32 Parts = 0;
				const int32 Wrong = Slide ? Slide->DevPaintMismatches(Paint, Parts) : -1;
				const bool bChanged = Paint != Entry.Value;
				OSDevReport(*GLog, FString::Printf(TEXT("PAINT %s %s: %d of %d loader parts differ from the base's paint, the base's paint changed %d (%d floats)"),
					*GetNameSafe(Entry.Key.IsValid() ? Entry.Key->GetClass() : nullptr), Wrong == 0 && bChanged && Parts > 0 ? TEXT("PASS") : TEXT("FAIL"),
					Wrong, Parts, bChanged ? 1 : 0, Paint.Num()));
			}
		}), 2.0f, false);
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
			KitS += Piece->GetAppliedKitTag() == FName(TEXT("OSKit_S")) || Piece->GetAppliedKitTag() == FName(TEXT("OSKit_F")) ? 1 : 0;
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

	/** -OpenStationsClientWatch: every 5 s, logs the view when it changed (and every 60 s anyway), and the pieces (PIECEVIEW) when they did. */
	void OSDevClientWatch(UWorld* World)
	{
		TSharedRef<TPair<FString, double>> Last = MakeShared<TPair<FString, double>>(FString(), 0.0);
		TSharedRef<TArray<FString>> LastViews = MakeShared<TArray<FString>>();
		FTimerHandle Handle;
		World->GetTimerManager().SetTimer(Handle, FTimerDelegate::CreateWeakLambda(World, [World, Last, LastViews]()
		{
			if (OSDevPieceViews(World) != *LastViews)
			{
				*LastViews = OSDevPieceViews(World);
				OSDevReportPieceViews(World);
			}
			const FString Now = OSDevViewState(World);
			const double Time = FPlatformTime::Seconds();
			if (Now != Last->Key || Time - Last->Value > 60.0)
			{
				Last->Key = Now;
				Last->Value = Time;
				UE_LOG(LogOpenStations, Log, TEXT("[OSClient] %s"), *Now);
			}
		}), 5.0f, true, 5.0f);
		// Every status screen this client has painted: one line each, and a picture of the first one that shows items, from the front.
		TSharedRef<TSet<TWeakObjectPtr<AOSStatusScreen>>> Painted = MakeShared<TSet<TWeakObjectPtr<AOSStatusScreen>>>();
		TSharedRef<bool> ScreenShot = MakeShared<bool>(false);
		FTimerHandle Screens;
		World->GetTimerManager().SetTimer(Screens, FTimerDelegate::CreateWeakLambda(World, [World, Painted, ScreenShot]()
		{
			for (TActorIterator<AOSStatusScreen> It(World); It; ++It)
			{
				if (!It->IsPainted() || It->GetData().Items.Num() == 0)
				{
					continue;
				}
				if (!Painted->Contains(*It))
				{
					Painted->Add(*It);
					UE_LOG(LogOpenStations, Log, TEXT("[OSClient] SCREEN painted: %s on %s: %s"), *It->GetName(), *GetNameSafe(It->GetBase()), *It->Describe());
				}
				if (!*ScreenShot)
				{
					*ScreenShot = true;
					FString Directory;
					if (!FParse::Value(FCommandLine::Get(), TEXT("-OpenStationsShotDir="), Directory))
					{
						Directory = FPaths::ProjectSavedDir() / TEXT("OpenStations");
					}
					const FTransform Frame = It->GetActorTransform();
					const TArray<FOSDevShot> Shots = { { Frame.TransformPosition(FVector(0.0, 22.0, 116.0)), Frame.TransformVector(FVector(60.0, 420.0, 10.0)) } };
					OSDevShoot(World, Shots, Directory, 0, []() {}, TEXT("Client_Screen_"), 3.0f);
				}
			}
		}), 3.0f, true, 6.0f);
		// The loaders as this client sees them: one line per slide (the host's TRAIN/SLIDE lines are the reference) and a
		// picture of the first slide in and the first slide out, from the host's transfer shot position.
		TSharedRef<TPair<bool, bool>> Shot = MakeShared<TPair<bool, bool>>(false, false);
		UOSCargoSlideComponent::DevOnSlideStart = [World, Shot](UOSCargoSlideComponent* Slide, bool bOut)
		{
			const AActor* Base = Slide ? Slide->GetOwner() : nullptr;
			if (!Base)
			{
				return;
			}
			UE_LOG(LogOpenStations, Log, TEXT("[OSClient] SLIDE %s %s starts"), *Base->GetName(), bOut ? TEXT("out") : TEXT("in"));
			bool& bDone = bOut ? Shot->Value : Shot->Key;
			if (bDone)
			{
				return;
			}
			bDone = true;
			FString Directory;
			if (!FParse::Value(FCommandLine::Get(), TEXT("-OpenStationsShotDir="), Directory))
			{
				Directory = FPaths::ProjectSavedDir() / TEXT("OpenStations");
			}
			const FTransform Frame = Base->GetActorTransform();
			const FOSDevShot View = { Frame.TransformPosition(FVector(0.0, 560.0, 500.0)), Frame.TransformVector(FVector(-2400.0, -1600.0, 1500.0)) };
			const TArray<FOSDevShot> Shots = bOut ? TArray<FOSDevShot>{ View, View } : TArray<FOSDevShot>{ View };
			UE_LOG(LogOpenStations, Log, TEXT("[OSClient] SLIDE shot of %s sliding %s"), *Base->GetName(), bOut ? TEXT("out") : TEXT("in"));
			OSDevShoot(World, Shots, Directory, bOut ? 1 : 0, []() {}, TEXT("Client_Transfer_"), bOut ? 2.2f : 5.0f);
		};
		// Every transfer on our cargo bases as this client sees it (the replicated docking status): its start with the loader
		// kind and whether the crane is on, its end with what the loader and the crane did. The first crane, over-track and
		// under-track transfer each get a picture 12 s in, framed as the host's films are.
		TSharedRef<TMap<TWeakObjectPtr<AFGBuildableTrainPlatformCargo>, uint8>> Status = MakeShared<TMap<TWeakObjectPtr<AFGBuildableTrainPlatformCargo>, uint8>>();
		TSharedRef<TSet<FString>> Pictured = MakeShared<TSet<FString>>();
		FTimerHandle Transfers;
		World->GetTimerManager().SetTimer(Transfers, FTimerDelegate::CreateWeakLambda(World, [World, Status, Pictured]()
		{
			const auto Busy = [](uint8 Value)
			{
				return Value == static_cast<uint8>(ETrainPlatformDockingStatus::ETPDS_Loading) || Value == static_cast<uint8>(ETrainPlatformDockingStatus::ETPDS_Unloading);
			};
			for (TActorIterator<AFGBuildableTrainPlatformCargo> It(World); It; ++It)
			{
				AFGBuildableTrainPlatformCargo* Base = *It;
				if (!OpenStations::IsOurs(Base))
				{
					continue;
				}
				const uint8 Now = static_cast<uint8>(Base->GetDockingStatus());
				uint8* Before = Status->Find(TWeakObjectPtr<AFGBuildableTrainPlatformCargo>(Base));
				if (!Before)
				{
					Status->Add(TWeakObjectPtr<AFGBuildableTrainPlatformCargo>(Base), Now);
					continue;
				}
				if (Busy(Now) == Busy(*Before))
				{
					*Before = Now;
					continue;
				}
				*Before = Now;
				const UOSCargoSlideComponent* Slide = Base->FindComponentByClass<UOSCargoSlideComponent>();
				const UOSCraneDrive* Crane = Base->FindComponentByClass<UOSCraneDrive>();
				const EOSCargoLoaderKind Kind = Slide ? Slide->GetKind() : EOSCargoLoaderKind::Side;
				const bool bCrane = Crane && Crane->IsCraneOn();
				const TCHAR* KindName = bCrane ? TEXT("crane") : Kind == EOSCargoLoaderKind::Over ? TEXT("over") : Kind == EOSCargoLoaderKind::Under ? TEXT("under") : TEXT("side");
				if (Busy(Now))
				{
					UE_LOG(LogOpenStations, Log, TEXT("[OSClient] TRANSFER %s starts: %s, loader %s, slide component %d, crane drive %d"), *Base->GetName(),
						Now == static_cast<uint8>(ETrainPlatformDockingStatus::ETPDS_Loading) ? TEXT("loading") : TEXT("unloading"), KindName, Slide ? 1 : 0, Crane ? 1 : 0);
					if (FCString::Strcmp(KindName, TEXT("side")) != 0 && !Pictured->Contains(KindName))
					{
						Pictured->Add(KindName);
						FString Directory;
						if (!FParse::Value(FCommandLine::Get(), TEXT("-OpenStationsShotDir="), Directory))
						{
							Directory = FPaths::ProjectSavedDir() / TEXT("OpenStations");
						}
						const FTransform Frame = Base->GetActorTransform();
						const bool bOver = Kind == EOSCargoLoaderKind::Over && !bCrane;
						const bool bUnder = Kind == EOSCargoLoaderKind::Under && !bCrane;
						const FVector Eye = Frame.TransformPosition(bOver ? FVector(0.0, -2300.0, 450.0) : bUnder ? FVector(0.0, -1800.0, 2000.0) : FVector(0.0, -2900.0, 1150.0));
						const FVector Target = Frame.TransformPosition(bOver ? FVector(0.0, 0.0, 1000.0) : bUnder ? FVector(0.0, 150.0, -450.0) : FVector(0.0, 300.0, 1000.0));
						UE_LOG(LogOpenStations, Log, TEXT("[OSClient] TRANSFER shot of %s (%s) in 12 s"), *Base->GetName(), KindName);
						OSDevShoot(World, { FOSDevShot{ Target, Eye - Target } }, Directory, 0, []() {}, FString::Printf(TEXT("Client_%s_"), KindName), 12.0f);
					}
					continue;
				}
				FString Stats;
				if (Slide)
				{
					const UOSCargoSlideComponent::FDevStats& S = Slide->GetDevStats();
					Stats += FString::Printf(TEXT(" | loader: %d cycle(s), in %d, out %d, end mismatches %d, cut short %d, loader %d, car copy %d"),
						S.Cycles, S.SlidesIn, S.SlidesOut, S.EndMismatches, S.CutShort, S.bLoader ? 1 : 0, S.bCarCopy ? 1 : 0);
				}
				if (Crane)
				{
					const UOSCraneDrive::FDevStats& S = Crane->GetDevStats();
					Stats += S.Samples > 0 ? FString::Printf(TEXT(" | crane: %d samples, closest %.0f cm, trolley Y %.0f..%.0f"), S.Samples, S.Closest, S.RailMinY, S.RailMaxY)
						: FString(TEXT(" | crane: no samples"));
				}
				UE_LOG(LogOpenStations, Log, TEXT("[OSClient] TRANSFER %s ends (%s)%s"), *Base->GetName(), KindName, *Stats);
			}
		}), 0.5f, true, 0.5f);
		UE_LOG(LogOpenStations, Log, TEXT("[OSClient] watch started (net mode %d)"), static_cast<int32>(World->GetNetMode()));
	}

	/**
	 * Sound check (dev builds, worlds that play sound; on with -OpenStationsSoundWatch, -OpenStationsDevFilm or
	 * -OpenStationsClientWatch). Vanilla's station sounds are Wwise events posted by animation notifies on its crane
	 * skeleton, which our bases hide but which may still animate. Two parts:
	 * - every event a notify posts on a cargo base's skeleton: one [OSSound] NOTIFY line (ours or vanilla, base, event,
	 *   animation, skeleton drawn), at most 400 per process;
	 * - while one of our cargo bases transfers (and 8 s after), every 0.25 s: the Wwise sources within 40 m with active
	 *   events (owner.component), logged when that set changes, and the base's skeletons at each transfer start.
	 */
	void OSDevSoundWatch(UWorld* World)
	{
		static bool bHooked = false;
		if (!bHooked)
		{
			bHooked = true;
			SUBSCRIBE_METHOD_EXPLICIT_VIRTUAL_AFTER(void(UFGAnimNotify_AutoAkEvent::*)(USkeletalMeshComponent*, UAnimSequenceBase*), UFGAnimNotify_AutoAkEvent::Notify,
				GetMutableDefault<UFGAnimNotify_AutoAkEvent>(), [](UFGAnimNotify_AutoAkEvent* Self, USkeletalMeshComponent* Mesh, UAnimSequenceBase* Animation)
				{
					static int32 Lines = 0;
					const AFGBuildableTrainPlatformCargo* Base = Mesh ? Cast<AFGBuildableTrainPlatformCargo>(Mesh->GetOwner()) : nullptr;
					if (!Base || !Self || Lines >= 400 || Mesh->GetWorld() == nullptr || Mesh->GetWorld()->IsNetMode(NM_DedicatedServer))
					{
						return;
					}
					++Lines;
					UE_LOG(LogOpenStations, Log, TEXT("[OSSound] NOTIFY %s %s: %s from %s on %s (drawn %d), status %d, at %.2f s"),
						OpenStations::IsOurs(Base) ? TEXT("ours") : TEXT("vanilla"), *Base->GetName(), *GetNameSafe(Self->GetAudioEvent()), *GetNameSafe(Animation),
						*Mesh->GetName(), Mesh->GetVisibleFlag() && !Mesh->bHiddenInGame ? 1 : 0, static_cast<int32>(Base->GetDockingStatus()), Mesh->GetWorld()->GetTimeSeconds());
				});
		}
		struct FWatch
		{
			FString Last;
			double QuietAt = 0.0;
			bool bBusy = false;
		};
		TSharedRef<TMap<TWeakObjectPtr<AFGBuildableTrainPlatformCargo>, FWatch>> Watches = MakeShared<TMap<TWeakObjectPtr<AFGBuildableTrainPlatformCargo>, FWatch>>();
		TSharedRef<int32> Lines = MakeShared<int32>(0);
		FTimerHandle Handle;
		World->GetTimerManager().SetTimer(Handle, FTimerDelegate::CreateWeakLambda(World, [World, Watches, Lines]()
		{
			if (*Lines >= 1500)
			{
				return;
			}
			const double Now = World->GetTimeSeconds();
			TArray<UObject*> Sources;
			bool bGathered = false;
			for (TActorIterator<AFGBuildableTrainPlatformCargo> It(World); It; ++It)
			{
				AFGBuildableTrainPlatformCargo* Base = *It;
				if (!OpenStations::IsOurs(Base))
				{
					continue;
				}
				const ETrainPlatformDockingStatus Status = Base->GetDockingStatus();
				const bool bBusy = Status == ETrainPlatformDockingStatus::ETPDS_Loading || Status == ETrainPlatformDockingStatus::ETPDS_Unloading;
				FWatch& Watch = Watches->FindOrAdd(TWeakObjectPtr<AFGBuildableTrainPlatformCargo>(Base));
				if (bBusy && !Watch.bBusy)
				{
					FString Skeletons;
					for (const USkeletalMeshComponent* Mesh : TInlineComponentArray<USkeletalMeshComponent*>(Base))
					{
						const UAnimInstance* Anim = Mesh->GetAnimInstance();
						Skeletons += FString::Printf(TEXT(" | %s drawn %d tick option %d anim %s (factory %d) montage %s"), *Mesh->GetName(),
							Mesh->GetVisibleFlag() && !Mesh->bHiddenInGame ? 1 : 0, static_cast<int32>(Mesh->VisibilityBasedAnimTickOption),
							*GetNameSafe(Anim ? Anim->GetClass() : nullptr), Cast<UFGFAnimInstanceFactory>(Anim) ? 1 : 0, *GetNameSafe(Anim ? Anim->GetCurrentActiveMontage() : nullptr));
					}
					UE_LOG(LogOpenStations, Log, TEXT("[OSSound] %s transfer starts (status %d) at %.2f s%s"), *Base->GetName(), static_cast<int32>(Status), Now, *Skeletons);
					++*Lines;
				}
				Watch.bBusy = bBusy;
				if (bBusy)
				{
					Watch.QuietAt = Now + 8.0;
				}
				else if (Now > Watch.QuietAt)
				{
					if (!Watch.Last.IsEmpty())
					{
						UE_LOG(LogOpenStations, Log, TEXT("[OSSound] %s watch ends at %.2f s"), *Base->GetName(), Now);
						++*Lines;
						Watch.Last.Empty();
					}
					continue;
				}
				if (!bGathered)
				{
					bGathered = true;
					// AkAudio by name and its Blueprint-callable IsPlaying: this module doesn't link AkAudio (FactoryGame's public
					// dependency brings its headers, not its import library; dev154 failed to link HasActiveEvents).
					static UClass* const AkComponentClass = FindObject<UClass>(nullptr, TEXT("/Script/AkAudio.AkComponent"));
					if (AkComponentClass)
					{
						GetObjectsOfClass(AkComponentClass, Sources, true, RF_ClassDefaultObject | RF_ArchetypeObject, EInternalObjectFlags::Garbage);
					}
				}
				TArray<FString> Playing;
				const FVector Center = Base->GetActorLocation();
				for (UObject* Object : Sources)
				{
					USceneComponent* Source = Cast<USceneComponent>(Object);
					UFunction* IsPlaying = Source ? Source->FindFunction(TEXT("IsPlaying")) : nullptr;
					const FBoolProperty* Result = IsPlaying ? CastField<FBoolProperty>(IsPlaying->GetReturnProperty()) : nullptr;
					if (!Result || IsPlaying->ParmsSize > 16 || Source->GetWorld() != World
						|| FVector::DistSquared(Source->GetComponentLocation(), Center) > FMath::Square(4000.0))
					{
						continue;
					}
					// The only parameter is the bool return value: a zeroed buffer is its initialized state.
					alignas(16) uint8 Parms[16] = {};
					Source->ProcessEvent(IsPlaying, Parms);
					if (Result->GetPropertyValue_InContainer(Parms))
					{
						Playing.Add(FString::Printf(TEXT("%s.%s"), *GetNameSafe(Source->GetOwner()), *Source->GetName()));
					}
				}
				for (const USkeletalMeshComponent* Mesh : TInlineComponentArray<USkeletalMeshComponent*>(Base))
				{
					if (const UFGFAnimInstanceFactory* Anim = Cast<UFGFAnimInstanceFactory>(Mesh->GetAnimInstance()))
					{
						for (const TPair<UFGAnimNotify_AutoAkEvent*, FPlayingAudioEventInfo>& Event : Anim->mPlayingAudioEvents)
						{
							Playing.Add(FString::Printf(TEXT("anim event %s%s"), *GetNameSafe(Event.Key ? Event.Key->GetAudioEvent() : nullptr),
								Event.Value.PlayingID != AK_INVALID_PLAYING_ID ? TEXT("") : TEXT(" (stopped)")));
						}
					}
				}
				Playing.Sort();
				const FString Line = Playing.IsEmpty() ? FString(TEXT("nothing playing")) : FString::Join(Playing, TEXT(", "));
				if (Line != Watch.Last)
				{
					Watch.Last = Line;
					UE_LOG(LogOpenStations, Log, TEXT("[OSSound] %s status %d at %.2f s: %s"), *Base->GetName(), static_cast<int32>(Status), Now, *Line);
					++*Lines;
				}
			}
		}), 0.25f, true, 0.25f);
		UE_LOG(LogOpenStations, Log, TEXT("[OSSound] watch started (net mode %d)"), static_cast<int32>(World->GetNetMode()));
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

	/** Multiplayer tests (-OpenStationsShowcasePlayers=<n>): waits up to 5 minutes for n players, then calls Then. */
	void OSDevWaitForPlayers(UWorld* World, const TCHAR* What, TFunction<void()> Then, double Started = 0.0)
	{
		int32 Wanted = 1;
		FParse::Value(FCommandLine::Get(), TEXT("-OpenStationsShowcasePlayers="), Wanted);
		const AGameStateBase* State = World->GetGameState();
		const int32 Have = State ? State->PlayerArray.Num() : 0;
		Started = Started > 0.0 ? Started : FPlatformTime::Seconds();
		if (Have < Wanted && FPlatformTime::Seconds() - Started < 300.0)
		{
			UE_LOG(LogOpenStations, Log, TEXT("[Dev] %s: waiting for %d players (have %d)"), What, Wanted, Have);
			FTimerHandle Wait;
			World->GetTimerManager().SetTimer(Wait, FTimerDelegate::CreateWeakLambda(World, [World, What, Then, Started]() { OSDevWaitForPlayers(World, What, Then, Started); }), 2.0f, false);
			return;
		}
		OSDevReport(*GLog, FString::Printf(TEXT("%s: starting with %d player(s) (%d wanted)"), What, Have, Wanted));
		Then();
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
		OSDevReportPieceStates(World);
		OSDevReportPieceViews(World);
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
	 * exactly their gantries, those gantries' children and a status screen; vanilla platforms get none of our pieces.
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
				Registry->GetSittingOn(Base, Gantries);   // and a status screen
				for (AOSStationPiece* Gantry : Gantries)
				{
					Want.Add(Gantry);
					TArray<AOSStationPiece*> Pieces;
					Registry->GetChildrenOf(Gantry, Pieces);
					for (AOSStationPiece* Piece : Pieces)
					{
						Want.Add(Piece);
						TArray<AOSStationPiece*> OnPiece;   // a footbridge or stairs on a walkway
						Registry->GetChildrenOf(Piece, OnPiece);
						for (AOSStationPiece* Upper : OnPiece)
						{
							Want.Add(Upper);
						}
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
	 * Really dismantles footbridges, stairs, a walkway and a base, the way the dismantle gun does (what the piece lists as its
	 * dismantle children, then it), and checks 3 s later: exactly the pieces standing on it are gone; the railings of every walkway
	 * left are open only where a footbridge or ground stairs still starts, in state and in the mesh shown; the opening itself is
	 * free before and blocked after; and the end railing of the footbridge or connecting stairs that met it is back.
	 * Runs after the save, so the saved showcase world keeps the pieces. Needs the pair group.
	 */
	struct FOSDevPieceDismantle
	{
		const TCHAR* Label;
		TFunction<AActor*(UWorld*)> Pick;
	};

	TArray<AOSStationPiece*> OSDevAllPieces(UWorld* World)
	{
		TArray<AOSStationPiece*> All;
		if (const UOSPieceRegistry* Registry = UOSPieceRegistry::Get(World))
		{
			Registry->GetAll(All);
		}
		All.RemoveAll([](const AOSStationPiece* Piece) { return !IsValid(Piece) || Piece->IsActorBeingDestroyed(); });
		return All;
	}

	/** Whether Piece stands on Target (a base or another piece), however far up. */
	bool OSDevStandsOn(const AOSStationPiece* Piece, const AActor* Target)
	{
		if (Piece->GetBase() == Target)
		{
			return true;
		}
		for (const AOSStationPiece* Under = Piece->GetParentPiece(); Under; Under = Under->GetParentPiece())
		{
			if (Under == Target)
			{
				return true;
			}
		}
		return false;
	}

	/** Where a piece's end railing is (its part tagged OSBeamEnd), or its own place without one. */
	FVector OSDevEndPlace(const AOSStationPiece* Piece)
	{
		TInlineComponentArray<UPrimitiveComponent*> Parts(Piece);
		for (const UPrimitiveComponent* Part : Parts)
		{
			if (Part && Part->ComponentHasTag(TEXT("OSBeamEnd")) && (Piece->GetAppliedKitTag().IsNone() || Part->ComponentHasTag(Piece->GetAppliedKitTag())))
			{
				return Part->GetComponentLocation();
			}
		}
		return Piece->GetActorLocation();
	}

	/** Whether Walkway blocks a player at hip height between two places. */
	bool OSDevRailBlocks(UWorld* World, const AActor* Walkway, const FVector& From, const FVector& To)
	{
		TArray<FHitResult> Hits;
		World->SweepMultiByObjectType(Hits, From, To, FQuat::Identity, FCollisionObjectQueryParams(FCollisionObjectQueryParams::AllObjects), FCollisionShape::MakeSphere(5.f));
		return Hits.ContainsByPredicate([Walkway](const FHitResult& Hit)
		{
			return Hit.GetActor() == Walkway && Hit.GetComponent() && Hit.GetComponent()->GetCollisionResponseToChannel(ECC_Pawn) == ECR_Block;
		});
	}

	void OSDevPieceDismantleTest(UWorld* World, TSharedRef<TArray<FOSDevPieceDismantle>> Cases, const int32 Index, TFunction<void()> Done)
	{
		if (Index >= Cases->Num())
		{
			if (World->GetNumPlayerControllers() < 2)
			{
				Done();
				return;
			}
			// What is left, for the comparison with a joined player, whose own list is up to 5 s old (compare_pieceviews.py).
			FTimerHandle Seen;
			World->GetTimerManager().SetTimer(Seen, FTimerDelegate::CreateWeakLambda(World, [World, Done]()
			{
				OSDevReportPieceViews(World, TEXT(", after dismantling"));
				Done();
			}), 8.0f, false);
			return;
		}
		const TCHAR* Label = (*Cases)[Index].Label;
		AActor* Target = (*Cases)[Index].Pick(World);
		if (!Target)
		{
			OSDevReport(*GLog, FString::Printf(TEXT("DISMANTLE %s FAIL: none in the world"), Label));
			OSDevPieceDismantleTest(World, Cases, Index + 1, Done);
			return;
		}
		const AOSStationPiece* Piece = Cast<AOSStationPiece>(Target);
		const FString Name = Target->GetName();
		// What must go, and what must stay.
		TArray<TWeakObjectPtr<AOSStationPiece>> Going, Staying;
		// Whose end railing must come back: footbridges and connecting stairs that met something that goes.
		TArray<TWeakObjectPtr<AOSStationPiece>> Reopened;
		const TArray<AOSStationPiece*> All = OSDevAllPieces(World);
		for (AOSStationPiece* Each : All)
		{
			(Each == Target || OSDevStandsOn(Each, Target) ? Going : Staying).Add(Each);
		}
		for (const TWeakObjectPtr<AOSStationPiece>& Each : Staying)
		{
			if (Each->IsBeamEndShown() || (Each->GetKind() != EOSPieceKind::Bridge && Each->GetKind() != EOSPieceKind::Link))
			{
				continue;
			}
			const FVector End = OSDevEndPlace(Each.Get());
			if (Going.ContainsByPredicate([&Each, &End](const TWeakObjectPtr<AOSStationPiece>& Gone)
			{
				return Each->GetKind() == EOSPieceKind::Bridge ? Gone->GetKind() == EOSPieceKind::Bridge && FVector::Dist(OSDevEndPlace(Gone.Get()), End) < 50.0 : Gone->HasHighEndAt(End);
			}))
			{
				Reopened.Add(Each);
			}
		}
		// The opening it stands in front of: at hip height, from the catwalk's floor to its edge.
		TWeakObjectPtr<AOSStationPiece> Walkway = Piece ? Piece->GetParentPiece() : nullptr;
		FVector RailFrom = FVector::ZeroVector, RailTo = FVector::ZeroVector;
		const bool bOpening = Walkway.IsValid() && (Piece->GetKind() == EOSPieceKind::Bridge || Piece->GetKind() == EOSPieceKind::Ground);
		if (bOpening)
		{
			const bool bBridge = Piece->GetKind() == EOSPieceKind::Bridge;
			RailFrom = Target->GetActorTransform().TransformPosition(bBridge ? FVector(0.0, 100.0, 60.0) : FVector(-260.0, -100.0, 60.0));
			RailTo = Target->GetActorTransform().TransformPosition(bBridge ? FVector(0.0, 5.0, 60.0) : FVector(-110.0, -100.0, 60.0));
		}
		const bool bFreeBefore = !bOpening || !OSDevRailBlocks(World, Walkway.Get(), RailFrom, RailTo);

		TArray<AActor*> Actors;
		IFGDismantleInterface::Execute_GetChildDismantleActors(Target, Actors);
		Actors.AddUnique(Target);
		for (AActor* Actor : Actors)
		{
			if (IsValid(Actor) && Actor->Implements<UFGDismantleInterface>())
			{
				IFGDismantleInterface::Execute_Dismantle(Actor);
			}
		}
		TWeakObjectPtr<AActor> WeakTarget = Target;
		FTimerHandle Unused;
		World->GetTimerManager().SetTimer(Unused, FTimerDelegate::CreateWeakLambda(World, [=]()
		{
			auto Alive = [](const AActor* Actor) { return IsValid(Actor) && !Actor->IsActorBeingDestroyed(); };
			int32 Left = Alive(WeakTarget.Get()) ? 1 : 0, Lost = 0, WrongRails = 0, NoEnd = 0;
			for (const TWeakObjectPtr<AOSStationPiece>& Each : Going)
			{
				Left += Alive(Each.Get()) ? 1 : 0;
			}
			for (const TWeakObjectPtr<AOSStationPiece>& Each : Staying)
			{
				Lost += Alive(Each.Get()) ? 0 : 1;
			}
			const TArray<AOSStationPiece*> Now = OSDevAllPieces(World);
			for (const AOSStationPiece* Each : Now)
			{
				if (Each->GetKind() != EOSPieceKind::Walkway)
				{
					continue;
				}
				const bool bBridge = Now.ContainsByPredicate([Each](const AOSStationPiece* Other) { return Other->GetParentPiece() == Each && Other->GetKind() == EOSPieceKind::Bridge; });
				const bool bGround = Now.ContainsByPredicate([Each](const AOSStationPiece* Other) { return Other->GetParentPiece() == Each && Other->GetKind() == EOSPieceKind::Ground; });
				bool bRight = Each->IsBridgeOpen() == bBridge && Each->IsBackOpen() == bGround;
				TInlineComponentArray<UStaticMeshComponent*> Parts(Each);
				for (const UStaticMeshComponent* Part : Parts)
				{
					const FString Mesh = Part && Part->GetVisibleFlag() && Part->GetStaticMesh() ? Part->GetStaticMesh()->GetName() : FString();
					if (Mesh.Contains(TEXT("Walkway_")))
					{
						bRight &= Mesh.Contains(TEXT("_Open")) == bBridge && Mesh.EndsWith(TEXT("Back")) == bGround;
					}
				}
				WrongRails += bRight ? 0 : 1;
			}
			for (const TWeakObjectPtr<AOSStationPiece>& Each : Reopened)
			{
				NoEnd += Alive(Each.Get()) && Each->IsBeamEndShown() ? 0 : 1;
			}
			const bool bShutAfter = !bOpening || (Alive(Walkway.Get()) && OSDevRailBlocks(World, Walkway.Get(), RailFrom, RailTo));
			const bool bPass = Left == 0 && Lost == 0 && WrongRails == 0 && NoEnd == 0 && bFreeBefore && bShutAfter;
			OSDevReport(*GLog, FString::Printf(TEXT("DISMANTLE %s %s: %s; %d piece(s) had to go, %d left; %d had to stay, %d lost; %d walkway(s) with wrong railings; %d end railing(s) had to come back, %d didn't%s"),
				Label, bPass ? TEXT("PASS") : TEXT("FAIL"), *Name, Going.Num(), Left, Staying.Num(), Lost, WrongRails, Reopened.Num(), NoEnd,
				bOpening ? *FString::Printf(TEXT("; its opening: free before %d, blocked after %d"), bFreeBefore, bShutAfter) : TEXT("")));
			// Copies: running the next case may outlive this lambda.
			const TFunction<void()> Finish = Done;
			OSDevPieceDismantleTest(World, Cases, Index + 1, Finish);
		}), 3.0f, false);
	}

	void OSDevPieceDismantleTests(UWorld* World, TFunction<void()> Done)
	{
		auto OfKind = [](const EOSPieceKind Kind, const bool bWantMet)
		{
			// Preferably one that meets another (bWantMet: its end railing is hidden).
			return [Kind, bWantMet](UWorld* InWorld) -> AActor*
			{
				AActor* Any = nullptr;
				for (AOSStationPiece* Piece : OSDevAllPieces(InWorld))
				{
					if (Piece->GetKind() == Kind)
					{
						if (Piece->IsBeamEndShown() != bWantMet)
						{
							return Piece;
						}
						Any = Piece;
					}
				}
				return Any;
			};
		};
		TSharedRef<TArray<FOSDevPieceDismantle>> Cases = MakeShared<TArray<FOSDevPieceDismantle>>();
		Cases->Add({ TEXT("ground stairs alone"), OfKind(EOSPieceKind::Ground, false) });
		Cases->Add({ TEXT("a footbridge that meets another"), OfKind(EOSPieceKind::Bridge, true) });
		Cases->Add({ TEXT("walkway stairs alone"), OfKind(EOSPieceKind::Stairs, false) });
		Cases->Add({ TEXT("connecting stairs alone"), OfKind(EOSPieceKind::Link, false) });
		if (OSDevAllPieces(World).ContainsByPredicate([](const AOSStationPiece* Piece) { return Piece->GetKind() == EOSPieceKind::Screen; }))   // the screen group ran
		{
			Cases->Add({ TEXT("a status screen alone"), OfKind(EOSPieceKind::Screen, false) });
			Cases->Add({ TEXT("a base with a gantry and a status screen"), [](UWorld* InWorld) -> AActor*
			{
				const TArray<AOSStationPiece*> All = OSDevAllPieces(InWorld);
				for (const AOSStationPiece* Screen : All)
				{
					if (Screen->GetKind() == EOSPieceKind::Screen && All.ContainsByPredicate([Screen](const AOSStationPiece* Gantry)
						{ return Gantry->GetKind() == EOSPieceKind::Gantry && Gantry->GetBase() && Gantry->GetBase() == Screen->GetBase(); }))
					{
						return Screen->GetBase();
					}
				}
				return nullptr;
			} });
		}
		// The wide walkway at the other connecting stairs' top, with its footbridge.
		Cases->Add({ TEXT("a walkway with a footbridge, at connecting stairs' top"), [](UWorld* InWorld) -> AActor*
		{
			const TArray<AOSStationPiece*> All = OSDevAllPieces(InWorld);
			for (AOSStationPiece* Walkway : All)
			{
				if (Walkway->GetKind() == EOSPieceKind::Walkway && Walkway->IsBridgeOpen() && All.ContainsByPredicate([Walkway](const AOSStationPiece* Link)
					{ return Link->GetKind() == EOSPieceKind::Link && Walkway->HasHighEndAt(OSDevEndPlace(Link)); }))
				{
					return Walkway;
				}
			}
			return nullptr;
		} });
		// The base with the most on it, with a footbridge or stairs among it.
		Cases->Add({ TEXT("a base with a gantry, a walkway and more"), [](UWorld* InWorld) -> AActor*
		{
			AActor* Best = nullptr;
			int32 Most = 2;
			const TArray<AOSStationPiece*> All = OSDevAllPieces(InWorld);
			for (const AOSStationPiece* Upper : All)
			{
				AActor* Base = Upper->GetParentPiece() && Upper->GetParentPiece()->GetKind() == EOSPieceKind::Walkway ? Upper->GetBase() : nullptr;
				int32 Count = 0;
				for (const AOSStationPiece* Piece : All)
				{
					Count += Base && OSDevStandsOn(Piece, Base) ? 1 : 0;
				}
				if (Count > Most)
				{
					Most = Count;
					Best = Base;
				}
			}
			return Best;
		} });
		OSDevPieceDismantleTest(World, Cases, 0, MoveTemp(Done));
	}

	/**
	 * PORTHOLES: really dismantles one base that has port holes (the DISMANTLE check above only lists children) and
	 * checks its holes are gone 2 s later (AOSPortHole destroys itself with its station). Runs after the save, so the
	 * saved showcase world keeps the base.
	 */
	void OSDevPortHoleDismantleCheck(UWorld* World, TFunction<void()> Done)
	{
		AActor* Station = nullptr;
		TArray<TWeakObjectPtr<AOSPortHole>> Holes;
		for (TActorIterator<AOSPortHole> It(World); It; ++It)
		{
			AActor* Owner = It->GetPort() ? It->GetPort()->GetOwner() : nullptr;
			Station = Station ? Station : Owner;
			if (Owner && Owner == Station)
			{
				Holes.Add(*It);
			}
		}
		if (!Station || Holes.Num() == 0)
		{
			OSDevReport(*GLog, TEXT("PORTHOLES dismantle FAIL: no base with port holes found"));
			Done();
			return;
		}
		const FString Name = Station->GetName();
		IFGDismantleInterface::Execute_Dismantle(Station);
		FTimerHandle Unused;
		World->GetTimerManager().SetTimer(Unused, FTimerDelegate::CreateLambda([World, Holes, Name, Done]()
		{
			int32 Left = 0;
			for (const TWeakObjectPtr<AOSPortHole>& Hole : Holes)
			{
				Left += Hole.IsValid() && !Hole->IsActorBeingDestroyed() ? 1 : 0;
			}
			OSDevReport(*GLog, FString::Printf(TEXT("PORTHOLES dismantle %s: %s had %d hole(s), %d left 2 s after dismantling it"),
				Left == 0 ? TEXT("PASS") : TEXT("FAIL"), *Name, Holes.Num(), Left));
			Done();
		}), 2.0f, false);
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
				// Over/under bases have no deck: their frame's first rail stands in for it.
				const bool bBodyLit = Lit.Contains(TEXT("Deck")) || Lit.Contains(TEXT("FrameRail0"));
				OSDevReport(*GLog, FString::Printf(TEXT("PARTS %s outline: %s, lit: %s; hidden parts drawn: %s"), *Base->GetClass()->GetName(),
					!bState ? TEXT("FAIL (no outline state)") : HiddenDrawn.Num() > 0 ? TEXT("FAIL (hidden parts)") : !bBodyLit ? TEXT("FAIL (deck/frame not lit)") : TEXT("OK"),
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
		const FOSDevShowcaseOnly Only = FOSDevShowcaseOnly::FromCommandLine(Ar);
		OSDevReport(Ar, FString::Printf(TEXT("SHOWCASE GROUPS: %s"), *Only.Describe()));
		OSDevReport(Ar, TEXT("Showcase: unlocking vanilla trains"));
		OSDevUnlockTrains(World, Ar);
		FTimerHandle Handle;
		World->GetTimerManager().SetTimer(Handle, FTimerDelegate::CreateWeakLambda(World, [World, Only]()
		{
			OSDevStatus(World, *GLog); // Unlocks should have been granted by now (next-tick grant after the recipe broadcast).
			OSDevPlaceAll(World, [World, Only](const TArray<FOSDevShot>& Focus)
			{
				// Let the new pieces resolve their links (next tick) before the status dump.
				FTimerHandle After;
				World->GetTimerManager().SetTimer(After, FTimerDelegate::CreateWeakLambda(World, [World, Focus, Only]()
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
					// Left-out stages: their shots are skipped (OSDevShoot with no shots left calls Done at once).
					TArray<FOSDevShot> Shots = Focus;
					for (FOSDevShot& Shot : Shots)
					{
						Shot.bSkip |= !Only.Stage(TEXT("shots"));
					}
					OSDevShoot(World, Shots, Directory, 0, [World, Focus, Directory, Only]()
					{
						if (Only.Stage(TEXT("dismantle")))
						{
							OSDevDismantleCheck(World);
						}
						if (Only.Stage(TEXT("parts")))
						{
							OSDevPartsCheck(World);
							OSDevWallCheck(World);
							OSDevSolidCheck(World);
						}
						auto Lights = [World, Focus, Directory, Only]()
						{
							auto Finish = [World, Only]()
							{
								OSDevSaveIfAsked(World, [World, Only]()
								{
									auto Announce = []() { UE_LOG(LogOpenStations, Log, TEXT("OPENSTATIONS SHOWCASE DONE")); };
									if (Only.Stage(TEXT("dismantle")))
									{
										auto Holes = [World, Announce]() { OSDevPortHoleDismantleCheck(World, Announce); };
										if (Only.Pair())
										{
											OSDevPieceDismantleTests(World, Holes);
										}
										else
										{
											Holes();
										}
									}
									else
									{
										Announce();
									}
								});
							};
							if (Only.Stage(TEXT("lights")))
							{
								OSDevLightsTest(World, Focus, Directory, Finish);
							}
							else
							{
								Finish();
							}
						};
						auto Train = [World, Lights, Only]()
						{
							if (Only.Has(TEXT("train")))
							{
								OSDevTrainTest(World, Lights);
							}
							else
							{
								Lights();
							}
						};
						if (Only.Stage(TEXT("parts")))
						{
							OSDevCraneSlotCheck(World, [World, Train]() { OSDevBuildEffectCheck(World, Train); });
						}
						else
						{
							Train();
						}
					});
				}), 3.0f, false);
			}, true, Only);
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
		/** The player, whose tick is paused while recording (see OSDevFilmRecord). */
		TWeakObjectPtr<AActor> Player;
		bool bPlayerTickedBefore = true;
		/** Captured frames to throw away first: clearing the outline rebuilds those components' render state, and a rebuilt
		 * component is drawn a frame late. */
		int32 Skip = 0;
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
		// -OpenStationsFilmListen: the same staging and camera at full speed, for a person to watch and listen (the loader
		// sounds): no fixed frame rate and no frames, which slow the game to the frame saving and leave the sound ahead.
		const bool bListen = FParse::Param(FCommandLine::Get(), TEXT("OpenStationsFilmListen"));
		if (!bListen)
		{
			GEngine->bUseFixedFrameRate = true;
			GEngine->FixedFrameRate = OSDevFilmRate;
		}
		// The player's use trace follows the view target (the film camera), so whatever the camera points at gets the
		// look-at outline, and when that thing stops being usable (a car docking) the game's HideOutline rebuilds its
		// render state and it's drawn a frame late (dev140: the "container blink" at the unload start was exactly this,
		// AFGCharacterPlayer::Tick -> UpdateBestUsableActor -> StopIsLookedAt -> HideOutline). The player stands idle
		// while filming: its tick is paused for the clip, so no use trace, no outline, no blink.
		if (APlayerController* Controller = World->GetFirstPlayerController(); Controller && Controller->GetPawn())
		{
			Clip->Player = Controller->GetPawn();
			Clip->bPlayerTickedBefore = Controller->GetPawn()->IsActorTickEnabled();
			Controller->GetPawn()->SetActorTickEnabled(false);
		}
		OSDevHideOutlines(World);
		// The look-at outline itself is custom depth on the looked-at actor's components (set by the useable's
		// StartIsLookedAt through UFGBlueprintFunctionLibrary::ShowOutline); with the player paused nothing would take it
		// off, so it's cleared here with the game's own HideOutline, and the frames its rebuild affects are skipped.
		int32 Cleared = 0;
		for (TActorIterator<AActor> It(World); It; ++It)
		{
			if (!It->IsA<AFGRailroadVehicle>() && !(It->IsA<AFGBuildable>() && OpenStations::IsOurs(Cast<AFGBuildable>(*It))))
			{
				continue;
			}
			TArray<UPrimitiveComponent*> Parts;
			It->GetComponents(Parts);
			for (UPrimitiveComponent* Part : Parts)
			{
				if (Part->bRenderCustomDepth)
				{
					UFGBlueprintFunctionLibrary::HideOutline(Part);
					++Cleared;
				}
			}
		}
		Clip->Skip = Cleared > 0 ? 2 : 0;
		if (Cleared > 0)
		{
			UE_LOG(LogOpenStations, Log, TEXT("[Dev] FILM %s: cleared the look-at outline on %d component(s)"), *FPaths::GetCleanFilename(Directory), Cleared);
		}
		if (bListen)
		{
			FTimerHandle Handle;
			World->GetTimerManager().SetTimer(Handle, FTimerDelegate::CreateWeakLambda(World, [Clip, Seconds, Done]()
			{
				FWorldDelegates::OnWorldPostActorTick.Remove(Clip->Ticked);
				if (AActor* Player = Clip->Player.Get())
				{
					Player->SetActorTickEnabled(Clip->bPlayerTickedBefore);
				}
				OSDevReport(*GLog, FString::Printf(TEXT("FILM %s LISTEN: %.0f s of game time in %.0f s"), *FPaths::GetCleanFilename(Clip->Directory), Seconds,
					FPlatformTime::Seconds() - Clip->Started));
				Done();
			}), static_cast<float>(Seconds), false);
			return;
		}
		Clip->Captured = UGameViewportClient::OnScreenshotCaptured().AddLambda([Clip](int32 Width, int32 Height, const TArray<FColor>& Colors)
		{
			if (Clip->Saved + Clip->Failed >= Clip->Wanted)
			{
				return;
			}
			if (Clip->Skip > 0)
			{
				--Clip->Skip;
				return;
			}
			IImageWrapperModule* Module = FModuleManager::LoadModulePtr<IImageWrapperModule>(TEXT("ImageWrapper"));
			const TSharedPtr<IImageWrapper> Image = Module ? Module->CreateImageWrapper(EImageFormat::JPEG) : nullptr;
			const FString File = FPaths::Combine(Clip->Directory, FString::Printf(TEXT("frame_%04d.jpg"), Clip->Saved));
			const bool bSaved = Image && Image->SetRaw(Colors.GetData(), int64(Colors.Num()) * sizeof(FColor), Width, Height, ERGBFormat::BGRA, 8)
				&& FFileHelper::SaveArrayToFile(Image->GetCompressed(92), *File);
			// Which game frame each film frame is (matches the DOCKFRAME lines' f<frame>).
			UE_LOG(LogOpenStations, Log, TEXT("[Dev] FILMFRAME %s/frame_%04d = f%llu"), *FPaths::GetCleanFilename(Clip->Directory), Clip->Saved,
				static_cast<unsigned long long>(GFrameCounter));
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
			if (AActor* Player = Clip->Player.Get())
			{
				Player->SetActorTickEnabled(Clip->bPlayerTickedBefore);
			}
			OSDevReport(*GLog, FString::Printf(TEXT("FILM %s %s: %d of %d frames (%d failed) in %.0f s"), *FPaths::GetCleanFilename(Clip->Directory),
				Clip->Saved == Clip->Wanted ? TEXT("PASS") : TEXT("FAIL"), Clip->Saved, Clip->Wanted, Clip->Failed, FPlatformTime::Seconds() - Clip->Started));
			if (Here)
			{
				Done();
			}
			return false;
		}));
	}

	/**
	 * Takes away the pad's foundations whose centre Inside() accepts, actors and lightweight instances alike (the pad's
	 * are lightweight by the time anything is built: spawned as actors, then migrated to the lightweight buildable
	 * subsystem; dev80 found none as actors). Sets TileZ to a removed tile's height.
	 */
	void OSDevRemovePadTiles(UWorld* World, TFunctionRef<bool(const FVector&)> Inside, TOptional<double>& TileZ, int32& OutActors, int32& OutLight)
	{
		OutActors = OutLight = 0;
		UClass* Foundation = LoadClass<AFGBuildable>(nullptr, TEXT("/Game/FactoryGame/Buildable/Building/Foundation/Build_Foundation_8x1_01.Build_Foundation_8x1_01_C"));
		if (!Foundation)
		{
			return;
		}
		TArray<AActor*> Over;
		for (TActorIterator<AFGBuildable> It(World); It; ++It)
		{
			if (It->GetClass() == Foundation && Inside(It->GetActorLocation()))
			{
				Over.Add(*It);
				TileZ = It->GetActorLocation().Z;
			}
		}
		for (AActor* Tile : Over)
		{
			Tile->Destroy();
		}
		OutActors = Over.Num();
		// Lightweight ones: removed by index; the subsystem keeps removed slots (mBuildableClassToEmptyIndices), so the
		// indices found first stay valid. A slot without instance handles is an empty one.
		if (AFGLightweightBuildableSubsystem* Lightweights = AFGLightweightBuildableSubsystem::Get(World))
		{
			TArray<int32> OverLight;
			if (const TArray<FRuntimeBuildableInstanceData>* Instances = Lightweights->GetAllLightweightBuildableInstances().Find(Foundation))
			{
				for (int32 Index = 0; Index < Instances->Num(); ++Index)
				{
					const FRuntimeBuildableInstanceData& Instance = (*Instances)[Index];
					if (Instance.Handles.Num() > 0 && Inside(Instance.Transform.GetLocation()))
					{
						OverLight.Add(Index);
						TileZ = Instance.Transform.GetLocation().Z;
					}
				}
			}
			for (const int32 Index : OverLight)
			{
				Lightweights->RemoveByInstanceIndex(Foundation, Index);
			}
			OutLight = OverLight.Num();
		}
	}

	/**
	 * The film's pad is whole, so it would roof over under-track bases' pits. Takes away the pad's foundations over each
	 * under base's 8 m lane (one row where the lane is on the pad's grid, two where it sits off it: the fluid chain's is
	 * 2 m off) and lays whole ones beside the lane instead, 1 cm higher than the pad (they overlap its remaining rows).
	 * The pad's foundations are lightweight instances by now (spawned as actors, then migrated to the lightweight
	 * buildable subsystem and destroyed; dev80 found none as actors), so both kinds are looked for.
	 */
	void OSDevOpenPits(UWorld* World, const TArray<AFGBuildable*>& Chain)
	{
		UClass* Foundation = LoadClass<AFGBuildable>(nullptr, TEXT("/Game/FactoryGame/Buildable/Building/Foundation/Build_Foundation_8x1_01.Build_Foundation_8x1_01_C"));
		AFGBuildableSubsystem* Buildables = AFGBuildableSubsystem::Get(World);
		TArray<const AFGBuildable*> Under;
		for (const AFGBuildable* Base : Chain)
		{
			const OpenStations::FBaseFootprint* Footprint = Base ? OpenStations::BaseHooks::FindFootprint(Base->GetClass()) : nullptr;
			if (Footprint && Footprint->Placement == OpenStations::EOSBasePlacement::Under)
			{
				Under.Add(Base);
			}
		}
		if (!Foundation || !Buildables || Under.Num() == 0)
		{
			return;
		}
		TOptional<double> TileZ;
		const auto OverALane = [&Under](const FVector& At)
		{
			const FBox Tile(At - FVector(399.0, 399.0, 300.0), At + FVector(399.0, 399.0, 300.0));
			for (const AFGBuildable* Base : Under)
			{
				if (FBox(FVector(-799.0, -399.0, -1100.0), FVector(799.0, 399.0, 100.0)).TransformBy(Base->GetActorTransform()).Intersect(Tile))
				{
					return true;
				}
			}
			return false;
		};
		int32 OverActors = 0, OverLight = 0;
		OSDevRemovePadTiles(World, OverALane, TileZ, OverActors, OverLight);
		int32 Laid = 0;
		for (const AFGBuildable* Base : Under)
		{
			if (!TileZ.IsSet())
			{
				break;   // no pad found over the lanes: nothing to patch, and no height to lay at
			}
			for (const double X : { -400.0, 400.0 })
			{
				for (const double Y : { -800.0, 800.0 })
				{
					FVector At = Base->GetActorTransform().TransformPosition(FVector(X, Y, 0.0));
					At.Z = TileZ.GetValue() + 1.0;
					const FTransform Transform(Base->GetActorRotation(), At);
					if (AFGBuildable* Tile = Buildables->BeginSpawnBuildable(Foundation, Transform))
					{
						Tile->FinishSpawning(Transform);
						++Laid;
					}
				}
			}
		}
		OSDevReport(*GLog, FString::Printf(TEXT("FILM pits: %d under base(s), %d pad foundation(s) taken away (%d actors, %d lightweight), %d laid beside the lanes"),
			Under.Num(), OverActors + OverLight, OverActors, OverLight, Laid));
	}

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
		// bases and the whole crane (container on the car at Z ~150 to the trolley at ~1900) in the picture. The over-track
		// film: both bases from beside the track, a little under the hatches (Z 1007), so the open hatch shows from below. The
		// under-track film: both bases from above beside the track, looking down into the pits (the near wall's rim, Z -60,
		// stays below the line of sight to the far side's lift).
		const bool bHeadOn = FParse::Param(FCommandLine::Get(), TEXT("OpenStationsFilmHeadOn"));
		const bool bCrane = FParse::Param(FCommandLine::Get(), TEXT("OpenStationsFilmCrane"));
		const bool bOver = FParse::Param(FCommandLine::Get(), TEXT("OpenStationsFilmOver"));
		const bool bUnder = FParse::Param(FCommandLine::Get(), TEXT("OpenStationsFilmUnder"));
		const FVector Eye = Frame.TransformPosition(bOver ? FVector(0.0, -2300.0, 450.0) : bUnder ? FVector(0.0, -1800.0, 2000.0)
			: bCrane ? FVector(0.0, -2900.0, 1150.0) : bHeadOn ? FVector(0.0, -1400.0, 950.0) : FVector(1000.0, -950.0, 1050.0));
		const FVector Target = Frame.TransformPosition(bOver ? FVector(0.0, 0.0, 1000.0) : bUnder ? FVector(0.0, 150.0, -450.0)
			: bCrane ? FVector(0.0, 300.0, 1000.0) : bHeadOn ? FVector(0.0, 400.0, 650.0) : FVector(30.0, 220.0, 460.0));
		ACameraActor* New = World->SpawnActor<ACameraActor>(Eye, (Target - Eye).Rotation());
		if (New)
		{
			New->GetCameraComponent()->SetFieldOfView(74.0f);
			Controller->SetViewTargetWithBlend(New, 0.0f);
			*Camera = New;
		}
	}

	/**
	 * Under-track film: cuts to a close-up of the joint between two bases' vehicles (Unload's and Load's: the unloading car's
	 * back coupler and the loading car's front one; or, with the station as Load, the locomotive's joint) while either
	 * lift's couplers unhitch or rehitch, and back to the wide shot (Wide) otherwise.
	 * Follows the lifts' own state each frame, after the actors' tick (the poses are this frame's) and before the frame is
	 * drawn. Returns the stop: the cuts end and the close-up camera goes; the view is left on the wide shot.
	 */
	TFunction<void()> OSDevFilmUnderCuts(UWorld* World, const AFGBuildable* Unload, const AFGBuildable* Load, TSharedRef<TWeakObjectPtr<ACameraActor>> Wide)
	{
		const TArray<TWeakObjectPtr<const UOSCargoSlideComponent>> Slides = {
			Unload ? Unload->FindComponentByClass<UOSCargoSlideComponent>() : nullptr, Load ? Load->FindComponentByClass<UOSCargoSlideComponent>() : nullptr };
		const TWeakObjectPtr<const AFGBuildable> WeakUnload = Unload, WeakLoad = Load;
		TSharedRef<TWeakObjectPtr<ACameraActor>> Close = MakeShared<TWeakObjectPtr<ACameraActor>>();
		TSharedRef<bool> bShowingClose = MakeShared<bool>(false);
		TSharedRef<int32> Cuts = MakeShared<int32>(0);
		TSharedRef<double> LastWanted = MakeShared<double>(-1.0);
		const FDelegateHandle Ticked = FWorldDelegates::OnWorldPostActorTick.AddLambda(
			[WeakWorld = TWeakObjectPtr<UWorld>(World), Slides, WeakUnload, WeakLoad, Wide, Close, bShowingClose, Cuts, LastWanted](UWorld* Here, ELevelTick, float)
		{
			APlayerController* Controller = Here == WeakWorld.Get() ? Here->GetFirstPlayerController() : nullptr;
			if (!Controller || !WeakUnload.IsValid() || !WeakLoad.IsValid())
			{
				return;
			}
			bool bWant = false;
			for (const TWeakObjectPtr<const UOSCargoSlideComponent>& Slide : Slides)
			{
				bWant |= Slide.IsValid() && Slide->IsUnderHitching();
			}
			// Held 0.5 s after the last (un)hitching frame: the timeline has a frame or two at rest between the knock and the
			// pull (dev83 cut away and back for those: 8 cuts for 4 events).
			const double Now = Here->GetTimeSeconds();
			if (bWant)
			{
				*LastWanted = Now;
			}
			bWant = bWant || (*bShowingClose && Now - *LastWanted < 0.5);
			if (bWant == *bShowingClose)
			{
				return;
			}
			if (bWant && !Close->IsValid())
			{
				// The joint: between the two wagons nearest the bases' middle (each docks off centre, the same way). Seen
				// from the wide shot's side of the track, 45 degrees down, close enough for both coupler heads.
				const FVector Middle = (WeakUnload->GetActorLocation() + WeakLoad->GetActorLocation()) / 2.0;
				TArray<const AFGRailroadVehicle*> Near;
				for (TActorIterator<AFGRailroadVehicle> It(Here); It; ++It)
				{
					if (FVector::Dist(It->GetActorLocation(), Middle) < 2000.0)
					{
						Near.Add(*It);
					}
				}
				Near.Sort([&Middle](const AFGRailroadVehicle& A, const AFGRailroadVehicle& B)
				{
					return FVector::DistSquared(A.GetActorLocation(), Middle) < FVector::DistSquared(B.GetActorLocation(), Middle);
				});
				FTransform Joint = WeakUnload->GetActorTransform();
				Joint.SetLocation(Near.Num() >= 2 ? (Near[0]->GetActorLocation() + Near[1]->GetActorLocation()) / 2.0 : Middle);
				const FVector Eye = Joint.TransformPosition(FVector(0.0, -520.0, 560.0));
				const FVector Target = Joint.TransformPosition(FVector(0.0, 0.0, 200.0));
				if (ACameraActor* New = Here->SpawnActor<ACameraActor>(Eye, (Target - Eye).Rotation()))
				{
					New->GetCameraComponent()->SetFieldOfView(55.0f);
					*Close = New;
				}
				OSDevReport(*GLog, FString::Printf(TEXT("FILM close-up at the joint %s of %s and %s (%d vehicle(s) near the bases' middle)"),
					*OSDevVec(Joint.GetLocation()), *GetNameSafe(Near.Num() > 0 ? Near[0] : nullptr), *GetNameSafe(Near.Num() > 1 ? Near[1] : nullptr), Near.Num()));
			}
			if (ACameraActor* View = bWant ? Close->Get() : Wide->Get())
			{
				Controller->SetViewTargetWithBlend(View, 0.0f);
				*bShowingClose = bWant;
				*Cuts += bWant ? 1 : 0;
			}
		});
		return [World, Ticked, Wide, Close, Cuts]()
		{
			FWorldDelegates::OnWorldPostActorTick.Remove(Ticked);
			APlayerController* Controller = World->GetFirstPlayerController();
			if (Controller && Wide->IsValid())
			{
				Controller->SetViewTargetWithBlend(Wide->Get(), 0.0f);
			}
			if (ACameraActor* Old = Close->Get())
			{
				Old->Destroy();
			}
			OSDevReport(*GLog, FString::Printf(TEXT("FILM close-up cuts: %d"), *Cuts));
		};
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
		auto BeforeDock = [World, Chain, Directory, Prefix, Stage, Camera, After](TFunction<void()> DockNow)
		{
			float CutAfter = 0.0f;
			FParse::Value(FCommandLine::Get(), TEXT("-OpenStationsFilmCut="), CutAfter);
			float CancelAfter = 0.0f;
			FParse::Value(FCommandLine::Get(), TEXT("-OpenStationsFilmCancel="), CancelAfter);
			const TFunction<void()> Dock = [World, Chain, After, DockNow, CutAfter, CancelAfter]()
			{
				DockNow();
				if (CancelAfter > 0.0f)
				{
					After(CancelAfter, [Chain]() { OSDevCancelDocking(Chain[1]); });
				}
				if (CutAfter > 0.0f)
				{
					After(CutAfter, [World, Chain]() { OSDevCutTransfer(World, { Chain[1], Chain[2] }); });
				}
			};
			*Stage = 1;
			if (FParse::Param(FCommandLine::Get(), TEXT("OpenStationsFilmPaint")))
			{
				OSDevPaintBases(World, Chain);
			}
			if (AFGCharacterPlayer* Player = OSDevFirstPlayer(World))
			{
				if (Player->IsBuildGunEquipped())
				{
					Player->ToggleBuildGun();
				}
				// Out of the picture: behind the camera, further along the track's far side.
				Player->TeleportTo(Chain[1]->GetActorTransform().TransformPosition(FVector(5500.0, -1500.0, 300.0)), FRotator::ZeroRotator);
			}
			// Multiplayer tests: joined players stand there too, so the filmed bases are relevant to them.
			OSDevBringPlayers(World, Chain[1]->GetActorTransform().TransformPosition(FVector(5500.0, -1500.0, 300.0)));
			const bool bOver = FParse::Param(FCommandLine::Get(), TEXT("OpenStationsFilmOver"));
			const bool bUnder = FParse::Param(FCommandLine::Get(), TEXT("OpenStationsFilmUnder"));
			if (bOver || bUnder || FParse::Param(FCommandLine::Get(), TEXT("OpenStationsFilmCrane")))
			{
				// Both bases at once (they run together): one clip of the whole 27 s transfer and the way home. Over-track: the
				// unloading base hoists its container up in the first half, the loading base lowers one in the second.
				OSDevFilmLookAt(World, Chain[1], Camera, Chain[2]);
				After(5.0f, [World, Chain, Directory, Prefix, Stage, Camera, After, Dock, bOver, bUnder]()
				{
					// Under-track: cut-ins of the couplers (un)hitching between the two cars, the wide shot otherwise.
					// The freight clip shows the cars' joint, the fluid clip the locomotive's: the couplers move the same on both.
					const TFunction<void()> StopCuts = bUnder ? OSDevFilmUnderCuts(World, Chain[1], Prefix == TEXT("fluid") ? Chain[0] : Chain[2], Camera)
						: TFunction<void()>([]() {});
					OSDevFilmRecord(World, FPaths::Combine(Directory, Prefix + (bOver ? TEXT("-over") : bUnder ? TEXT("-under") : TEXT("-crane"))),
						FParse::Param(FCommandLine::Get(), TEXT("OpenStationsSelfDrive")) ? 46.0 : 31.0, [World, Stage, Camera, StopCuts]()
					{
						StopCuts();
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

	// ---- The port look (-OpenStationsDevPortLook): every cargo port variant on its own, what is at each port, and shots ----

	/** A base's cargo ports (belt or pipe connections). */
	TArray<USceneComponent*> OSDevCargoPorts(AFGBuildable* Base)
	{
		TArray<USceneComponent*> Out;
		TInlineComponentArray<USceneComponent*> Scenes(Base);
		for (USceneComponent* Scene : Scenes)
		{
			if (Cast<UFGFactoryConnectionComponent>(Scene) || Cast<UFGPipeConnectionComponentBase>(Scene))
			{
				Out.Add(Scene);
			}
		}
		return Out;
	}

	/**
	 * What a player sees at each of Base's ports: "PORTLOOK <base>.<port>: facing <dir>, at <base frame>; surface <what> at
	 * <d> cm (behind the port: negative); visible within 150 cm: <base parts, nearest first>". The surface is the first
	 * visibility hit of a trace from 150 cm out along the port's facing back to 60 cm behind it.
	 */
	void OSDevDescribePorts(UWorld* World, AFGBuildable* Base)
	{
		const FTransform BaseTransform = Base->GetActorTransform();
		for (USceneComponent* Port : OSDevCargoPorts(Base))
		{
			const FVector At = Port->GetComponentLocation();
			const FVector Facing = Port->GetForwardVector();
			const FVector LocalFacing = BaseTransform.InverseTransformVectorNoScale(Facing);
			const TCHAR* Dir = LocalFacing.Z > 0.7 ? TEXT("up") : LocalFacing.Z < -0.7 ? TEXT("down")
				: LocalFacing.Y > 0.7 ? TEXT("+Y (out)") : LocalFacing.Y < -0.7 ? TEXT("-Y") : LocalFacing.X > 0.7 ? TEXT("+X") : TEXT("-X");
			FHitResult Hit;
			FCollisionQueryParams Params(TEXT("OSDevPortLook"), true);
			const bool bHit = World->LineTraceSingleByChannel(Hit, At + Facing * 150.0, At - Facing * 60.0, ECC_Visibility, Params);
			const FString Surface = bHit ? FString::Printf(TEXT("%s.%s at %+.0f cm"), *GetNameSafe(Hit.GetActor()), *GetNameSafe(Hit.GetComponent()),
				FVector::DotProduct(Hit.ImpactPoint - At, Facing)) : FString(TEXT("none within 150 cm out / 60 cm behind"));
			TArray<TPair<double, FString>> Near;
			TInlineComponentArray<UPrimitiveComponent*> Prims(Base);
			for (const UPrimitiveComponent* Prim : Prims)
			{
				if (!Prim || !Prim->IsVisible() || !Prim->IsRegistered())
				{
					continue;
				}
				const double Distance = FMath::Sqrt(Prim->Bounds.GetBox().ComputeSquaredDistanceToPoint(At));
				if (Distance <= 150.0)
				{
					Near.Emplace(Distance, FString::Printf(TEXT("%s (%.0f)"), *Prim->GetName(), Distance));
				}
			}
			Near.Sort([](const TPair<double, FString>& A, const TPair<double, FString>& B) { return A.Key < B.Key; });
			TArray<FString> Names;
			for (const TPair<double, FString>& Entry : Near)
			{
				Names.Add(Entry.Value);
			}
			OSDevReport(*GLog, FString::Printf(TEXT("PORTLOOK %s.%s: facing %s, at %s; surface %s; visible within 150 cm: %s"), *Base->GetClass()->GetName(),
				*Port->GetName(), Dir, *OSDevVec(BaseTransform.InverseTransformPosition(At)), *Surface, Names.Num() > 0 ? *FString::Join(Names, TEXT(", ")) : TEXT("nothing")));
		}
	}

	/**
	 * Builds every cargo port variant (freight and fluid; side, below, up, over, under, over side, under side) on its
	 * own with the build gun, opens the pad under the under-track ones, logs PORTLOOK lines for every port, then takes one
	 * shot per base from out along its ports' facing (PortLook_NN) and the same again with a marker post along each port
	 * (PortLookMarked_NN). The pad is 100 m up, so the cameras for ports facing down look up from under it.
	 */
	/**
	 * Adds the build steps of every freight and fluid port variant (side, below, up, over, under, over side, under side), each
	 * a station with the base after it (a cargo base must attach to a train platform, FGCDMustAttachToTrainPlatform), on
	 * the pad around Origin: columns 40 m apart along X, rows 22 m apart along Y (a side base's deck reaches ~13 m to one
	 * side). Returns the bases built (filled as the plan runs). Tag prefixes the "NOT BUILT" lines.
	 */
	/** Row pitch of the port variant layout (port look, hookup), and its pad: 22 x 34 tiles, Y -51..+221 m, past the last row's far ends. */
	constexpr double OSDevPortVariantRowPitch = 3600.0;
	void OSDevSpawnPortVariantPad(UWorld* World, const FVector& Origin)
	{
		OSDevSpawnPad(World, Origin + FVector(4000.0, 8500.0, 0.0), 22, 34);
	}

	TSharedRef<TArray<AFGBuildable*>> OSDevAddPortVariantSteps(UWorld* World, TSharedRef<FOSDevPlan> Plan, const FVector& Origin, const FString& Tag)
	{
		TSharedRef<TArray<AFGBuildable*>> Bases = MakeShared<TArray<AFGBuildable*>>();
		static const TCHAR* const Directions[] = { TEXT(""), TEXT("Below"), TEXT("Up"), TEXT("Over"), TEXT("Under"), TEXT("OverSide"), TEXT("UnderSide") };
		int32 Column = 0;
		for (const TCHAR* Kind : { TEXT("Freight"), TEXT("Fluid") })
		{
			for (int32 Row = 0; Row < UE_ARRAY_COUNT(Directions); ++Row)
			{
				// Rows 36 m apart (22 m to dev104): a side port's far end (10 m out, the container's body beyond it) and the
				// vertical ports' tanks reached into the next row, and the test's clicks hit that row's bases.
				const FVector At = Origin + FVector(Column * 4000.0, -3000.0 + Row * OSDevPortVariantRowPitch, 60.0);
				const FString Name = FString(Kind) + Directions[Row];
				TSharedRef<AFGBuildable*> Station = MakeShared<AFGBuildable*>(nullptr);
				Plan->Steps.Add([World, At, Station](TFunction<void()> Next)
				{
					OSDevGunBuild(World, OSDevFindPieceRecipe(TEXT("Station")), TEXT("Station"), OSDevPointAimAt(At), [Station, Next](AFGBuildable* Built)
					{
						*Station = Built;
						Next();
					});
				});
				Plan->Steps.Add([World, Bases, Station, Name, Tag](TFunction<void()> Next)
				{
					if (!*Station)
					{
						OSDevReport(*GLog, FString::Printf(TEXT("%s %s: NOT BUILT (its station wasn't)"), *Tag, *Name));
						Next();
						return;
					}
					OSDevGunBuild(World, OSDevFindPieceRecipe(Name), Name, OSDevAfterAim([Station]() { return *Station; }), [Bases, Name, Next, Tag](AFGBuildable* Built)
					{
						if (Built)
						{
							Bases->Add(Built);
						}
						else
						{
							OSDevReport(*GLog, FString::Printf(TEXT("%s %s: NOT BUILT"), *Tag, *Name));
						}
						Next();
					});
				});
			}
			++Column;
		}
		return Bases;
	}

	/**
	 * Opens the pad under the port variants: the under-track bases' pits (OSDevOpenPits), and the tiles under the Below bases'
	 * decks, whose ports face down into the pad (dev90's shots looked into it).
	 */
	void OSDevOpenPortVariantPads(UWorld* World, const TArray<AFGBuildable*>& Bases, const FString& Tag)
	{
		OSDevOpenPits(World, Bases);
		TArray<const AFGBuildable*> Below;
		for (const AFGBuildable* Base : Bases)
		{
			if (Base->GetClass()->GetName().Contains(TEXT("Below")))
			{
				Below.Add(Base);
			}
		}
		TOptional<double> TileZ;
		int32 Actors = 0, Light = 0;
		OSDevRemovePadTiles(World, [&Below](const FVector& At)
		{
			const FBox Tile(At - FVector(399.0, 399.0, 300.0), At + FVector(399.0, 399.0, 300.0));
			for (const AFGBuildable* Base : Below)
			{
				if (FBox(FVector(-799.0, 290.0, -300.0), FVector(799.0, 1314.0, 100.0)).TransformBy(Base->GetActorTransform()).Intersect(Tile))
				{
					return true;
				}
			}
			return false;
		}, TileZ, Actors, Light);
		OSDevReport(*GLog, FString::Printf(TEXT("%s pad: %d tile(s) taken away under %d Below deck(s)"), *Tag, Actors + Light, Below.Num()));
	}

	// ---- The hologram look (-OpenStationsDevHoloLook): what a player sees while placing each base, per build mode ----

	struct FOSDevHoloShot
	{
		FString Piece;
		int32 Layout = 0;   // 0 the hologram's default (mixed), 1 loading-only, 2 unloading-only
		bool bKeep = false; // the same hologram as the look before (a mode switch on it, not a fresh one)
	};

	/**
	 * One hologram look: the menu recipe in the build gun (fresh hologram), the build mode selected as with the build mode
	 * key, the player 25 m out and 12 m up looking at a pad point, then a shot from the player's own view (a camera actor
	 * would move the build gun's aim with it). Logs the hologram's class, the mode it took and its disqualifiers.
	 */
	void OSDevHoloStep(UWorld* World, TSharedRef<TArray<FOSDevHoloShot>> Shots, const int32 Index, const FVector& Target, const FString& Directory)
	{
		APlayerController* Controller = World->GetFirstPlayerController();
		AFGCharacterPlayer* Player = Controller ? Cast<AFGCharacterPlayer>(Controller->GetPawn()) : nullptr;
		AFGBuildGun* Gun = Player ? Player->GetBuildGun() : nullptr;
		if (!Gun || Index >= Shots->Num())
		{
			if (Gun)
			{
				Gun->GotoNoneState();
			}
			OSDevReport(*GLog, FString::Printf(TEXT("HOLOLOOK DONE: %d of %d looks"), FMath::Min(Index, Shots->Num()), Shots->Num()));
			UE_LOG(LogOpenStations, Log, TEXT("OPENSTATIONS HOLOLOOK DONE"));
			return;
		}
		const FOSDevHoloShot Shot = (*Shots)[Index];
		const TSubclassOf<UFGRecipe> Recipe = OSDevFindPieceRecipe(Shot.Piece);
		if (!Recipe)
		{
			OSDevReport(*GLog, FString::Printf(TEXT("HOLOLOOK %02d %s FAIL: no recipe"), Index, *Shot.Piece));
			OSDevHoloStep(World, Shots, Index + 1, Target, Directory);
			return;
		}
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
		if (!Shot.bKeep)
		{
			Gun->GotoNoneState();
			Gun->GotoBuildState(Recipe);
		}
		if (UCharacterMovementComponent* Movement = Player->GetCharacterMovement())
		{
			Movement->SetMovementMode(MOVE_Flying);
		}
		const FVector Stand = Target + FVector(-1500.0, -2000.0, 1200.0);
		Player->TeleportTo(Stand, (Target - Stand).Rotation());
		FTimerHandle ModeHandle;
		World->GetTimerManager().SetTimer(ModeHandle, FTimerDelegate::CreateWeakLambda(World, [World, Shots, Index, Target, Directory, Shot]()
		{
			OSDevAimAt(World, Target);
			APlayerController* C = World->GetFirstPlayerController();
			AFGCharacterPlayer* P = C ? Cast<AFGCharacterPlayer>(C->GetPawn()) : nullptr;
			AFGBuildGun* G = P ? P->GetBuildGun() : nullptr;
			if (G && Shot.Layout != 0)
			{
				G->SetCurrentBuildGunMode(OpenStations::LayoutModes::ModeFor(Shot.Layout));
			}
			else if (G && Shot.bKeep)
			{
				// Back to mixed on the same hologram: its default mode, as the build mode key cycles to it.
				const UFGBuildGunStateBuild* KeptState = Cast<UFGBuildGunStateBuild>(G->GetCurrentState());
				if (AFGHologram* Kept = KeptState ? KeptState->GetHologram() : nullptr)
				{
					G->SetCurrentBuildGunMode(Kept->GetDefaultBuildGunMode());
				}
			}
			FTimerHandle ShotHandle;
			World->GetTimerManager().SetTimer(ShotHandle, FTimerDelegate::CreateWeakLambda(World, [World, Shots, Index, Target, Directory, Shot]()
			{
				OSDevAimAt(World, Target);
				APlayerController* C2 = World->GetFirstPlayerController();
				AFGCharacterPlayer* P2 = C2 ? Cast<AFGCharacterPlayer>(C2->GetPawn()) : nullptr;
				AFGBuildGun* G2 = P2 ? P2->GetBuildGun() : nullptr;
				const UFGBuildGunStateBuild* State = G2 ? Cast<UFGBuildGunStateBuild>(G2->GetCurrentState()) : nullptr;
				AFGHologram* Hologram = State ? State->GetHologram() : nullptr;
				const TSubclassOf<UFGHologramBuildModeDescriptor> Wanted = OpenStations::LayoutModes::ModeFor(Shot.Layout);
				TInlineComponentArray<UStaticMeshComponent*> Meshes(Hologram);
				int32 Shown = 0;
				int32 MarkersIn = 0;
				int32 MarkersOut = 0;
				for (const UStaticMeshComponent* Mesh : Meshes)
				{
					Shown += Mesh && Mesh->IsVisible() && Mesh->GetStaticMesh() ? 1 : 0;
					const FString Material = Mesh && Mesh->GetMaterial(0) ? Mesh->GetMaterial(0)->GetName() : FString();
					MarkersIn += Material.StartsWith(TEXT("Hologram_")) && Material.EndsWith(TEXT("_Input")) ? 1 : 0;
					MarkersOut += Material.StartsWith(TEXT("Hologram_")) && Material.EndsWith(TEXT("_Output")) ? 1 : 0;
				}
				// The port markers must say the layout (cargo bases): loading-only all inputs, unloading-only all outputs,
				// mixed half and half.
				const bool bCargo = Shot.Piece.StartsWith(TEXT("Freight")) || Shot.Piece.StartsWith(TEXT("Fluid"));
				const bool bMarkers = !bCargo || (MarkersIn + MarkersOut > 0 && (Shot.Layout == 1 ? MarkersOut == 0 : Shot.Layout == 2 ? MarkersIn == 0 : MarkersIn == MarkersOut));
				OSDevReport(*GLog, FString::Printf(TEXT("HOLOLOOK %02d %s layout %d: hologram %s (%s) at %s, mode %s, %d mesh components shown, markers in %d / out %d, disqualifiers [%s]"),
					Index, *Shot.Piece, Shot.Layout, *GetNameSafe(Hologram), Hologram ? *GetNameSafe(Hologram->GetBuildClass()) : TEXT("-"),
					Hologram ? *OSDevVec(Hologram->GetActorLocation()) : TEXT("-"),
					!Wanted ? TEXT("default") : Hologram && Hologram->IsCurrentBuildMode(Wanted) ? TEXT("selected") : TEXT("NOT SELECTED"),
					Shown, MarkersIn, MarkersOut, *OSDevDisqualifiers(Hologram)));
				if (bCargo)
				{
					// A stable key for the results history (no positions or actor names before PASS/FAIL).
					OSDevReport(*GLog, FString::Printf(TEXT("HOLOMARKERS %s%s layout %d %s: in %d, out %d"), *Shot.Piece, Shot.bKeep ? TEXT(" switched") : TEXT(""), Shot.Layout,
						bMarkers ? TEXT("PASS") : TEXT("FAIL"), MarkersIn, MarkersOut));
				}
				// Freight and Fluid, mixed and loading-only: every hologram mesh (the port markers, dev113).
				if (Index < 2 || Index == 21 || Index == 22)
				{
					for (const UStaticMeshComponent* Mesh : Meshes)
					{
						OSDevReport(*GLog, FString::Printf(TEXT("HOLOLOOK %02d part %s (%s): mesh %s, material %s, visible %d, at %s, parent %s"), Index, *GetNameSafe(Mesh),
							*GetNameSafe(Mesh ? Mesh->GetClass() : nullptr), *GetNameSafe(Mesh ? Mesh->GetStaticMesh() : nullptr), *GetNameSafe(Mesh ? Mesh->GetMaterial(0) : nullptr),
							Mesh && Mesh->IsVisible() ? 1 : 0, Mesh && Hologram ? *OSDevVec(Hologram->GetActorTransform().InverseTransformPosition(Mesh->GetComponentLocation())) : TEXT("-"),
							*GetNameSafe(Mesh ? Mesh->GetAttachParent() : nullptr)));
					}
				}
				const FString File = FPaths::Combine(Directory, FString::Printf(TEXT("HoloLook_%02d.png"), Index));
				FScreenshotRequest::RequestScreenshot(File, false, false);
				FTimerHandle NextHandle;
				World->GetTimerManager().SetTimer(NextHandle, FTimerDelegate::CreateWeakLambda(World, [World, Shots, Index, Target, Directory]()
				{
					OSDevHoloStep(World, Shots, Index + 1, Target, Directory);
				}), 1.5f, false);
			}), 2.0f, false);
		}), 1.5f, false);
	}

	void OSDevHoloLook(UWorld* World)
	{
		FString Directory;
		if (!FParse::Value(FCommandLine::Get(), TEXT("-OpenStationsShotDir="), Directory))
		{
			Directory = FPaths::ProjectSavedDir() / TEXT("OpenStations");
		}
		OSDevUnlockTrains(World, *GLog);
		FTimerHandle Handle;
		World->GetTimerManager().SetTimer(Handle, FTimerDelegate::CreateWeakLambda(World, [World, Directory]()
		{
			AFGCharacterPlayer* Player = OSDevFirstPlayer(World);
			if (!Player)
			{
				OSDevReport(*GLog, TEXT("HOLOLOOK FAIL: no player"));
				UE_LOG(LogOpenStations, Log, TEXT("OPENSTATIONS HOLOLOOK DONE"));
				return;
			}
			if (AFGTimeOfDaySubsystem* Time = AFGTimeOfDaySubsystem::Get(World))
			{
				Time->SetDaySeconds(39600.0f);
			}
			const FVector Origin(-81600.0, 217477.0, 11492.0);
			OSDevSpawnPad(World, Origin + FVector(4000.0, 4000.0, 0.0), 22, 21);
			Player->TeleportTo(Origin + FVector(4000.0, 4000.0, 300.0), FRotator::ZeroRotator);
			TSharedRef<TArray<FOSDevHoloShot>> Shots = MakeShared<TArray<FOSDevHoloShot>>();
			for (const TCHAR* Kind : { TEXT("Freight"), TEXT("Fluid") })
			{
				for (const TCHAR* Direction : { TEXT(""), TEXT("Below"), TEXT("Up"), TEXT("Over"), TEXT("Under"), TEXT("OverSide"), TEXT("UnderSide") })
				{
					for (int32 Layout = 0; Layout < 3; ++Layout)
					{
						Shots->Add({ FString(Kind) + Direction, Layout });
					}
				}
			}
			for (const TCHAR* Plain : { TEXT("Station"), TEXT("StationRight"), TEXT("StationOver"), TEXT("StationUnder"), TEXT("Empty"), TEXT("EmptyOver"), TEXT("EmptyUnder") })
			{
				Shots->Add({ Plain, 0 });
			}
			// Mode switches on one hologram (looks 49-52): loading-only, back to mixed, unloading-only, mixed again.
			Shots->Add({ TEXT("FreightUp"), 1, false });
			Shots->Add({ TEXT("FreightUp"), 0, true });
			Shots->Add({ TEXT("FreightUp"), 2, true });
			Shots->Add({ TEXT("FreightUp"), 0, true });
			// The middle of the pad, where nothing stands.
			const FVector Target = Origin + FVector(4000.0, 4000.0, 60.0);
			FTimerHandle StartHandle;
			World->GetTimerManager().SetTimer(StartHandle, FTimerDelegate::CreateWeakLambda(World, [World, Shots, Target, Directory]()
			{
				OSDevHoloStep(World, Shots, 0, Target, Directory);
			}), 3.0f, false);
		}), 3.0f, false);
	}

	void OSDevPortLook(UWorld* World)
	{
		FString Directory;
		if (!FParse::Value(FCommandLine::Get(), TEXT("-OpenStationsShotDir="), Directory))
		{
			Directory = FPaths::ProjectSavedDir() / TEXT("OpenStations");
		}
		OSDevUnlockTrains(World, *GLog);
		FTimerHandle Handle;
		World->GetTimerManager().SetTimer(Handle, FTimerDelegate::CreateWeakLambda(World, [World, Directory]()
		{
			AFGCharacterPlayer* Player = OSDevFirstPlayer(World);
			if (!Player)
			{
				OSDevReport(*GLog, TEXT("PORTLOOK FAIL: no player"));
				UE_LOG(LogOpenStations, Log, TEXT("OPENSTATIONS PORTLOOK DONE"));
				return;
			}
			if (AFGTimeOfDaySubsystem* Time = AFGTimeOfDaySubsystem::Get(World))
			{
				Time->SetDaySeconds(39600.0f);
			}
			const FVector Origin(-81600.0, 217477.0, 11492.0);
			OSDevSpawnPortVariantPad(World, Origin);
			Player->TeleportTo(Origin + FVector(4000.0, 4000.0, 300.0), FRotator::ZeroRotator);
			TSharedRef<FOSDevPlan> Plan = MakeShared<FOSDevPlan>();
			TSharedRef<TArray<AFGBuildable*>> Bases = OSDevAddPortVariantSteps(World, Plan, Origin, TEXT("PORTLOOK"));
			Plan->OnFinished = [World, Directory, Bases](const TArray<FOSDevShot>&)
			{
				OSDevOpenPortVariantPads(World, *Bases, TEXT("PORTLOOK"));
				TArray<FOSDevShot> Shots;
				for (AFGBuildable* Base : *Bases)
				{
					OSDevDescribePorts(World, Base);
					const TArray<USceneComponent*> Ports = OSDevCargoPorts(Base);
					if (Ports.Num() == 0)
					{
						continue;
					}
					FVector Centre = FVector::ZeroVector, Facing = FVector::ZeroVector;
					for (const USceneComponent* Port : Ports)
					{
						Centre += Port->GetComponentLocation();
						Facing += Port->GetForwardVector();
					}
					Centre /= Ports.Num();
					Facing = Facing.GetSafeNormal();
					// Out along the ports' facing, back along the track a little, and up (side ports) or across (up/down
					// ports) so the shot has some perspective on the face the ports sit on.
					FOSDevShot Shot;
					Shot.Target = Centre;
					// 9 m out for sideways ports (rows are 22 m apart: dev90's 18 m stood in the next row's base), 18 m otherwise.
					Shot.EyeOffset = Facing * (FMath::Abs(Facing.Z) < 0.5 ? 900.0 : 1800.0) - Base->GetActorForwardVector() * 700.0
						// Sideways ports under the base (UnderSide: the pit's wall) are seen from under the pad (dev91: from above, the
						// camera looked at the pad's edge).
						+ (FMath::Abs(Facing.Z) < 0.5 ? FVector(0.0, 0.0, Centre.Z < Base->GetActorLocation().Z ? -300.0 : 400.0) : -Base->GetActorRightVector() * 900.0);
					Shots.Add(Shot);
					OSDevReport(*GLog, FString::Printf(TEXT("PORTLOOK shot %02d: %s, %d ports facing %s"), Shots.Num() - 1, *Base->GetClass()->GetName(), Ports.Num(), *OSDevVec(Facing * 100.0)));
				}
				OSDevShoot(World, Shots, Directory, 0, [World, Directory, Shots]()
				{
					// Marker posts along each port's facing (as the up-port check's), then the same shots again.
					UStaticMesh* Post = LoadObject<UStaticMesh>(nullptr, TEXT("/Game/FactoryGame/Buildable/Building/Pillars/Mesh/SM_Beam_01.SM_Beam_01"));
					int32 Markers = 0;
					for (TActorIterator<AFGBuildableTrainPlatformCargo> It(World); It && Post; ++It)
					{
						for (const USceneComponent* Port : OSDevCargoPorts(*It))
						{
							const FTransform Transform(FRotationMatrix::MakeFromZ(Port->GetForwardVector()).ToQuat(), Port->GetComponentLocation(), FVector(0.3, 0.3, 4.0));
							if (AStaticMeshActor* Marker = World->SpawnActor<AStaticMeshActor>(AStaticMeshActor::StaticClass(), Transform))
							{
								Marker->GetStaticMeshComponent()->SetMobility(EComponentMobility::Movable);
								Marker->GetStaticMeshComponent()->SetStaticMesh(Post);
								Marker->GetStaticMeshComponent()->SetCollisionEnabled(ECollisionEnabled::NoCollision);
								Marker->SetActorTransform(Transform);
								++Markers;
							}
						}
					}
					OSDevReport(*GLog, FString::Printf(TEXT("PORTLOOK markers: %d"), Markers));
					OSDevShoot(World, Shots, Directory, 0, []()
					{
						UE_LOG(LogOpenStations, Log, TEXT("OPENSTATIONS PORTLOOK DONE"));
					}, TEXT("PortLookMarked_"));
				}, TEXT("PortLook_"));
			};
			OSDevRunPlan(World, Plan);
		}), 3.0f, false);
	}

	// ---- Build menu icons (-OpenStationsDevIcons): each menu piece built on its own, then pictures of just that piece ----
	//
	// The shipped icons are made from these pictures. A scene capture draws only the subject: its own components, plus the
	// shared instance components that draw its lightweight instances, with every other actor's instances on those hidden
	// for the capture. The sun is turned to light the subject from behind the camera, exposure is measured once on the first
	// subject, and each picture is rendered at 4x and averaged down to 256 px, transparent where scene depth found nothing.

	constexpr int32 OSDevIconSize = 256;
	constexpr int32 OSDevIconSuper = 4;
	constexpr double OSDevIconFov = 25.0;

	struct FOSDevIconSubject
	{
		/** As in Desc_OS_<Name>. */
		FString Name;
		/** The piece first, then a base's port holes. */
		TArray<TWeakObjectPtr<AActor>> Actors;
		/** A base's own track: drawn in the pictures tagged "t", left out of those tagged "n". */
		TWeakObjectPtr<AActor> Track;
		/** The mirrored station: the views are mirrored too, so its icon reads as the mirror image of the station's. */
		bool bMirrored = false;
		/** Framing only: when set, the camera fits these instead of Actors, so a part of a group is pictured with the
		 * group's camera (the mod icon's mask of one base in a pair). */
		TArray<TWeakObjectPtr<AActor>> FrameActors;
	};

	struct FOSDevIconVariant
	{
		/** Degrees around the subject's up axis from its +X (positive: toward its +Y, the deck side of a station). */
		double Yaw;
		/** Degrees above the horizon. */
		double Pitch;
		bool bTrack;
	};

	struct FOSDevIconRig
	{
		TWeakObjectPtr<ASceneCapture2D> Capture;
		TStrongObjectPtr<UTextureRenderTarget2D> Colour;
		TStrongObjectPtr<UTextureRenderTarget2D> Depth;
		FString Directory;
		/** Mean linear luminance of the first subject's main picture that the exposure is set for. */
		double Target = 0.18;
		float Bias = 0.0f;
		bool bCalibrated = false;
		int32 Subjects = 0;
		int32 Passed = 0;
		int32 Written = 0;
	};

	struct FOSDevIconStats
	{
		double Coverage = 0.0;
		double Luminance = 0.0;
		int32 Parts = 0;
		int32 InstanceParts = 0;
		int32 Hidden = 0;
		/** Other actors' instances still drawn inside the picture (want 0). */
		int32 Foreign = 0;
		FVector Size = FVector::ZeroVector;
	};

	struct FOSDevIconView
	{
		FVector Eye = FVector::ZeroVector;
		FRotator Rotation = FRotator::ZeroRotator;
	};

	/**
	 * An instance handle's hidden flag (protected, no getter). HideInstance leaves an already hidden instance alone and
	 * UnHideInstance shows any hidden one (both decompiled, CL 520140), so a capture shows again only what it hid itself.
	 */
	struct FOSDevInstanceHandleAccess : FInstanceOwnershipHandle
	{
		static bool IsHidden(const FInstanceHandle& Handle)
		{
			bool FInstanceHandle::* const Flag = &FOSDevInstanceHandleAccess::IsBigOffsetHidden;
			return Handle.*Flag;
		}
	};

	void OSDevIconHandles(const AActor* Actor, TArray<FInstanceHandlePtr>& Out)
	{
		if (const AFGBuildable* Buildable = Cast<AFGBuildable>(Actor))
		{
			Out.Append(Buildable->GetLightweightInstanceHandles().HandleArray);
			Out.Append(Buildable->GetDynamicLightweightInstanceHandles().HandleArray);
		}
	}

	const UPrimitiveComponent* OSDevIconInstanceComponent(const FInstanceHandlePtr& Handle)
	{
		return Handle.IsValid() && Handle->IsInstanced() && !FOSDevInstanceHandleAccess::IsHidden(*Handle) ? Handle->GetInstanceComponent() : nullptr;
	}

	TArray<AActor*> OSDevIconActors(const FOSDevIconSubject& Subject, const bool bTrack)
	{
		TArray<AActor*> Actors;
		for (const TWeakObjectPtr<AActor>& Actor : Subject.Actors)
		{
			if (Actor.IsValid())
			{
				Actors.Add(Actor.Get());
			}
		}
		if (bTrack && Subject.Track.IsValid() && Actors.Num() > 0)
		{
			Actors.AddUnique(Subject.Track.Get());
		}
		return Actors;
	}

	/** The actors the camera is fitted to: FrameActors when set, else the drawn ones. */
	TArray<AActor*> OSDevIconFramingActors(const FOSDevIconSubject& Subject, const bool bTrack)
	{
		TArray<AActor*> Actors;
		for (const TWeakObjectPtr<AActor>& Actor : Subject.FrameActors)
		{
			if (Actor.IsValid())
			{
				Actors.Add(Actor.Get());
			}
		}
		return Actors.Num() > 0 ? Actors : OSDevIconActors(Subject, bTrack);
	}

	/** Corners of the bounds of everything Actors draw: their visible components and their lightweight instances. */
	void OSDevIconPoints(const TArray<AActor*>& Actors, TArray<FVector>& Out, FOSDevIconStats& Stats)
	{
		auto AddBox = [&Out](const FBox& Box)
		{
			if (Box.IsValid)
			{
				FVector Corners[8];
				Box.GetVertices(Corners);
				Out.Append(Corners, 8);
			}
		};
		for (AActor* Actor : Actors)
		{
			Actor->ForEachComponent<UPrimitiveComponent>(false, [&AddBox, &Stats](UPrimitiveComponent* Part)
			{
				// Visible ones (IsVisible is false under bHiddenInGame, as on the clearance boxes), none over 100 m across.
				if (Part->IsRegistered() && Part->IsVisible() && Part->Bounds.SphereRadius > 1.0 && Part->Bounds.SphereRadius < 5000.0)
				{
					AddBox(Part->Bounds.GetBox());
					++Stats.Parts;
				}
			});
			TArray<FInstanceHandlePtr> Handles;
			OSDevIconHandles(Actor, Handles);
			for (const FInstanceHandlePtr& Handle : Handles)
			{
				const UStaticMeshComponent* Instances = Cast<UStaticMeshComponent>(OSDevIconInstanceComponent(Handle));
				if (const UStaticMesh* Mesh = Instances ? Instances->GetStaticMesh() : nullptr)
				{
					AddBox(Mesh->GetBoundingBox().TransformBy(Handle->GetWorldTransform()));
					++Stats.InstanceParts;
				}
			}
		}
	}

	/** Where the camera stands so that all Points fit the picture (6% margin), seen from Yaw/Pitch in the subject's frame. */
	bool OSDevIconFrame(const TArray<FVector>& Points, const FQuat& SubjectRotation, const double YawDeg, const double PitchDeg, FOSDevIconView& Out)
	{
		if (Points.Num() == 0)
		{
			return false;
		}
		const double Yaw = FMath::DegreesToRadians(YawDeg);
		const double Pitch = FMath::DegreesToRadians(PitchDeg);
		const FVector Back = SubjectRotation.RotateVector(FVector(FMath::Cos(Pitch) * FMath::Cos(Yaw), FMath::Cos(Pitch) * FMath::Sin(Yaw), FMath::Sin(Pitch)));
		const FRotator Rotation = (-Back).Rotation();
		const FQuat Q = Rotation.Quaternion();
		const FVector Forward = Q.GetForwardVector(), Right = Q.GetRightVector(), Up = Q.GetUpVector();
		const double Tan = FMath::Tan(FMath::DegreesToRadians(OSDevIconFov * 0.5)) / 1.06;
		FVector Centre = FBox(Points).GetCenter();
		auto FitDistance = [&Points, &Centre, Forward, Right, Up, Tan]()
		{
			double Distance = 0.0;
			for (const FVector& Point : Points)
			{
				const FVector V = Point - Centre;
				Distance = FMath::Max(Distance, FMath::Max(FMath::Abs(V | Right), FMath::Abs(V | Up)) / Tan - (V | Forward));
			}
			return Distance;
		};
		double Distance = FitDistance();
		// In perspective the box's centre isn't the picture's: move sideways to centre the projected extents, then fit again.
		for (int32 Pass = 0; Pass < 3; ++Pass)
		{
			double MinX = DBL_MAX, MaxX = -DBL_MAX, MinY = DBL_MAX, MaxY = -DBL_MAX;
			for (const FVector& Point : Points)
			{
				const FVector V = Point - Centre;
				const double Depth = FMath::Max(Distance + (V | Forward), 1.0);
				MinX = FMath::Min(MinX, (V | Right) / Depth);
				MaxX = FMath::Max(MaxX, (V | Right) / Depth);
				MinY = FMath::Min(MinY, (V | Up) / Depth);
				MaxY = FMath::Max(MaxY, (V | Up) / Depth);
			}
			Centre += (Right * ((MinX + MaxX) * 0.5) + Up * ((MinY + MaxY) * 0.5)) * Distance;
			Distance = FitDistance();
		}
		Out.Eye = Centre - Forward * Distance;
		Out.Rotation = Rotation;
		return true;
	}

	/** The world's sun: its brightest visible directional light. */
	UDirectionalLightComponent* OSDevIconSun(UWorld* World)
	{
		UDirectionalLightComponent* Best = nullptr;
		for (TObjectIterator<UDirectionalLightComponent> It; It; ++It)
		{
			if (It->GetWorld() == World && It->IsRegistered() && It->IsVisible() && It->bAffectsWorld && (!Best || It->Intensity > Best->Intensity))
			{
				Best = *It;
			}
		}
		return Best;
	}

	bool OSDevIconRigUp(UWorld* World, FOSDevIconRig& Rig)
	{
		ASceneCapture2D* Actor = World->SpawnActor<ASceneCapture2D>(FVector::ZeroVector, FRotator::ZeroRotator);
		if (!Actor)
		{
			return false;
		}
		USceneCaptureComponent2D* Capture = Actor->GetCaptureComponent2D();
		Capture->bCaptureEveryFrame = false;
		Capture->bCaptureOnMovement = false;
		// A view state, or the renderer skips the exposure pass and tonemaps at exposure 1 whatever the bias says (dev124:
		// GetEyeAdaptationBuffer hands transient views a buffer of ones). AEM_Manual clamps to one value, so no history is needed.
		Capture->bAlwaysPersistRenderingState = true;
		Capture->PrimitiveRenderMode = ESceneCapturePrimitiveRenderMode::PRM_UseShowOnlyList;
		Capture->FOVAngle = OSDevIconFov;
		// The piece on nothing: no sky, fog, clouds or lens effects. Edges are smoothed by rendering 4x and averaging.
		Capture->ShowFlags.SetAtmosphere(false);
		Capture->ShowFlags.SetFog(false);
		Capture->ShowFlags.SetVolumetricFog(false);
		Capture->ShowFlags.SetCloud(false);
		Capture->ShowFlags.SetBloom(false);
		Capture->ShowFlags.SetMotionBlur(false);
		Capture->ShowFlags.SetDepthOfField(false);
		Capture->ShowFlags.SetVignette(false);
		Capture->ShowFlags.SetAntiAliasing(false);
		Capture->ShowFlags.SetTemporalAA(false);
		// The EyeAdaptation flag stays on: without it the manual exposure (bias) is replaced by a default.
		// Lens flares and grain are fixed show flags in Shipping: turned off through the post process instead.
		FPostProcessSettings& Post = Capture->PostProcessSettings;
		Post.bOverride_LensFlareIntensity = true;
		Post.LensFlareIntensity = 0.0f;
		Post.bOverride_FilmGrainIntensity = true;
		Post.FilmGrainIntensity = 0.0f;
		Post.bOverride_AutoExposureMethod = true;
		Post.AutoExposureMethod = AEM_Manual;
		Post.bOverride_AutoExposureApplyPhysicalCameraExposure = true;
		Post.AutoExposureApplyPhysicalCameraExposure = false;
		Post.bOverride_AutoExposureBias = true;
		Post.AutoExposureBias = 0.0f;
		// With a view state, Lumen GI/reflections would run and build up over frames (pictures would depend on the capture
		// order); without one they never ran. Pinned to the methods that need no history.
		Post.bOverride_DynamicGlobalIlluminationMethod = true;
		Post.DynamicGlobalIlluminationMethod = EDynamicGlobalIlluminationMethod::None;
		Post.bOverride_ReflectionMethod = true;
		Post.ReflectionMethod = EReflectionMethod::None;
		Capture->PostProcessBlendWeight = 1.0f;
		auto MakeTarget = [](const ETextureRenderTargetFormat Format)
		{
			UTextureRenderTarget2D* Target = NewObject<UTextureRenderTarget2D>(GetTransientPackage());
			Target->RenderTargetFormat = Format;
			Target->ClearColor = FLinearColor::Transparent;
			Target->bAutoGenerateMips = false;
			Target->InitAutoFormat(OSDevIconSize * OSDevIconSuper, OSDevIconSize * OSDevIconSuper);
			Target->UpdateResourceImmediate(true);
			return Target;
		};
		Rig.Capture = Actor;
		Rig.Colour.Reset(MakeTarget(RTF_RGBA8));
		Rig.Depth.Reset(MakeTarget(RTF_RGBA16f));
		return true;
	}

	/**
	 * One picture of Subject alone (OutIcon: 256 x 256 BGRA, transparent background; null to measure only). False when
	 * nothing could be drawn or read back.
	 */
	bool OSDevIconCapture(UWorld* World, FOSDevIconRig& Rig, const FOSDevIconSubject& Subject, const FOSDevIconVariant& Variant, const float Bias,
		TArray<FColor>* OutIcon, FOSDevIconStats& Stats)
	{
		ASceneCapture2D* CaptureActor = Rig.Capture.Get();
		const TArray<AActor*> Actors = OSDevIconActors(Subject, Variant.bTrack);
		if (!CaptureActor || Actors.Num() == 0 || !Rig.Colour.IsValid() || !Rig.Depth.IsValid())
		{
			return false;
		}
		USceneCaptureComponent2D* Capture = CaptureActor->GetCaptureComponent2D();
		const TArray<AActor*> Framing = OSDevIconFramingActors(Subject, Variant.bTrack);
		TArray<FVector> Points;
		OSDevIconPoints(Framing, Points, Stats);
		FOSDevIconView View;
		if (Framing.Num() == 0 || !OSDevIconFrame(Points, Framing[0]->GetActorQuat(), Subject.bMirrored ? -Variant.Yaw : Variant.Yaw, Variant.Pitch, View))
		{
			return false;
		}
		Stats.Size = FBox(Points).GetSize();
		Capture->SetWorldLocationAndRotation(View.Eye, View.Rotation);
		const FQuat ViewQuat = View.Rotation.Quaternion();
		const FVector Forward = ViewQuat.GetForwardVector(), Right = ViewQuat.GetRightVector(), Up = ViewQuat.GetUpVector();
		const double Tan = FMath::Tan(FMath::DegreesToRadians(OSDevIconFov * 0.5));

		// The instance components that draw the subject's lightweight instances, and its instances' indices on each (an
		// instance's index on its component is its handle ID: HideInstance reads the instance's transform with it).
		TSet<AActor*> Own(Actors);
		TMap<const UPrimitiveComponent*, TSet<int32>> OwnInstances;
		for (AActor* Actor : Actors)
		{
			TArray<FInstanceHandlePtr> Handles;
			OSDevIconHandles(Actor, Handles);
			for (const FInstanceHandlePtr& Handle : Handles)
			{
				if (const UPrimitiveComponent* Instances = OSDevIconInstanceComponent(Handle))
				{
					OwnInstances.FindOrAdd(Instances).Add(int32(Handle->GetHandleID()));
				}
			}
		}
		// Everyone else's instances on those components: hidden for the capture.
		TArray<FInstanceOwnershipHandle*> Hidden;
		for (TActorIterator<AFGBuildable> It(World); It; ++It)
		{
			if (Own.Contains(*It))
			{
				continue;
			}
			TArray<FInstanceHandlePtr> Handles;
			OSDevIconHandles(*It, Handles);
			for (const FInstanceHandlePtr& Handle : Handles)
			{
				const UPrimitiveComponent* Instances = OSDevIconInstanceComponent(Handle);
				if (Instances && OwnInstances.Contains(Instances))
				{
					// A buildable's handles are all ownership handles (its getters hand out mInstanceHandles' entries as base handles).
					FInstanceOwnershipHandle* Owned = static_cast<FInstanceOwnershipHandle*>(Handle.Get());
					Owned->HideInstance(true);
					Hidden.Add(Owned);
				}
			}
		}
		Stats.Hidden = Hidden.Num();
		// Whatever else is still drawn on those components inside the picture (lightweight buildables have no actor to
		// hide them through): counted by instance origin, so the line shows whether the picture holds only the subject.
		for (const TPair<const UPrimitiveComponent*, TSet<int32>>& Entry : OwnInstances)
		{
			const UInstancedStaticMeshComponent* Instances = Cast<UInstancedStaticMeshComponent>(Entry.Key);
			for (int32 Index = 0; Instances && Index < Instances->GetInstanceCount(); ++Index)
			{
				FTransform Transform;
				if (Entry.Value.Contains(Index) || !Instances->GetInstanceTransform(Index, Transform, true) || Transform.GetScale3D().GetAbsMin() < 0.01)
				{
					continue;
				}
				const FVector V = Transform.GetLocation() - View.Eye;
				const double Depth = V | Forward;
				if (Depth > 0.0 && FMath::Abs(V | Right) < Depth * Tan && FMath::Abs(V | Up) < Depth * Tan)
				{
					++Stats.Foreign;
				}
			}
		}
		Capture->ShowOnlyActors.Reset();
		Capture->ClearShowOnlyComponents();
		for (AActor* Actor : Actors)
		{
			Capture->ShowOnlyActors.Add(Actor);
		}
		for (const TPair<const UPrimitiveComponent*, TSet<int32>>& Entry : OwnInstances)
		{
			Capture->ShowOnlyComponent(const_cast<UPrimitiveComponent*>(Entry.Key));
		}
		// Lit from behind the camera's left shoulder, from above (CaptureScene pushes the moved sun and the hidden instances
		// to the renderer first; both go back right after).
		UDirectionalLightComponent* Sun = OSDevIconSun(World);
		const FRotator SunBefore = Sun ? Sun->GetComponentRotation() : FRotator::ZeroRotator;
		if (Sun)
		{
			const FVector From = (-Forward - Right * 0.7 + FVector::UpVector * 0.9).GetSafeNormal();
			Sun->SetWorldRotation((-From).Rotation());
		}
		Capture->PostProcessSettings.AutoExposureBias = Bias;
		Capture->CaptureSource = SCS_SceneDepth;
		Capture->TextureTarget = Rig.Depth.Get();
		Capture->CaptureScene();
		Capture->CaptureSource = SCS_FinalColorLDR;
		Capture->TextureTarget = Rig.Colour.Get();
		Capture->CaptureScene();
		for (FInstanceOwnershipHandle* Owned : Hidden)
		{
			Owned->UnHideInstance(true);
		}
		if (Sun)
		{
			Sun->SetWorldRotation(SunBefore);
		}

		TArray<FColor> Colour;
		TArray<FFloat16Color> Depth;
		FTextureRenderTargetResource* ColourTarget = Rig.Colour->GameThread_GetRenderTargetResource();
		FTextureRenderTargetResource* DepthTarget = Rig.Depth->GameThread_GetRenderTargetResource();
		const int32 Wide = OSDevIconSize * OSDevIconSuper;
		if (!ColourTarget || !DepthTarget || !ColourTarget->ReadPixels(Colour) || !DepthTarget->ReadFloat16Pixels(Depth)
			|| Colour.Num() != Wide * Wide || Depth.Num() != Wide * Wide)
		{
			OSDevReport(*GLog, FString::Printf(TEXT("ICON %s: read back %d colour and %d depth pixels (want %d)"), *Subject.Name, Colour.Num(), Depth.Num(), Wide * Wide));
			return false;
		}
		// Covered where scene depth found something (unrendered pixels read as far away or empty).
		TBitArray<> Covered(false, Wide * Wide);
		int64 CoveredCount = 0;
		double Luminance = 0.0;
		for (int32 Index = 0; Index < Wide * Wide; ++Index)
		{
			const float Distance = Depth[Index].R.GetFloat();
			if (FMath::IsFinite(Distance) && Distance > 1.0f && Distance < 60000.0f)
			{
				Covered[Index] = true;
				++CoveredCount;
				const FLinearColor Linear(Colour[Index]);
				Luminance += 0.2126 * Linear.R + 0.7152 * Linear.G + 0.0722 * Linear.B;
			}
		}
		Stats.Coverage = double(CoveredCount) / double(Wide * Wide);
		Stats.Luminance = CoveredCount > 0 ? Luminance / double(CoveredCount) : 0.0;
		if (OutIcon)
		{
			// 4 x 4 samples per pixel: colour averaged (linear) over the covered ones, alpha = the covered share.
			OutIcon->SetNumZeroed(OSDevIconSize * OSDevIconSize);
			for (int32 Y = 0; Y < OSDevIconSize; ++Y)
			{
				for (int32 X = 0; X < OSDevIconSize; ++X)
				{
					FLinearColor Sum = FLinearColor::Transparent;
					int32 Count = 0;
					for (int32 SY = 0; SY < OSDevIconSuper; ++SY)
					{
						for (int32 SX = 0; SX < OSDevIconSuper; ++SX)
						{
							const int32 Index = (Y * OSDevIconSuper + SY) * Wide + X * OSDevIconSuper + SX;
							if (Covered[Index])
							{
								Sum += FLinearColor(Colour[Index]);
								++Count;
							}
						}
					}
					FColor& Pixel = (*OutIcon)[Y * OSDevIconSize + X];
					if (Count > 0)
					{
						Pixel = (Sum / float(Count)).ToFColor(true);
						Pixel.A = uint8(FMath::RoundToInt(255.0f * Count / float(OSDevIconSuper * OSDevIconSuper)));
					}
				}
			}
		}
		return true;
	}

	bool OSDevIconWritePng(const FString& File, const TArray<FColor>& Pixels)
	{
		IImageWrapperModule* Module = FModuleManager::LoadModulePtr<IImageWrapperModule>(TEXT("ImageWrapper"));
		const TSharedPtr<IImageWrapper> Image = Module ? Module->CreateImageWrapper(EImageFormat::PNG) : nullptr;
		return Image && Image->SetRaw(Pixels.GetData(), int64(Pixels.Num()) * sizeof(FColor), OSDevIconSize, OSDevIconSize, ERGBFormat::BGRA, 8)
			&& FFileHelper::SaveArrayToFile(Image->GetCompressed(), *File);
	}

	/** Exposure for all pictures, from the first subject's main view (or -OpenStationsIconBias=<EV>). */
	void OSDevIconCalibrate(UWorld* World, FOSDevIconRig& Rig, const FOSDevIconSubject& Subject)
	{
		Rig.bCalibrated = true;
		if (FParse::Value(FCommandLine::Get(), TEXT("-OpenStationsIconBias="), Rig.Bias))
		{
			OSDevReport(*GLog, FString::Printf(TEXT("ICONS exposure: bias %.2f (given)"), Rig.Bias));
			return;
		}
		const FOSDevIconVariant Main{ 35.0, 25.0, true };
		float Bias = 0.0f;
		for (int32 Step = 0; Step < 6; ++Step)
		{
			FOSDevIconStats Stats;
			if (!OSDevIconCapture(World, Rig, Subject, Main, Bias, nullptr, Stats) || Stats.Coverage <= 0.0)
			{
				OSDevReport(*GLog, FString::Printf(TEXT("ICONS exposure step %d: nothing drawn at bias %.2f"), Step, Bias));
				break;
			}
			// The tone curve isn't linear: a few steps toward the wanted mean.
			const double Delta = Stats.Luminance <= 0.0005 ? 4.0 : Stats.Luminance >= 0.95 ? -3.0 : FMath::Log2(Rig.Target / Stats.Luminance);
			OSDevReport(*GLog, FString::Printf(TEXT("ICONS exposure step %d: bias %.2f, mean %.3f over %.0f%% of the picture"), Step, Bias, Stats.Luminance, Stats.Coverage * 100.0));
			if (FMath::Abs(Delta) < 0.1)
			{
				break;
			}
			Bias = FMath::Clamp(Bias + float(Delta), -16.0f, 16.0f);
		}
		Rig.Bias = Bias;
		const UDirectionalLightComponent* Sun = OSDevIconSun(World);
		OSDevReport(*GLog, FString::Printf(TEXT("ICONS exposure: bias %.2f for mean %.2f; sun %s (intensity %.1f)"), Rig.Bias, Rig.Target,
			*GetPathNameSafe(Sun), Sun ? Sun->Intensity : 0.0f));
	}

	/** The pictures of one subject, Icon_<Name>_y<yaw>p<pitch>[t|n].png, after 3 s of the player's view on it (textures stream in for that view). */
	void OSDevIconShoot(UWorld* World, TSharedRef<FOSDevIconRig> Rig, const FOSDevIconSubject& Subject, TFunction<void()> Done)
	{
		++Rig->Subjects;
		AActor* Main = Subject.Actors.Num() > 0 ? Subject.Actors[0].Get() : nullptr;
		if (!Main)
		{
			OSDevReport(*GLog, FString::Printf(TEXT("ICON %s FAIL: not built"), *Subject.Name));
			Done();
			return;
		}
		APlayerController* Controller = World->GetFirstPlayerController();
		TWeakObjectPtr<ACameraActor> Camera;
		FOSDevIconStats Probe;
		TArray<FVector> Points;
		const TArray<AActor*> Framing = OSDevIconFramingActors(Subject, true);
		OSDevIconPoints(Framing, Points, Probe);
		FOSDevIconView View;
		if (Controller && Framing.Num() > 0 && OSDevIconFrame(Points, Framing[0]->GetActorQuat(), Subject.bMirrored ? -35.0 : 35.0, 25.0, View))
		{
			if (AFGCharacterPlayer* Player = Cast<AFGCharacterPlayer>(Controller->GetPawn()); Player && Player->IsBuildGunEquipped())
			{
				Player->ToggleBuildGun();
			}
			Camera = World->SpawnActor<ACameraActor>(View.Eye, View.Rotation);
			if (Camera.IsValid())
			{
				Camera->GetCameraComponent()->SetFieldOfView(float(OSDevIconFov));
				Controller->SetViewTargetWithBlend(Camera.Get(), 0.0f);
			}
		}
		FTimerHandle Handle;
		World->GetTimerManager().SetTimer(Handle, FTimerDelegate::CreateWeakLambda(World, [World, Rig, Subject, Done, Camera]()
		{
			OSDevHideOutlines(World);
			if (!Rig->bCalibrated)
			{
				OSDevIconCalibrate(World, *Rig, Subject);
			}
			static const FOSDevIconVariant Variants[] = {
				{ 35.0, 25.0, true }, { 35.0, 40.0, true }, { 145.0, 25.0, true }, { 145.0, 40.0, true },
				{ 35.0, 25.0, false }, { 35.0, 40.0, false }, { 145.0, 25.0, false }, { 145.0, 40.0, false } };
			const bool bHasTrack = Subject.Track.IsValid();
			int32 Tried = 0, Wrote = 0, Foreign = 0;
			FOSDevIconStats MainStats;
			for (const FOSDevIconVariant& Variant : Variants)
			{
				if (!Variant.bTrack && !bHasTrack)
				{
					continue;   // a piece has no track: these would repeat the pictures above
				}
				const FString Tag = FString::Printf(TEXT("y%.0fp%.0f%s"), Variant.Yaw, Variant.Pitch, bHasTrack ? (Variant.bTrack ? TEXT("t") : TEXT("n")) : TEXT(""));
				const FString File = FPaths::Combine(Rig->Directory, FString::Printf(TEXT("Icon_%s_%s.png"), *Subject.Name, *Tag));
				FOSDevIconStats Stats;
				TArray<FColor> Icon;
				if (OSDevIconCapture(World, *Rig, Subject, Variant, Rig->Bias, &Icon, Stats) && OSDevIconWritePng(File, Icon))
				{
					++Wrote;
					++Rig->Written;
				}
				Foreign = FMath::Max(Foreign, Stats.Foreign);
				if (Tried++ == 0)
				{
					MainStats = Stats;
				}
			}
			const bool bPass = Tried > 0 && Wrote == Tried && Foreign == 0 && MainStats.Coverage > 0.02 && MainStats.Coverage < 0.95;
			Rig->Passed += bPass ? 1 : 0;
			OSDevReport(*GLog, FString::Printf(TEXT("ICON %s %s: %d of %d pictures; main view %.0f%% covered, mean %.3f, %d parts + %d instances, ")
				TEXT("%d others' instances hidden, %d still in the picture (want 0), %.1f x %.1f x %.1f m"), *Subject.Name, bPass ? TEXT("PASS") : TEXT("FAIL"),
				Wrote, Tried, MainStats.Coverage * 100.0, MainStats.Luminance, MainStats.Parts, MainStats.InstanceParts, MainStats.Hidden, Foreign,
				MainStats.Size.X / 100.0, MainStats.Size.Y / 100.0, MainStats.Size.Z / 100.0));
			if (APlayerController* Viewer = World->GetFirstPlayerController(); Viewer && Viewer->GetPawn())
			{
				Viewer->SetViewTargetWithBlend(Viewer->GetPawn(), 0.0f);
			}
			if (Camera.IsValid())
			{
				Camera->Destroy();
			}
			Done();
		}), 3.0f, false);
	}

	/** A base as a subject: the base, its port holes, and its own track. */
	FOSDevIconSubject OSDevIconBaseSubject(UWorld* World, const FString& Name, AFGBuildable* Base)
	{
		FOSDevIconSubject Subject;
		Subject.Name = Name;
		Subject.bMirrored = Name == TEXT("StationRight");
		if (!Base)
		{
			return Subject;
		}
		Subject.Actors.Add(Base);
		for (TActorIterator<AOSPortHole> It(World); It; ++It)
		{
			if (const UFGFactoryConnectionComponent* Port = It->GetPort(); Port && Port->GetOwner() == Base)
			{
				Subject.Actors.Add(*It);
			}
		}
		// mRailroadTrack is protected, with no getter (as OSCargoSlideUnder reads it).
		if (const FObjectPropertyBase* Property = FindFProperty<FObjectPropertyBase>(AFGBuildableTrainPlatform::StaticClass(), TEXT("mRailroadTrack"));
			Property && Base->IsA<AFGBuildableTrainPlatform>())
		{
			Subject.Track = Cast<AActor>(Property->GetObjectPropertyValue_InContainer(Base));
		}
		return Subject;
	}

	void OSDevIconShootAll(UWorld* World, TSharedRef<FOSDevIconRig> Rig, TSharedRef<TArray<FOSDevIconSubject>> Subjects, const int32 Index, TFunction<void()> Done)
	{
		if (Index >= Subjects->Num())
		{
			Done();
			return;
		}
		OSDevIconShoot(World, Rig, (*Subjects)[Index], [World, Rig, Subjects, Index, Done]()
		{
			OSDevIconShootAll(World, Rig, Subjects, Index + 1, Done);
		});
	}

	void OSDevIcons(UWorld* World)
	{
		TSharedRef<FOSDevIconRig> Rig = MakeShared<FOSDevIconRig>();
		if (!FParse::Value(FCommandLine::Get(), TEXT("-OpenStationsShotDir="), Rig->Directory))
		{
			Rig->Directory = FPaths::ProjectSavedDir() / TEXT("OpenStations");
		}
		Rig->Directory = FPaths::Combine(Rig->Directory, TEXT("Icons"));
		IFileManager::Get().MakeDirectory(*Rig->Directory, true);
		double Target = 0.0;
		if (FParse::Value(FCommandLine::Get(), TEXT("-OpenStationsIconTarget="), Target) && Target > 0.0 && Target < 1.0)
		{
			Rig->Target = Target;
		}
		OSDevUnlockTrains(World, *GLog);
		FTimerHandle Handle;
		World->GetTimerManager().SetTimer(Handle, FTimerDelegate::CreateWeakLambda(World, [World, Rig]()
		{
			AFGCharacterPlayer* Player = OSDevFirstPlayer(World);
			if (!Player || !OSDevIconRigUp(World, *Rig))
			{
				OSDevReport(*GLog, FString::Printf(TEXT("ICONS FAIL: %s"), Player ? TEXT("no scene capture") : TEXT("no player")));
				UE_LOG(LogOpenStations, Log, TEXT("OPENSTATIONS ICONS DONE"));
				return;
			}
			if (AFGTimeOfDaySubsystem* Time = AFGTimeOfDaySubsystem::Get(World))
			{
				Time->SetDaySeconds(39600.0f);
			}
			// The port variants' pad and rows (14 cargo bases, each behind a station), and a third column: the station and
			// empty bases, each behind a station of its own (the first row's station is the Station subject), and the
			// mirrored station alone. 24 m past the second column, so its stations can't snap onto that column's bases.
			const FVector Origin(-81600.0, 217477.0, 11492.0);
			OSDevSpawnPortVariantPad(World, Origin);
			Player->TeleportTo(Origin + FVector(4000.0, 4000.0, 300.0), FRotator::ZeroRotator);
			TSharedRef<FOSDevPlan> Plan = MakeShared<FOSDevPlan>();
			TSharedRef<TArray<AFGBuildable*>> Cargo = OSDevAddPortVariantSteps(World, Plan, Origin, TEXT("ICONS"));
			TSharedRef<TMap<FString, AFGBuildable*>> Built = MakeShared<TMap<FString, AFGBuildable*>>();
			static const TCHAR* const Rows[][2] = {
				{ TEXT("Station"), TEXT("Empty") }, { TEXT("Station"), TEXT("StationOver") }, { TEXT("Station"), TEXT("StationUnder") },
				{ TEXT("Station"), TEXT("EmptyOver") }, { TEXT("Station"), TEXT("EmptyUnder") }, { TEXT("StationRight"), nullptr } };
			for (int32 Row = 0; Row < UE_ARRAY_COUNT(Rows); ++Row)
			{
				const FVector At = Origin + FVector(9600.0, -3000.0 + Row * OSDevPortVariantRowPitch, 60.0);
				const FString HeadName = Rows[Row][0];
				const bool bHeadIsSubject = Row == 0 || !Rows[Row][1];
				TSharedRef<AFGBuildable*> Head = MakeShared<AFGBuildable*>(nullptr);
				Plan->Steps.Add([World, At, Head, HeadName, bHeadIsSubject, Built](TFunction<void()> Next)
				{
					OSDevGunBuild(World, OSDevFindPieceRecipe(HeadName), HeadName, OSDevPointAimAt(At), [Head, HeadName, bHeadIsSubject, Built, Next](AFGBuildable* Base)
					{
						*Head = Base;
						if (Base && bHeadIsSubject)
						{
							Built->Add(HeadName, Base);
						}
						Next();
					});
				});
				if (const TCHAR* const After = Rows[Row][1])
				{
					const FString Name = After;
					Plan->Steps.Add([World, Head, Name, Built](TFunction<void()> Next)
					{
						if (!*Head)
						{
							OSDevReport(*GLog, FString::Printf(TEXT("ICONS %s: NOT BUILT (its station wasn't)"), *Name));
							Next();
							return;
						}
						OSDevGunBuild(World, OSDevFindPieceRecipe(Name), Name, OSDevAfterAim([Head]() { return *Head; }), [Name, Built, Next](AFGBuildable* Base)
						{
							if (Base)
							{
								Built->Add(Name, Base);
							}
							Next();
						});
					});
				}
			}
			// The mod icon's pair, in the column's free seventh row: an under-track freight base behind an under-track
			// station, and 8 m beside it (+Y) an over-track freight base behind an over-track station, built as the
			// showcase's chains G and F are (the second head aimed beside the first, from nearly above).
			{
				const FVector At = Origin + FVector(9600.0, -3000.0 + 6 * OSDevPortVariantRowPitch, 60.0);
				TSharedRef<AFGBuildable*> UnderHead = MakeShared<AFGBuildable*>(nullptr);
				TSharedRef<AFGBuildable*> OverHead = MakeShared<AFGBuildable*>(nullptr);
				auto PairStep = [World, Plan, Built](const TCHAR* Recipe, FOSDevAim Aim, TSharedRef<AFGBuildable*> Into, const TCHAR* Key)
				{
					Plan->Steps.Add([World, Recipe, Aim, Into, Key, Built](TFunction<void()> Next)
					{
						OSDevGunBuild(World, OSDevFindPieceRecipe(Recipe), Recipe, Aim, [Into, Key, Built, Next](AFGBuildable* Base)
						{
							*Into = Base;
							if (Base && Key)
							{
								Built->Add(Key, Base);
							}
							Next();
						});
					});
				};
				TSharedRef<AFGBuildable*> Ignored = MakeShared<AFGBuildable*>(nullptr);
				PairStep(TEXT("StationUnder"), OSDevPointAimAt(At), UnderHead, nullptr);
				PairStep(TEXT("FreightUnder"), OSDevAfterAim([UnderHead]() { return *UnderHead; }), Ignored, TEXT("Pair_FreightUnder"));
				PairStep(TEXT("StationOver"), FOSDevAim([UnderHead](FOSDevTarget& Out)
				{
					if (!*UnderHead)
					{
						return false;
					}
					Out.Point = (*UnderHead)->GetActorLocation() + FVector(0.0, OpenStations::PairTrackPitch, 10.0);
					Out.Approach = FVector(0.0, -1.0, 0.0);
					Out.bFromAbove = true;
					Out.AboveHeight = OpenStations::OverFrameTop + 420.0;
					return true;
				}), OverHead, nullptr);
				PairStep(TEXT("FreightOver"), OSDevAfterAim([OverHead]() { return *OverHead; }), Ignored, TEXT("Pair_FreightOver"));
			}
			Plan->OnFinished = [World, Rig, Cargo, Built](const TArray<FOSDevShot>&)
			{
				for (AFGBuildable* Base : *Cargo)
				{
					FString Name = Base->GetClass()->GetName();
					Name.RemoveFromStart(TEXT("Build_OS_"));
					Name.RemoveFromEnd(TEXT("_C"));
					Built->Add(Name, Base);
				}
				// Menu order; a missing one gets its FAIL line.
				TArray<FString> Names = { TEXT("Station"), TEXT("StationRight"), TEXT("StationOver"), TEXT("StationUnder") };
				for (const TCHAR* Kind : { TEXT("Freight"), TEXT("Fluid") })
				{
					for (const TCHAR* Direction : { TEXT(""), TEXT("Below"), TEXT("Up"), TEXT("Over"), TEXT("Under"), TEXT("OverSide"), TEXT("UnderSide") })
					{
						Names.Add(FString(Kind) + Direction);
					}
				}
				Names.Append({ TEXT("Empty"), TEXT("EmptyOver"), TEXT("EmptyUnder") });
				TSharedRef<TArray<FOSDevIconSubject>> Bases = MakeShared<TArray<FOSDevIconSubject>>();
				for (const FString& Name : Names)
				{
					Bases->Add(OSDevIconBaseSubject(World, Name, Built->FindRef(Name)));
				}
				// The bases first, with nothing on them; then each piece right after it is built, before anything is
				// added to it (a span or walkway changes a gantry's beam ends).
				OSDevIconShootAll(World, Rig, Bases, 0, [World, Rig, Built]()
				{
					TSharedRef<FOSDevPlan> Pieces = MakeShared<FOSDevPlan>();
					TSharedRef<TMap<FString, AFGBuildable*>> PieceBuilt = MakeShared<TMap<FString, AFGBuildable*>>();
					// Under: what the next pieces find it as; given: only built, no pictures.
					auto Piece = [World, Rig, Pieces, PieceBuilt](const TCHAR* Name, FOSDevAim Aim, const TCHAR* Under = nullptr)
					{
						Pieces->Steps.Add([World, Rig, PieceBuilt, Name, Aim, Under](TFunction<void()> Next)
						{
							OSDevSetPieceCost(World, Name, true);
							OSDevGunBuild(World, OSDevFindPieceRecipe(Name), Name, Aim, [World, Rig, PieceBuilt, Name, Under, Next](AFGBuildable* Made)
							{
								if (Under)
								{
									PieceBuilt->Add(Under, Made);
									Next();
									return;
								}
								FOSDevIconSubject Subject;
								Subject.Name = Name;
								if (Made)
								{
									PieceBuilt->Add(Name, Made);
									Subject.Actors.Add(Made);
								}
								OSDevIconShoot(World, Rig, Subject, Next);
							});
						});
					};
					auto On = [](TSharedRef<TMap<FString, AFGBuildable*>> Map, const TCHAR* Name) { return [Map, Name]() { return Map->FindRef(Name); }; };
					Piece(TEXT("Gantry_Station"), OSDevSlotAim(On(Built, TEXT("Station")), UOSAttach_BaseGantrySlot::StaticClass(), 0));
					Piece(TEXT("Gantry_Freight"), OSDevSlotAim(On(Built, TEXT("Freight")), UOSAttach_BaseGantrySlot::StaticClass(), 0));
					Piece(TEXT("Gantry_Fluid"), OSDevSlotAim(On(Built, TEXT("Fluid")), UOSAttach_BaseGantrySlot::StaticClass(), 0));
					Piece(TEXT("Walkway"), OSDevSlotAim(On(PieceBuilt, TEXT("Gantry_Station")), UOSAttach_GantryTopSlot::StaticClass(), 0));
					Piece(TEXT("Bridge"), OSDevSlotAim(On(PieceBuilt, TEXT("Walkway")), UOSAttach_WalkwayBridgeSlot::StaticClass(), 0));
					Piece(TEXT("Stairs"), OSDevSlotAim(On(PieceBuilt, TEXT("Walkway")), UOSAttach_WalkwayStairsSlot::StaticClass(), 0));
					Piece(TEXT("Link"), OSDevSlotAim(On(PieceBuilt, TEXT("Walkway")), UOSAttach_WalkwayLinkSlot::StaticClass(), -2));
					Piece(TEXT("Gantry_Station"), OSDevSlotAim(On(Built, TEXT("FreightBelow")), UOSAttach_BaseGantrySlot::StaticClass(), 0), TEXT("CargoGantry"));
					Piece(TEXT("Walkway"), OSDevSlotAim(On(PieceBuilt, TEXT("CargoGantry")), UOSAttach_GantryTopSlot::StaticClass(), 0), TEXT("CargoWalkway"));
					Piece(TEXT("Ground"), OSDevSlotAim(On(PieceBuilt, TEXT("CargoWalkway")), UOSAttach_WalkwayGroundSlot::StaticClass(), 0));
					// The mod's own icon (Resources/Icon128.png): the over/under pair side by side, and the
					// under-track base alone with the pair's camera (Mod_PairUnder: the mask make_icons.py brightens it by; its
					// pit walls are a black material). Mirrored views put the camera on the under-track side, so nothing stands
					// in front of the under-track base and its mask is exact. Tracks are drawn in every view.
					Pieces->Steps.Add([World, Rig, Built](TFunction<void()> Next)
					{
						const FOSDevIconSubject Under = OSDevIconBaseSubject(World, TEXT("Pair_FreightUnder"), Built->FindRef(TEXT("Pair_FreightUnder")));
						const FOSDevIconSubject Over = OSDevIconBaseSubject(World, TEXT("Pair_FreightOver"), Built->FindRef(TEXT("Pair_FreightOver")));
						FOSDevIconSubject Mask;
						Mask.Name = TEXT("Mod_PairUnder");
						Mask.bMirrored = true;
						Mask.Actors = Under.Actors;
						if (Under.Track.IsValid() && Under.Actors.Num() > 0)
						{
							Mask.Actors.Add(Under.Track);
						}
						FOSDevIconSubject Pair;
						Pair.Name = TEXT("Mod_Pair");
						Pair.bMirrored = true;
						Pair.Actors = Mask.Actors;
						if (Over.Actors.Num() > 0)
						{
							Pair.Actors.Append(Over.Actors);
							if (Over.Track.IsValid())
							{
								Pair.Actors.Add(Over.Track);
							}
						}
						Mask.FrameActors = Pair.Actors;
						OSDevIconShoot(World, Rig, Pair, [World, Rig, Mask, Next]() { OSDevIconShoot(World, Rig, Mask, Next); });
					});
					Piece(TEXT("Span_Station"), OSDevSlotAim(On(PieceBuilt, TEXT("Gantry_Station")), UOSAttach_GantryMiddleSlot::StaticClass(), 0));
					Piece(TEXT("Span_Freight"), OSDevSlotAim(On(PieceBuilt, TEXT("Gantry_Freight")), UOSAttach_GantryMiddleSlot::StaticClass(), 0));
					Piece(TEXT("Span_Fluid"), OSDevSlotAim(On(PieceBuilt, TEXT("Gantry_Fluid")), UOSAttach_GantryMiddleSlot::StaticClass(), 0));
					// The status screen: on a base with no gantry to hide it from the build gun, and with something to show.
					Piece(TEXT("Screen"), OSDevSlotAim(On(Built, TEXT("FreightUp")), UOSAttach_BaseScreenSlot::StaticClass(), 0), TEXT("Screen"));
					Pieces->Steps.Add([World, Rig, PieceBuilt](TFunction<void()> Next)
					{
						OSDevFillScreenBases(World);
						FTimerHandle Painted;
						World->GetTimerManager().SetTimer(Painted, FTimerDelegate::CreateWeakLambda(World, [World, Rig, PieceBuilt, Next]()
						{
							FOSDevIconSubject Subject;
							Subject.Name = TEXT("Screen");
							if (AFGBuildable* Screen = PieceBuilt->FindRef(TEXT("Screen")))
							{
								Subject.Actors.Add(Screen);
							}
							OSDevIconShoot(World, Rig, Subject, Next);
						}), 66.0f, false);   // over a minute: the screen's In must have forgotten the test's fill
					});
					Pieces->OnFinished = [World, Rig](const TArray<FOSDevShot>&)
					{
						OSDevReport(*GLog, FString::Printf(TEXT("ICONS DONE: %d of %d subjects PASS, %d pictures in %s, exposure bias %.2f"),
							Rig->Passed, Rig->Subjects, Rig->Written, *Rig->Directory, Rig->Bias));
						if (Rig->Capture.IsValid())
						{
							Rig->Capture->Destroy();
						}
						UE_LOG(LogOpenStations, Log, TEXT("OPENSTATIONS ICONS DONE"));
					};
					OSDevRunPlan(World, Pieces);
				});
			};
			OSDevRunPlan(World, Plan);
		}), 3.0f, false);
	}

	// ---- The build menu with our icons (-OpenStationsDevBuildMenu) ----

	/** The first key mapped to the game's quick switch action, or none. Called by name: no EnhancedInput dependency for a test. */
	FKey OSDevQuickSwitchKey(UWorld* World)
	{
		const APlayerController* Controller = World->GetFirstPlayerController();
		const ULocalPlayer* Local = Controller ? Controller->GetLocalPlayer() : nullptr;
		UClass* Class = LoadClass<ULocalPlayerSubsystem>(nullptr, TEXT("/Script/EnhancedInput.EnhancedInputLocalPlayerSubsystem"));
		UObject* Action = LoadObject<UObject>(nullptr, TEXT("/Game/FactoryGame/Inputs/Equipment/Buildgun/IA_QuickSwitch.IA_QuickSwitch"));
		UObject* Subsystem = Local && Class ? Local->GetSubsystemBase(Class) : nullptr;
		UFunction* Query = Subsystem ? Subsystem->FindFunction(TEXT("QueryKeysMappedToAction")) : nullptr;
		struct FQueryParams
		{
			const UObject* Action = nullptr;
			TArray<FKey> Keys;
		};
		if (!Action || !Query || Query->ParmsSize != sizeof(FQueryParams))
		{
			OSDevReport(*GLog, FString::Printf(TEXT("BUILDMENU quick switch lookup: action %d, function %d, parms %d (want %d)"),
				Action ? 1 : 0, Query ? 1 : 0, Query ? Query->ParmsSize : 0, static_cast<int32>(sizeof(FQueryParams))));
			return FKey();
		}
		FQueryParams Params;
		Params.Action = Action;
		Subsystem->ProcessEvent(Query, &Params);
		for (const FKey& Key : Params.Keys)
		{
			if (!Key.IsGamepadKey())
			{
				return Key;
			}
		}
		return FKey();
	}

	/** What the game's own quick switch lookup returns for each of our recipes: only ours, and the group sizes. */
	void OSDevReportQuickSwitchGroups(UWorld* World)
	{
		AFGRecipeManager* Recipes = AFGRecipeManager::Get(World);
		if (!Recipes)
		{
			OSDevReport(*GLog, TEXT("BUILDMENU quick switch groups FAIL: no recipe manager"));
			return;
		}
		const TArray<TSubclassOf<UFGRecipe>> Available = Recipes->GetAllAvailableRecipes();
		TMap<FString, int32> Sizes;
		int32 Foreign = 0;
		for (const TSubclassOf<UFGRecipe>& Recipe : Available)
		{
			if (!Recipe || !Recipe->GetName().StartsWith(TEXT("Recipe_OS_")))
			{
				continue;
			}
			UClass* Group = UFGBlueprintFunctionLibrary::GetQuickSwitchGroupFromRecipe(Recipe);
			if (!Group)
			{
				Sizes.FindOrAdd(TEXT("none"))++;
				continue;
			}
			TArray<TSubclassOf<UFGRecipe>> Matches;
			UFGBlueprintFunctionLibrary::GetMatchingQuickSwitchGroupRecipes(Recipe, Available, Matches);
			for (const TSubclassOf<UFGRecipe>& Match : Matches)
			{
				Foreign += Match && Match->GetName().StartsWith(TEXT("Recipe_OS_")) ? 0 : 1;
			}
			Sizes.Add(Group->GetName(), Matches.Num());
		}
		FString Text;
		for (const TPair<FString, int32>& Size : Sizes)
		{
			Text += FString::Printf(TEXT(" %s %d"), *Size.Key, Size.Value);
		}
		// Six groups, and only the walkway, the footbridge, the three stairs and the status screen without one.
		const bool bPass = Foreign == 0 && Sizes.Num() == 7 && Sizes.FindRef(TEXT("none")) == 6;
		OSDevReport(*GLog, FString::Printf(TEXT("BUILDMENU quick switch groups %s:%s; not ours %d"), bPass ? TEXT("PASS") : TEXT("FAIL"), *Text, Foreign));
	}

	UFGBuildGunStateBuild* OSDevBuildState(UWorld* World)
	{
		APlayerController* Controller = World->GetFirstPlayerController();
		AFGCharacterPlayer* Player = Controller ? Cast<AFGCharacterPlayer>(Controller->GetPawn()) : nullptr;
		AFGBuildGun* Gun = Player ? Player->GetBuildGun() : nullptr;
		return Gun ? Cast<UFGBuildGunStateBuild>(Gun->GetBuildGunStateFor(EBuildGunState::BGS_BUILD)) : nullptr;
	}

	FString OSDevActiveRecipeName(UWorld* World)
	{
		const UFGBuildGunStateBuild* Build = OSDevBuildState(World);
		const UClass* Recipe = Build ? Build->GetActiveRecipe().Get() : nullptr;
		return Recipe ? Recipe->GetName() : FString(TEXT("none"));
	}

	/**
	 * Puts a freight base in the build gun, then holds the game's quick switch key for 3 s (BuildMenu_03.png while it is
	 * held) and taps it twice (BuildMenu_04.png after), with TestHelper's key presses. The active recipe is logged after each.
	 */
	void OSDevQuickSwitch(UWorld* World, const FString& Directory)
	{
		OSDevReportQuickSwitchGroups(World);
		const TSubclassOf<UFGRecipe> Recipe = OSDevFindPieceRecipe(TEXT("Freight"));
		UFGBuildGunStateBuild* Build = OSDevBuildState(World);
		if (!Recipe || !Build || !Build->GetBuildGun())
		{
			OSDevReport(*GLog, TEXT("BUILDMENU quick switch FAIL: no freight base recipe or build gun"));
			return;
		}
		Build->GetBuildGun()->GotoBuildState(Recipe);
		TSharedRef<TSet<FString>> Seen = MakeShared<TSet<FString>>();
		const auto At = [World](float Seconds, TFunction<void()> Step)
		{
			FTimerHandle Handle;
			World->GetTimerManager().SetTimer(Handle, FTimerDelegate::CreateWeakLambda(World, MoveTemp(Step)), Seconds, false);
		};
		const auto Press = [World](float Hold)
		{
			const FKey Key = OSDevQuickSwitchKey(World);
			OSDevReport(*GLog, FString::Printf(TEXT("BUILDMENU quick switch key %s held %.1f s with %s"), *Key.ToString(), Hold, *OSDevActiveRecipeName(World)));
			// Through the controller, as TestHelper's own runner does. TestHelper.Key needs TestHelper dev.8 or newer.
			APlayerController* Controller = World->GetFirstPlayerController();
			if (Key.IsValid() && Controller)
			{
				Controller->ConsoleCommand(FString::Printf(TEXT("TestHelper.Key %s %.1f"), *Key.ToString(), Hold), true);
			}
		};
		const auto Note = [World, Seen](const TCHAR* When)
		{
			const FString Name = OSDevActiveRecipeName(World);
			Seen->Add(Name);
			OSDevReport(*GLog, FString::Printf(TEXT("BUILDMENU quick switch %s: %s"), When, *Name));
		};
		const auto Shoot = [Directory](int32 Index)
		{
			const FString File = FPaths::Combine(Directory, FString::Printf(TEXT("BuildMenu_%02d.png"), Index));
			FScreenshotRequest::RequestScreenshot(File, true, false);
			OSDevReport(*GLog, FString::Printf(TEXT("BUILDMENU screenshot requested: %s"), *File));
		};
		At(2.0f, [Press, Note]() { Note(TEXT("before")); Press(3.0f); });
		At(4.0f, [Shoot]() { Shoot(3); });
		At(6.0f, [Press, Note]() { Note(TEXT("after the hold")); Press(0.1f); });
		At(7.5f, [Press, Note]() { Note(TEXT("after tap 1")); Press(0.1f); });
		At(9.0f, [Note, Shoot, Seen]()
		{
			Note(TEXT("after tap 2"));
			Shoot(4);
			bool bOurs = true;
			for (const FString& Name : *Seen)
			{
				bOurs &= Name.StartsWith(TEXT("Recipe_OS_Freight"));
			}
			OSDevReport(*GLog, FString::Printf(TEXT("BUILDMENU quick switch key %s: %d different freight bases in the build gun"),
				bOurs && Seen->Num() > 1 ? TEXT("PASS") : TEXT("FAIL"), Seen->Num()));
		});
	}

	/**
	 * Opens the build menu on the Open Stations tab and takes screenshots with
	 * the UI (BuildMenu_00..02.png in -OpenStationsShotDir; the last after the test scrolls the list). The train schematics are given first; ours unlock with them.
	 * The menu opens on the build state's last focused category, so that is set to our tab before opening.
	 */
	void OSDevBuildMenu(UWorld* World)
	{
		OSDevUnlockTrains(World, *GLog);
		FTimerHandle Handle;
		World->GetTimerManager().SetTimer(Handle, FTimerDelegate::CreateWeakLambda(World, [World]()
		{
			APlayerController* Controller = World->GetFirstPlayerController();
			AFGCharacterPlayer* Player = Controller ? Cast<AFGCharacterPlayer>(Controller->GetPawn()) : nullptr;
			AFGRecipeManager* Recipes = AFGRecipeManager::Get(World);
			int32 Ours = 0;
			if (Recipes)
			{
				for (const TSubclassOf<UFGRecipe>& Recipe : Recipes->GetAllAvailableRecipes())
				{
					Ours += Recipe && Recipe->GetName().StartsWith(TEXT("Recipe_OS_")) ? 1 : 0;
				}
			}
			UClass* OurTab = LoadClass<UFGBuildCategory>(nullptr, TEXT("/OpenStations/Buildable/Menu/BC_OpenStations.BC_OpenStations_C"));
			AFGBuildGun* Gun = Player ? Player->GetBuildGun() : nullptr;
			UFGBuildGunStateBuild* Build = Gun ? Cast<UFGBuildGunStateBuild>(Gun->GetBuildGunStateFor(EBuildGunState::BGS_BUILD)) : nullptr;
			if (Build && OurTab)
			{
				Build->mLastFocusedCategory = OurTab;
			}
			OSDevReport(*GLog, FString::Printf(TEXT("BUILDMENU: %d Open Stations recipes available; category %s; opening the menu"),
				Ours, Build && OurTab ? TEXT("set to Open Stations") : TEXT("NOT SET")));
			if (!Player)
			{
				OSDevReport(*GLog, TEXT("BUILDMENU FAIL: no player"));
				UE_LOG(LogOpenStations, Log, TEXT("OPENSTATIONS BUILDMENU DONE"));
				return;
			}
			Player->EquipBuildGunAndGoToMenuState();
			FString Directory;
			if (!FParse::Value(FCommandLine::Get(), TEXT("-OpenStationsShotDir="), Directory))
			{
				Directory = FPaths::ProjectSavedDir() / TEXT("Screenshots");
			}
			// Shots 4 and 8 s after opening (the menu animates in, icons load after it opens); the test scrolls the list
			// down at 10 s (TestHelper.Wheel), and the shot at 13 s shows the rest of the Open Stations entries.
			const float ShotTimes[] = { 4.0f, 8.0f, 13.0f };
			for (int32 Index = 0; Index < UE_ARRAY_COUNT(ShotTimes); ++Index)
			{
				FTimerHandle Shot;
				World->GetTimerManager().SetTimer(Shot, FTimerDelegate::CreateWeakLambda(World, [Directory, Index]()
				{
					const FString File = FPaths::Combine(Directory, FString::Printf(TEXT("BuildMenu_%02d.png"), Index));
					FScreenshotRequest::RequestScreenshot(File, true, false);
					OSDevReport(*GLog, FString::Printf(TEXT("BUILDMENU screenshot requested: %s"), *File));
				}), ShotTimes[Index], false);
			}
			FTimerHandle Quick;
			World->GetTimerManager().SetTimer(Quick, FTimerDelegate::CreateWeakLambda(World, [World, Directory]()
			{
				OSDevQuickSwitch(World, Directory);
			}), 15.0f, false);
			FTimerHandle Done;
			World->GetTimerManager().SetTimer(Done, FTimerDelegate::CreateWeakLambda(World, []()
			{
				UE_LOG(LogOpenStations, Log, TEXT("OPENSTATIONS BUILDMENU DONE"));
			}), 30.0f, false);
		}), 4.0f, false);
	}

	// ---- The port hookup test (-OpenStationsDevPortHookup): belts, lifts and pipes onto every port, then flow ----

	/** Gives the schematics that unlock these recipes (as OSDevUnlockTrains does for the train recipes). */
	void OSDevUnlockRecipes(UWorld* World, std::initializer_list<const TCHAR*> RecipePaths)
	{
		AFGSchematicManager* Schematics = AFGSchematicManager::Get(World);
		TSet<UClass*> Wanted;
		for (const TCHAR* Path : RecipePaths)
		{
			if (UClass* Recipe = LoadClass<UFGRecipe>(nullptr, Path))
			{
				Wanted.Add(Recipe);
			}
		}
		if (!Schematics || Wanted.Num() == 0)
		{
			OSDevReport(*GLog, TEXT("HOOKUP: no schematic manager or recipes"));
			return;
		}
		TArray<TSubclassOf<UFGSchematic>> All;
		Schematics->GetAllSchematics(All);
		for (const TSubclassOf<UFGSchematic>& Schematic : All)
		{
			bool bWanted = false;
			for (const UFGUnlock* Unlock : UFGSchematic::GetUnlocks(Schematic))
			{
				if (const UFGUnlockRecipe* RecipeUnlock = Cast<UFGUnlockRecipe>(Unlock))
				{
					for (const TSubclassOf<UFGRecipe>& Recipe : RecipeUnlock->GetRecipesToUnlock())
					{
						bWanted |= Wanted.Contains(Recipe.Get());
					}
				}
			}
			if (bWanted && !Schematics->IsSchematicPurchased(Schematic))
			{
				Schematics->GiveAccessToSchematic(Schematic, nullptr);
				OSDevReport(*GLog, FString::Printf(TEXT("HOOKUP: schematic %s given"), *Schematic->GetName()));
			}
		}
	}

	/** One click of a multi-step build: where the player stands, what they aim at, and what the aim must hit (or null). */
	struct FOSDevClick
	{
		FVector Stand;
		FVector Point;
		TWeakObjectPtr<AActor> Expected;
		/** Log how far the hologram is from here when the click fires (0: it snapped to the port there). */
		bool bCheckSnap = false;
		FVector SnapTo = FVector::ZeroVector;
		/** Move the player so the camera itself is at Stand (straight-on looks at vertical ports). The other stands were
		 * tuned with the camera where it is: dev101 moved every click and its flatter far-end rays hit the next row. */
		bool bCameraOnStand = false;
	};

	struct FOSDevClickJob
	{
		TSubclassOf<UFGRecipe> Recipe;
		FString Label;
		TArray<FOSDevClick> Clicks;
		int32 Next = 0;
		int32 Try = 0;
		TSet<AActor*> Before;
		TFunction<void(AFGBuildable*)> Done;
	};

	void OSDevClickStep(UWorld* World, TSharedRef<FOSDevClickJob> Job);

	/**
	 * A belt, lift or pipe with the player's real build gun, one click per FOSDevClick (start, then end): the multi-step
	 * placement a player makes. Done gets the new conveyor or pipe (or null after 2 tries). Logs each click's hit,
	 * hologram and disqualifiers.
	 */
	void OSDevGunClicks(UWorld* World, const TSubclassOf<UFGRecipe> Recipe, const FString& Label, TArray<FOSDevClick> Clicks, TFunction<void(AFGBuildable*)> Done)
	{
		APlayerController* Controller = World->GetFirstPlayerController();
		AFGCharacterPlayer* Player = Controller ? Cast<AFGCharacterPlayer>(Controller->GetPawn()) : nullptr;
		if (!Player || !Player->GetBuildGun() || !Recipe)
		{
			OSDevReport(*GLog, FString::Printf(TEXT("HOOKUP %s: no player, build gun or recipe"), *Label));
			Done(nullptr);
			return;
		}
		// Belts and pipes cost by length: plenty of every ingredient.
		if (UFGInventoryComponent* Inventory = Player->GetInventory())
		{
			for (const FItemAmount& Ingredient : UFGRecipe::GetIngredients(World, Recipe))
			{
				Inventory->AddStack(FInventoryStack(Ingredient.Amount * 50, Ingredient.ItemClass), true);
			}
		}
		if (!Player->IsBuildGunEquipped())
		{
			Player->ToggleBuildGun();
		}
		TSharedRef<FOSDevClickJob> Job = MakeShared<FOSDevClickJob>();
		Job->Recipe = Recipe;
		Job->Label = Label;
		Job->Clicks = MoveTemp(Clicks);
		Job->Done = MoveTemp(Done);
		FTimerHandle Handle;
		World->GetTimerManager().SetTimer(Handle, FTimerDelegate::CreateWeakLambda(World, [World, Job]()
		{
			APlayerController* C = World->GetFirstPlayerController();
			AFGCharacterPlayer* P = C ? Cast<AFGCharacterPlayer>(C->GetPawn()) : nullptr;
			// Out of the build state and back: a fresh hologram. Re-selecting the same recipe kept the old one, half placed
			// (dev97: one pipe hologram carried through every later hookup, so each "first click" was another one's second).
			if (P && P->GetBuildGun())
			{
				P->GetBuildGun()->GotoNoneState();
				P->GetBuildGun()->GotoBuildState(Job->Recipe);
			}
			Job->Before.Reset();
			for (TActorIterator<AFGBuildable> It(World); It; ++It)
			{
				Job->Before.Add(*It);
			}
			OSDevClickStep(World, Job);
		}), 1.0f, false);
	}

	void OSDevClickStep(UWorld* World, TSharedRef<FOSDevClickJob> Job)
	{
		APlayerController* Controller = World->GetFirstPlayerController();
		AFGCharacterPlayer* Player = Controller ? Cast<AFGCharacterPlayer>(Controller->GetPawn()) : nullptr;
		if (!Player)
		{
			Job->Done(nullptr);
			return;
		}
		if (Job->Next >= Job->Clicks.Num())
		{
			// Every click made: what did it build?
			FTimerHandle CheckHandle;
			World->GetTimerManager().SetTimer(CheckHandle, FTimerDelegate::CreateWeakLambda(World, [World, Job]()
			{
				AFGBuildable* Made = nullptr;
				for (TActorIterator<AFGBuildable> It(World); It; ++It)
				{
					if (!Job->Before.Contains(*It) && (Cast<AFGBuildableConveyorBase>(*It) || Cast<AFGBuildablePipeline>(*It)))
					{
						Made = *It;
					}
				}
				if (Made || ++Job->Try >= 2)
				{
					OSDevReport(*GLog, FString::Printf(TEXT("HOOKUP %s: %s (try %d)"), *Job->Label, Made ? *FString::Printf(TEXT("built %s"), *Made->GetName()) : TEXT("NOTHING BUILT"), Job->Try));
					const TFunction<void(AFGBuildable*)> Finish = Job->Done;
					Finish(Made);
					return;
				}
				Job->Next = 0;
				APlayerController* C = World->GetFirstPlayerController();
				AFGCharacterPlayer* P = C ? Cast<AFGCharacterPlayer>(C->GetPawn()) : nullptr;
				if (P && P->GetBuildGun())
				{
					P->GetBuildGun()->GotoNoneState();
					P->GetBuildGun()->GotoBuildState(Job->Recipe);
				}
				OSDevClickStep(World, Job);
			}), 1.5f, false);
			return;
		}
		const FOSDevClick Click = Job->Clicks[Job->Next];
		if (UCharacterMovementComponent* Movement = Player->GetCharacterMovement())
		{
			Movement->SetMovementMode(MOVE_Flying);
		}
		// A stand inside something refuses the teleport (dev96: 20 times, beside the next row's station): higher, then closer.
		bool bThere = false;
		for (const FVector& Nudge : { FVector::ZeroVector, FVector(0.0, 0.0, 300.0), FVector(0.0, 0.0, 600.0), (Click.Point - Click.Stand) * 0.4 })
		{
			if (Player->TeleportTo(Click.Stand + Nudge, (Click.Point - Click.Stand - Nudge).Rotation()))
			{
				bThere = true;
				break;
			}
		}
		if (!bThere)
		{
			OSDevReport(*GLog, FString::Printf(TEXT("HOOKUP %s click %d: TELEPORT FAILED to %s and nearby (player stays at %s)"), *Job->Label, Job->Next,
				*OSDevVec(Click.Stand), *OSDevVec(Player->GetActorLocation())));
		}
		FTimerHandle AimHandle;
		World->GetTimerManager().SetTimer(AimHandle, FTimerDelegate::CreateWeakLambda(World, [World, Job, Click]()
		{
			// The camera sits ~1.6 m off the player (dev99): move the player so the camera itself is at the stand, or a
			// straight-on look at a vertical port comes in at an angle (dev100: up-facing pipe ports' holograms 11-20 m off).
			// Then update the camera at once: the aim below reads its location, which otherwise stays the old one until the
			// next frame (dev101: aimed from the old spot, the gun's hit landed 7 m behind the camera).
			// The offset turns with the view (dev102: moved before turning, the camera ended 2.3 m to the side of a stand
			// straight above an up port, looking down past the deck's edge): turn first, then move until it's there.
			if (APlayerController* C0 = World->GetFirstPlayerController(); Click.bCameraOnStand && C0 && C0->PlayerCameraManager && C0->GetPawn())
			{
				// The pawn's yaw too: it follows the control yaw on the next tick and swings the camera's offset with it
				// (dev103: on the stand, 0 cm off, at the aim; 2.3 m off again when the click fired).
				const FRotator Look = (Click.Point - Click.Stand).Rotation();
				C0->SetControlRotation(Look);
				C0->GetPawn()->SetActorRotation(FRotator(0.0, Look.Yaw, 0.0));
				C0->PlayerCameraManager->UpdateCamera(0.0f);
				double Left = 0.0;
				for (int32 Pass = 0; Pass < 4; ++Pass)
				{
					const FVector Off = C0->PlayerCameraManager->GetCameraLocation() - Click.Stand;
					Left = Off.Size();
					if (Left < 5.0)
					{
						break;
					}
					C0->GetPawn()->SetActorLocation(C0->GetPawn()->GetActorLocation() - Off, false, nullptr, ETeleportType::TeleportPhysics);
					C0->PlayerCameraManager->UpdateCamera(0.0f);
					Left = (C0->PlayerCameraManager->GetCameraLocation() - Click.Stand).Size();
				}
				OSDevReport(*GLog, FString::Printf(TEXT("HOOKUP %s click %d try %d: camera put on the stand, %.0f cm off"), *Job->Label, Job->Next, Job->Try, Left));
			}
			OSDevAimAt(World, Click.Point);
			FTimerHandle FireHandle;
			World->GetTimerManager().SetTimer(FireHandle, FTimerDelegate::CreateWeakLambda(World, [World, Job, Click]()
			{
				OSDevAimAt(World, Click.Point);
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
				const FHitResult& Hit = Gun->GetHitResult();
				OSDevReport(*GLog, FString::Printf(TEXT("HOOKUP %s click %d try %d: camera %s, aim %s; hit %s (%s at %s), hologram %s, disqualifiers [%s]%s"), *Job->Label, Job->Next, Job->Try,
					C && C->PlayerCameraManager ? *OSDevVec(C->PlayerCameraManager->GetCameraLocation()) : TEXT("-"), *OSDevVec(Click.Point),
					*GetNameSafe(Hit.GetActor()), *GetNameSafe(Hit.GetComponent()), Hit.bBlockingHit ? *OSDevVec(Hit.ImpactPoint) : TEXT("-"), *GetNameSafe(Hologram),
					*OSDevDisqualifiers(Hologram), Click.Expected.IsValid() && Hit.GetActor() != Click.Expected.Get() ? *FString::Printf(TEXT(" AIM MISS (expected %s)"), *GetNameSafe(Click.Expected.Get())) : TEXT("")));
				if (Click.bCheckSnap && Hologram)
				{
					OSDevReport(*GLog, FString::Printf(TEXT("HOOKUP %s click %d try %d: hologram %.0f cm from the port"), *Job->Label, Job->Next, Job->Try,
						FVector::Distance(Hologram->GetActorLocation(), Click.SnapTo)));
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
				++Job->Next;
				FTimerHandle NextHandle;
				World->GetTimerManager().SetTimer(NextHandle, FTimerDelegate::CreateWeakLambda(World, [World, Job]() { OSDevClickStep(World, Job); }), 0.8f, false);
			}), 1.0f, false);
		}), 0.6f, false);
	}

	/** One port under test and what was hooked onto it. */
	struct FOSDevHookup
	{
		TWeakObjectPtr<AFGBuildable> Base;
		TWeakObjectPtr<USceneComponent> Port;
		FString Label;          // <base class>.<port>
		bool bPipe = false;
		bool bInput = false;
		bool bVertical = false;
		TWeakObjectPtr<AFGBuildable> Far;    // the container or fluid buffer at the other end
		TWeakObjectPtr<AFGBuildable> Built;  // the belt, lift or pipe
		bool bPortConnected = false;
		FString FarEnd = TEXT("-");
		double FlowBefore = 0.0;
		/** A tank's amount right after its fill: a third of it is gone by the time FlowBefore is read. */
		double FlowAtFill = 0.0;
		double FlowAfter = 0.0;
		double StationBefore = 0.0;   // the base's own inventory over the same phase (items, or litres of fluid)
		double StationAfter = 0.0;
	};

	/** Everything in an inventory: items, or litres for fluids. */
	double OSDevInventoryAmount(UFGInventoryComponent* Inventory)
	{
		if (!Inventory)
		{
			return -1.0;
		}
		TArray<FInventoryStack> Stacks;
		Inventory->GetInventoryStacks(Stacks);
		double Amount = 0.0;
		for (const FInventoryStack& Stack : Stacks)
		{
			Amount += Stack.NumItems;
		}
		return Amount;
	}

	UClass* OSDevHookupClass(const TCHAR* Path) { return LoadClass<AFGBuildable>(nullptr, Path); }

	/** The station port's partner (the thing on the other side of the connection), or null. */
	AActor* OSDevPortPartner(USceneComponent* Port)
	{
		if (UFGFactoryConnectionComponent* Belt = Cast<UFGFactoryConnectionComponent>(Port))
		{
			return Belt->IsConnected() ? Belt->GetConnection()->GetOwner() : nullptr;
		}
		if (UFGPipeConnectionComponent* Pipe = Cast<UFGPipeConnectionComponent>(Port))
		{
			return Pipe->IsConnected() && Pipe->GetConnection() ? Pipe->GetConnection()->GetOwner() : nullptr;
		}
		return nullptr;
	}

	/** Items in a storage, or m3 in a fluid buffer. */
	double OSDevHookupAmount(AFGBuildable* Far)
	{
		if (AFGBuildableStorage* Storage = Cast<AFGBuildableStorage>(Far))
		{
			return OSDevInventoryAmount(Storage->GetStorageInventory());
		}
		if (AFGBuildablePipeReservoir* Tank = Cast<AFGBuildablePipeReservoir>(Far))
		{
			return Tank->GetFluidContent();
		}
		return -1.0;
	}

	/**
	 * Every port of every port variant gets what a player would put on it, with the real build gun: a belt (sideways
	 * ports), a conveyor lift (ports facing up or down) or a pipe, from the port to a storage container or fluid buffer
	 * (spawned as the far end). HOOKUP lines: built, the station's port connected to it, the far end snapped (or, belts
	 * only, joined by the test). Then flow: inputs with the bases in load mode and their sources filled (each source must
	 * drain), outputs in unload mode with the bases' inventories filled (each sink must fill). "HOOKUP DONE" at the end.
	 */
	/**
	 * RELOAD round trip, phase 1 (-OpenStationsReloadPrep, at the end of the port hookup): every base's lift count is
	 * logged, then the FreightBelow base is stripped of its lifts and port holes, like a base built with v0.1.0 (no holes,
	 * nothing could connect to those ports), and the world is saved (-OpenStationsShowcaseSave=<name>).
	 */
	void OSDevReloadPrep(UWorld* World, const TArray<AFGBuildable*>& Bases, TFunction<void()> Done)
	{
		if (!FParse::Param(FCommandLine::Get(), TEXT("OpenStationsReloadPrep")))
		{
			Done();
			return;
		}
		for (AFGBuildable* Base : Bases)
		{
			if (!IsValid(Base))
			{
				continue;
			}
			TInlineComponentArray<UFGFactoryConnectionComponent*> Ports(Base);
			int32 Lifts = 0;
			for (UFGFactoryConnectionComponent* Port : Ports)
			{
				Lifts += Port->IsConnected() && Cast<AFGBuildableConveyorLift>(Port->GetConnection()->GetOwner()) ? 1 : 0;
			}
			const bool bStrip = Base->GetClass()->GetName() == TEXT("Build_OS_FreightBelow_C");
			int32 Holes = 0;
			if (bStrip)
			{
				for (UFGFactoryConnectionComponent* Port : Ports)
				{
					if (Port->IsConnected())
					{
						if (AFGBuildableConveyorLift* Lift = Cast<AFGBuildableConveyorLift>(Port->GetConnection()->GetOwner()))
						{
							IFGDismantleInterface::Execute_Dismantle(Lift);
						}
					}
				}
				for (TActorIterator<AOSPortHole> It(World); It; ++It)
				{
					if (It->GetPort() && It->GetPort()->GetOwner() == Base)
					{
						It->Destroy();
						++Holes;
					}
				}
			}
			OSDevReport(*GLog, FString::Printf(TEXT("RELOAD PREP %s: %d lift(s) connected%s"), *Base->GetName(), bStrip ? 0 : Lifts,
				bStrip ? *FString::Printf(TEXT(" (stripped like a v0.1.0 base: %d lift(s) and %d hole(s) removed)"), Lifts, Holes) : TEXT("")));
		}
		OSDevSaveIfAsked(World, Done);
	}

	/**
	 * RELOAD round trip, phase 2 (-OpenStationsDevReloadCheck, after loading phase 1's save): every vertical belt port of
	 * an Open Stations base has exactly one port hole (kept from the save, or made on load for the stripped base), and every
	 * lift connected to such a port is still snapped to that port's hole. reload_test.ps1 compares the lift counts with
	 * phase 1's RELOAD PREP lines.
	 */
	void OSDevReloadCheck(UWorld* World)
	{
		TMap<const UFGFactoryConnectionComponent*, int32> HoleCount;
		TMap<const UFGFactoryConnectionComponent*, AOSPortHole*> HoleOf;
		int32 AllHoles = 0;
		int32 Orphans = 0;
		for (TActorIterator<AOSPortHole> It(World); It; ++It)
		{
			++AllHoles;
			if (const UFGFactoryConnectionComponent* Port = It->GetPort())
			{
				HoleCount.FindOrAdd(Port)++;
				HoleOf.Add(Port, *It);
			}
			else
			{
				++Orphans;
			}
		}
		int32 Checked = 0;
		int32 Passed = 0;
		for (TActorIterator<AFGBuildableTrainPlatform> It(World); It; ++It)
		{
			if (!OpenStations::IsOurs(*It))
			{
				continue;
			}
			TInlineComponentArray<UFGFactoryConnectionComponent*> Ports(*It);
			int32 Vertical = 0, OneHole = 0, Lifts = 0, Snapped = 0;
			for (UFGFactoryConnectionComponent* Port : Ports)
			{
				if (FMath::Abs(Port->GetComponentRotation().Vector().Z) < 0.5)
				{
					continue;
				}
				++Vertical;
				OneHole += HoleCount.FindRef(Port) == 1 ? 1 : 0;
				AFGBuildableConveyorLift* Lift = Port->IsConnected() ? Cast<AFGBuildableConveyorLift>(Port->GetConnection()->GetOwner()) : nullptr;
				if (Lift)
				{
					++Lifts;
					AOSPortHole* Hole = HoleOf.FindRef(Port);
					Snapped += Hole && Lift->GetSnappedPassthroughs().Contains(Hole) ? 1 : 0;
				}
			}
			if (Vertical == 0)
			{
				continue;
			}
			const bool bPass = OneHole == Vertical && Snapped == Lifts;
			++Checked;
			Passed += bPass ? 1 : 0;
			OSDevReport(*GLog, FString::Printf(TEXT("RELOAD %s %s: %d vertical belt port(s), %d with exactly one hole, %d lift(s) connected, %d snapped to the port's hole"),
				*It->GetName(), bPass ? TEXT("PASS") : TEXT("FAIL"), Vertical, OneHole, Lifts, Snapped));
		}
		OSDevReportPieceStates(World);
		if (TActorIterator<AOSStatusScreen>(World))
		{
			OSDevCheckScreens(World);
		}
		OSDevReport(*GLog, FString::Printf(TEXT("RELOAD DONE: %d of %d bases passed; %d port hole(s) in the world, %d without a port"), Passed, Checked, AllHoles, Orphans));
		UE_LOG(LogOpenStations, Log, TEXT("OPENSTATIONS RELOAD DONE"));
	}

	/** What the two rounds of OSDevRound found, to compare them; lives as long as the process. */
	struct FOSDevRounds
	{
		int32 Round = 0;
		TMap<FString, int32> Meshes;   // round 1: every mesh (with its material) on our buildables and how often
	};
	FOSDevRounds GOSDevRounds;

	/** Plays every loader sound once at the player; returns how many were posted. */
	int32 OSDevPlayAllCues(UWorld* World)
	{
		using OpenStations::LoaderSounds::ECue;
		const AFGCharacterPlayer* Player = OSDevFirstPlayer(World);
		int32 Posted = 0;
		for (uint8 Cue = 0; Player && Cue < static_cast<uint8>(ECue::Count); ++Cue)
		{
			Posted += OpenStations::LoaderSounds::Play(World, static_cast<ECue>(Cue), Player->GetActorLocation(), 1.0f) ? 1 : 0;
		}
		return Posted;
	}

	void OSDevRoundsDone(const TCHAR* Failed = nullptr)
	{
		if (Failed)
		{
			OSDevReport(*GLog, FString::Printf(TEXT("ROUNDS menu FAIL: %s"), Failed));
		}
		UE_LOG(LogOpenStations, Log, TEXT("OPENSTATIONS ROUNDS DONE"));
	}

	/** The way back in: 20 s in the main menu, a garbage collection, then the save is loaded again. */
	void OSDevRoundsMenu(UFGGameInstance* Instance)
	{
		FString Save;
		FParse::Value(FCommandLine::Get(), TEXT("-OpenStationsRoundsSave="), Save);
		FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([WeakInstance = TWeakObjectPtr<UFGGameInstance>(Instance), Save, Seconds = 0, InMenu = 0](float) mutable
		{
			const UFGGameInstance* Here = WeakInstance.Get();
			if (!Here || ++Seconds > 180)
			{
				OSDevRoundsDone(TEXT("the main menu wasn't reached"));
				return false;
			}
			const AFGGameMode* Mode = Here->GetWorld() ? Here->GetWorld()->GetAuthGameMode<AFGGameMode>() : nullptr;
			InMenu = Mode && Mode->IsMainMenuGameMode() ? InMenu + 1 : 0;
			if (InMenu == 20)
			{
				GEngine->ForceGarbageCollection(true);
			}
			if (InMenu < 24)
			{
				return true;
			}
			OSDevReport(*GLog, FString::Printf(TEXT("ROUNDS menu PASS: reached after %d s; %d loader sound(s) unloaded there"), Seconds - InMenu,
				OpenStations::LoaderSounds::DevUnloadedEvents()));
			GEngine->DeferredCommands.Add(FString::Printf(TEXT("open Persistent_Level?loadgame=%s?listen"), *Save));
			return false;
		}), 1.0f);
	}

	/**
	 * Two worlds in one game process (-OpenStationsDevRounds, with -OpenStationsRoundsSave=<the save that is loaded>): every loader
	 * sound plays, back to the main menu, the same save again, every sound must play again and our buildables must have the same meshes.
	 * Sounds the game unloads in the same world (garbage collection) are logged and must play again too.
	 */
	void OSDevRound(UWorld* World)
	{
		const int32 Round = GOSDevRounds.Round;
		constexpr int32 AllCues = static_cast<int32>(OpenStations::LoaderSounds::ECue::Count);
		TMap<FString, int32> Meshes;
		int32 Buildables = 0, Parts = 0, Empty = 0;
		for (TActorIterator<AFGBuildable> It(World); It; ++It)
		{
			if (!OpenStations::IsOurs(*It))
			{
				continue;
			}
			++Buildables;
			TInlineComponentArray<UStaticMeshComponent*> Components(*It);
			for (const UStaticMeshComponent* Component : Components)
			{
				++Parts;
				Empty += Component->GetStaticMesh() ? 0 : 1;
				// Plain names: parts made at run time are numbered differently in every world. The material's base, for the same reason.
				UMaterialInterface* Material = Component->GetMaterial(0);
				Meshes.FindOrAdd(FString::Printf(TEXT("%s %s: %s, %s"), *It->GetClass()->GetName(), *Component->GetFName().GetPlainNameString(),
					*GetNameSafe(Component->GetStaticMesh()), *GetNameSafe(Material ? Material->GetBaseMaterial() : nullptr)))++;
			}
		}
		const int32 Unloaded = OpenStations::LoaderSounds::DevUnloadedEvents();
		const int32 Posted = OSDevPlayAllCues(World);
		OSDevReport(*GLog, FString::Printf(TEXT("ROUNDS sounds, world %d %s: %d of %d posted, %d had been unloaded before"), Round,
			Posted == AllCues ? TEXT("PASS") : TEXT("FAIL"), Posted, AllCues, Unloaded));
		OSDevReport(*GLog, FString::Printf(TEXT("ROUNDS world %d: %d buildables of ours, %d mesh parts, %d of them empty"), Round, Buildables, Parts, Empty));
		if (Round > 1)
		{
			int32 Differ = 0;
			for (const TPair<FString, int32>& Mesh : GOSDevRounds.Meshes)
			{
				if (Meshes.FindRef(Mesh.Key) != Mesh.Value && ++Differ <= 20)
				{
					OSDevReport(*GLog, FString::Printf(TEXT("ROUNDS mesh differs: %s, %d then, %d now"), *Mesh.Key, Mesh.Value, Meshes.FindRef(Mesh.Key)));
				}
			}
			for (const TPair<FString, int32>& Mesh : Meshes)
			{
				if (!GOSDevRounds.Meshes.Contains(Mesh.Key) && ++Differ <= 20)
				{
					OSDevReport(*GLog, FString::Printf(TEXT("ROUNDS mesh differs: %s, 0 then, %d now"), *Mesh.Key, Mesh.Value));
				}
			}
			OSDevReport(*GLog, FString::Printf(TEXT("ROUNDS meshes %s: %d kinds in the first world, %d differ in the second"),
				Differ == 0 && Parts > 0 ? TEXT("PASS") : TEXT("FAIL"), GOSDevRounds.Meshes.Num(), Differ));
			FTimerHandle Handle;
			World->GetTimerManager().SetTimer(Handle, FTimerDelegate::CreateWeakLambda(World, []() { OSDevRoundsDone(); }), 5.0f, false);
			return;
		}
		GOSDevRounds.Meshes = MoveTemp(Meshes);
		// The sounds are over after 1 s; then a garbage collection in the running world, and all of them again.
		FTimerHandle Handle;
		World->GetTimerManager().SetTimer(Handle, FTimerDelegate::CreateWeakLambda(World, []() { GEngine->ForceGarbageCollection(true); }), 6.0f, false);
		FTimerHandle AgainHandle;
		World->GetTimerManager().SetTimer(AgainHandle, FTimerDelegate::CreateWeakLambda(World, [World]()
		{
			const int32 Gone = OpenStations::LoaderSounds::DevUnloadedEvents();
			const int32 Again = OSDevPlayAllCues(World);
			OSDevReport(*GLog, FString::Printf(TEXT("ROUNDS sounds, after a garbage collection %s: %d of %d posted, %d had been unloaded before"),
				Again == AllCues ? TEXT("PASS") : TEXT("FAIL"), Again, AllCues, Gone));
		}), 10.0f, false);
		FTimerHandle MenuHandle;
		World->GetTimerManager().SetTimer(MenuHandle, FTimerDelegate::CreateWeakLambda(World, [World]()
		{
			UFGGameInstance* Instance = Cast<UFGGameInstance>(World->GetGameInstance());
			APlayerController* Controller = World->GetFirstPlayerController();
			if (!Instance || !Controller)
			{
				OSDevRoundsDone(TEXT("no game instance or player"));
				return;
			}
			OSDevRoundsMenu(Instance);
			OSDevReport(*GLog, TEXT("ROUNDS back to the main menu"));
			UFGBlueprintFunctionLibrary::TravelToMainMenu(Controller);
		}), 16.0f, false);
	}

	/** What the hook-up test's status screens showed, looked at once a second: the highest and the sum of the flows per minute. */
	struct FOSDevScreenSeen
	{
		int32 PeakIn = 0;
		int32 PeakOut = 0;
		double SumIn = 0.0;
		double SumOut = 0.0;
	};
	TMap<TWeakObjectPtr<AOSStatusScreen>, FOSDevScreenSeen> GOSDevScreensSeen;

	/** A status screen on every freight and fluid base here, made without the build gun: each must find its base by its place. */
	void OSDevAddScreens(UWorld* World)
	{
		GOSDevScreensSeen.Reset();
		UClass* Class = LoadClass<AFGBuildable>(nullptr, TEXT("/OpenStations/Buildable/Pieces/Build_OS_Screen.Build_OS_Screen_C"));
		AFGBuildableSubsystem* Buildables = AFGBuildableSubsystem::Get(World);
		int32 Wanted = 0, Made = 0;
		TArray<AFGBuildableTrainPlatformCargo*> Bases;
		for (TActorIterator<AFGBuildableTrainPlatformCargo> It(World); It; ++It)
		{
			if (OpenStations::IsOurs(*It))
			{
				Bases.Add(*It);
			}
		}
		for (AFGBuildableTrainPlatformCargo* Base : Bases)
		{
			++Wanted;
			TArray<const FFGAttachmentPoint*> Points;
			Base->GetAttachmentPoints(Points);
			for (const FFGAttachmentPoint* Point : Points)
			{
				if (Class && Buildables && Point && Point->Type == UOSAttach_BaseScreenSlot::StaticClass())
				{
					const FTransform At(Base->GetActorRotation(), (Point->RelativeTransform * Base->GetActorTransform()).GetLocation());
					if (AFGBuildable* Screen = Buildables->BeginSpawnBuildable(Class, At))
					{
						Screen->FinishSpawning(At);
						++Made;
					}
				}
			}
		}
		OSDevReport(*GLog, FString::Printf(TEXT("SCREENFLOW %s: %d status screens on %d freight and fluid bases"), Made == Wanted && Made > 0 ? TEXT("PASS") : TEXT("FAIL"), Made, Wanted));
		FTimerHandle Handle;
		World->GetTimerManager().SetTimer(Handle, FTimerDelegate::CreateWeakLambda(World, [World]()
		{
			for (TActorIterator<AOSStatusScreen> It(World); It; ++It)
			{
				FOSDevScreenSeen& Seen = GOSDevScreensSeen.FindOrAdd(*It);
				Seen.PeakIn = FMath::Max(Seen.PeakIn, It->GetData().InPerMinute);
				Seen.PeakOut = FMath::Max(Seen.PeakOut, It->GetData().OutPerMinute);
				Seen.SumIn += It->GetData().InPerMinute;
				Seen.SumOut += It->GetData().OutPerMinute;
			}
		}), 1.0f, true);
	}

	/** What the belts and pipes of a base did over a phase of the hook-up test, from their far ends and its stock. */
	struct FOSDevBaseFlow
	{
		double FromSources = 0.0;
		double ToSinks = 0.0;
		double StockChange = 0.0;
	};

	/**
	 * SCREENFLOW lines, after a phase of a minute: each screen's flow against what its belts and pipes moved. An input's cargo runs
	 * straight through to the outputs, so both show in both phases (dev197). Belts: Out is what arrived in the sinks (known in phase 2),
	 * In is what left the sources, less what is still on the belts, and In minus Out is how the stock changed. What the test puts into
	 * the bases, and its splitting and sorting there, must not show. Pipes: the flow of the moment, long over by the end, so its sum
	 * over the phase: In against what left the sources, In minus Out against the stock.
	 */
	void OSDevCheckScreenFlow(UWorld* World, const bool bIn, const TMap<AActor*, FOSDevBaseFlow>& Flows)
	{
		int32 Checked = 0, Passed = 0;
		for (TActorIterator<AOSStatusScreen> It(World); It; ++It)
		{
			const FOSDevBaseFlow* Flow = Flows.Find(It->GetBase());
			if (!Flow)
			{
				continue;
			}
			++Checked;
			const FOSScreenData& Data = It->GetData();
			const FOSDevScreenSeen Seen = GOSDevScreensSeen.FindRef(*It);
			bool bPass = false;
			if (Data.bFluid)
			{
				const double Balance = (Seen.SumIn - Seen.SumOut) / 60.0 - Flow->StockChange / 1000.0;
				bPass = FMath::Abs(Balance) <= 5.0 && (bIn ? Flow->FromSources > 1.0 && FMath::Abs(Seen.SumIn / 60.0 - Flow->FromSources) <= Flow->FromSources * 0.1
					: Flow->ToSinks > 1.0 && Seen.SumOut / 60.0 > Flow->ToSinks * 0.95);
			}
			else
			{
				const double Balance = Data.InPerMinute - Data.OutPerMinute - Flow->StockChange;
				bPass = FMath::Abs(Balance) <= 8.0 && (bIn ? Data.InPerMinute > Flow->FromSources * 0.75 && Data.InPerMinute < Flow->FromSources * 1.1
					: Flow->ToSinks > 0.0 && FMath::Abs(Data.OutPerMinute - Flow->ToSinks) <= FMath::Max(4.0, Flow->ToSinks * 0.05));
			}
			Passed += bPass ? 1 : 0;
			OSDevReport(*GLog, FString::Printf(TEXT("SCREENFLOW %s: %s, %s: from sources %.1f, to sinks %.1f, stock %+.0f; shows in %d out %d per min, peaks in %d out %d, sums in %.1f out %.1f"),
				bPass ? TEXT("PASS") : TEXT("FAIL"), *GetNameSafe(It->GetBase()), bIn ? TEXT("inputs") : TEXT("outputs"), Flow->FromSources, Flow->ToSinks, Flow->StockChange,
				Data.InPerMinute, Data.OutPerMinute, Seen.PeakIn, Seen.PeakOut, Seen.SumIn / 60.0, Seen.SumOut / 60.0));
		}
		OSDevReport(*GLog, FString::Printf(TEXT("SCREENFLOW %s: %s, %d of %d screens right"), Checked > 0 && Passed == Checked ? TEXT("PASS") : TEXT("FAIL"),
			bIn ? TEXT("inputs") : TEXT("outputs"), Passed, Checked));
		GOSDevScreensSeen.Reset();
	}

	/**
	 * What a player can do inside a platform's window: split a stack, move one to the far end, sort. The first and the last raise
	 * the inventory's events without another inventory, like the belts; SCREENFLOW's belt numbers show whether the screen counts them.
	 */
	void OSDevRearrange(AFGBuildableTrainPlatformCargo* Cargo)
	{
		UFGInventoryComponent* Inventory = Cargo->GetInventory();
		auto Used = [Inventory]()
		{
			FString Slots;
			for (int32 Index = 0; Index < Inventory->GetSizeLinear(); ++Index)
			{
				FInventoryStack Stack;
				if (Inventory->GetStackFromIndex(Index, Stack) && Stack.HasItems())
				{
					Slots += FString::Printf(TEXT(" %d:%d"), Index, Stack.NumItems);
				}
			}
			return Slots;
		};
		const int32 Last = Inventory->GetSizeLinear() - 1;
		const FString Before = Used();
		Inventory->SplitStackAtIdx(0, 40);
		const FString Split = Used();
		UFGInventoryLibrary::MoveInventoryItem(Inventory, 0, Inventory, Last);
		const FString Moved = Used();
		Inventory->SortInventory();
		const FString Sorted = Used();
		OSDevReport(*GLog, FString::Printf(TEXT("SCREENFLOW %s: rearranged %s:%s | split%s | moved%s | sorted%s"),
			Split != Before && Moved != Split && Sorted != Moved ? TEXT("PASS") : TEXT("FAIL"), *Cargo->GetName(), *Before, *Split, *Moved, *Sorted));
	}

	void OSDevPortHookup(UWorld* World)
	{
		OSDevUnlockTrains(World, *GLog);
		OSDevUnlockRecipes(World, { TEXT("/Game/FactoryGame/Recipes/Buildings/Recipe_ConveyorBeltMk1.Recipe_ConveyorBeltMk1_C"),
			TEXT("/Game/FactoryGame/Recipes/Buildings/Recipe_ConveyorLiftMk1.Recipe_ConveyorLiftMk1_C"), TEXT("/Game/FactoryGame/Recipes/Buildings/Recipe_Pipeline.Recipe_Pipeline_C") });
		FTimerHandle Handle;
		World->GetTimerManager().SetTimer(Handle, FTimerDelegate::CreateWeakLambda(World, [World]()
		{
			AFGCharacterPlayer* Player = OSDevFirstPlayer(World);
			if (!Player)
			{
				OSDevReport(*GLog, TEXT("HOOKUP FAIL: no player"));
				UE_LOG(LogOpenStations, Log, TEXT("OPENSTATIONS HOOKUP DONE"));
				return;
			}
			if (AFGTimeOfDaySubsystem* Time = AFGTimeOfDaySubsystem::Get(World))
			{
				Time->SetDaySeconds(39600.0f);
			}
			const FVector Origin(-81600.0, 217477.0, 11492.0);
			OSDevSpawnPortVariantPad(World, Origin);
			Player->TeleportTo(Origin + FVector(4000.0, 4000.0, 300.0), FRotator::ZeroRotator);
			TSharedRef<FOSDevPlan> Plan = MakeShared<FOSDevPlan>();
			TSharedRef<TArray<AFGBuildable*>> Bases = OSDevAddPortVariantSteps(World, Plan, Origin, TEXT("HOOKUP"));
			Plan->OnFinished = [World, Bases, Origin](const TArray<FOSDevShot>&)
			{
				OSDevOpenPortVariantPads(World, *Bases, TEXT("HOOKUP"));
				UClass* Container = OSDevHookupClass(TEXT("/Game/FactoryGame/Buildable/Factory/StorageContainerMk1/Build_StorageContainerMk1.Build_StorageContainerMk1_C"));
				UClass* Tank = OSDevHookupClass(TEXT("/Game/FactoryGame/Buildable/Factory/StorageTank/Build_PipeStorageTank.Build_PipeStorageTank_C"));
				AFGBuildableSubsystem* Buildables = AFGBuildableSubsystem::Get(World);
				TSharedRef<TArray<FOSDevHookup>> Hookups = MakeShared<TArray<FOSDevHookup>>();
				TSharedRef<FOSDevPlan> Hooks = MakeShared<FOSDevPlan>();
				for (AFGBuildable* Base : *Bases)
				{
					const TArray<USceneComponent*> BasePorts = OSDevCargoPorts(Base);
					for (USceneComponent* Port : BasePorts)
					{
						// The port's place along the base (by local X, then height): spreads the far ends so they never overlap.
						const FVector Mine = Base->GetActorTransform().InverseTransformPosition(Port->GetComponentLocation());
						int32 Rank = 0;
						for (const USceneComponent* Other : BasePorts)
						{
							const FVector Theirs = Base->GetActorTransform().InverseTransformPosition(Other->GetComponentLocation());
							const bool bSameX = FMath::Abs(Theirs.X - Mine.X) <= 1.0;
							Rank += Theirs.X < Mine.X - 1.0 || (bSameX && Theirs.Z < Mine.Z - 1.0) ? 1 : 0;
							// Two ports in a row across the base (FluidBelow): the far end of the one behind (lower Y) goes further
							// from the base's middle, or its pipe runs under the other port and blocks the look at it (to dev170).
							Rank += bSameX && FMath::Abs(Theirs.Z - Mine.Z) <= 1.0 && (Mine.X > 0.0 ? Theirs.Y > Mine.Y + 1.0 : Theirs.Y < Mine.Y - 1.0) ? 1 : 0;
						}
						FOSDevHookup& Hookup = Hookups->AddDefaulted_GetRef();
						Hookup.Base = Base;
						Hookup.Port = Port;
						Hookup.Label = FString::Printf(TEXT("%s.%s"), *Base->GetClass()->GetName(), *Port->GetName());
						Hookup.bPipe = Cast<UFGPipeConnectionComponentBase>(Port) != nullptr;
						Hookup.bInput = Hookup.bPipe ? Cast<UFGPipeConnectionComponent>(Port) && Cast<UFGPipeConnectionComponent>(Port)->GetPipeConnectionType() == EPipeConnectionType::PCT_CONSUMER
							: Cast<UFGFactoryConnectionComponent>(Port)->GetDirection() == EFactoryConnectionDirection::FCD_INPUT;
						const FVector P = Port->GetComponentLocation();
						const FVector F = Port->GetForwardVector();
						Hookup.bVertical = FMath::Abs(F.Z) > 0.7;
						// The far end, its connection facing back toward the run. Sideways ports: 18 m out, fanned 6 m apart along the
						// base (a storage container is ~5 m wide: dev95's 8 m runs side by side overlapped and snapped to the wrong
						// containers). Ports facing up or down: 6, 14, 22 or 30 m along the facing, 2.5 m out to the deck side (+Y,
						// away from the track), so the far ends stack instead of overlapping.
						const FVector Out = Base->GetActorRightVector();
						const FVector Along = Base->GetActorForwardVector();
						// Vertical ports (dev97: the stacked far ends blocked the first click's ray, and a lift's top can't reach a
						// container beside it anyway): a pipe runs 6 m along the facing and out to a buffer 8 m + 6 m per rank to
						// the deck side; a lift goes 6 m along the facing, its top is joined by the test to a container 12 m +
						// 7 m per rank out (plumbing only: what is tested is the station's end).
						const FVector LiftTop = P + F * 600.0;
						// A pipe input facing down takes its source tank 3 m ABOVE the port, not 6 m below it: nothing pushes fluid up
						// into the station (dev104: FluidUnder/FluidBelow inputs connected, but the tanks below only filled up).
						const bool bSourceAbove = Hookup.bVertical && Hookup.bPipe && Hookup.bInput && F.Z < 0.0;
						// Sideways: 10 m out (18 m to dev104, into the next row). Vertical pipes: tanks 8 m out, fanned 6 m apart along
						// the base (they were 8-26 m out in a stack; the up row's reached the over row's stands, dev104).
						// 9 m apart for sideways pipe tanks (6 m to dev105: Fluid_C's four buffers stood almost touching).
						const FVector Fan = Along * ((Rank - 1.5) * (Hookup.bPipe && !Hookup.bVertical ? 900.0 : 600.0));
						// Lifts at up-facing ports: containers 9 m out, fanned 7 m apart along the base (dev119: stacked 12-33 m out,
						// the Up row's reached the over-track row 24 m away and blocked its looks at the roof ports).
						const bool bUpLiftFarEnd = Hookup.bVertical && !Hookup.bPipe && F.Z > 0.0;
						const FVector C = !Hookup.bVertical ? P + F * 1000.0 + Fan
							: bSourceAbove ? P + FVector(0.0, 0.0, 300.0) + Out * 800.0 + Fan
							: Hookup.bPipe ? P + F * 600.0 + Out * 800.0 + Fan
							: bUpLiftFarEnd ? LiftTop + Out * 900.0 + Along * ((Rank - 1.5) * 700.0)
							: LiftTop + Out * (1200.0 + Rank * 700.0);
						const FVector Facing = Hookup.bVertical ? -Out : -F;
						// Container: the station's inputs take from its Output1 (local (0, 400, 100), facing +Y), its outputs give
						// to Input0 ((0, -400, 100), facing -Y); buffer: ConnectionAny0 ((0, 200, 175), facing +Y).
						const bool bUseOutput = Hookup.bPipe || Hookup.bInput;
						const FVector Local = Hookup.bPipe ? FVector(0.0, 200.0, 175.0) : (bUseOutput ? FVector(0.0, 400.0, 100.0) : FVector(0.0, -400.0, 100.0));
						const double Yaw = FMath::RadiansToDegrees(FMath::Atan2(Facing.Y, Facing.X)) + (bUseOutput ? -90.0 : 90.0);
						const FRotator Rotation(0.0, Yaw, 0.0);
						const FTransform Transform(Rotation, C - Rotation.RotateVector(Local));
						// Spawned right before this port's hookup (dev98/99: far ends and lift targets spawned up front blocked later
						// ports' aims).
						UClass* FarClass = Hookup.bPipe ? Tank : Container;
						// Where the player stands: in front of a sideways port, or beside a vertical one on the deck side (dev95 stood
						// over the track and aimed at it); for the far end, beside it.
						// Vertical ports: 4 m straight along the facing (a little to the deck side), looking at the port.
						// Lifts at up-facing ports: 3.5 m up and 3.5 m out to the deck side, looking down at the port's hole. The up-facing
						// ports stand in one row along the base (pairs 2.3 m apart), so a look across the row crosses no neighbour.
						// dev116: straight above, the lift going up from the hole hit the player (FGCDEncroachingPlayer); dev117/118:
						// stands along the row looked through the neighbouring port's hole or lift.
						const bool bLiftUp = Hookup.bVertical && !Hookup.bPipe && F.Z > 0.0;
						const FVector Stand = bLiftUp ? P + F * 350.0 + Out * 350.0
							: P + F * 400.0 + (Hookup.bVertical ? FVector::ZeroVector : FVector(0.0, 0.0, 200.0));
						if (Hookup.bVertical)
						{
							// What a player looking straight at the port from 3 m hits: the build gun snaps only from a hit on the base
							// (dev98: aims at up-facing ports went on to the pad below).
							FHitResult Hit;
							FCollisionQueryParams TraceParams(TEXT("OSDevHookupTrace"), true);
							const bool bHit = World->LineTraceSingleByChannel(Hit, P + F * 300.0, P - F * 300.0, ECC_Visibility, TraceParams);
							OSDevReport(*GLog, FString::Printf(TEXT("HOOKUP %s: straight at the port from 3 m hits %s"), *Hookup.Label,
								bHit ? *FString::Printf(TEXT("%s.%s at %.0f cm past the port"), *GetNameSafe(Hit.GetActor()), *GetNameSafe(Hit.GetComponent()), FVector::DotProduct(P - Hit.ImpactPoint, F))
								: TEXT("nothing within 3 m past it")));
						}
						const FVector FarStand = Hookup.bVertical ? (Hookup.bPipe ? C - F * 300.0 + Out * 700.0 : LiftTop - Out * 600.0) : Stand;
						// The second click: the buffer or container's connection, or (lifts) a target block beside the lift's top: the
						// lift's height step needs a hit (dev98: aimed at the open air, FGCDInvalidAimLocation).
						FVector FarAim = C;
						const FTransform TargetTransform(Base->GetActorRotation(), LiftTop + Out * 600.0 - FVector(0.0, 0.0, 50.0));
						if (Hookup.bVertical && !Hookup.bPipe)
						{
							FarAim = LiftTop + Out * 200.0 - FVector(0.0, 0.0, 50.0);   // the middle of the target block's near face
						}
						const int32 Index = Hookups->Num() - 1;
						const TCHAR* RecipePath = Hookup.bPipe ? TEXT("/Game/FactoryGame/Recipes/Buildings/Recipe_Pipeline.Recipe_Pipeline_C")
							: Hookup.bVertical ? TEXT("/Game/FactoryGame/Recipes/Buildings/Recipe_ConveyorLiftMk1.Recipe_ConveyorLiftMk1_C")
							: TEXT("/Game/FactoryGame/Recipes/Buildings/Recipe_ConveyorBeltMk1.Recipe_ConveyorBeltMk1_C");
						const bool bLift = Hookup.bVertical && !Hookup.bPipe;
						Hooks->Steps.Add([World, Hookups, Index, P, FarAim, Stand, FarStand, RecipePath, bLift, Buildables, FarClass, Transform, TargetTransform](TFunction<void()> Next)
						{
							FOSDevHookup& H = (*Hookups)[Index];
							if (Buildables && FarClass)
							{
								if (AFGBuildable* Far = Buildables->BeginSpawnBuildable(FarClass, Transform))
								{
									Far->FinishSpawning(Transform);
									H.Far = Far;
								}
							}
							TSharedRef<TWeakObjectPtr<AActor>> Target = MakeShared<TWeakObjectPtr<AActor>>();
							UClass* Foundation = bLift ? LoadClass<AFGBuildable>(nullptr, TEXT("/Game/FactoryGame/Buildable/Building/Foundation/Build_Foundation_8x1_01.Build_Foundation_8x1_01_C")) : nullptr;
							if (AFGBuildable* Block = Buildables && Foundation ? Buildables->BeginSpawnBuildable(Foundation, TargetTransform) : nullptr)
							{
								Block->FinishSpawning(TargetTransform);
								*Target = Block;
							}
							TArray<FOSDevClick> Clicks;
							FOSDevClick First{ Stand, P, H.Base };
							if (bLift)
							{
								// Lifts reach a vertical belt port through its floor hole (AOSPortHole): aim at the hole's middle.
								for (TActorIterator<AOSPortHole> It(World); It; ++It)
								{
									if (It->GetPort() == H.Port.Get())
									{
										First.Point = It->GetActorLocation();
										First.Expected = *It;
										break;
									}
								}
								OSDevReport(*GLog, FString::Printf(TEXT("HOOKUP %s: port hole %s"), *H.Label,
									First.Expected.Get() != H.Base.Get() ? *GetNameSafe(First.Expected.Get()) : TEXT("NONE")));
							}
							First.bCheckSnap = true;
							First.SnapTo = P;
							First.bCameraOnStand = H.bVertical;
							Clicks.Add(First);
							Clicks.Add({ FarStand, FarAim, bLift ? TWeakObjectPtr<AActor>() : TWeakObjectPtr<AActor>(H.Far.Get()) });
							OSDevGunClicks(World, LoadClass<UFGRecipe>(nullptr, RecipePath), H.Label, MoveTemp(Clicks), [Hookups, Index, Next, Target](AFGBuildable* Built)
							{
								if (Target->IsValid())
								{
									Target->Get()->Destroy();   // the lift's height target: done with it
								}
								FOSDevHookup& Done = (*Hookups)[Index];
								Done.Built = Built;
								Done.bPortConnected = Built && Done.Port.IsValid() && OSDevPortPartner(Done.Port.Get()) == Built;
								if (Built && Done.Far.IsValid())
								{
									// The far end: snapped to the container/buffer, or (belts) joined by the test.
									bool bSnapped = false;
									UFGFactoryConnectionComponent* OpenEnd = nullptr;
									if (const AFGBuildableConveyorBase* Conveyor = Cast<AFGBuildableConveyorBase>(Built))
									{
										for (UFGFactoryConnectionComponent* End : { Conveyor->GetConnection0(), Conveyor->GetConnection1() })
										{
											bSnapped |= End && End->IsConnected() && End->GetConnection()->GetOwner() == Done.Far.Get();
											if (End && !End->IsConnected())
											{
												OpenEnd = End;
											}
										}
										if (!bSnapped && OpenEnd)
										{
											TInlineComponentArray<UFGFactoryConnectionComponent*> FarEnds(Done.Far.Get());
											for (UFGFactoryConnectionComponent* FarEnd : FarEnds)
											{
												if (!FarEnd->IsConnected() && FarEnd->GetDirection() != OpenEnd->GetDirection())
												{
													OpenEnd->SetConnection(FarEnd);
													Done.FarEnd = TEXT("joined by the test");
													break;
												}
											}
										}
									}
									else if (const AFGBuildablePipeline* Pipe = Cast<AFGBuildablePipeline>(Built))
									{
										for (UFGPipeConnectionComponent* End : { Pipe->GetPipeConnection0(), Pipe->GetPipeConnection1() })
										{
											bSnapped |= End && End->IsConnected() && End->GetConnection() && End->GetConnection()->GetOwner() == Done.Far.Get();
										}
									}
									if (bSnapped)
									{
										Done.FarEnd = TEXT("snapped");
									}
									else if (Done.FarEnd == TEXT("-"))
									{
										Done.FarEnd = TEXT("OPEN");
									}
								}
								Next();
							});
						});
					}
				}
				Hooks->OnFinished = [World, Hookups, Bases, Origin](const TArray<FOSDevShot>&)
				{
					// The player hovers over the middle of the layout while the flow is measured: the rows span ~216 m since dev105,
					// and the row farthest from where the last hookup left the player never moved fluid (dev105/106/108 Fluid_C,
					// dev107 reversed: FluidUnderSide), while every row near the player did. The game's own behaviour, not the
					// stations': dev110's plain buffer-pipe-buffer pairs 253 m from the player lost their fill the same way.
					if (APlayerController* PC = World->GetFirstPlayerController(); PC && PC->GetPawn())
					{
						const FVector Middle = Origin + FVector(2000.0, -3000.0 + 3.0 * OSDevPortVariantRowPitch, 2500.0);
						PC->GetPawn()->TeleportTo(Middle, FRotator(-60.0, 90.0, 0.0));
						OSDevReport(*GLog, FString::Printf(TEXT("HOOKUP flow: player held at %s (over the middle row)"), *OSDevVec(PC->GetPawn()->GetActorLocation())));
					}
					// Every building powered (the showcase's no-power cheat; a fluid platform pumps only with power: dev96's
					// fluid outputs never moved), put back at the end.
					AFGGameState* GameState = World->GetGameState<AFGGameState>();
					const bool bCheatBefore = GameState && GameState->GetCheatNoPower();
					if (GameState)
					{
						GameState->SetCheatNoPower(true);
					}
					OSDevAddScreens(World);
					// Flow, phase 1: inputs. Bases in load mode; every input's source filled.
					UClass* Plate = LoadClass<UFGItemDescriptor>(nullptr, TEXT("/Game/FactoryGame/Resource/Parts/SteelPlate/Desc_SteelPlate.Desc_SteelPlate_C"));
					UClass* Water = LoadClass<UFGItemDescriptor>(nullptr, TEXT("/Game/FactoryGame/Resource/RawResources/Water/Desc_Water.Desc_Water_C"));
					AFGPipeSubsystem* Pipes = AFGPipeSubsystem::Get(World);
					for (FOSDevHookup& H : *Hookups)
					{
						if (AFGBuildableTrainPlatformCargo* Cargo = Cast<AFGBuildableTrainPlatformCargo>(H.Base.Get()))
						{
							Cargo->SetIsInLoadMode(true);
						}
						if (!H.bInput || !H.Far.IsValid())
						{
							continue;
						}
						if (AFGBuildableStorage* Storage = Cast<AFGBuildableStorage>(H.Far.Get()))
						{
							Storage->GetStorageInventory()->AddStack(FInventoryStack(100, Plate), true);
						}
						else if (AFGBuildablePipeReservoir* Tank = Cast<AFGBuildablePipeReservoir>(H.Far.Get()))
						{
							// The fluid type belongs to the pipe network: set it there, then fill the buffer's fluid box.
							TArray<UFGPipeConnectionComponent*> Ends = Tank->GetPipeConnections();
							AFGPipeNetwork* Network = Pipes && Ends.Num() > 0 && Ends[0] ? Pipes->FindPipeNetwork(Ends[0]->GetPipeNetworkID()) : nullptr;
							if (Network)
							{
								Network->TrySetFluidDescriptor(Water);
							}
							if (FFluidBox* Box = Tank->GetFluidBox())
							{
								Box->Content = FMath::Min(Box->MaxContent, 50.0f);
								H.FlowAtFill = Box->Content;
							}
						}
					}
					// A buffer filled in code shows its content only once the pipe simulation has run (dev95 read 0 right after).
					FTimerHandle Settle;
					World->GetTimerManager().SetTimer(Settle, FTimerDelegate::CreateWeakLambda(World, [Hookups]()
					{
						for (FOSDevHookup& H : *Hookups)
						{
							AFGBuildableTrainPlatformCargo* Cargo = Cast<AFGBuildableTrainPlatformCargo>(H.Base.Get());
							H.StationBefore = Cargo ? OSDevInventoryAmount(Cargo->GetInventory()) : -1.0;
							if (H.bInput && H.Far.IsValid())
							{
								H.FlowBefore = OSDevHookupAmount(H.Far.Get());
							}
							// Pipes: which network each end is on, and its fluid (dev105: Fluid_C's four connected, but its sources read 0
							// after the fill and nothing flowed either way).
							if (const AFGBuildablePipeReservoir* Tank = H.bPipe ? Cast<AFGBuildablePipeReservoir>(H.Far.Get()) : nullptr)
							{
								AFGPipeSubsystem* PipeSystem = AFGPipeSubsystem::GetPipeSubsystem(Tank->GetWorld());
								FString Ends;
								for (const UFGPipeConnectionComponent* End : const_cast<AFGBuildablePipeReservoir*>(Tank)->GetPipeConnections())
								{
									const int32 Id = End ? End->GetPipeNetworkID() : -1;
									AFGPipeNetwork* Net = PipeSystem && End ? PipeSystem->FindPipeNetwork(Id) : nullptr;
									Ends += FString::Printf(TEXT(" [%s net %d %s, connected %d]"), *GetNameSafe(End), Id,
										Net ? *GetNameSafe(Net->GetFluidDescriptor().Get()) : TEXT("-"), End && End->IsConnected() ? 1 : 0);
								}
								const UFGPipeConnectionComponentBase* Port = Cast<UFGPipeConnectionComponentBase>(H.Port.Get());
								const UFGPipeConnectionComponent* PortPipe = Cast<UFGPipeConnectionComponent>(Port);
								OSDevReport(*GLog, FString::Printf(TEXT("HOOKUP %s: tank %s at %s holds %.1f;%s; port net %d"), *H.Label, *Tank->GetName(),
									*OSDevVec(Tank->GetActorLocation()), OSDevHookupAmount(H.Far.Get()), *Ends, PortPipe ? PortPipe->GetPipeNetworkID() : -1));
							}
						}
					}), 3.0f, false);
					FTimerHandle InputWait;
					World->GetTimerManager().SetTimer(InputWait, FTimerDelegate::CreateWeakLambda(World, [World, Hookups, Plate, Water, Bases, bCheatBefore]()
					{
						TMap<AActor*, FOSDevBaseFlow> InFlows;
						for (FOSDevHookup& H : *Hookups)
						{
							AFGBuildableTrainPlatformCargo* InputCargo = Cast<AFGBuildableTrainPlatformCargo>(H.Base.Get());
							if (H.bInput)
							{
								H.StationAfter = InputCargo ? OSDevInventoryAmount(InputCargo->GetInventory()) : -1.0;
								InFlows.FindOrAdd(H.Base.Get()).StockChange = H.StationAfter - H.StationBefore;
							}
							if (H.bInput && H.Far.IsValid())
							{
								H.FlowAfter = OSDevHookupAmount(H.Far.Get());
								InFlows.FindOrAdd(H.Base.Get()).FromSources += (H.bPipe ? H.FlowAtFill : H.FlowBefore) - H.FlowAfter;
							}
							// Phase 2: outputs. Unload mode, the bases' inventories filled.
							if (AFGBuildableTrainPlatformCargo* Cargo = Cast<AFGBuildableTrainPlatformCargo>(H.Base.Get()))
							{
								Cargo->SetIsInLoadMode(false);
							}
						}
						OSDevCheckScreenFlow(World, true, InFlows);
						TSet<AFGBuildable*> Filled;
						for (FOSDevHookup& H : *Hookups)
						{
							AFGBuildableTrainPlatformCargo* Cargo = Cast<AFGBuildableTrainPlatformCargo>(H.Base.Get());
							if (Cargo && !Filled.Contains(Cargo) && Cargo->GetInventory())
							{
								Filled.Add(Cargo);
								Cargo->GetInventory()->AddStack(H.bPipe ? FInventoryStack(50000, Water) : FInventoryStack(200, Plate), true);
								if (!H.bPipe)
								{
									OSDevRearrange(Cargo);
								}
							}
						}
						for (FOSDevHookup& H : *Hookups)
						{
							AFGBuildableTrainPlatformCargo* Cargo = Cast<AFGBuildableTrainPlatformCargo>(H.Base.Get());
							if (!H.bInput)
							{
								H.StationBefore = Cargo ? OSDevInventoryAmount(Cargo->GetInventory()) : -1.0;
							}
							if (!H.bInput && H.Far.IsValid())
							{
								H.FlowBefore = OSDevHookupAmount(H.Far.Get());
							}
						}
						FTimerHandle OutputWait;
						World->GetTimerManager().SetTimer(OutputWait, FTimerDelegate::CreateWeakLambda(World, [World, Hookups, Bases, bCheatBefore]()
						{
							int32 Built = 0, Connected = 0, Flowed = 0;
							TMap<AActor*, FOSDevBaseFlow> OutFlows;
							for (FOSDevHookup& H : *Hookups)
							{
								AFGBuildableTrainPlatformCargo* OutputCargo = Cast<AFGBuildableTrainPlatformCargo>(H.Base.Get());
								if (!H.bInput)
								{
									H.StationAfter = OutputCargo ? OSDevInventoryAmount(OutputCargo->GetInventory()) : -1.0;
									FOSDevBaseFlow& Flow = OutFlows.FindOrAdd(H.Base.Get());
									Flow.StockChange = H.StationAfter - H.StationBefore;
								}
								if (!H.bInput && H.Far.IsValid())
								{
									H.FlowAfter = OSDevHookupAmount(H.Far.Get());
									OutFlows.FindOrAdd(H.Base.Get()).ToSinks += H.FlowAfter - H.FlowBefore;
								}
								const bool bFlow = H.bInput ? H.FlowAfter < H.FlowBefore : H.FlowAfter > H.FlowBefore;
								Built += H.Built.IsValid() ? 1 : 0;
								Connected += H.bPortConnected ? 1 : 0;
								Flowed += H.bPortConnected && bFlow ? 1 : 0;
								OSDevReport(*GLog, FString::Printf(TEXT("HOOKUP %s (%s, %s) %s: %s, port connected %d, far end %s, %s %.1f -> %.1f, station %.0f -> %.0f"), *H.Label,
									H.bPipe ? TEXT("pipe") : H.bVertical ? TEXT("lift") : TEXT("belt"), H.bInput ? TEXT("in") : TEXT("out"),
									H.bPortConnected && bFlow ? TEXT("PASS") : TEXT("FAIL"), H.Built.IsValid() ? *H.Built->GetClass()->GetName() : TEXT("NOT BUILT"),
									H.bPortConnected ? 1 : 0, *H.FarEnd, H.bInput ? TEXT("source") : TEXT("sink"), H.FlowBefore, H.FlowAfter, H.StationBefore, H.StationAfter));
							}
							OSDevCheckScreenFlow(World, false, OutFlows);
							OSDevReport(*GLog, FString::Printf(TEXT("HOOKUP DONE: %d ports, %d built, %d connected to the port, %d with flow"), Hookups->Num(), Built, Connected, Flowed));
							if (AFGGameState* State = World->GetGameState<AFGGameState>())
							{
								State->SetCheatNoPower(bCheatBefore);
							}
							// A look at every variant with its hookups (Hookup_NN): from above on the deck side, and from below for
							// the bases whose ports face down.
							FString Directory;
							if (!FParse::Value(FCommandLine::Get(), TEXT("-OpenStationsShotDir="), Directory))
							{
								Directory = FPaths::ProjectSavedDir() / TEXT("OpenStations");
							}
							TArray<FOSDevShot> Shots;
							for (AFGBuildable* Base : *Bases)
							{
								if (!IsValid(Base))
								{
									continue;
								}
								const FVector Middle = Base->GetActorLocation() + Base->GetActorRightVector() * 600.0;
								FOSDevShot Above;
								Above.Target = Middle;
								Above.EyeOffset = Base->GetActorRightVector() * 3200.0 - Base->GetActorForwardVector() * 2200.0 + FVector(0.0, 0.0, 2600.0);
								Shots.Add(Above);
								const FString Name = Base->GetClass()->GetName();
								if (Name.Contains(TEXT("Below")) || (Name.Contains(TEXT("Under")) && !Name.Contains(TEXT("Side"))))
								{
									FOSDevShot Under;
									Under.Target = Middle - FVector(0.0, 0.0, 800.0);
									Under.EyeOffset = Base->GetActorRightVector() * 2600.0 - Base->GetActorForwardVector() * 1800.0 - FVector(0.0, 0.0, 2400.0);
									Shots.Add(Under);
								}
								if (Name.Contains(TEXT("OverSide")) || Name.Contains(TEXT("UnderSide")))
								{
									// Close, along the wall: two ports with their belts or pipes going into the housings.
									FOSDevShot Close;
									Close.Target = Base->GetActorTransform().TransformPosition(FVector(-450.0, 430.0, Name.Contains(TEXT("Under")) ? -420.0 : 1180.0));
									Close.EyeOffset = Base->GetActorForwardVector() * 450.0 + Base->GetActorRightVector() * 520.0 + FVector(0.0, 0.0, 180.0);
									Shots.Add(Close);
								}
								OSDevReport(*GLog, FString::Printf(TEXT("HOOKUP shot(s) up to %02d: %s"), Shots.Num() - 1, *Name));
							}
							OSDevShoot(World, Shots, Directory, 0, [World, Bases]()
							{
								// The reload round trip's phase 1 (only with -OpenStationsReloadPrep), then done.
								OSDevReloadPrep(World, *Bases, []() { UE_LOG(LogOpenStations, Log, TEXT("OPENSTATIONS HOOKUP DONE")); });
							}, TEXT("Hookup_"), 2.5f);
						}), 60.0f, false);
					}), 60.0f, false);
				};
				OSDevRunPlan(World, Hooks);
			};
			OSDevRunPlan(World, Plan);
		}), 3.0f, false);
	}

	/**
	 * Film runs render natively: no upscaler, 100% screen percentage, no frame generation (the films
	 * looked heavily upscaled otherwise; tests may keep whatever the profile has). Through the game's own options, so its handlers
	 * set the AA method and cvars; each option is read as the type it has (a missing one is left alone). Logs the
	 * resulting cvars and returns a function that puts the previous values back.
	 */
	TFunction<void()> OSDevFilmNativeRendering()
	{
		UFGGameUserSettings* Settings = UFGGameUserSettings::GetFGGameUserSettings();
		if (!Settings)
		{
			OSDevReport(*GLog, TEXT("FILM rendering: no game user settings, left as they are"));
			return []() {};
		}
		struct FWanted { const TCHAR* Key; double Value; };
		static const FWanted Wanted[] = { { TEXT("FG.UpScalingMethod"), 0.0 }, { TEXT("r.ScreenPercentage"), 100.0 }, { TEXT("FG.FrameGeneration"), 0.0 } };
		TArray<TPair<FString, FVariant>> Old;
		TArray<FString> Changes;
		for (const FWanted& Want : Wanted)
		{
			const FVariant Before = Settings->GetOptionValue(Want.Key, FVariant());
			FVariant After;
			switch (Before.GetType())
			{
			case EVariantTypes::Int32: After = FVariant(static_cast<int32>(Want.Value)); Changes.Add(FString::Printf(TEXT("%s %d -> %d"), Want.Key, Before.GetValue<int32>(), After.GetValue<int32>())); break;
			case EVariantTypes::Bool: After = FVariant(Want.Value != 0.0); Changes.Add(FString::Printf(TEXT("%s %d -> %d"), Want.Key, Before.GetValue<bool>() ? 1 : 0, After.GetValue<bool>() ? 1 : 0)); break;
			case EVariantTypes::Float: After = FVariant(static_cast<float>(Want.Value)); Changes.Add(FString::Printf(TEXT("%s %.0f -> %.0f"), Want.Key, Before.GetValue<float>(), After.GetValue<float>())); break;
			default: Changes.Add(FString::Printf(TEXT("%s: no such option (type %d), left alone"), Want.Key, (int32)Before.GetType())); continue;
			}
			Old.Emplace(Want.Key, Before);
			Settings->SetOptionValue(Want.Key, After);
		}
		Settings->ApplyChanges();
		auto Cvar = [](const TCHAR* Name)
		{
			const IConsoleVariable* Var = IConsoleManager::Get().FindConsoleVariable(Name);
			return Var ? Var->GetString() : FString(TEXT("-"));
		};
		OSDevReport(*GLog, FString::Printf(TEXT("FILM rendering: %s; now r.ScreenPercentage %s, r.AntiAliasingMethod %s, r.NGX.DLSS.Enable %s, r.FidelityFX.FSR3.Enabled %s"),
			*FString::Join(Changes, TEXT(", ")), *Cvar(TEXT("r.ScreenPercentage")), *Cvar(TEXT("r.AntiAliasingMethod")), *Cvar(TEXT("r.NGX.DLSS.Enable")),
			*Cvar(TEXT("r.FidelityFX.FSR3.Enabled"))));
		return [Old]()
		{
			if (UFGGameUserSettings* Back = UFGGameUserSettings::GetFGGameUserSettings())
			{
				for (const TPair<FString, FVariant>& Entry : Old)
				{
					Back->SetOptionValue(Entry.Key, Entry.Value);
				}
				Back->ApplyChanges();
				OSDevReport(*GLog, FString::Printf(TEXT("FILM rendering: %d option(s) put back"), Old.Num()));
			}
		};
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
		const TFunction<void()> RestoreRendering = OSDevFilmNativeRendering();
		FTimerHandle Handle;
		World->GetTimerManager().SetTimer(Handle, FTimerDelegate::CreateWeakLambda(World, [World, Directory, RestoreRendering]()
		{
			AFGCharacterPlayer* Player = OSDevFirstPlayer(World);
			if (!Player)
			{
				OSDevReport(*GLog, TEXT("FILM FAIL: no player"));
				RestoreRendering();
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
			// -OpenStationsFilmOver / -OpenStationsFilmUnder: over- or under-track bases (an unloading one, then a loading one;
			// the last only for track slack).
			const bool bOver = FParse::Param(FCommandLine::Get(), TEXT("OpenStationsFilmOver"));
			const bool bUnder = FParse::Param(FCommandLine::Get(), TEXT("OpenStationsFilmUnder"));
			const TCHAR* const Level = bOver ? TEXT("Over") : bUnder ? TEXT("Under") : nullptr;
			const auto Pieces = [Level](const TCHAR* Kind, const TCHAR* Last) -> TArray<FString>
			{
				if (Level)
				{
					return { TEXT("Station"), FString(Kind) + TEXT("Out") + Level, FString(Kind) + TEXT("In") + Level, FString(Kind) + Level };
				}
				return { TEXT("Station"), FString(Kind) + TEXT("Out"), FString(Kind) + TEXT("In"), FString(Kind) + Last };
			};
			const TArray<FString> FreightPieces = Pieces(TEXT("Freight"), TEXT("InBelow")), FluidPieces = Pieces(TEXT("Fluid"), TEXT("InBelow"));
			const TSharedRef<TArray<AFGBuildable*>> Freight = BuildChain(Origin + FVector(0.0, 0.0, 60.0),
				{ *FreightPieces[0], *FreightPieces[1], *FreightPieces[2], *FreightPieces[3] });
			const TSharedRef<TArray<AFGBuildable*>> Fluid = BuildChain(Origin + FVector(0.0, 5000.0, 60.0),
				{ *FluidPieces[0], *FluidPieces[1], *FluidPieces[2], *FluidPieces[3] });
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
			Plan->OnFinished = [World, Directory, Freight, Fluid, bUnder, RestoreRendering](const TArray<FOSDevShot>&)
			{
				if (bUnder)
				{
					OSDevOpenPits(World, *Freight);
					OSDevOpenPits(World, *Fluid);
				}
				OSDevFilmTrain(World, *Freight, Directory, TEXT("freight"), [World, Directory, Fluid, RestoreRendering]()
				{
					OSDevFilmTrain(World, *Fluid, Directory, TEXT("fluid"), [World, RestoreRendering]()
					{
						RestoreRendering();
						// The world with both trains, for the dedicated server tests.
						OSDevSaveIfAsked(World, []() { UE_LOG(LogOpenStations, Log, TEXT("OPENSTATIONS FILM DONE")); });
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
	GOSDevCommands.Add(Console.RegisterConsoleCommand(TEXT("OpenStations.Dev.Train"), TEXT("Open Stations: docks the train standing at one of our stations (loaded test saves)"),
		FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateLambda([](const TArray<FString>&, UWorld* World, FOutputDevice& Ar)
		{
			if (OSDevIsServer(World, Ar)) { OSDevTrainAgain(World); }
		})));
	UE_LOG(LogOpenStations, Log, TEXT("Development commands installed (OpenStations.Dev.*)"));
}

void OpenStations::Dev::OnClientWorldReady(UWorld* World)
{
	if (World && World->GetNetMode() == NM_Client && FParse::Param(FCommandLine::Get(), TEXT("OpenStationsClientWatch")))
	{
		OSDevClientWatch(World);
	}
	if (World && World->IsGameWorld() && !World->IsNetMode(NM_DedicatedServer) && (FParse::Param(FCommandLine::Get(), TEXT("OpenStationsSoundWatch"))
		|| FParse::Param(FCommandLine::Get(), TEXT("OpenStationsDevFilm")) || FParse::Param(FCommandLine::Get(), TEXT("OpenStationsClientWatch"))))
	{
		OSDevSoundWatch(World);
	}
}

namespace
{
	/**
	 * Per-frame docking log (dev builds, any world): after all actors have ticked, i.e. what this frame draws, one
	 * DOCKFRAME line per cargo base with a slide whenever its state changes: the platform's docking status, the docked car's
	 * container (vanilla's visible flag, our bHiddenInGame), the car's own mesh hidden, and the slide's box / car copy.
	 * Shows which frame leaves the car with no container drawn and who catches up when. At most 800 lines per world.
	 */
	void OSDevInstallDockFrameLog(UWorld* World)
	{
		struct FState
		{
			TMap<TWeakObjectPtr<AFGBuildableTrainPlatformCargo>, FString> Last;
			int32 Lines = 0;
		};
		TSharedRef<FState> State = MakeShared<FState>();
		FWorldDelegates::OnWorldPostActorTick.AddLambda([WeakWorld = TWeakObjectPtr<UWorld>(World), State](UWorld* Ticked, ELevelTick, float)
		{
			if (Ticked != WeakWorld.Get() || State->Lines >= 800)
			{
				return;
			}
			for (TActorIterator<AFGBuildableTrainPlatformCargo> It(Ticked); It; ++It)
			{
				const UOSCargoSlideComponent* Slide = It->FindComponentByClass<UOSCargoSlideComponent>();
				if (!Slide)
				{
					continue;
				}
				const AFGFreightWagon* Wagon = Cast<AFGFreightWagon>(It->GetDockedActor());
				FString Car = TEXT("no car");
				if (Wagon)
				{
					const UStaticMeshComponent* Cargo = nullptr;
					for (UActorComponent* Component : Wagon->GetComponents())
					{
						if (Component->GetFName() == AFGFreightWagon::CargoMeshComponentName)
						{
							Cargo = Cast<UStaticMeshComponent>(Component);
						}
					}
					const USkeletalMeshComponent* Body = Wagon->FindComponentByClass<USkeletalMeshComponent>();
					// The car body's world position too (to the cm): a train that jumps shows as a line per frame.
					const FVector At = Body ? Body->GetComponentLocation() : Wagon->GetActorLocation();
					// Render side: a container that is "visible" but has no scene proxy (or a render state about to be rebuilt) is
					// not drawn this frame; the engine can hold a new proxy back until its shaders are ready.
					const UMaterialInterface* Material = Cargo ? Cargo->GetMaterial(0) : nullptr;
					Car = FString::Printf(TEXT("car %s at (%.0f, %.0f, %.0f) cargo vis %d hid %d drawn %d proxy %d dirty %d mesh %s mat %s (%s), car body hid %d"),
						*Wagon->GetName(), At.X, At.Y, At.Z, Cargo && Cargo->GetVisibleFlag() ? 1 : 0, Cargo && Cargo->bHiddenInGame ? 1 : 0,
						Cargo && Cargo->GetVisibleFlag() && !Cargo->bHiddenInGame ? 1 : 0, Cargo && Cargo->SceneProxy ? 1 : 0,
						Cargo && Cargo->IsRenderStateDirty() ? 1 : 0, Cargo ? *GetNameSafe(Cargo->GetStaticMesh()) : TEXT("-"),
						*GetNameSafe(Material), Material ? *Material->GetClass()->GetName() : TEXT("-"), Body && Body->bHiddenInGame ? 1 : 0);
				}
				const FString Line = FString::Printf(TEXT("status %d, %s | %s"), static_cast<int32>(It->GetDockingStatus()), *Car, *Slide->DevVisualState());
				FString& Last = State->Last.FindOrAdd(*It);
				if (Line != Last)
				{
					Last = Line;
					++State->Lines;
					UE_LOG(LogOpenStations, Log, TEXT("[Dev] DOCKFRAME f%llu %s: %s"), static_cast<unsigned long long>(GFrameCounter), *It->GetName(), *Line);
				}
			}
		});
	}
}

void OpenStations::Dev::OnWorldReady(UWorld* World)
{
	if (World && World->GetNetMode() != NM_Client)
	{
		OSDevInstallDockFrameLog(World);
	}
	if (World && World->GetNetMode() != NM_Client && FParse::Param(FCommandLine::Get(), TEXT("OpenStationsDevReloadCheck")))
	{
		// The reload round trip's phase 2: once the loaded save has settled (the bases' next-tick port hole pass included).
		FTimerHandle ReloadHandle;
		World->GetTimerManager().SetTimer(ReloadHandle, FTimerDelegate::CreateWeakLambda(World, [World]() { OSDevReloadCheck(World); }), 40.0f, false);
		UE_LOG(LogOpenStations, Log, TEXT("[Dev] Reload check scheduled in 40 s"));
	}
	if (World && World->GetNetMode() != NM_Client && FParse::Param(FCommandLine::Get(), TEXT("OpenStationsDevRounds")))
	{
		// After the reload check (40 s), which runs in both worlds when its flag is given too.
		++GOSDevRounds.Round;
		FTimerHandle RoundHandle;
		World->GetTimerManager().SetTimer(RoundHandle, FTimerDelegate::CreateWeakLambda(World, [World]() { OSDevRound(World); }), 50.0f, false);
		UE_LOG(LogOpenStations, Log, TEXT("[Dev] World %d: sounds and meshes checked in 50 s"), GOSDevRounds.Round);
	}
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
	const bool bPortLook = FParse::Param(FCommandLine::Get(), TEXT("OpenStationsDevPortLook"));
	const bool bHookup = FParse::Param(FCommandLine::Get(), TEXT("OpenStationsDevPortHookup"));
	const bool bHoloLook = FParse::Param(FCommandLine::Get(), TEXT("OpenStationsDevHoloLook"));
	const bool bIcons = FParse::Param(FCommandLine::Get(), TEXT("OpenStationsDevIcons"));
	const bool bBuildMenu = FParse::Param(FCommandLine::Get(), TEXT("OpenStationsDevBuildMenu"));
	if (!World || World->GetNetMode() == NM_Client
		|| (!bFilm && !bPortLook && !bHookup && !bHoloLook && !bIcons && !bBuildMenu && !FParse::Param(FCommandLine::Get(), TEXT("OpenStationsDevShowcase"))))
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
	World->GetTimerManager().SetTimer(Handle, FTimerDelegate::CreateWeakLambda(World, [World, bFilm, bPortLook, bHookup, bHoloLook, bIcons, bBuildMenu]()
	{
		bFilm ? OSDevWaitForPlayers(World, TEXT("Film"), [World]() { OSDevFilm(World); }) : bPortLook ? OSDevPortLook(World) : bHookup ? OSDevPortHookup(World) : bHoloLook ? OSDevHoloLook(World)
			: bIcons ? OSDevIcons(World) : bBuildMenu ? OSDevBuildMenu(World) : OSDevShowcase(World);
	}), 15.0f, false);
	UE_LOG(LogOpenStations, Log, TEXT("[Dev] %s scheduled in 15 s"), bFilm ? TEXT("Film") : bPortLook ? TEXT("Port look") : bHookup ? TEXT("Port hookup")
		: bHoloLook ? TEXT("Hologram look") : bIcons ? TEXT("Icons") : bBuildMenu ? TEXT("Build menu") : TEXT("Showcase"));
}

#else

void OpenStations::Dev::Install() {}
void OpenStations::Dev::OnWorldReady(UWorld*) {}
void OpenStations::Dev::OnClientWorldReady(UWorld*) {}

#endif
