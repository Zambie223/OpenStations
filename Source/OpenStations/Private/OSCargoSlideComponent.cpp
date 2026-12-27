#include "OSCargoSlideComponent.h"

#include "OpenStationsLog.h"
#include "OSCargoSlideShared.h"
#include "OSLoaderSounds.h"
#include "OSRuntimeSlice.h"

#include "Buildables/FGBuildableTrainPlatform.h"
#include "Buildables/FGBuildableTrainPlatformCargo.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Misc/ScopeExit.h"
#if OPENSTATIONS_DEV_COMMANDS
#include "Animation/AnimInstance.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#endif
#include "FGFreightWagon.h"
#include "FGGameState.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/GameStateBase.h"
#include "UObject/UnrealType.h"

TFunction<void(UOSCargoSlideComponent*, bool)> UOSCargoSlideComponent::DevOnSlideStart;

using namespace OpenStations::CargoSlide;

namespace
{
	/** The base's own container or tank, as the vanilla crane carries it (hidden on our bases; this name on both kinds). */
	const FName StationCargoName(TEXT("SM_Freight_Cargo"));
	/** At most this long per bare slide; shorter cycles use a quarter of their length. */
	constexpr double MaxSlideSeconds = 2.0;
	/** Margin inside the base's box at the end of a slide in. */
	constexpr double FitMargin = 0.97;
	/** Longest wait after a transfer for vanilla to set the car's container visibility (a safety margin, not measured). */
	constexpr double MaxHandoverSeconds = 1.0;

	// ---- The loader (base frame, cm). The layout was checked offline against the vanilla meshes: the container clears the
	// car, the base's box and the deck all the way, freight and fluid. ----
	/** One way; at most LoaderShare of the cycle (faster then). */
	constexpr double LoaderSeconds = 8.4;
	constexpr double LoaderShare = 0.4;
	/** How far the container goes; further in, the tank would touch the back of its box. */
	constexpr double LoaderTravel = 700.0;
	/** The car's side rails need 58. */
	constexpr double LoaderLift = 64.0;
	/** The arms, over the container's lifting points, so the claws come down on them: the freight container's top clamps
	 * (X 518..591) and the tank's strap lugs (X 416..526). The hanging claws stay above the car's stakes (top Z 501). */
	constexpr double LoaderArmXFreight = 555.0;
	constexpr double LoaderArmXTank = 471.0;
	constexpr double LoaderClawZ = 794.0;
	constexpr double LoaderClawGap = 30.0;   // pivot to container side; the claw mesh reaches 28 in and 26 out
	const FVector LoaderClawScale(1.1, 1.0, 1.3);
	/** The tank's claws hook under its strap lugs (SM_Freight_Fuel, its mesh frame, measured at the claws' X 437..505): a
	 * lug sticks out from the strap (|Y| 243) to |Y| 251.5, underside Z 549 (550-555 further out), top Z 586. The claw
	 * (Loader_Claw, unscaled from its pivot) has its lip's top 140.8 down, reaching 28.4 in (|Y| 14.6..28.4), and the
	 * block above the throat ends 108.5 down. So: the pivot at |Y| 274 puts the lip under the lug's outer 6 cm (and
	 * clear of the far-side stakes, |Y| up to 246), and a longer claw (TankClawScaleZ) brings the lip 2 cm under it,
	 * the block ~18 cm over the lug's top. The arms stay at LoaderClawZ: lower, they would hit the tank's top (Z 775). */
	constexpr double LoaderTankClawY = 274.0;
	constexpr double LoaderTankLugUnderZ = 549.0;
	constexpr double LoaderTankLipGap = 2.0;
	constexpr double LoaderClawLipDepth = 140.8;
	/** The most the arms move sideways for a car that stopped off the middle (room to the doorway's ends: 141 for freight). */
	constexpr double LoaderMaxCarOffset = 140.0;
	/** How far the container is pulled before the traverse: clear of the far-side stakes (their inner faces at 202, the
	 * container's wall at 210 from the car's middle). */
	constexpr double LoaderClearStakes = 60.0;
	/** The shutter: slats hanging in front of the doorway (Z 303..876), raised behind the housing above it. */
	constexpr int32 LoaderSlats = 8;
	constexpr double LoaderSlatHeight = 72.0;
	/** The mesh is one 50 cm plank, X -724..725: 72.5 high to overlap a little, and X +-739 to lap the guides beside the
	 * doorway (cut at X +-726; the bare plank left a sliver open at each side). */
	const FVector LoaderSlatScale(1.02, 1.45, 1.0);
	constexpr double LoaderSlatFirstZ = 302.0;
	constexpr double LoaderSlatTopZ = 877.0;
	constexpr double LoaderSlatY = 391.0;    // their back; the stowed claws come to 392
	/** The door guides: a post at each side of the doorway, from the shutter's back to the box's front face, which stands
	 * back from it (measured at the doorway's edges: freight base Y 406..445, fluid 405..538, its lower part curving in).
	 * Without them one could look in past the shutter's ends. */
	constexpr double LoaderGuideX0 = 728.0, LoaderGuideX1 = 764.0, LoaderGuideY0 = 392.0;
	constexpr double LoaderGuideBackFreight = 448.0, LoaderGuideBackFluid = 545.0;
	constexpr double LoaderGuidePlateX0 = 762.0, LoaderGuidePlateX1 = 772.0;   // fluid: a flat plate over the post's outer side
	const FName LoaderCarMeshName(TEXT("SK_Freight_Wagon"));
	/** A coupler further than this from its resting place (cm) is no slack: MeasureCouplers. Measured: up to 7.8. */
	constexpr double CouplerMaxSlack = 30.0;

	FTransform LoaderSlatTransform(int32 Index, double Open)
	{
		// The strip's length is along X; its width (local Y) goes up and its ribbed top (local Z) faces the track.
		static const FQuat Rotation = FRotationMatrix::MakeFromYZ(FVector::UpVector, FVector(0.0, -1.0, 0.0)).ToQuat();
		const double Z = FMath::Min(LoaderSlatTopZ, LoaderSlatFirstZ + Index * LoaderSlatHeight + Open * (LoaderSlatTopZ - LoaderSlatFirstZ));
		return FTransform(Rotation, FVector(0.0, LoaderSlatY, Z), LoaderSlatScale);
	}

	void LoaderApplyPaint(UPrimitiveComponent* Part, const TArray<float>& Paint)
	{
		for (int32 Index = 0; Part && Index < Paint.Num(); ++Index)
		{
			Part->SetCustomPrimitiveDataFloat(Index, Paint[Index]);
		}
	}

	/** A stand-in lit like the original (vanilla's container casts no shadow: one that did would visibly pop in). */
	void LoaderCopyLighting(const UPrimitiveComponent* From, UPrimitiveComponent* To)
	{
		To->SetCastShadow(From->CastShadow);
		To->SetAffectDynamicIndirectLighting(From->bAffectDynamicIndirectLighting);
		To->SetAffectDistanceFieldLighting(From->bAffectDistanceFieldLighting);
	}

	/** AFGBuildableTrainPlatformCargo keeps these protected (EditDefaultsOnly or Replicated); read by reflection. */
	float ReadFloat(const UObject* Object, const TCHAR* Name)
	{
		const FFloatProperty* Property = FindFProperty<FFloatProperty>(AFGBuildableTrainPlatformCargo::StaticClass(), Name);
		return Property ? Property->GetPropertyValue_InContainer(Object) : -1.0f;
	}

	bool ReadBool(const UObject* Object, const TCHAR* Name, bool bFallback)
	{
		const FBoolProperty* Property = FindFProperty<FBoolProperty>(AFGBuildableTrainPlatformCargo::StaticClass(), Name);
		return Property ? Property->GetPropertyValue_InContainer(Object) : bFallback;
	}

	UStaticMeshComponent* FindCargoMesh(const AFGFreightWagon* Wagon)
	{
		if (!Wagon)
		{
			return nullptr;
		}
		TInlineComponentArray<UStaticMeshComponent*> Meshes(Wagon);
		for (UStaticMeshComponent* Mesh : Meshes)
		{
			if (Mesh && Mesh->GetFName() == AFGFreightWagon::CargoMeshComponentName)
			{
				return Mesh;
			}
		}
		return nullptr;
	}

#if OPENSTATIONS_DEV_COMMANDS
	const TCHAR* StatusName(uint8 Status)
	{
		return Status == static_cast<uint8>(ETrainPlatformDockingStatus::ETPDS_Loading) ? TEXT("loading") : TEXT("unloading");
	}

	constexpr int32 CraneLogMaxDockings = 3;
	constexpr double CraneLogStep = 0.5;
	const FName CraneLogBones[] = { TEXT("clawRail"), TEXT("clawRailTransform"), TEXT("clawBase"), TEXT("cargo"), TEXT("container") };
#endif
}

void UOSCargoSlideComponent::DevCraneLog(float DeltaTime)
{
#if OPENSTATIONS_DEV_COMMANDS
	static const bool bWanted = FParse::Param(FCommandLine::Get(), TEXT("OpenStationsCraneLog"));
	const AFGBuildableTrainPlatformCargo* Base = Cast<AFGBuildableTrainPlatformCargo>(GetOwner());
	if (!bWanted || !Base || CraneLogDockings > CraneLogMaxDockings)
	{
		return;
	}
	USkeletalMeshComponent* Crane = nullptr;
	for (USkeletalMeshComponent* Mesh : TInlineComponentArray<USkeletalMeshComponent*>(Base))
	{
		if (Mesh && Mesh->GetFName() == TEXT("MainMesh_skl"))
		{
			Crane = Mesh;
			break;
		}
	}
	if (!Crane)
	{
		return;
	}
	if (!bCraneLogArmed)
	{
		// Hidden, it would only tick its pose when rendered: keep it animating so the bones move as vanilla's do.
		bCraneLogArmed = true;
		Crane->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
		FString Bones;
		for (int32 Index = 0; Index < Crane->GetNumBones(); ++Index)
		{
			Bones += (Index ? TEXT(" ") : TEXT("")) + Crane->GetBoneName(Index).ToString();
		}
		UE_LOG(LogOpenStations, Log, TEXT("[Dev] CRANE %s: skeleton at %s rot %s, anim %s, %d bones: %s"), *GetNameSafe(Base),
			*Crane->GetRelativeLocation().ToCompactString(), *Crane->GetRelativeRotation().ToCompactString(),
			*GetNameSafe(Crane->GetAnimInstance() ? Crane->GetAnimInstance()->GetClass() : nullptr), Crane->GetNumBones(), *Bones);
	}
	const bool bDocked = Base->GetDockedActor() != nullptr;
	if (bDocked != bCraneLogDocked)
	{
		bCraneLogDocked = bDocked;
		if (bDocked)
		{
			++CraneLogDockings;
			CraneLogClock = 0.0;
			CraneLogNext = 0.0;
		}
		if (CraneLogDockings > CraneLogMaxDockings)
		{
			return;
		}
		UE_LOG(LogOpenStations, Log, TEXT("[Dev] CRANE %s: %s (docking %d)"), *GetNameSafe(Base), bDocked ? TEXT("docked") : TEXT("undocked"),
			CraneLogDockings);
	}
	// From docking until 30 s after it ends (vanilla's sequences run 26.6 s and may outlast the transfer).
	CraneLogClock += DeltaTime;
	if (bDocked)
	{
		CraneLogUntil = CraneLogClock + 30.0;
	}
	if (CraneLogDockings == 0 || CraneLogClock > CraneLogUntil || CraneLogClock < CraneLogNext)
	{
		return;
	}
	CraneLogNext = CraneLogClock + CraneLogStep;
	FString Line;
	for (const FName& Bone : CraneLogBones)
	{
		if (Crane->GetBoneIndex(Bone) == INDEX_NONE)
		{
			Line += FString::Printf(TEXT(" | %s missing"), *Bone.ToString());
			continue;
		}
		const FVector At = Crane->GetBoneLocation(Bone, EBoneSpaces::ComponentSpace);
		const FRotator Turn = Crane->GetBoneQuaternion(Bone, EBoneSpaces::ComponentSpace).Rotator();
		Line += FString::Printf(TEXT(" | %s %.0f %.0f %.0f r%.0f %.0f %.0f"), *Bone.ToString(), At.X, At.Y, At.Z, Turn.Pitch, Turn.Yaw, Turn.Roll);
	}
	UE_LOG(LogOpenStations, Log, TEXT("[Dev] CRANE %s d%d t=%.1f status %d%s"), *GetNameSafe(Base), CraneLogDockings, CraneLogClock,
		static_cast<int32>(Base->GetDockingStatus()), *Line);
#endif
}

UOSCargoSlideComponent::UOSCargoSlideComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.bStartWithTickEnabled = true;
	PrimaryComponentTick.TickInterval = IdleTickInterval;
	bAutoActivate = true;
}

void UOSCargoSlideComponent::AddTo(AFGBuildableTrainPlatformCargo* Base, EOSCargoLoaderKind Kind)
{
	if (!Base || Base->IsNetMode(NM_DedicatedServer) || Base->FindComponentByClass<UOSCargoSlideComponent>())
	{
		return;
	}
	UStaticMeshComponent* Station = nullptr;
	UStaticMeshComponent* OwnCargo = nullptr;
	TInlineComponentArray<UStaticMeshComponent*> Meshes(Base);
	for (UStaticMeshComponent* Mesh : Meshes)
	{
		if (!Mesh || !Mesh->GetStaticMesh())
		{
			continue;
		}
		if (Mesh->GetFName() == StationBoxName || Mesh->GetFName() == StationTankName)
		{
			Station = Mesh;
		}
		else if (Mesh->GetFName() == StationCargoName)
		{
			OwnCargo = Mesh;
		}
	}
	if (!Station)
	{
#if OPENSTATIONS_DEV_COMMANDS
		UE_LOG(LogOpenStations, Warning, TEXT("[Dev] SLIDE %s: no container box component, no slide"), *GetNameSafe(Base));
#endif
		return;
	}
	UOSCargoSlideComponent* Slide = NewObject<UOSCargoSlideComponent>(Base, TEXT("OSCargoSlide"), RF_Transient);
	Slide->Kind = Kind;
	Slide->StationBox = Station;
	Slide->StationCargo = OwnCargo;
	Slide->RegisterComponent();
}

#if OPENSTATIONS_DEV_COMMANDS
TArray<FString> UOSCargoSlideComponent::DevPartsIn(const FBox& Lane) const
{
	TArray<FString> Out;
	const USceneComponent* Root = GetOwner() ? GetOwner()->GetRootComponent() : nullptr;
	const auto Check = [&Out, &Lane](const UStaticMesh* Mesh, const FTransform& InBase, const UPrimitiveComponent* Part, int32 Index)
	{
		const FBox Bounds = Mesh->GetBoundingBox().TransformBy(InBase);
		if (Bounds.Intersect(Lane))
		{
			Out.Add(FString::Printf(TEXT("%s[%d] (%s) X %.0f..%.0f Y %.0f..%.0f Z %.0f..%.0f"), *Part->GetName(), Index, *Mesh->GetName(),
				Bounds.Min.X, Bounds.Max.X, Bounds.Min.Y, Bounds.Max.Y, Bounds.Min.Z, Bounds.Max.Z));
		}
	};
	for (const UPrimitiveComponent* Part : LoaderParts)
	{
		const UStaticMeshComponent* AsMesh = Cast<UStaticMeshComponent>(Part);
		const UStaticMesh* Mesh = AsMesh ? AsMesh->GetStaticMesh() : nullptr;
		if (!Root || !Mesh || !Part->GetVisibleFlag() || Part->bHiddenInGame)
		{
			continue;
		}
		const FTransform InBase = Part->GetComponentTransform().GetRelativeTransform(Root->GetComponentTransform());
		const UInstancedStaticMeshComponent* Instances = Cast<UInstancedStaticMeshComponent>(Part);
		for (int32 Index = 0; Index < (Instances ? Instances->GetInstanceCount() : 1); ++Index)
		{
			FTransform Instance = FTransform::Identity;
			if (Instances)
			{
				Instances->GetInstanceTransform(Index, Instance, false);
			}
			Check(Mesh, Instance * InBase, Part, Index);
		}
	}
	return Out;
}

int32 UOSCargoSlideComponent::DevRaisedMastPartsIn(const FBox& Lane)
{
	if (Kind != EOSCargoLoaderKind::Under || !HasLoader() || IsCycling() || !UnderPose.IsHome())
	{
		return -1;
	}
	FUnderPose Raised;
	Raised.Post = 1.0;
	ApplyUnderPose(Raised);
	const int32 Found = DevPartsIn(Lane).Num();
	ApplyUnderPose(FUnderPose());
	return Found;
}

int32 UOSCargoSlideComponent::DevPaintMismatches(TArray<float>& OutPaint, int32& OutParts) const
{
	OutPaint.Reset();
	OutParts = LoaderParts.Num();
	const UStaticMeshComponent* Station = StationBox.Get();
	if (!HasLoader() || !Station)
	{
		return -1;
	}
	OutPaint = Station->GetCustomPrimitiveData().Data;
	int32 Wrong = 0;
	for (const UPrimitiveComponent* Part : LoaderParts)
	{
		Wrong += !Part || Part->GetCustomPrimitiveData().Data != OutPaint ? 1 : 0;
	}
	return Wrong;
}
#endif

FString UOSCargoSlideComponent::DevVisualState() const
{
	auto Drawn = [](const UPrimitiveComponent* Part) { return Part && Part->GetVisibleFlag() && !Part->bHiddenInGame ? 1 : 0; };
	return FString::Printf(TEXT("box %d copy %d cycling %d tick %.2f"), Drawn(Box), Drawn(CarBody), IsCycling() ? 1 : 0,
		PrimaryComponentTick.TickInterval);
}

void UOSCargoSlideComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
	DevCraneLog(DeltaTime);
	const AFGBuildableTrainPlatformCargo* Base = Cast<AFGBuildableTrainPlatformCargo>(GetOwner());
	if (!Base || !StationBox.IsValid())
	{
		if (bCycling)
		{
			StopCycle(TEXT("no box"));   // never leave a car or its container hidden
		}
		return;
	}
	if (bCraneMode && !IsCycling())
	{
		return;   // the crane moves the containers (OSCraneDrive switches only between cycles)
	}
	const ETrainPlatformDockingStatus Status = Base->GetDockingStatus();
	AFGFreightWagon* Wagon = Cast<AFGFreightWagon>(Base->GetDockedActor());
	const bool bTransfer = Wagon && (Status == ETrainPlatformDockingStatus::ETPDS_Loading || Status == ETrainPlatformDockingStatus::ETPDS_Unloading);
	if (!bTransfer)
	{
		if (bCycling && !bHandover)
		{
			if (!bOutDecided || DecisionClock < Duration - EndSlack())
			{
				bOutDecided = false;   // it didn't get to what was decided: nothing to compare at the end
				++DevStats.CutShort;
				StopCycle(TEXT("transfer cut short"));
				return;
			}
			bHandover = true;
			HandoverElapsed = 0.0;
		}
		if (bHandover)
		{
			// In case vanilla sets the car's container visibility after the status changes: until its flag matches,
			// keep our box on the car (slid out) or away (not), so the swap happens in one frame with no gap.
			HandoverElapsed += DeltaTime;
			const UStaticMeshComponent* Cargo = HiddenCargo.Get();
			if (!Cargo || Cargo->GetVisibleFlag() == bSlideOut)
			{
				StopCycle(TEXT("transfer over"));
			}
			else if (HandoverElapsed >= MaxHandoverSeconds)
			{
				StopCycle(TEXT("transfer over, vanilla never matched"));
			}
			else if (bSlideOut)
			{
				Step(SlideTime, true);   // its way out done: on the car
			}
			else
			{
				HideAll();
			}
		}
		else if (bRetreat)
		{
			StepRetreat(DeltaTime);
		}
		else if (const AFGBuildable* Building = Cast<AFGBuildable>(GetOwner()); HasLoader() || !Building || !Building->IsPlayingBuildEffect())
		{
			// Not while a new base's build animation runs: the finished loader stood in the half-built base.
			EnsureLoader();
			CopyPaint();
		}
		return;
	}
	bool bStarted = false;
	if (!bCycling || bHandover || Wagon != CycleWagon.Get() || static_cast<uint8>(Status) != CycleStatus)
	{
		if (bCycling)
		{
			StopCycle(TEXT("next transfer"));
		}
		StartCycle(Wagon, static_cast<uint8>(Status));
		bStarted = true;
	}
	else if (DecisionClock >= Duration + FMath::Min(MaxSlideSeconds, Duration / 4.0))
	{
		// Still the same status well past one cycle: the platform runs another one.
		StopCycle(TEXT("another cycle"));
		StartCycle(Wagon, static_cast<uint8>(Status));
		bStarted = true;
	}
	if (!bCycling)
	{
		return;
	}
	const float Interval = IsViewerWithin(LoaderSmoothDistance) ? 0.0f : IdleTickInterval;
	if (PrimaryComponentTick.TickInterval != Interval)
	{
		SetComponentTickInterval(Interval);
	}
	// Every time, not just when the loader moves: on a client, the car may still be settling into place.
	if (Kind == EOSCargoLoaderKind::Under)
	{
		PlaceUnderCar();
	}
	else
	{
		PlaceCarCopy(Pose.Stakes);
	}
	// The transfer pauses without power (vanilla keeps the remaining time); so does the slide. A cycle that just
	// started counts from now (DeltaTime still holds the idle interval before it).
	const AFGGameState* GameState = GetWorld() ? GetWorld()->GetGameState<AFGGameState>() : nullptr;
	const bool bRunning = !bStarted && (Base->HasPower() || (GameState && GameState->GetCheatNoPower()));
	if (bRunning)
	{
		Elapsed += DeltaTime;
	}
	// Read every tick (so the server time read stays current), counted only while the cycle runs.
	const double ClockBefore = DecisionClock;
	AdvanceDecisionClock(DeltaTime);
	if (!bRunning)
	{
		DecisionClock = ClockBefore;
	}

	if (bSlideIn && Elapsed < SlideTime)
	{
		Step(Elapsed, false);
		return;
	}
	if (Elapsed < Duration - SlideTime)
	{
		HideAll();
		return;
	}
	if (!bOutDecided)
	{
		bOutDecided = true;
		// The car leaves with a container unless a full unload emptied it: loading keeps or adds cargo (if any moves).
		const bool bLoadMode = Base->GetIsInLoadMode();
		bSlideOut = bLoadMode ? (bSlideIn || ReadBool(Base, TEXT("mCanLoadAny"), true)) : (bSlideIn && !Base->IsFullUnload());
		// A new container comes from the base: the car's own only turns into the right kind when vanilla shows it
		// (mTimeToSwapLoadVisibility, 20 s into the 27; the side loader starts at 18.6, the hoist at 13.5). The flags are set
		// when the transfer starts.
		bSlideOut = bSlideOut && PrepareBox(!bSlideIn);
		if (bSlideOut)
		{
			++DevStats.SlidesOut;
			if (DevOnSlideStart)
			{
				DevOnSlideStart(this, true);
			}
		}
#if OPENSTATIONS_DEV_COMMANDS
		UE_LOG(LogOpenStations, Log, TEXT("[Dev] SLIDE %s: out %s at %.1f s (full unload %d, can load any %d)"), *GetNameSafe(Base),
			bSlideOut ? TEXT("starts") : TEXT("skipped"), Elapsed, Base->IsFullUnload() ? 1 : 0, ReadBool(Base, TEXT("mCanLoadAny"), true) ? 1 : 0);
#endif
	}
	if (bSlideOut)
	{
		Step(Elapsed - (Duration - SlideTime), true);
	}
	else
	{
		HideAll();
	}
}

void UOSCargoSlideComponent::AdvanceDecisionClock(float DeltaTime)
{
	const AActor* Owner = GetOwner();
	const UWorld* World = GetWorld();
	const AGameStateBase* GameState = World ? World->GetGameState() : nullptr;
	static const FDoubleProperty* ServerTimeProperty = FindFProperty<FDoubleProperty>(AGameStateBase::StaticClass(), TEXT("ReplicatedWorldTimeSecondsDouble"));
	if (!Owner || Owner->HasAuthority() || !World || !GameState || !ServerTimeProperty)
	{
		DecisionClock += DeltaTime;
		return;
	}
	const double ServerTime = *ServerTimeProperty->ContainerPtrToValuePtr<double>(GameState);
	const double Now = World->GetTimeSeconds();
	if (LastServerTime < 0.0 || ServerTime < LastServerTime)
	{
		// First read, or the server's clock went back (a new session): count from here.
		LastServerTime = ServerTime;
		LastServerTimeMoved = Now;
		return;
	}
	if (ServerTime > LastServerTime)
	{
		DecisionClock += ServerTime - LastServerTime;
		LastServerTime = ServerTime;
		LastServerTimeMoved = Now;
	}
	else if (Now - LastServerTimeMoved > 1.0)
	{
		// No server time for a second (it isn't being sent): our own clock, as before.
		DecisionClock += DeltaTime;
	}
}

void UOSCargoSlideComponent::StartCycle(AFGFreightWagon* Wagon, uint8 Status)
{
	const AFGBuildableTrainPlatformCargo* Base = Cast<AFGBuildableTrainPlatformCargo>(GetOwner());
	UStaticMeshComponent* Cargo = FindCargoMesh(Wagon);
	if (!Base || !Cargo)
	{
		return;
	}
	const bool bLoading = Status == static_cast<uint8>(ETrainPlatformDockingStatus::ETPDS_Loading);
	Duration = ReadFloat(Base, bLoading ? TEXT("mTimeToCompleteLoad") : TEXT("mTimeToCompleteUnload"));
	if (Duration <= 0.0)
	{
		return;  // nothing to time the slide by
	}
	bCycling = true;
	// Our moving box stands in for the container during the transfer. Vanilla's own platform container (SM_Freight_Cargo)
	// is shown by its swap timer (mTimeToSwapUnloadVisibility, ~6 s into an unload) and hidden again at the end; with the
	// loader still carrying the car's container across, that showed a second one in the base (dev138 fluid-unload film;
	// the fluid box's open front shows it, the freight box hides it). Kept hidden here; crane mode shows it again
	// (the crane carries that very component). The under-track lift hides it for good (EnsureUnderLoader).
	LoaderSetHidden(StationCargo.Get(), true);
	CycleWagon = Wagon;
	CycleStatus = Status;
	Elapsed = 0.0;
	DecisionClock = 0.0;
	LastServerTime = -1.0;
	AdvanceDecisionClock(0.0f);   // takes the server time at the start
	HandoverElapsed = 0.0;
	bRetreat = false;
	EnsureLoader();
	CopyPaint();
	SlideTime = !HasLoader() ? FMath::Min(MaxSlideSeconds, Duration / 4.0)
		: Kind == EOSCargoLoaderKind::Over ? FMath::Min(OverHalfSeconds(), Duration * OverShare)
		: Kind == EOSCargoLoaderKind::Under ? FMath::Min(UnderHalfSeconds(), Duration * UnderShare)
		: FMath::Min(LoaderSeconds, Duration * LoaderShare);
	PrepareCarCopy(Wagon);
	bOutDecided = false;
	bSlideOut = false;
	++DevStats.Cycles;
	// Vanilla's flag (Visible). IsVisible() would also read our bHiddenInGame and say false for a whole cycle.
	const bool bCargoVisible = Cargo->GetVisibleFlag();
	// A back-to-back cycle keeps the state from the first one. Animate and HideAll hide it.
	if (HiddenCargo.Get() != Cargo)
	{
		HiddenCargo = Cargo;
		bCarOffsetClampLogged = false;
		bCargoHiddenBefore = Cargo->bHiddenInGame;
	}
	// The first step of the cycle only sets where the loader is: no sounds for a jump into it.
	bCuesPrimed = false;
	// The car arrived with a container unless this is a full load (vanilla: a whole container goes onto an empty car).
	const bool bLoadMode = Base->GetIsInLoadMode();
	bSlideIn = (bLoadMode ? !Base->IsFullLoad() : ReadBool(Base, TEXT("mCanUnloadAny"), true)) && PrepareBox(false);
	if (bSlideIn)
	{
		++DevStats.SlidesIn;
		Step(0.0, false);
		if (DevOnSlideStart)
		{
			DevOnSlideStart(this, false);
		}
	}
	else
	{
		HideAll();
	}
	SetComponentTickInterval(0.0f);
#if OPENSTATIONS_DEV_COMMANDS
	UE_LOG(LogOpenStations, Log, TEXT("[Dev] SLIDE %s: %s cycle %.1f s (slides %.1f s), car %s container %s, in %s (load mode %d, full load %d), fit %.3f"),
		*GetNameSafe(Base), StatusName(Status), Duration, SlideTime, *GetNameSafe(Wagon), bCargoVisible ? TEXT("shown") : TEXT("hidden"),
		bSlideIn ? TEXT("starts") : TEXT("skipped"), bLoadMode ? 1 : 0, Base->IsFullLoad() ? 1 : 0, FitScale);
#else
	(void)bCargoVisible;
#endif
}

void UOSCargoSlideComponent::StopCycle(const TCHAR* Why)
{
	bCycling = false;
	bHandover = false;
	HideBox();
	UStaticMeshComponent* Cargo = HiddenCargo.Get();
	const bool bVanillaShows = Cargo && Cargo->GetVisibleFlag();
	// Only a cycle that got as far as the slide out can be compared: one cut short says nothing about the prediction.
	if (bOutDecided && bVanillaShows != bSlideOut)
	{
		++DevStats.EndMismatches;
	}
	if (Cargo)
	{
		Cargo->SetHiddenInGame(bCargoHiddenBefore);
	}
	HiddenCargo.Reset();
	HideCarCopy();
	// Cut short with the loader out: it folds up by itself instead of vanishing.
	bRetreat = HasLoader() && !(Kind == EOSCargoLoaderKind::Over ? OverPose.IsHome(OverStow)
		: Kind == EOSCargoLoaderKind::Under ? UnderPose.IsHome() : Pose.IsHome());
	SetComponentTickInterval(bRetreat ? 0.0f : IdleTickInterval);
#if OPENSTATIONS_DEV_COMMANDS
	UE_LOG(LogOpenStations, Log, TEXT("[Dev] SLIDE %s: %s after %.1f of %.1f s (+%.2f s handover), car container now %s (slid out %d)"),
		*GetNameSafe(GetOwner()), Why, Elapsed, Duration, HandoverElapsed, bVanillaShows ? TEXT("shown") : TEXT("hidden"), bSlideOut ? 1 : 0);
#else
	(void)Why;
#endif
}

bool UOSCargoSlideComponent::PrepareBox(bool bNew)
{
	UStaticMeshComponent* Cargo = HiddenCargo.Get();
	const UStaticMeshComponent* Station = StationBox.Get();
	const UStaticMeshComponent* Look = bNew && StationCargo.IsValid() ? StationCargo.Get() : Cargo;
	UStaticMesh* Mesh = Look ? Look->GetStaticMesh() : nullptr;
	if (!Cargo || !Station || !Mesh)
	{
		return false;
	}
	if (!Box)
	{
		AActor* Owner = GetOwner();
		Box = NewObject<UStaticMeshComponent>(Owner, TEXT("OSCargoSlideBox"), RF_Transient);
		Box->SetMobility(EComponentMobility::Movable);
		Box->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Box->SetGenerateOverlapEvents(false);
		Box->SetCanEverAffectNavigation(false);
		Box->SetHiddenInGame(true);
		// Not attached: placed in world space every frame of a slide.
		Box->RegisterComponent();
	}
	LoaderCopyLighting(Cargo, Box);
	Box->SetStaticMesh(Mesh);
	for (int32 Index = 0; Index < Look->GetNumMaterials(); ++Index)
	{
		Box->SetMaterial(Index, Look->GetMaterial(Index));
	}
	// The car's paint lives in its meshes' custom primitive data (AFGVehicle::ApplyMeshPrimitiveData).
	const TArray<float>& Paint = Cargo->GetCustomPrimitiveData().Data;
	for (int32 Index = 0; Index < Paint.Num(); ++Index)
	{
		Box->SetCustomPrimitiveDataFloat(Index, Paint[Index]);
	}
	const FVector Across = GetOwner()->GetActorRightVector();
	const FVector CargoExtent = Mesh->GetBounds().BoxExtent * Cargo->GetComponentScale().GetAbs();
	CargoHalfWidth = FMath::Abs(Across | Cargo->GetForwardVector()) * CargoExtent.X + FMath::Abs(Across | Cargo->GetRightVector()) * CargoExtent.Y
		+ FMath::Abs(Across | Cargo->GetUpVector()) * CargoExtent.Z;
	if (Station->GetFName() == StationTankName)   // not bTankLoader: the loader may be built after this
	{
		// From the car's own tank, not an assumed car height: its lugs' underside in the base frame.
		const double LugUnderZ = GetOwner()->GetActorTransform().InverseTransformPosition(Cargo->GetComponentTransform().TransformPosition(
			FVector(LoaderArmXTank, LoaderTankClawY, LoaderTankLugUnderZ))).Z;
		TankClawScaleZ = FMath::Clamp((LoaderClawZ - (LugUnderZ - LoaderTankLipGap)) / LoaderClawLipDepth, LoaderClawScale.Z, 2.2);
#if OPENSTATIONS_DEV_COMMANDS
		UE_LOG(LogOpenStations, Log, TEXT("[Dev] LOADER %s: tank lugs' underside at base Z %.1f, claw height scale %.3f"), *GetNameSafe(GetOwner()), LugUnderZ, TankClawScaleZ);
#endif
	}
	// Fit inside the base's box (the bare slide): the moving box's half sizes along the base box's axes, against that box's.
	const FTransform CargoFrame = Cargo->GetComponentTransform();
	const FTransform StationFrame = Station->GetComponentTransform();
	const FVector CargoHalf = Mesh->GetBounds().BoxExtent * CargoFrame.GetScale3D().GetAbs();
	const FVector StationHalf = Station->GetStaticMesh()->GetBounds().BoxExtent * StationFrame.GetScale3D().GetAbs();
	FitScale = FitMargin;
	for (int32 Axis = 0; Axis < 3; ++Axis)
	{
		const FVector Along = StationFrame.GetUnitAxis(static_cast<EAxis::Type>(EAxis::X + Axis));
		const double Half = FMath::Abs(Along | CargoFrame.GetUnitAxis(EAxis::X)) * CargoHalf.X
			+ FMath::Abs(Along | CargoFrame.GetUnitAxis(EAxis::Y)) * CargoHalf.Y
			+ FMath::Abs(Along | CargoFrame.GetUnitAxis(EAxis::Z)) * CargoHalf.Z;
		if (Half > KINDA_SMALL_NUMBER)
		{
			FitScale = FMath::Min(FitScale, FitMargin * StationHalf[Axis] / Half);
		}
	}
	return true;
}

void UOSCargoSlideComponent::PlaceBox(double Alpha)
{
	const UStaticMeshComponent* Cargo = HiddenCargo.Get();
	const UStaticMeshComponent* Station = StationBox.Get();
	const UStaticMesh* Mesh = Box ? Box->GetStaticMesh() : nullptr;
	if (!Cargo || !Station || !Mesh)
	{
		HideBox();
		return;
	}
	const FTransform CargoFrame = Cargo->GetComponentTransform();
	const FVector Scale = CargoFrame.GetScale3D() * FMath::Lerp(1.0, FitScale, Alpha);
	const FVector Centre = FMath::Lerp(MeshCentre(Cargo), MeshCentre(Station), Alpha);
	const FQuat Rotation = CargoFrame.GetRotation();
	Box->SetWorldTransform(FTransform(Rotation, Centre - Rotation.RotateVector(Scale * Mesh->GetBounds().Origin), Scale));
	if (Box->bHiddenInGame)
	{
		Box->SetHiddenInGame(false);
	}
}

void UOSCargoSlideComponent::HideBox()
{
	if (Box && !Box->bHiddenInGame)
	{
		Box->SetHiddenInGame(true);
	}
}

bool UOSCargoSlideComponent::GetCarCargoCentre(const AFGFreightWagon* Wagon, FVector& OutCentre)
{
	const UStaticMeshComponent* Cargo = FindCargoMesh(Wagon);
	if (!Cargo)
	{
		return false;
	}
	OutCentre = MeshCentre(Cargo);
	return true;
}

void UOSCargoSlideComponent::SetCraneMode(bool bOn)
{
	if (bCraneMode == bOn)
	{
		return;
	}
	bCraneMode = bOn;
	UStaticMeshComponent* Station = StationBox.Get();
	if (bOn)
	{
		HideAll();
		for (UPrimitiveComponent* Part : LoaderParts)
		{
			LoaderSetHidden(Part, true);
		}
		LoaderSetHidden(Station, false);
		// The crane's hoist carries the base's own container: vanilla's visibility flag drives it again (StartCycle hid it).
		if (Kind != EOSCargoLoaderKind::Under)
		{
			LoaderSetHidden(StationCargo.Get(), false);
		}
	}
	else if (HasLoader())
	{
		// As built: the doorway box, shutter and room shown, the arms stowed inside.
		for (UPrimitiveComponent* Part : LoaderParts)
		{
			UStaticMeshComponent* Mesh = Cast<UStaticMeshComponent>(Part);
			LoaderSetHidden(Part, Mesh && InsideParts.Contains(Mesh));
		}
		LoaderSetHidden(Station, true);
		bInsideShown = false;
		ApplyPose(FLoaderPose());
	}
}

void UOSCargoSlideComponent::HideAll()
{
	HideBox();
	LoaderSetHidden(HiddenCargo.Get(), true);
	if (Kind == EOSCargoLoaderKind::Over)
	{
		if (HasLoader() && (OverPose.bCarried || OverPose.Grip > 0.0 || !OverPose.IsHome(OverStow)))
		{
			ApplyOverPose(OverHome());
		}
		return;
	}
	if (Kind == EOSCargoLoaderKind::Under)
	{
		if (HasLoader() && (UnderPose.bLoaded || !UnderPose.IsHome()))
		{
			ApplyUnderPose(FUnderPose());
		}
		return;
	}
	if (HasLoader() && (Pose.Pull > 0.0 || Pose.Shift > 0.0 || Pose.Grip > 0.0 || !Pose.IsHome()))
	{
		ApplyPose(FLoaderPose());
	}
}

UOSCargoSlideComponent::FLoaderPose UOSCargoSlideComponent::PoseAt(double Seconds)
{
	const auto Ramp = [Seconds](double From, double To) { return Ease((Seconds - From) / (To - From)); };
	FLoaderPose Out;
	// The pull stops after the first LoaderClearStakes for the traverse: the car's far-side stakes stand against the
	// container's far wall (8 cm) and higher than the lift, so it moves sideways only once clear of them. The arms hold the
	// container all the way, so they pull back as far as it has come.
	constexpr double Clear = LoaderClearStakes / LoaderTravel;
	Out.Open = Ramp(0.2, 1.4) - Ramp(7.1, 8.2);
	Out.Stakes = Ramp(1.2, 2.8) - Ramp(7.0, 8.2);
	Out.Grip = Ramp(3.1, 3.7);
	Out.Lift = Ramp(3.9, 4.5);
	Out.Pull = Clear * Ramp(4.5, 4.9) + (1.0 - Clear) * Ramp(5.6, 7.0);
	Out.Shift = Ramp(4.9, 5.6);
	Out.Extend = Ramp(1.0, 3.0) - Out.Pull;
	return Out;
}

bool UOSCargoSlideComponent::IsViewerWithin(double Distance) const
{
	const UWorld* World = GetWorld();
	const APlayerController* Player = World ? World->GetFirstPlayerController() : nullptr;
	if (!Player || !GetOwner())
	{
		return false;
	}
	FVector Location;
	FRotator Rotation;
	Player->GetPlayerViewPoint(Location, Rotation);
	return FVector::DistSquared(Location, GetOwner()->GetActorLocation()) <= FMath::Square(Distance);
}

UStaticMeshComponent* UOSCargoSlideComponent::AddPart(UStaticMesh* Mesh, const FTransform& Relative, bool bInside)
{
	AActor* Owner = GetOwner();
	UStaticMeshComponent* Part = NewObject<UStaticMeshComponent>(Owner, NAME_None, RF_Transient);
	LoaderSetUpPart(Part);
	Part->SetStaticMesh(Mesh);
	Part->SetupAttachment(Owner->GetRootComponent());
	Part->SetRelativeTransform(Relative);
	Part->SetHiddenInGame(bInside);
	Part->RegisterComponent();
	LoaderParts.Add(Part);
	if (bInside)
	{
		InsideParts.Add(Part);
	}
	return Part;
}

void UOSCargoSlideComponent::EnsureLoader()
{
	using OpenStations::RuntimeSlice::ELoaderMesh;
	using OpenStations::RuntimeSlice::GetLoaderMesh;
	if (Kind == EOSCargoLoaderKind::Over)
	{
		EnsureOverLoader();
		return;
	}
	if (Kind == EOSCargoLoaderKind::Under)
	{
		EnsureUnderLoader();
		return;
	}
	UStaticMeshComponent* Station = StationBox.Get();
	AActor* Owner = GetOwner();
	if (HasLoader() || bLoaderFailed || !Station || !Owner || !Owner->GetRootComponent() || !IsViewerWithin(LoaderBuildDistance))
	{
		return;
	}
	const bool bTank = Station->GetFName() == StationTankName;
	ArmX = bTank ? LoaderArmXTank : LoaderArmXFreight;
	bTankLoader = bTank;
	UStaticMesh* BoxMesh = GetLoaderMesh(bTank ? ELoaderMesh::FluidBox : ELoaderMesh::FreightBox);
	UStaticMesh* Slat = GetLoaderMesh(ELoaderMesh::Slat);
	UStaticMesh* Lid = GetLoaderMesh(ELoaderMesh::Lid);
	UStaticMesh* Claw = GetLoaderMesh(ELoaderMesh::Claw);
	UStaticMesh* Beam = LoadObject<UStaticMesh>(nullptr, LoaderBeamPath);
	if (!BoxMesh || !Slat || !Lid || !Claw || !Beam)
	{
		bLoaderFailed = true;
#if OPENSTATIONS_DEV_COMMANDS
		UE_LOG(LogOpenStations, Warning, TEXT("[Dev] LOADER %s: missing meshes (box %d, slat %d, lid %d, claw %d, beam %d), bare slide"), *GetNameSafe(Owner),
			BoxMesh ? 1 : 0, Slat ? 1 : 0, Lid ? 1 : 0, Claw ? 1 : 0, Beam ? 1 : 0);
#endif
		return;
	}
	// The base's box with a doorway in place of the whole one, which stays as collision and as the slide's end point.
	AddPart(BoxMesh, Station->GetComponentTransform().GetRelativeTransform(Owner->GetRootComponent()->GetComponentTransform()), false);
	Station->SetHiddenInGame(true);

	Slats = NewObject<UInstancedStaticMeshComponent>(Owner, NAME_None, RF_Transient);
	LoaderSetUpPart(Slats);
	Slats->SetStaticMesh(Slat);
	Slats->SetupAttachment(Owner->GetRootComponent());
	Slats->RegisterComponent();
	for (int32 Index = 0; Index < LoaderSlats; ++Index)
	{
		Slats->AddInstance(LoaderSlatTransform(Index, 0.0));
	}
	LoaderParts.Add(Slats);
	AddPart(Beam, LoaderFitBeam(Beam, FVector(-765.0, 343.0, 874.0), FVector(765.0, 425.0, 952.0)), false);   // the housing
	for (const double Side : { -1.0, 1.0 })
	{
		const double A = Side * LoaderGuideX0, B = Side * LoaderGuideX1;
		AddPart(Beam, LoaderFitBeam(Beam, FVector(FMath::Min(A, B), LoaderGuideY0, LoaderSlatFirstZ),
			FVector(FMath::Max(A, B), bTank ? LoaderGuideBackFluid : LoaderGuideBackFreight, LoaderSlatTopZ)), false);
		if (bTank)
		{
			// The tank box's own frame (|X| up to 762.1) showed through the groove in the post's outer side (dev167).
			const double C = Side * LoaderGuidePlateX0, D = Side * LoaderGuidePlateX1;
			AddPart(Beam, LoaderFitBeam(Beam, FVector(FMath::Min(C, D), LoaderGuideY0, LoaderSlatFirstZ),
				FVector(FMath::Max(C, D), LoaderGuideBackFluid, LoaderSlatTopZ)), false);
		}
	}
	// The room behind the doorway, all from the ribbed lid: roof, floor, back (behind the deck's own wall) and ends. Shown
	// with the shutter down too: beside it, one can look in (and through the box's one-sided walls).
	const auto Facing = [](const FVector& Top, const FVector& Length) { return FRotationMatrix::MakeFromZX(Top, Length).ToQuat(); };
	AddPart(Lid, FTransform(FQuat::Identity, FVector(3.0, 714.0, 870.0), FVector(1.008, 1.11, 1.0)), false);
	AddPart(Lid, FTransform(FQuat::Identity, FVector(0.0, 708.0, 273.0), FVector(1.005, 1.13, 1.0)), false);
	AddPart(Lid, FTransform(Facing(FVector(0.0, -1.0, 0.0), FVector(1.0, 0.0, 0.0)), FVector(0.0, 1045.0, 589.0), FVector(1.01, 1.138, 1.0)), false);
	for (const double Side : { -1.0, 1.0 })
	{
		AddPart(Lid, FTransform(Facing(FVector(-Side, 0.0, 0.0), FVector(0.0, 1.0, 0.0)), FVector(Side * 760.0, 708.0, 589.0), FVector(0.392, 1.138, 1.0)), false);
	}
	const auto AddArm = [this, Beam](double X, double Half, double Y0, double Y1)
	{
		ArmRest.Add(LoaderFitBeam(Beam, FVector(X - Half, Y0, LoaderClawZ - Half), FVector(X + Half, Y1, LoaderClawZ + Half)));
		Arms.Add(AddPart(Beam, ArmRest.Last(), true));
	};
	for (const double Side : { -1.0, 1.0 })
	{
		AddArm(Side * ArmX, 18.0, -306.0, 320.0);
		AddArm(Side * ArmX, 24.0, 60.0, 430.0);
		AddArm(Side * ArmX, 30.0, 410.0, 780.0);
		Claws.Add(AddPart(Claw, FTransform::Identity, true));
		Claws.Add(AddPart(Claw, FTransform::Identity, true));
	}
	bLoaderBuilt = true;
	LastPaint.Reset();
	CopyPaint();
	ApplyPose(FLoaderPose());
	DevStats.bLoader = true;
#if OPENSTATIONS_DEV_COMMANDS
	UE_LOG(LogOpenStations, Log, TEXT("[Dev] LOADER %s: built, %d parts, paint %d floats"), *GetNameSafe(Owner), LoaderParts.Num(), LastPaint.Num());
#endif
}

void UOSCargoSlideComponent::CopyPaint()
{
	const UStaticMeshComponent* Station = StationBox.Get();
	if (!HasLoader() || !Station || Station->GetCustomPrimitiveData().Data == LastPaint)
	{
		return;
	}
	LastPaint = Station->GetCustomPrimitiveData().Data;
	for (UPrimitiveComponent* Part : LoaderParts)
	{
		LoaderApplyPaint(Part, LastPaint);
	}
}

void UOSCargoSlideComponent::Step(double Seconds, bool bOut)
{
	const FLoaderPose Before = Pose;
	const FOverPose OverBefore = OverPose;
	const FUnderPose UnderBefore = UnderPose;
	ON_SCOPE_EXIT { PlayCues(Before, OverBefore, UnderBefore); };
	if (Kind == EOSCargoLoaderKind::Over && HasLoader())
	{
		AnimateOver(Seconds, bOut);
		return;
	}
	if (Kind == EOSCargoLoaderKind::Under && HasLoader())
	{
		AnimateUnder(Seconds, bOut);
		return;
	}
	const double Fraction = SlideTime > 0.0 ? Seconds / SlideTime : 1.0;
	Animate(bOut ? 1.0 - Fraction : Fraction);
}

void UOSCargoSlideComponent::PlayCues(const FLoaderPose& Before, const FOverPose& OverBefore, const FUnderPose& UnderBefore)
{
	const AActor* Owner = GetOwner();
	const UWorld* World = GetWorld();
	if (!HasLoader() || !Owner || !World || World->IsNetMode(NM_DedicatedServer))
	{
		return;
	}
	if (!bCuesPrimed)
	{
		bCuesPrimed = true;
		return;
	}
	TArray<FCue> Cues;
	if (Kind == EOSCargoLoaderKind::Over)
	{
		AddOverCues(OverBefore, Cues);
	}
	else if (Kind == EOSCargoLoaderKind::Under)
	{
		AddUnderCues(UnderBefore, Cues);
	}
	else
	{
		AddSideCues(Before, Cues);
	}
	// More than a few at once is a jump (a long frame, a retreat's reset), not motion anyone saw: nothing.
	if (Cues.Num() == 0 || Cues.Num() > 3)
	{
		return;
	}
	// Where the loader works: between the car and the base's box (side), over the track (over), in the pit (under).
	const FVector Local = Kind == EOSCargoLoaderKind::Over ? FVector(0.0, 0.0, 800.0) : Kind == EOSCargoLoaderKind::Under ? FVector(0.0, 0.0, -300.0)
		: FVector(CarOffsetX, 350.0, 450.0);
	const FVector Where = Owner->GetActorTransform().TransformPosition(Local);
	for (const FCue& Cue : Cues)
	{
		const OpenStations::LoaderSounds::ECue Which = static_cast<OpenStations::LoaderSounds::ECue>(Cue.Key);
		const bool bPosted = OpenStations::LoaderSounds::Play(this, Which, Where, Cue.Value);
#if OPENSTATIONS_DEV_COMMANDS
		static int32 CueLines = 0;
		if (CueLines < 600)
		{
			++CueLines;
			UE_LOG(LogOpenStations, Log, TEXT("[OSSound] CUE %s %s: posted %d, stop after %.2f s, at %.2f s"), *Owner->GetName(), OpenStations::LoaderSounds::CueName(Which),
				bPosted ? 1 : 0, Cue.Value, World->GetTimeSeconds());
		}
#endif
	}
}

void UOSCargoSlideComponent::AddSideCues(const FLoaderPose& Before, TArray<FCue>& Out) const
{
	using OpenStations::LoaderSounds::ECue;
	const auto Add = [&Out](ECue Cue, float Seconds) { Out.Emplace(static_cast<uint8>(Cue), Seconds); };
	const auto Rose = [](double Old, double New, double Level) { return Old <= Level && New > Level; };
	const auto Fell = [](double Old, double New, double Level) { return Old >= Level && New < Level; };
	// PoseAt's seconds to real ones (a shorter cycle runs the loader faster).
	const float Scale = static_cast<float>(FMath::Max(SlideTime, 0.01) / LoaderSeconds);
	constexpr double Clear = LoaderClearStakes / LoaderTravel;
	if (Rose(Before.Open, Pose.Open, 0.0))
	{
		Add(ECue::HatchOpen, 1.2f * Scale);
	}
	if (Fell(Before.Open, Pose.Open, 1.0))
	{
		Add(ECue::HatchClose, 1.1f * Scale);
	}
	if (Rose(Before.Grip, Pose.Grip, 0.0))
	{
		Add(ECue::Grip, 0.0f);
	}
	if (Fell(Before.Grip, Pose.Grip, 1.0))
	{
		Add(ECue::Release, 0.0f);
	}
	// A retreat (StepRetreat) drops the pull and the lift at once: the container went with the transfer, nothing moved.
	if (FMath::Abs(Pose.Pull - Before.Pull) > 0.5 || FMath::Abs(Pose.Lift - Before.Lift) > 0.5)
	{
		return;
	}
	if (Rose(Before.Lift, Pose.Lift, 0.0))
	{
		Add(ECue::Pickup, 0.0f);
	}
	if (Before.Lift > 0.0 && Pose.Lift <= 0.0)
	{
		Add(ECue::SetDown, 0.0f);
	}
	// The pull in two stages (clear of the stakes, then across), both ways.
	if (Rose(Before.Pull, Pose.Pull, 0.0) || Rose(Before.Pull, Pose.Pull, Clear))
	{
		Add(ECue::TraverseIn, (Pose.Pull > Clear ? 1.4f : 0.4f) * Scale);
	}
	if (Fell(Before.Pull, Pose.Pull, 1.0) || Fell(Before.Pull, Pose.Pull, Clear))
	{
		Add(ECue::TraverseOut, (Pose.Pull >= Clear ? 1.4f : 0.4f) * Scale);
	}
	if (Before.Pull < 1.0 && Pose.Pull >= 1.0)
	{
		Add(ECue::EndStop, 0.0f);
	}
}

void UOSCargoSlideComponent::Animate(double Fraction)
{
	Fraction = FMath::Clamp(Fraction, 0.0, 1.0);
	if (HasLoader())
	{
		if (const UStaticMeshComponent* OnCar = HiddenCargo.Get(); OnCar && GetOwner())
		{
			const double Offset = GetOwner()->GetActorTransform().InverseTransformPosition(MeshCentre(OnCar)).X;
			CarOffsetX = FMath::Clamp(Offset, -LoaderMaxCarOffset, LoaderMaxCarOffset);
			if (CarOffsetX != Offset && !bCarOffsetClampLogged)
			{
				// The box still starts on the car's container, so the arms grip short of it. Not seen in tests (about 70 cm at most).
				bCarOffsetClampLogged = true;
				UE_LOG(LogOpenStations, Warning, TEXT("LOADER %s: car container %.0f cm off-centre, arms reach %.0f cm"), *GetNameSafe(GetOwner()),
					Offset, LoaderMaxCarOffset);
			}
		}
		ApplyPose(PoseAt(Fraction * LoaderSeconds));
	}
	// On the car, the car's own container shows if vanilla has it there. Our box stands in only off the car: the game may
	// take some frames to draw a new component (its shaders), so it needs the time before.
	UStaticMeshComponent* Cargo = HiddenCargo.Get();
	const bool bOnCar = HasLoader() ? Pose.Lift <= 0.0 && Pose.Pull <= 0.0 : Fraction <= 0.0;
	if (bOnCar && Cargo && Cargo->GetVisibleFlag())
	{
		LoaderSetHidden(Cargo, bCargoHiddenBefore);
		HideBox();
		return;
	}
	LoaderSetHidden(Cargo, true);
	if (!HasLoader())
	{
		PlaceBox(Ease(Fraction));
		return;
	}
	const UStaticMesh* Mesh = Box ? Box->GetStaticMesh() : nullptr;
	if (!Cargo || !Mesh)
	{
		HideBox();
		return;
	}
	// From where the car's container sits: up with the lift, and to the middle of the base's box with the pull. (Freight and
	// tank meshes share an origin, so a container the car doesn't have yet lands where vanilla shows it.)
	const FTransform Base = GetOwner()->GetActorTransform();
	FTransform Where = Cargo->GetComponentTransform();
	const FVector Centre = Base.InverseTransformPosition(Where.TransformPosition(Mesh->GetBounds().Origin));
	Where.AddToTranslation(Base.TransformVectorNoScale(FVector(-Centre.X * Pose.Shift, (LoaderTravel - Centre.Y) * Pose.Pull, Pose.Lift * LoaderLift)));
	Box->SetWorldTransform(Where);
	LoaderSetHidden(Box, false);
}

void UOSCargoSlideComponent::ApplyPose(const FLoaderPose& NewPose)
{
	Pose = NewPose;
	if (!HasLoader())
	{
		return;
	}
	const bool bInside = Pose.Open > 0.0 || Pose.Extend > 0.0;
	if (bInside != bInsideShown)
	{
		bInsideShown = bInside;
		for (UStaticMeshComponent* Part : InsideParts)
		{
			LoaderSetHidden(Part, !bInside);
		}
	}
	TArray<FTransform> SlatTransforms;
	for (int32 Index = 0; Index < LoaderSlats; ++Index)
	{
		SlatTransforms.Add(LoaderSlatTransform(Index, Pose.Open));
	}
	Slats->BatchUpdateInstancesTransforms(0, SlatTransforms, false, true, true);
	if (bInside)
	{
		// Reaching out, the arm goes all the way and the tube half of it; the sleeve only rises with the lift.
		const double Back = (1.0 - Pose.Extend) * LoaderTravel;
		const double Up = Pose.Lift * LoaderLift;
		const double Along = CarOffsetX * (1.0 - Pose.Shift);   // over the car's container until the traverse
		constexpr double Shares[3] = { 1.0, 0.5, 0.0 };
		for (int32 Index = 0; Index < Arms.Num(); ++Index)
		{
			FTransform Where = ArmRest[Index];
			Where.AddToTranslation(FVector(Along, Back * Shares[Index % 3], Up));
			Arms[Index]->SetRelativeTransform(Where);
		}
		const double ClawY = bTankLoader ? LoaderTankClawY : CargoHalfWidth + LoaderClawGap;
		const FVector ClawScale(LoaderClawScale.X, LoaderClawScale.Y, bTankLoader ? TankClawScaleZ : LoaderClawScale.Z);
		for (int32 Index = 0; Index < Claws.Num(); ++Index)
		{
			// Stowed, a claw lies along the track toward the middle (outward it would reach past the doorway's ends):
			// swinging down it stays beside the container.
			const double SideX = Index < 2 ? -1.0 : 1.0;
			const double SideY = Index % 2 == 0 ? -1.0 : 1.0;
			const FQuat Swing(FVector::YAxisVector, SideX * (1.0 - Pose.Grip) * UE_DOUBLE_HALF_PI);
			const FQuat Turn(FVector::ZAxisVector, SideY > 0.0 ? UE_DOUBLE_PI : 0.0);
			Claws[Index]->SetRelativeTransform(FTransform(Swing * Turn,
				FVector(SideX * ArmX + Along, SideY * ClawY + Back, LoaderClawZ + Up), ClawScale));
		}
	}
	PlaceCarCopy(Pose.Stakes);
}

void UOSCargoSlideComponent::StepRetreat(double DeltaSeconds)
{
	const FLoaderPose Before = Pose;
	const FOverPose OverBefore = OverPose;
	const FUnderPose UnderBefore = UnderPose;
	ON_SCOPE_EXIT { PlayCues(Before, OverBefore, UnderBefore); };
	if (Kind == EOSCargoLoaderKind::Over)
	{
		StepOverRetreat(DeltaSeconds);
		return;
	}
	if (Kind == EOSCargoLoaderKind::Under)
	{
		StepUnderRetreat(DeltaSeconds);
		return;
	}
	FLoaderPose Next = Pose;
	Next.Pull = 0.0;
	Next.Stakes = 0.0;
	if (Next.Shift > 0.0)
	{
		Next.Shift = FMath::Max(0.0, Next.Shift - DeltaSeconds / 0.7);
	}
	else if (Next.Grip > 0.0)
	{
		Next.Grip = FMath::Max(0.0, Next.Grip - DeltaSeconds / 0.4);
	}
	else if (Next.Extend > 0.0)
	{
		Next.Extend = FMath::Max(0.0, Next.Extend - DeltaSeconds / 1.2);
	}
	else
	{
		Next.Open = FMath::Max(0.0, Next.Open - DeltaSeconds / 1.2);
	}
	ApplyPose(Next);
	if (Next.IsHome())
	{
		ApplyPose(FLoaderPose());
		bRetreat = false;
		SetComponentTickInterval(IdleTickInterval);
	}
}

void UOSCargoSlideComponent::PrepareCarCopy(AFGFreightWagon* Wagon)
{
	using OpenStations::RuntimeSlice::ELoaderMesh;
	using OpenStations::RuntimeSlice::GetLoaderMesh;
	if (Kind == EOSCargoLoaderKind::Over)
	{
		return;   // the hoist lifts the container straight up, clear of the stakes
	}
	USkeletalMeshComponent* Car = Wagon ? Wagon->GetMesh() : nullptr;
	if (HiddenCar.IsValid() && HiddenCar.Get() != Car)
	{
		HideCarCopy();
	}
	// Only the vanilla car: the copy is of its mesh. (A car another mod changed keeps its own look, stakes up; under a lift,
	// it stays up: AnimateUnder.) The lift's copy has its couplers' heads apart, to draw them in.
	const bool bUnder = Kind == EOSCargoLoaderKind::Under;
	UStaticMesh* Body = GetLoaderMesh(ELoaderMesh::CarFrame);
	UStaticMesh* Stakes[2] = { GetLoaderMesh(ELoaderMesh::CarStakesRight), GetLoaderMesh(ELoaderMesh::CarStakesLeft) };
	UStaticMesh* Couplers[2] = { GetLoaderMesh(bUnder ? ELoaderMesh::CarCouplerFront : ELoaderMesh::CarWholeCouplerFront),
		GetLoaderMesh(bUnder ? ELoaderMesh::CarCouplerBack : ELoaderMesh::CarWholeCouplerBack) };
	UStaticMesh* Drawbars[2] = { GetLoaderMesh(ELoaderMesh::CarDrawbarFront), GetLoaderMesh(ELoaderMesh::CarDrawbarBack) };
	UStaticMesh* Knuckles[2] = { GetLoaderMesh(ELoaderMesh::CarKnuckleFront), GetLoaderMesh(ELoaderMesh::CarKnuckleBack) };
	if (!HasLoader() || !Car || HiddenCar.IsValid() || Car->bHiddenInGame || !Car->GetSkeletalMeshAsset()
		|| Car->GetSkeletalMeshAsset()->GetFName() != LoaderCarMeshName || !Body || !Stakes[0] || !Stakes[1]
		|| !Couplers[0] || !Couplers[1] || (bUnder && (!Knuckles[0] || !Knuckles[1] || !Drawbars[0] || !Drawbars[1])))
	{
		return;
	}
	const auto Dress = [Car](UStaticMeshComponent* Part)
	{
		LoaderCopyLighting(Car, Part);
		// The same sections in the same order as the car's mesh, so its materials (and paint) go on by index.
		for (int32 Index = 0; Index < FMath::Min(Part->GetNumMaterials(), Car->GetNumMaterials()); ++Index)
		{
			Part->SetMaterial(Index, Car->GetMaterial(Index));
		}
		LoaderApplyPaint(Part, Car->GetCustomPrimitiveData().Data);
	};
	const auto Make = [this](UStaticMesh* Mesh)
	{
		UStaticMeshComponent* Part = NewObject<UStaticMeshComponent>(GetOwner(), NAME_None, RF_Transient);
		LoaderSetUpPart(Part);
		Part->SetStaticMesh(Mesh);
		Part->SetHiddenInGame(true);
		Part->RegisterComponent();   // not attached: it stands where the car does
		return Part;
	};
	if (bUnder)
	{
		if (UnderCar.Num() == 0)
		{
			for (UStaticMesh* Mesh : { Body, Stakes[0], Stakes[1], Couplers[0], Couplers[1] })
			{
				UnderCar.Add(Make(Mesh));
			}
			// A cap over each coupler's cut face (the slicer leaves cuts open: hanging, the head showed a hollow back in the
			// dev86 film): the coupler itself, mirrored and squashed to a slab (OSCargoSlideUnder.cpp places it), so
			// it has the coupler's own look. dev101's plate of the vanilla beam in the car's material showed a light, busy
			// patch of the car's texture.
			UnderCar.Add(Make(Couplers[0]));
			UnderCar.Add(Make(Couplers[1]));
			// Each coupler's knuckle, apart so it can open (7, 8).
			UnderCar.Add(Make(Knuckles[0]));
			UnderCar.Add(Make(Knuckles[1]));
			// The drawbars (9, 10): they slide with the couplers' slack, but stay when a head pulls back.
			UnderCar.Add(Make(Drawbars[0]));
			UnderCar.Add(Make(Drawbars[1]));
		}
		HiddenCar = Car;
		bCarHiddenBefore = Car->bHiddenInGame;
		MeasureCouplers();
		for (UStaticMeshComponent* Part : UnderCar)
		{
			Dress(Part);
		}
		return;
	}
	if (!CarBody)
	{
		CarBody = Make(Body);
		CarStakes.Add(Make(Stakes[0]));
		CarStakes.Add(Make(Stakes[1]));
		CarCouplers.Add(Make(Couplers[0]));
		CarCouplers.Add(Make(Couplers[1]));
	}
	HiddenCar = Car;
	bCarHiddenBefore = Car->bHiddenInGame;
	MeasureCouplers();
	UE_LOG(LogOpenStations, Verbose, TEXT("%s: couplers %.2f / %.2f cm along the car"), *Wagon->GetName(), CouplerSlack[0].GetLocation().X, CouplerSlack[1].GetLocation().X);
	StationSide = (GetOwner()->GetActorRightVector() | Car->GetRightVector()) >= 0.0 ? 0 : 1;
	Dress(CarBody);
	for (UStaticMeshComponent* Part : CarStakes)
	{
		Dress(Part);
	}
	for (UStaticMeshComponent* Part : CarCouplers)
	{
		Dress(Part);
	}
}

void UOSCargoSlideComponent::MeasureCouplers()
{
	// A coupled car's animation slides its couplers along it (measured on docked cars: front 1.4 cm out, back 4.1 or 7.8 cm
	// in), so couplers left in the mesh's resting pose jumped when the copy took over. How each bone stands now against that
	// pose is how its coupler goes on the copy.
	const USkeletalMeshComponent* Car = HiddenCar.Get();
	const USkeletalMesh* Mesh = Car ? Car->GetSkeletalMeshAsset() : nullptr;
	if (!Mesh)
	{
		return;
	}
	const FReferenceSkeleton& Skeleton = Mesh->GetRefSkeleton();
	static const FName Bones[2] = { TEXT("connector_front"), TEXT("connector_back") };
	for (int32 End = 0; End < 2; ++End)
	{
		CouplerSlack[End] = FTransform::Identity;
		const int32 Bone = Skeleton.FindBoneIndex(Bones[End]);
		if (Bone == INDEX_NONE)
		{
			continue;
		}
		FTransform Rest = FTransform::Identity;
		for (int32 Up = Bone; Up != INDEX_NONE; Up = Skeleton.GetParentIndex(Up))
		{
			Rest = Rest * Skeleton.GetRefBonePose()[Up];
		}
		const FTransform Now = Car->GetSocketTransform(Bones[End], RTS_Component);
		// Never far off in a coupled train; a pose not there yet (or broken) would throw the coupler away from the car.
		if (FVector::Dist(Now.GetLocation(), Rest.GetLocation()) < CouplerMaxSlack)
		{
			CouplerSlack[End] = Rest.Inverse() * Now;
		}
	}
}

void UOSCargoSlideComponent::HideCarCopy()
{
	LoaderSetHidden(CarBody, true);
	for (UStaticMeshComponent* Part : CarStakes)
	{
		LoaderSetHidden(Part, true);
	}
	for (UStaticMeshComponent* Part : CarCouplers)
	{
		LoaderSetHidden(Part, true);
	}
	for (UStaticMeshComponent* Part : UnderCar)
	{
		LoaderSetHidden(Part, true);
	}
	if (USkeletalMeshComponent* Car = HiddenCar.Get())
	{
		Car->SetHiddenInGame(bCarHiddenBefore);
	}
	HiddenCar.Reset();
}

void UOSCargoSlideComponent::PlaceCarCopy(double StakesDown)
{
	USkeletalMeshComponent* Car = HiddenCar.Get();
	if (!Car || !CarBody)
	{
		return;
	}
	// The car itself while its stakes are up (and so the copy has a second to get its shaders, as in Animate).
	const bool bCopy = StakesDown > 0.0;
	if (!bCopy)
	{
		MeasureCouplers();   // as they last showed on the car itself
	}
	LoaderSetHidden(Car, bCopy || bCarHiddenBefore);
	LoaderSetHidden(CarBody, !bCopy);
	DevStats.bCarCopy |= bCopy;
	CarBody->SetWorldTransform(Car->GetComponentTransform());
	for (int32 End = 0; End < CarCouplers.Num(); ++End)
	{
		CarCouplers[End]->SetWorldTransform(CouplerSlack[End] * Car->GetComponentTransform());
		LoaderSetHidden(CarCouplers[End], !bCopy);
	}
	for (int32 Side = 0; Side < CarStakes.Num(); ++Side)
	{
		const double Height = Side == StationSide ? 1.0 - StakesDown : 1.0;
		CarStakes[Side]->SetWorldTransform(FTransform(FQuat::Identity, FVector(0.0, 0.0, LoaderStakeFootZ), FVector(1.0, 1.0, FMath::Max(Height, 0.01))) * Car->GetComponentTransform());
		LoaderSetHidden(CarStakes[Side], !bCopy || Height < 0.02);
	}
}

void UOSCargoSlideComponent::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	if (bCycling)
	{
		StopCycle(TEXT("base gone"));
	}
	HideCarCopy();
	SetUnderTrackDepth(0.0);   // never leave the base's track down in the pit
	for (UPrimitiveComponent* Part : LoaderParts)
	{
		if (Part)
		{
			Part->DestroyComponent();
		}
	}
	LoaderParts.Reset();
	InsideParts.Reset();
	Arms.Reset();
	Claws.Reset();
	Slats = nullptr;
	OverParts = nullptr;
	OverPanels = nullptr;
	UnderParts = nullptr;
	UnderSlats = nullptr;
	UnderDeck = nullptr;
	UnderWalls = nullptr;
	UnderFloor = nullptr;
	bLoaderBuilt = false;
	for (UStaticMeshComponent* Part : CarStakes)
	{
		if (Part)
		{
			Part->DestroyComponent();
		}
	}
	CarStakes.Reset();
	for (UStaticMeshComponent* Part : CarCouplers)
	{
		if (Part)
		{
			Part->DestroyComponent();
		}
	}
	CarCouplers.Reset();
	for (UStaticMeshComponent* Part : UnderCar)
	{
		if (Part)
		{
			Part->DestroyComponent();
		}
	}
	UnderCar.Reset();
	if (CarBody)
	{
		CarBody->DestroyComponent();
		CarBody = nullptr;
	}
	if (Box)
	{
		Box->DestroyComponent();
		Box = nullptr;
	}
	Super::EndPlay(EndPlayReason);
}
