#include "OSBaseHooks.h"

#include "OSAttachmentPointTypes.h"
#include "OSCargoSlideComponent.h"
#include "OSCraneDrive.h"
#include "OSPieceRegistry.h"
#include "OSPortHole.h"
#include "OSStationPiece.h"
#include "OpenStationsConstants.h"
#include "OpenStationsLog.h"

#include "Buildables/FGBuildable.h"
#include "Buildables/FGBuildableTrainPlatform.h"
#include "Buildables/FGBuildableRailroadStation.h"
#include "Buildables/FGBuildableTrainPlatformCargo.h"
#include "FGClearanceData.h"
#include "FGColoredInstanceMeshProxy.h"
#include "FGFactoryConnectionComponent.h"
#include "Hologram/FGTrainPlatformHologram.h"
#include "Components/TextRenderComponent.h"
#include "FGTextRenderer.h"
#include "Patching/NativeHookManager.h"
#include "TimerManager.h"

namespace
{
	/** Access to AFGBuildable's protected clearance list (no public setter; EditDefaultsOnly). */
	struct FOSBuildableClearanceAccess : AFGBuildable
	{
		static TArray<FFGClearanceData> AFGBuildable::* Clearance() { return &FOSBuildableClearanceAccess::mClearanceData; }
	};

	/** Our one-sided base classes, resolved once (holograms ask every frame). */
	TMap<const UClass*, const OpenStations::FBaseFootprint*> GFootprintByClass;

	/**
	 * Moves a station name screen of one of our bases onto the base's sign board: the same place on the board as on the
	 * vanilla one, at the board's scale. Scaled through the board because the station's Blueprint sets the screen's own
	 * scale right after this. The text (renames, hidden player names) stays the game's.
	 */
	void PlaceOurNameScreen(UFGTextRenderer* Screen)
	{
		const AActor* Owner = Screen ? Screen->GetOwner() : nullptr;
		if (!Owner || !OpenStations::IsOurs(Owner))
		{
			return;
		}
		static const FName BoardName(TEXT("NameSign"));
		TInlineComponentArray<UStaticMeshComponent*> Meshes(Owner);
		UStaticMeshComponent* const* Board = Meshes.FindByPredicate([](const UStaticMeshComponent* Mesh) { return Mesh->GetFName() == BoardName; });
		if (!Board)
		{
			UE_LOG(LogOpenStations, Warning, TEXT("%s has no sign board for its name screen"), *Owner->GetName());
			return;
		}
		if (Screen->GetAttachParent() == *Board)
		{
			return;
		}
		const FVector OnBoard = Screen->GetRelativeLocation() - OpenStations::NameSignCentre;
		Screen->AttachToComponent(*Board, FAttachmentTransformRules::KeepRelativeTransform);
		Screen->SetRelativeLocation(OnBoard);
#if OPENSTATIONS_DEV_COMMANDS
		UE_LOG(LogOpenStations, Log, TEXT("[Dev] Name screen %s of %s at %s on its board"), *Screen->GetName(), *Owner->GetName(), *OnBoard.ToCompactString());
#endif
	}

	/** Dev builds: logs which BeginPlay hook first caught each base class (shows whether a Super call was inlined). */
	void LogBeganPlayHook(const AActor* Base, const TCHAR* Via)
	{
#if OPENSTATIONS_DEV_COMMANDS
		static TSet<FString> Logged;
		const FString Key = FString::Printf(TEXT("%s via %s"), *GetNameSafe(Base->GetClass()), Via);
		if (!Logged.Contains(Key))
		{
			Logged.Add(Key);
			UE_LOG(LogOpenStations, Log, TEXT("BeginPlay hook: %s"), *Key);
		}
#else
		(void)Base;
		(void)Via;
#endif
	}

	const TCHAR* const PortPivotPrefix = TEXT("OS_PortPivot_");

	/**
	 * Lets conveyor lifts snap to our vertical freight ports (Ports Above / Below). A lift's first click
	 * (AFGConveyorLiftHologram::SetHologramLocationAndRotation, CL 520140) finds the nearest port and then drops it when
	 * the port's RELATIVE rotation (USceneComponent::RelativeRotation, +0x160) points within ~25 degrees of up or down,
	 * unless the port belongs to a conveyor attachment. Everything after that reads the port's world facing
	 * (GetConnectorNormal, IsVerticalConnection, CanConnectToConnection), which handles vertical lift ends. So each
	 * vertical belt port moves under a pivot that carries its rotation: the port's relative rotation becomes level and its
	 * world transform stays as it was (lifts never snapped to tilted ones; ports stay vertical).
	 * Pipes connect to vertical ports already (same test) and are left alone. Idempotent; runtime only, nothing saved.
	 */
	void PivotVerticalBeltPorts(AFGBuildableTrainPlatform* Base)
	{
		TInlineComponentArray<UFGFactoryConnectionComponent*> Ports(Base);
		int32 Pivoted = 0;
		for (UFGFactoryConnectionComponent* Port : Ports)
		{
			USceneComponent* Parent = Port ? Port->GetAttachParent() : nullptr;
			if (!Parent || Parent->GetName().StartsWith(PortPivotPrefix)
				|| FMath::Abs(Port->GetRelativeRotation().Vector().Z) < 0.5)
			{
				continue;
			}
			USceneComponent* Pivot = NewObject<USceneComponent>(Base, *FString::Printf(TEXT("%s%s"), PortPivotPrefix, *Port->GetName()));
			Pivot->SetupAttachment(Parent, Port->GetAttachSocketName());
			Pivot->SetRelativeTransform(Port->GetRelativeTransform());
			Pivot->RegisterComponent();
			Port->AttachToComponent(Pivot, FAttachmentTransformRules::KeepWorldTransform);
			Port->SetRelativeTransform(FTransform::Identity);
			++Pivoted;
		}
#if OPENSTATIONS_DEV_COMMANDS
		if (Pivoted > 0)
		{
			UE_LOG(LogOpenStations, Log, TEXT("[Dev] Port pivots: %d vertical belt port(s) on %s"), Pivoted, *Base->GetName());
		}
#endif
	}

	/**
	 * Keeps the hidden vanilla parts of a base out of the build/dismantle outline. UFGOutlineComponent::ShowOutline
	 * (CL 520140) draws a proxy for every UFGColoredInstanceMeshProxy on the actor without looking at its visibility; it
	 * skips only components tagged "OutlineIgnore" and those that block instancing (ShouldBlockInstancing). The vanilla
	 * platform meshes block it, but the station's production indicator doesn't, so every station base outlined that hidden
	 * post floating beside the track. Tags all hidden ones. The visible parts (deck, container) are
	 * plain mesh components, which UpdateOutlineState highlights directly. Idempotent; runtime only, nothing saved.
	 */
	void KeepHiddenPartsOutOfOutline(AFGBuildableTrainPlatform* Base)
	{
		static const FName OutlineIgnore(TEXT("OutlineIgnore"));
		TInlineComponentArray<UFGColoredInstanceMeshProxy*> Proxies(Base);
		int32 Tagged = 0;
		for (UFGColoredInstanceMeshProxy* Proxy : Proxies)
		{
			if (Proxy && (!Proxy->GetVisibleFlag() || Proxy->bHiddenInGame) && !Proxy->ComponentHasTag(OutlineIgnore))
			{
				Proxy->ComponentTags.Add(OutlineIgnore);
				++Tagged;
			}
		}
#if OPENSTATIONS_DEV_COMMANDS
		UE_LOG(LogOpenStations, Log, TEXT("[Dev] Outline: %d hidden part(s) tagged OutlineIgnore on %s"), Tagged, *Base->GetName());
#else
		(void)Tagged;
#endif
	}

	/** Dev builds: logs when the load lock replaced a requested mode. Empty otherwise. */
	void LogLoadLock(const AActor* Base, bool bLocked)
	{
#if OPENSTATIONS_DEV_COMMANDS
		UE_LOG(LogOpenStations, Log, TEXT("Load lock: %s stays %s"), *GetNameSafe(Base), bLocked ? TEXT("loading") : TEXT("unloading"));
#else
		(void)Base;
		(void)bLocked;
#endif
	}

	/** Dev builds: logs a back-to-back snap once per target (the hook runs every frame while aiming). Empty otherwise. */
	void LogBackToBackSnap(const AActor* Hologram, const AActor* Target)
	{
#if OPENSTATIONS_DEV_COMMANDS
		static TWeakObjectPtr<const AActor> LastLogged;
		if (LastLogged.Get() != Target)
		{
			LastLogged = Target;
			UE_LOG(LogOpenStations, Log, TEXT("Back-to-back snap: %s behind %s at %s"), *GetNameSafe(Hologram),
				*GetNameSafe(Target), *Hologram->GetActorLocation().ToString());
		}
#else
		(void)Hologram;
		(void)Target;
#endif
	}
}

/**
 * The platform hologram's snapping is protected. Config/AccessTransformers.ini makes this class a friend of
 * AFGTrainPlatformHologram (SML's AccessTransformers adds the friend line to the generated header at build time), so the
 * plain SML macro can take the method's address. Global namespace on purpose: that is where the friend declaration
 * points. Access structs failed in Shipping: a using-declaration as the template argument (C2440, dev16), and a
 * constexpr member pointer through the derived struct (C1001 internal compiler error in ConvertFunctionPointer, dev16b).
 * Compiled in editor builds too (only installed outside the editor), so the editor step catches mistakes here.
 */
class FOSStationHologramHooks
{
public:
	/** What built this buildable (set by construction only, so null for loaded ones). AFGBuildable keeps it protected;
	 * Config/AccessTransformers.ini befriends this class. */
	static AActor* GetBuildInstigator(const AFGBuildable* Buildable)
	{
		return Buildable ? Buildable->mBuildEffectInstignator.Get() : nullptr;
	}

	/**
	 * Aiming one of our base holograms at one of our bases puts it back to back with that base: 8 m behind its track,
	 * deck facing away (a pair by eye came out 10 m and 6 m apart in showcases #11 and #12). Opposite hands (the station
	 * and the mirrored station) always pair; a station aimed at any base's track-side half, away from its ends, pairs
	 * turned around; everything else chains end to end as in vanilla.
	 * TrySnapToActor, not SetHologramLocationAndRotation: aiming at a platform makes the vanilla snap chain the new one onto
	 * that platform's end, and when it returns true the build gun skips SetHologramLocationAndRotation for the frame
	 * (FGHologram.h). dev16c hooked the latter and showcase #13's pair came out chained, 16 m along the track.
	 * Every train platform hologram (station, cargo, empty) runs this one function; no subclass overrides it.
	 */
	static void InstallBackToBackSnap()
	{
		SUBSCRIBE_METHOD_VIRTUAL(AFGTrainPlatformHologram::TrySnapToActor, GetMutableDefault<AFGTrainPlatformHologram>(),
			[](TCallScope<bool(*)(AFGTrainPlatformHologram*, const FHitResult&)>& Scope, AFGTrainPlatformHologram* Self, const FHitResult& Hit)
			{
				using namespace OpenStations;
				const FBaseFootprint* Mine = BaseHooks::FindFootprint(Self->GetBuildClass());
				const AActor* Target = Mine ? Hit.GetActor() : nullptr;
				const FBaseFootprint* Theirs = Target ? BaseHooks::FindFootprint(Target->GetClass()) : nullptr;
				// Over/under bases have no deck to snap behind: vanilla chaining for them, and nothing snaps behind them.
				if (!Theirs || Mine->Placement != EOSBasePlacement::Side || Theirs->Placement != EOSBasePlacement::Side)
				{
					return;  // vanilla snapping
				}
				const FTransform TargetTransform = Target->GetActorTransform();
				const double TheirDeckSign = Theirs->bDeckOnMinusY ? -1.0 : 1.0;
				FQuat Rotation = TargetTransform.GetRotation();
				if (Theirs->bDeckOnMinusY == Mine->bDeckOnMinusY)
				{
					// Same hand: stations only (a cargo or empty platform must join a station's chain, so one on its own
					// can't be placed), and only aimed at the deck's track-side half, away from the ends (those chain).
					const UClass* Building = Self->GetBuildClass();
					if (!Building || !Building->IsChildOf(AFGBuildableRailroadStation::StaticClass()))
					{
						return;
					}
					const FVector Aim = TargetTransform.InverseTransformPosition(Hit.ImpactPoint);
					if (Aim.Y * TheirDeckSign > BackToBackAimDeckY || FMath::Abs(Aim.X) > BackToBackAimHalfLength)
					{
						return;
					}
					Rotation = Rotation * FQuat(FVector::UpVector, PI);   // turned around: its deck faces away
				}
				Self->SetActorLocationAndRotation(TargetTransform.TransformPosition(FVector(0.0, -TheirDeckSign * PairTrackPitch, 0.0)), Rotation);
				// A pair is two separate stations, never one chain. A vanilla snap on an earlier frame (aiming at a platform's
				// end) can leave its connections set; without this the pair could be built linked (#13's chained pair was).
				Self->mConnectedPlatformComponents[0] = nullptr;
				Self->mConnectedPlatformComponents[1] = nullptr;
				Self->mIsOrientationReversed = false;
				LogBackToBackSnap(Self, Target);  // no #if in here: directives inside a macro's arguments broke dev17
				Scope.Override(true);
			});
	}

	/**
	 * The station's name billboards are created at runtime by Add Component nodes in its Blueprint (their templates
	 * are NODE_AddBP_TextRendererComponent_Default-0/-1) whenever a player comes near, and destroyed when they leave, so
	 * each one is caught at its own BeginPlay. UFGTextRenderer::BeginPlay is private; the friend line is in
	 * Config/AccessTransformers.ini.
	 */
	static void InstallNameScreens()
	{
		SUBSCRIBE_METHOD_VIRTUAL_AFTER(UFGTextRenderer::BeginPlay, GetMutableDefault<UFGTextRenderer>(),
			[](UFGTextRenderer* Self) { PlaceOurNameScreen(Self); });
	}
};

const OpenStations::FBaseFootprint* OpenStations::BaseHooks::FindFootprint(const UClass* Class)
{
	const FBaseFootprint* const* Found = Class ? GFootprintByClass.Find(Class) : nullptr;
	return Found ? *Found : nullptr;
}

void OpenStations::BaseHooks::ApplyBaseFootprints()
{
	for (const FBaseFootprint& Base : OneSidedBases)
	{
		UClass* Class = TSoftClassPtr<AFGBuildable>(FSoftObjectPath(Base.BuildClass)).LoadSynchronous();
		AFGBuildable* Defaults = Class ? Class->GetDefaultObject<AFGBuildable>() : nullptr;
		if (!Defaults)
		{
			UE_LOG(LogOpenStations, Error, TEXT("Could not load %s; it keeps the vanilla clearance"), Base.BuildClass);
			continue;
		}
		// Keep it loaded for good: this map and the CDO edits below must not outlive the class. A base class that no recipe
		// references (the loading/unloading layouts) was otherwise purged by the next garbage collection, leaving dangling
		// pointers here and in OSLayoutModes (dev28 crash: "Assertion failed: mBuildClass" on the first layout build).
		Class->AddToRoot();
		GFootprintByClass.Add(Class, &Base);
		TArray<FFGClearanceData>& Clearance = Defaults->*FOSBuildableClearanceAccess::Clearance();
		if (Base.Placement != EOSBasePlacement::Side)
		{
			// Over/under bases: one box, the 8 m lane, from the pit's floor (or the ground: over, and under without a pit)
			// to the frame's top or the train envelope's.
			FFGClearanceData Lane;
			const bool bOver = Base.Placement == EOSBasePlacement::Over;
			Lane.ClearanceBox = FBox(FVector(-BaseHalfLength, -VerticalHalfWidth, bOver || !Base.bPit ? 0.0 : UnderPitBottom),
				FVector(BaseHalfLength, VerticalHalfWidth, bOver ? OverFrameTop : TrackClearanceHeight));
			Clearance.Reset();
			Clearance.Add(Lane);
			UE_LOG(LogOpenStations, Log, TEXT("%s: clearance lane Y +-%.0f Z %.0f..%.0f (%s track)"), *Class->GetName(), VerticalHalfWidth,
				Lane.ClearanceBox.Min.Z, Lane.ClearanceBox.Max.Z, bOver ? TEXT("over") : TEXT("under"));
			continue;
		}
		// Two boxes: the train envelope over the track, and the deck on one side.
		const double Sign = Base.bDeckOnMinusY ? -1.0 : 1.0;
		const double DeckNear = FMath::Min(Sign * DeckBackEdge, Sign * DeckFarEdge);
		const double DeckFar = FMath::Max(Sign * DeckBackEdge, Sign * DeckFarEdge);
		FFGClearanceData Track;
		Track.ClearanceBox = FBox(FVector(-BaseHalfLength, -DeckBackEdge, 0.0), FVector(BaseHalfLength, DeckBackEdge, TrackClearanceHeight));
		FFGClearanceData Deck;
		Deck.ClearanceBox = FBox(FVector(-BaseHalfLength, DeckNear, 0.0), FVector(BaseHalfLength, DeckFar, Base.DeckClearanceHeight));
		Clearance.Reset();
		Clearance.Add(Track);
		Clearance.Add(Deck);
		if (Base.bNameSign)
		{
			FFGClearanceData NameSign;
			NameSign.ClearanceBox = FBox(FVector(Sign * NameSignClearance.Min.X, Sign * NameSignClearance.Min.Y, NameSignClearance.Min.Z),
				FVector(Sign * NameSignClearance.Max.X, Sign * NameSignClearance.Max.Y, NameSignClearance.Max.Z));
			NameSign.ClearanceBox = FBox(NameSign.ClearanceBox.Min.ComponentMin(NameSign.ClearanceBox.Max), NameSign.ClearanceBox.Min.ComponentMax(NameSign.ClearanceBox.Max));
			Clearance.Add(NameSign);
		}
		UE_LOG(LogOpenStations, Log, TEXT("%s: clearance track Y +-%.0f Z %.0f, deck Y %.0f..%.0f Z %.0f"), *Class->GetName(),
			DeckBackEdge, TrackClearanceHeight, DeckNear, DeckFar, Base.DeckClearanceHeight);
	}
}

/**
 * Dismantling a base also dismantles its gantries and their pieces: a hook on the train platform's
 * GetChildDismantleActors_Implementation, which IFGDismantleInterface (a secondary base of AFGBuildable) declares.
 * It is hooked through the INTERFACE's vtable slot, the one the dismantle gun's call takes (Execute_ -> ProcessEvent ->
 * execGetChildDismantleActors -> `call *0x50` on the interface subobject), and the handler gets the interface subobject:
 * - MSVC (Windows): the slot holds the override itself, which takes `this` as the interface subobject. Hooking it through
 *   the platform's method pointer handed that pointer on typed as the platform: used as one, it read 0x2b0 bytes off
 *   and crashed the moment the dismantle gun aimed at any train platform (a release-candidate test).
 * - Itanium (Linux server, clang): the platform's own method pointer resolves to its PRIMARY vtable (SML: "This
 *   adjustment: 0x0, virtual function table offset: 0x978"), but the interface slot holds the "non-virtual thunk",
 *   which clang emitted as a full copy of the function body (0xae bytes each, the copy reads its field at 0x510 instead
 *   of 0x7c0), not a jump to it. The dismantle path only runs the copy, so that hook never fired: dismantling a base on a
 *   Linux server left its gantries standing (dev50 mpds-linux: DISMANTLE 18 of 25, no hook lines; objdump of
 *   libFactoryServer-FactoryGame-Linux-Shipping.so, CL 520140).
 * The object comes from the interface's own _getUObject (a virtual, so each ABI adjusts it itself), then a checked Cast:
 * a plain downcast assumed only train platform code sits behind the patched address, which identical-code folding
 * (MSVC /OPT:ICF, linker ICF) could in principle break by sharing the body with another class's override. Proven with
 * the plain downcast in dev51 (showcase, Windows and Linux DS: this - platform = 0x2b0 everywhere).
 */
static const AFGBuildableTrainPlatform* PlatformFromDismantleInterface(const IFGDismantleInterface* Interface)
{
	return Interface ? Cast<AFGBuildableTrainPlatform>(Interface->_getUObject()) : nullptr;
}

/** Dev builds: proof for the DISMANTLE check, once per class (the recovered platform must equal the platform's own address). */
static void LogDismantleHookOnce(const void* RawThis, const AFGBuildableTrainPlatform* Self)
{
#if OPENSTATIONS_DEV_COMMANDS
	static TSet<const UClass*> Logged;
	if (!Logged.Contains(Self->GetClass()))
	{
		Logged.Add(Self->GetClass());
		UE_LOG(LogOpenStations, Log, TEXT("[Dev] Dismantle hook: this %p -> platform %p (%s)"), RawThis, Self, *Self->GetName());
	}
#else
	(void)RawThis;
	(void)Self;
#endif
}

void OpenStations::BaseHooks::Install()
{
#if !WITH_EDITOR
	// Dismantle children: hooked through the interface slot, see PlatformFromDismantleInterface. The sample object is the
	// platform default object's interface subobject; the offset is logged for the dev proof (this - platform).
	const IFGDismantleInterface* DismantleSample = GetMutableDefault<AFGBuildableTrainPlatform>();
	UE_LOG(LogOpenStations, Log, TEXT("Dismantle hook: IFGDismantleInterface sits at +0x%x in a train platform"),
		static_cast<int32>(reinterpret_cast<const uint8*>(DismantleSample) - reinterpret_cast<const uint8*>(GetDefault<AFGBuildableTrainPlatform>())));
	SUBSCRIBE_METHOD_VIRTUAL_AFTER(IFGDismantleInterface::GetChildDismantleActors_Implementation, DismantleSample,
		[](const IFGDismantleInterface* Interface, TArray<AActor*>& OutChildren)
		{
			const AFGBuildableTrainPlatform* Self = PlatformFromDismantleInterface(Interface);
			if (!Self)
			{
				return;
			}
			LogDismantleHookOnce(Interface, Self);  // no #if in here: directives inside a macro's arguments broke dev17 and dev49
			if (!OpenStations::IsOurs(Self))
			{
				return;
			}
			const UOSPieceRegistry* Registry = UOSPieceRegistry::Get(Self->GetWorld());
			if (!Registry)
			{
				return;
			}
			TArray<AOSStationPiece*> Sitting;   // the gantry and the status screen
			Registry->GetSittingOn(Self, Sitting);
			for (AOSStationPiece* Piece : Sitting)
			{
				OutChildren.AddUnique(Piece);
				TArray<AOSStationPiece*> Children;
				Registry->GetAllAbove(Piece, Children);
				for (AOSStationPiece* Child : Children)
				{
					OutChildren.AddUnique(Child);
				}
			}
		});

	// Base begin play. The station and cargo classes override BeginPlay; their Super call into the hooked
	// AFGBuildableTrainPlatform::BeginPlay may be inlined in Shipping, and then that hook never runs for them. #15 had
	// every station's name billboards still registered after the hide. So each overriding class gets its own hook.
	// OnBaseBeganPlay is idempotent, so running twice (both hooks firing, as they do for stations and cargo bases) is
	// harmless; its pair completion is claimed once per base.
	SUBSCRIBE_METHOD_VIRTUAL_AFTER(AFGBuildableTrainPlatform::BeginPlay, GetMutableDefault<AFGBuildableTrainPlatform>(),
		[](AFGBuildableTrainPlatform* Self) { OnBaseBeganPlay(Self, TEXT("TrainPlatform")); });
	SUBSCRIBE_METHOD_VIRTUAL_AFTER(AFGBuildableRailroadStation::BeginPlay, GetMutableDefault<AFGBuildableRailroadStation>(),
		[](AFGBuildableRailroadStation* Self) { OnBaseBeganPlay(Self, TEXT("RailroadStation")); });
	SUBSCRIBE_METHOD_VIRTUAL_AFTER(AFGBuildableTrainPlatformCargo::BeginPlay, GetMutableDefault<AFGBuildableTrainPlatformCargo>(),
		[](AFGBuildableTrainPlatformCargo* Self) { OnBaseBeganPlay(Self, TEXT("TrainPlatformCargo")); });
	// Loading-only and unloading-only cargo bases keep their mode: an inputs-only base set to unload would take the cargo
	// off the train with nowhere to send it. The interact panel's toggle reaches this through execSetIsInLoadMode's
	// virtual call; the function is 20 bytes and shares its address with no other export (dumpbin, CL 520140), so the
	// hook sees every call. OnBaseBeganPlay sets the locked mode on load and on build.
	SUBSCRIBE_METHOD_VIRTUAL(AFGBuildableTrainPlatformCargo::SetIsInLoadMode, GetMutableDefault<AFGBuildableTrainPlatformCargo>(),
		[](TCallScope<void(*)(AFGBuildableTrainPlatformCargo*, bool)>& Scope, AFGBuildableTrainPlatformCargo* Self, bool bIsInLoadMode)
		{
			const OpenStations::FBaseFootprint* Base = OpenStations::BaseHooks::FindFootprint(Self->GetClass());
			if (!Base || Base->LoadLock == OpenStations::EOSLoadLock::None)
			{
				return;
			}
			const bool bLocked = Base->LoadLock == OpenStations::EOSLoadLock::Load;
			if (bIsInLoadMode != bLocked)
			{
				LogLoadLock(Self, bLocked);
				Scope(Self, bLocked);
			}
		});
	FOSStationHologramHooks::InstallBackToBackSnap();
	FOSStationHologramHooks::InstallNameScreens();
	UE_LOG(LogOpenStations, Log, TEXT("Installed the train platform hooks (child dismantle, base begin play x3 with pair completion, load lock, back-to-back snap, name screens)"));
#endif
}

void OpenStations::BaseHooks::OnBaseBeganPlay(AFGBuildableTrainPlatform* Self, const TCHAR* Via)
{
	{
		if (!OpenStations::IsOurs(Self))
		{
			return;
		}
		LogBeganPlayHook(Self, Via);
		// Every machine: the gantry slots must exist for the build gun (client holograms) and for link resolution.
		OpenStations::EnsureAttachmentPoints(Self);
		// Every machine (each player's build gun reads its own copy): freight ports above or below take conveyor lifts.
		PivotVerticalBeltPorts(Self);
		// Every machine (the outline is drawn locally; a tag costs nothing on a server): hidden vanilla parts out of the dismantle outline.
		KeepHiddenPartsOutOfOutline(Self);
		// Every machine that renders: the container slides in from the side instead of the hidden vanilla crane; over-track
		// bases hoist it up through a hatch; under-track bases lower the car into their pit.
		const OpenStations::FBaseFootprint* Footprint = OpenStations::BaseHooks::FindFootprint(Self->GetClass());
		const OpenStations::EOSBasePlacement Placement = Footprint ? Footprint->Placement : OpenStations::EOSBasePlacement::Side;
		if (AFGBuildableTrainPlatformCargo* SlideBase = Cast<AFGBuildableTrainPlatformCargo>(Self))
		{
			if (Placement == OpenStations::EOSBasePlacement::Side)
			{
				UOSCargoSlideComponent::AddTo(SlideBase);
				// With a crane gantry, the vanilla crane instead (switched between transfers).
				UOSCraneDrive::AddTo(SlideBase, SlideBase->FindComponentByClass<UOSCargoSlideComponent>());
			}
			else if (Placement == OpenStations::EOSBasePlacement::Over)
			{
				UOSCargoSlideComponent::AddTo(SlideBase, EOSCargoLoaderKind::Over);
			}
			else if (Placement == OpenStations::EOSBasePlacement::Under)
			{
				UOSCargoSlideComponent::AddTo(SlideBase, EOSCargoLoaderKind::Under);
			}
		}
			// The vanilla station's name text sat on its (hidden) building, 20 m up; its Blueprint re-shows it even when
			// the asset hides or shrinks it (showcases #11, #12). Hide it at runtime, every machine, after that has run.
			// These are the Name/Name_back text components; the name screens (UFGTextRenderer) move to the sign board instead.
			Self->GetWorldTimerManager().SetTimerForNextTick(FTimerDelegate::CreateWeakLambda(Self, [Self]()
			{
				TInlineComponentArray<UTextRenderComponent*> Texts(Self);
				for (UTextRenderComponent* Text : Texts)
				{
					Text->SetHiddenInGame(true);
					Text->SetVisibility(false);
				}
			}));
			if (!Self->HasAuthority())
			{
				return;
			}
			// A loading-only or unloading-only base: its locked mode (the setter hook replaces any other value).
			if (AFGBuildableTrainPlatformCargo* Cargo = Cast<AFGBuildableTrainPlatformCargo>(Self))
			{
				const FBaseFootprint* Base = BaseHooks::FindFootprint(Cargo->GetClass());
				if (Base && Base->LoadLock != EOSLoadLock::None)
				{
					Cargo->SetIsInLoadMode(Base->LoadLock == EOSLoadLock::Load);
				}
			}
			// Next tick, so the pieces of a loading save have begun play too.
			Self->GetWorldTimerManager().SetTimerForNextTick(FTimerDelegate::CreateWeakLambda(Self, [Self]()
			{
				// Vertical belt ports: a floor hole each, so conveyor lifts can connect (a loading save keeps its holes).
				AOSPortHole::EnsureFor(Self);
				const UOSPieceRegistry* Registry = UOSPieceRegistry::Get(Self->GetWorld());
				if (!Registry)
				{
					return;
				}
				TArray<AOSStationPiece*> Orphans;
				Registry->GetOrphans(Orphans);
				int32 Adopted = 0;
				for (AOSStationPiece* Piece : Orphans)
				{
					if (Piece->SitsOnBase() && Piece->ResolveAttachment(TEXT("base begun play")))
					{
						++Adopted;
					}
				}
				if (Adopted > 0)
				{
					// Each orphan attaches to whichever base has a slot at its position, not necessarily this one (convert t6
					// read like one Empty base had taken all 256).
					UE_LOG(LogOpenStations, Log, TEXT("%s begun play: %d orphaned piece%s resolved to the bases at their positions"), *Self->GetName(),
						Adopted, Adopted == 1 ? TEXT("") : TEXT("s"));
				}
			}));
			// A freshly built base (not a loaded one) behind a base with a gantry gets the matching gantry,
			// free. A little later, so pieces placed together (a Blueprint) exist first.
			// Once per base: a station or cargo base comes through two of the hooks above (dev38 built two partner gantries
			// and charged twice).
			UOSPieceRegistry* PairRegistry = UOSPieceRegistry::Get(Self->GetWorld());
			APawn* Builder = Cast<APawn>(FOSStationHologramHooks::GetBuildInstigator(Self));
			if (Builder && PairRegistry && PairRegistry->ClaimPairCheck(Self))
			{
				FTimerHandle Unused;
				Self->GetWorldTimerManager().SetTimer(Unused, FTimerDelegate::CreateWeakLambda(Self, [Self, WeakBuilder = TWeakObjectPtr<APawn>(Builder)]()
				{
					if (UOSPieceRegistry* Registry = UOSPieceRegistry::Get(Self->GetWorld()))
					{
						Registry->ReleasePairCheck(Self);
					}
					AOSStationPiece::CompletePair(Self, WeakBuilder.Get(), TEXT("base built"));
				}), 1.0f, false);
			}
	}
}
