#include "OSCraneDrive.h"

#include "OSCargoSlideComponent.h"
#include "OSPieceRegistry.h"
#include "OSStationPiece.h"
#include "OpenStationsConstants.h"
#include "OpenStationsLog.h"

#include "Buildables/FGBuildableTrainPlatform.h"
#include "Buildables/FGBuildableTrainPlatformCargo.h"
#include "Components/PoseableMeshComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/World.h"
#include "FGFreightWagon.h"

namespace
{
	const FName SkeletonName(TEXT("MainMesh_skl"));
	const FName CargoName(TEXT("SM_Freight_Cargo"));
	const FName BoxName(TEXT("SM_DockingContainer_01"));
	const FName TankName(TEXT("SM_DockingContainerLiquid_01"));
	const FName CargoSocket(TEXT("cargo"));

	// Bones (SK_DockingPlatform_01): the trolley on the beam (its wheels are its children), the hoist under it (claws below
	// it; vanilla adds its docking offset here), the moving container's bone (a child of the hoist, animated on its own while
	// the crane runs empty) and the two cable anchors on the root (the only cable bones with vertices).
	const FName RailBone(TEXT("clawRail"));
	const FName HoistBone(TEXT("clawRailTransform"));
	const FName CargoBone(TEXT("cargo"));
	const FName CableBones[] = { TEXT("cable_02"), TEXT("cable_05") };

	/** Vanilla's crane over the box (component Y); 0 is over vanilla's track (dev63 crane log). */
	constexpr double ParkY = 1104.0;
	/** Our track in the skeleton's frame: the skeleton sits 400 cm toward the track (create_assets CARGO_SKELETON_SHIFT_Y). */
	constexpr double TrackY = 400.0;
	constexpr double MaxCarOffset = 300.0;
	/** The hoist eases onto the car's offset and back like vanilla's (its ModifyBone alpha, interp speed 1.5). */
	constexpr float OffsetInterpSpeed = 1.5f;
	/** After undocking, the crane runs home (vanilla: back at rest about 2 s after the transfer ends). */
	constexpr double SettleSeconds = 5.0;
	constexpr float CraneIdleTickInterval = 0.25f;

	double MapY(double Y) { return TrackY + Y * (ParkY - TrackY) / ParkY; }
	/** 1 over the track, 0 over the box. */
	double OverTrack(double Y) { return 1.0 - FMath::Clamp(Y / ParkY, 0.0, 1.0); }
}

UOSCraneDrive::UOSCraneDrive()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.bStartWithTickEnabled = true;
	PrimaryComponentTick.TickInterval = CraneIdleTickInterval;
	// After the skeleton's animation (a prerequisite too) has finished for the frame.
	PrimaryComponentTick.TickGroup = TG_PostUpdateWork;
	bAutoActivate = true;
}

void UOSCraneDrive::AddTo(AFGBuildableTrainPlatformCargo* Base, UOSCargoSlideComponent* Slide)
{
	if (!Base || !Slide || Base->IsNetMode(NM_DedicatedServer) || Base->FindComponentByClass<UOSCraneDrive>())
	{
		return;
	}
	USkeletalMeshComponent* Skeleton = nullptr;
	for (USkeletalMeshComponent* Mesh : TInlineComponentArray<USkeletalMeshComponent*>(Base))
	{
		if (Mesh && Mesh->GetFName() == SkeletonName && Mesh->GetSkinnedAsset())
		{
			Skeleton = Mesh;
		}
	}
	UStaticMeshComponent* Cargo = nullptr;
	UStaticMeshComponent* Box = nullptr;
	for (UStaticMeshComponent* Mesh : TInlineComponentArray<UStaticMeshComponent*>(Base))
	{
		if (Mesh && Mesh->GetFName() == CargoName)
		{
			Cargo = Mesh;
		}
		else if (Mesh && (Mesh->GetFName() == BoxName || Mesh->GetFName() == TankName))
		{
			Box = Mesh;
		}
	}
	if (!Skeleton || !Cargo)
	{
		UE_LOG(LogOpenStations, Warning, TEXT("Crane %s: no crane skeleton or moving container (%d, %d): no crane"), *GetNameSafe(Base),
			Skeleton ? 1 : 0, Cargo ? 1 : 0);
		return;
	}
	UOSCraneDrive* Drive = NewObject<UOSCraneDrive>(Base, TEXT("OSCraneDrive"), RF_Transient);
	Drive->Slide = Slide;
	Drive->Skeleton = Skeleton;
	Drive->Cargo = Cargo;
	Drive->StationBox = Box;
	Drive->RegisterComponent();
	Drive->AddTickPrerequisiteComponent(Skeleton);
}

bool UOSCraneDrive::WantsCrane() const
{
	AFGBuildable* Base = Cast<AFGBuildable>(GetOwner());
	if (!Base)
	{
		return false;
	}
	if (HasSlot < 0)
	{
		// Class-level: bases with ports above have no gantry slot (a converted save may still put a gantry over one).
		const_cast<UOSCraneDrive*>(this)->HasSlot = AOSStationPiece::HasGantrySlot(Base) ? 1 : 0;
	}
	const UOSPieceRegistry* Registry = HasSlot ? UOSPieceRegistry::Get(GetWorld()) : nullptr;
	if (!Registry)
	{
		return false;
	}
	TArray<AOSStationPiece*> Gantries;
	Registry->GetGantriesOn(Base, Gantries);
	return Gantries.ContainsByPredicate([](const AOSStationPiece* Gantry) { return Gantry && Gantry->CarriesCrane(); });
}

void UOSCraneDrive::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
	const AFGBuildableTrainPlatformCargo* Base = Cast<AFGBuildableTrainPlatformCargo>(GetOwner());
	UOSCargoSlideComponent* Loader = Slide.Get();
	const UWorld* World = GetWorld();
	if (!Base || !Loader || !World || !Skeleton.IsValid() || !Cargo.IsValid())
	{
		return;
	}
	const bool bDocked = Base->GetDockedActor() != nullptr || Base->GetDockingStatus() != ETrainPlatformDockingStatus::ETPDS_None;
	const bool bWants = WantsCrane();
	if (bWants != bOn && !bDocked && !Loader->IsCycling())
	{
		SetOn(bWants);
	}
	if (!bOn)
	{
		return;
	}
	const double Now = World->GetTimeSeconds();
	if (bDocked)
	{
		BusyUntil = Now + SettleSeconds;
		FVector Centre;
		if (UOSCargoSlideComponent::GetCarCargoCentre(Cast<AFGFreightWagon>(Base->GetDockedActor()), Centre))
		{
			CarOffsetX = FMath::Clamp(Base->GetActorTransform().InverseTransformPosition(Centre).X, -MaxCarOffset, MaxCarOffset);
		}
	}
	OffsetAlpha = FMath::FInterpTo(OffsetAlpha, bDocked ? 1.0f : 0.0f, DeltaTime, OffsetInterpSpeed);
	SetBusy(Now < BusyUntil);
	if (bBusy)
	{
		CopyLook();
		DrivePose();
	}
#if OPENSTATIONS_DEV_COMMANDS
	const UStaticMeshComponent* Moving = Cargo.Get();
	if (bDocked && Crane && Moving)
	{
		FVector CarCentre;
		if (Moving->GetVisibleFlag() && !Moving->bHiddenInGame && Moving->GetStaticMesh()
			&& UOSCargoSlideComponent::GetCarCargoCentre(Cast<AFGFreightWagon>(Base->GetDockedActor()), CarCentre))
		{
			const double Distance = FVector::Dist(Moving->GetComponentTransform().TransformPosition(Moving->GetStaticMesh()->GetBounds().Origin), CarCentre);
			DevStats.Closest = DevStats.Closest < 0.0 ? Distance : FMath::Min(DevStats.Closest, Distance);
		}
		const double RailY = Base->GetActorTransform().InverseTransformPosition(Crane->GetBoneLocation(RailBone)).Y;
		DevStats.RailMinY = FMath::Min(DevStats.RailMinY, RailY);
		DevStats.RailMaxY = FMath::Max(DevStats.RailMaxY, RailY);
		++DevStats.Samples;
	}
#endif
}

void UOSCraneDrive::SetOn(bool bNewOn)
{
	USkeletalMeshComponent* Skel = Skeleton.Get();
	UStaticMeshComponent* Moving = Cargo.Get();
	UOSCargoSlideComponent* Loader = Slide.Get();
	AActor* Owner = GetOwner();
	if (bOn == bNewOn || !Skel || !Moving || !Loader || !Owner)
	{
		return;
	}
	if (bNewOn)
	{
		if (!Crane)
		{
			Crane = NewObject<UPoseableMeshComponent>(Owner, TEXT("OSCrane"), RF_Transient);
			Crane->SetSkinnedAssetAndUpdate(Skel->GetSkinnedAsset());
			Crane->SetMobility(EComponentMobility::Movable);
			Crane->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			Crane->SetGenerateOverlapEvents(false);
			Crane->SetCanEverAffectNavigation(false);
			Crane->SetupAttachment(Skel->GetAttachParent());
			Crane->SetRelativeTransform(Skel->GetRelativeTransform());
			Crane->RegisterComponent();
			for (int32 Index = 0; Index < Skel->GetNumMaterials(); ++Index)
			{
				Crane->SetMaterial(Index, Skel->GetMaterial(Index));
			}
		}
		Crane->SetHiddenInGame(false);
		SkeletonTickBefore = static_cast<uint8>(Skel->VisibilityBasedAnimTickOption);
		Loader->SetCraneMode(true);
		Moving->AttachToComponent(Crane, FAttachmentTransformRules::KeepRelativeTransform, CargoSocket);
		LastPaint.Reset();
		// Animate for a moment, so the copy starts from vanilla's resting pose (over the track), not the mesh's bind pose.
		BusyUntil = (GetWorld() ? GetWorld()->GetTimeSeconds() : 0.0) + SettleSeconds;
		bOn = true;
	}
	else
	{
		bOn = false;
		SetBusy(false);
		Moving->AttachToComponent(Skel, FAttachmentTransformRules::KeepRelativeTransform, CargoSocket);
		if (Crane)
		{
			Crane->SetHiddenInGame(true);
		}
		Loader->SetCraneMode(false);
	}
	UE_LOG(LogOpenStations, Log, TEXT("Crane %s: %s"), *GetNameSafe(Owner), bOn ? TEXT("on (crane gantry)") : TEXT("off (side loader)"));
}

void UOSCraneDrive::SetBusy(bool bNewBusy)
{
	USkeletalMeshComponent* Skel = Skeleton.Get();
	if (bBusy == bNewBusy || !Skel)
	{
		return;
	}
	bBusy = bNewBusy;
	if (bBusy)
	{
		// Hidden, the skeleton would only animate while rendered.
		Skel->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
		SetComponentTickInterval(0.0f);
	}
	else
	{
		if (bOn)
		{
			DrivePose();   // the resting pose, kept until the next docking
		}
		Skel->VisibilityBasedAnimTickOption = static_cast<EVisibilityBasedAnimTickOption>(SkeletonTickBefore);
		SetComponentTickInterval(CraneIdleTickInterval);
	}
}

void UOSCraneDrive::DrivePose()
{
	USkeletalMeshComponent* Skel = Skeleton.Get();
	if (!Crane || !Skel || Skel->GetBoneSpaceTransforms().IsEmpty())
	{
		return;
	}
	Crane->CopyPoseFromSkeletalComponent(Skel);
	const FVector Rail = Skel->GetBoneLocation(RailBone, EBoneSpaces::ComponentSpace);
	const FVector Hoist = Skel->GetBoneLocation(HoistBone, EBoneSpaces::ComponentSpace);
	const FVector Load = Skel->GetBoneLocation(CargoBone, EBoneSpaces::ComponentSpace);
	const double Offset = CarOffsetX * OffsetAlpha;
	// Parents first: each call works out the bone's local transform from its parent's current one. The trolley and the
	// cable anchors follow our beam, centred on vanilla's mirror axis; the hoist and the container keep vanilla's X to the
	// box (and to each other) and slide along to the car's container toward the track.
	const double BeamX = -OpenStations::FreightBeamAxisX;
	Crane->SetBoneLocationByName(RailBone, FVector(Rail.X + BeamX, MapY(Rail.Y), Rail.Z), EBoneSpaces::ComponentSpace);
	Crane->SetBoneLocationByName(HoistBone, FVector(Rail.X + Offset * OverTrack(Rail.Y), MapY(Hoist.Y), Hoist.Z), EBoneSpaces::ComponentSpace);
	// The container's bone hangs from the hoist, so its X already holds vanilla's docking offset (hoist minus trolley): out.
	const double VanillaOffset = Hoist.X - Rail.X;
	Crane->SetBoneLocationByName(CargoBone, FVector(Load.X - VanillaOffset + Offset * OverTrack(Load.Y), MapY(Load.Y), Load.Z), EBoneSpaces::ComponentSpace);
	for (const FName& Cable : CableBones)
	{
		const FVector Anchor = Skel->GetBoneLocation(Cable, EBoneSpaces::ComponentSpace);
		Crane->SetBoneLocationByName(Cable, FVector(Anchor.X + BeamX, MapY(Anchor.Y), Anchor.Z), EBoneSpaces::ComponentSpace);
	}
}

void UOSCraneDrive::CopyLook()
{
	const USkeletalMeshComponent* Skel = Skeleton.Get();
	const UStaticMeshComponent* Box = StationBox.Get();
	if (!Crane || !Skel)
	{
		return;
	}
	// The base's paint: on the skeleton (vanilla paints all of the building's meshes), else on the box.
	const TArray<float>& Paint = !Skel->GetCustomPrimitiveData().Data.IsEmpty() || !Box ? Skel->GetCustomPrimitiveData().Data : Box->GetCustomPrimitiveData().Data;
	if (Paint == LastPaint)
	{
		return;
	}
	LastPaint = Paint;
	for (int32 Index = 0; Index < Paint.Num(); ++Index)
	{
		Crane->SetCustomPrimitiveDataFloat(Index, Paint[Index]);
	}
}

void UOSCraneDrive::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	if (Crane)
	{
		Crane->DestroyComponent();
		Crane = nullptr;
	}
	Super::EndPlay(EndPlayReason);
}
