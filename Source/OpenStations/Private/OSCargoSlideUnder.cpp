// The under-track bases' lift (EOSCargoLoaderKind::Under): the car goes down into a pit under the track and comes back up.
// The cycle (when each way runs, the hand-over to vanilla) is UOSCargoSlideComponent's.
//
// One way (in: the car arrives loaded and leaves empty; out: the reverse):
// - The car's couplers unhitch where they are seen, as knuckle couplers do: while still coupled, a pin puller at each pit
//   end (a mast that comes up out of the end wall beside the coupling) swings its boom over the coupling, hooks the
//   coupler's lock pin and pulls it up, then swings back and sinks out of the train's way; the car goes down 55 cm, its
//   coupler level, until the head is clear below the neighbour's (the heads don't overlap in plan, so it slides straight
//   out); there it stops, the knuckle opens, the coupler pulls back 10 cm and folds down, and the car goes on down. Coming
//   back: it stops 55 cm down, the coupler folds up and pushes in, the knuckle shuts, the car slides up into place and
//   the pin drops. The neighbours' couplers stay as they are.
// - A copy of the car (runtime cuts of the vanilla car: frame, stakes, couplers; the real car hidden) goes down on a lift
//   deck with the base's own track (its lightweight instances moved; mRailroadTrack).
// - Roller covers run out from drums along the pit's long rims and shut over it; the container goes (or comes) under them;
//   they roll back up, and the car comes up and couples again.
//
// The pit (base frame, cm): the base's container box, hidden (its collision stays: a floor over the pit at Z -22, so
// nobody falls in), the frame's posts and rails (Tools/create_assets.py), and vanilla concrete placed here: long walls at
// |Y| 340..380 under the rails (Z -60 down past the floor), a floor at Z -1000, and end walls just past the car's ends.
// Cars don't stop centred on their base (the over-track film measured +91 cm, the same on every car): the end walls and the
// lift follow the docked car (MeasureUnderCar), since the car's body (X +-754) fills the pit's length.

#include "OSCargoSlideComponent.h"

#include "OpenStationsLog.h"
#include "OSCargoSlideShared.h"
#include "OSLoaderSounds.h"
#include "OSRuntimeSlice.h"

#include "Buildables/FGBuildable.h"
#include "Buildables/FGBuildableTrainPlatform.h"
#include "Buildables/FGBuildableTrainPlatformCargo.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "InstanceData.h"
#include "UObject/UnrealType.h"

using namespace OpenStations::CargoSlide;

namespace
{
	const TCHAR* const UnderWallPath = TEXT("/Game/FactoryGame/Buildable/Building/Wall/ConcreteWallSet/SM_WallSet_Concrete_8x4.SM_WallSet_Concrete_8x4");
	const TCHAR* const UnderFloorPath = TEXT("/Game/FactoryGame/Buildable/Building/Foundation/ConcreteSet/Meshes/SM_Foundation_Concrete_8x1.SM_Foundation_Concrete_8x1");

	// ---- The pit (base frame, cm) ----
	constexpr double PitWallY0 = 340.0, PitWallY1 = 380.0;   // the long walls, under the frame's rails (Y 340..400)
	constexpr double PitTopZ = -60.0;                         // the rails' underside
	constexpr double PitFloorZ = -1000.0;                     // OpenStations::UnderPitBottom
	constexpr double PitRowHeight = 400.0;                    // the walls in rows of the vanilla 8 m x 4 m wall
	constexpr int32 PitRows = 3;                              // -60 down to -1260: the lowest row's foot under the floor
	// The end walls, this far past the car's ends (clear of the hanging couplers, 775), at least this thick and out to the
	// base's ends; two under bases' walls (car pitch 1600) stay a few cm apart: 776..796 and 804..824.
	constexpr double PitEndGap = 22.0, PitEndThick = 20.0;
	constexpr double FloorThick = 100.0;

	// ---- The car (car frame, cm) ----
	constexpr double CarHalfLength = 754.0;                   // the body's ends
	constexpr double CouplerPivotX = 750.0, CouplerPivotZ = 237.0;   // Loader_CarCoupler* origin (OSRuntimeSlice.cpp)
	// Unhitching: the coupler folds down only once its head is clear
	// below the neighbour's, and its knuckle opens first, so nothing passes through the neighbour's head. Folded 85 degrees
	// from a root pulled back 10 with the knuckle open, it reaches X 768.8, short of the pit's end wall (776).
	constexpr double CouplerRetract = 10.0;
	constexpr double CouplerDroopDeg = 85.0;
	constexpr double UnderClearDepth = 55.0;                  // the head (Z 214..261) clear below the neighbour's
	// The knuckle turns on its pin (coupler frame: front X 50, Y 18; the back coupler's turned about Z), opening outward.
	constexpr double KnucklePinX = 50.0, KnucklePinY = 18.0, KnuckleOpenDeg = 38.0;
	// The lock pin (ours only, on the copy): on the head's middle line, its top 2 cm under the head's top (car Z 260.7)
	// while locked, so a parked car looks as vanilla; pulled up 14 to unlatch. A 5 cm rod with a lifting eye on top.
	constexpr double LockPinX = 28.0, LockPinTopZ = 21.7, LockPinRaise = 14.0, LockPinHalf = 2.6, LockPinLength = 12.0;
	constexpr double LockEyeHalfX = 5.0, LockEyeHalfY = 2.0, LockEyeDrop = 8.0;
	// The cut face at the coupler's back (car X 740.8) is the drawbar's end: the bar measured at car X 740, Y -18.2..20.2,
	// Z 220.5..254.9 (the slicer's source mesh). The cap is that size, not the head's (the head's outline showed as a collar
	// around the bar once the coupler folded, dev102).
	constexpr double BarCentreY = 1.0, BarWidth = 38.4, BarCentreZ = 0.7, BarHeight = 34.4;   // coupler frame (front)
	/** Sanity limit on the car's measured offset along the track (the end walls follow it). */
	constexpr double UnderMaxCarOffset = 200.0;

	// ---- The lift (base frame, cm; Z at home) ----
	constexpr double UnderDepth = 840.0;                      // the tank's top (775 on the car) ends under the shut covers
	constexpr double DeckHalfX = 750.0, DeckHalfY = 295.0, DeckZ0 = -33.0, DeckZ1 = -2.0;
	constexpr double DrumY0 = 300.0, DrumY1 = 338.0, DrumZ0 = -42.0, DrumZ1 = -4.0;
	constexpr double CoverRun = DrumY0;                       // each side's cover runs from its drum to the middle
	constexpr int32 CoverSlats = 6;
	constexpr double CoverZ0 = -14.0, CoverZ1 = -4.0;
	constexpr double RamX = 500.0, RamY = 170.0, SleeveHalf = 30.0, PistonHalf = 20.0, SleeveTopZ = -880.0;
	// The pin pullers (base frame; the -X end's turned about Z): a mast on the end wall's inner edge (the covers end at the
	// pit's end - 5, X 771 from the car), between the car bodies (754..846 at the 1600 car pitch) and beside the coupling
	// (heads |Y| <= 37); a boom from its top that tips about X, upright when parked, flat over the pin when in (turning
	// about the post swept through the neighbour car's end); a line and hook from the boom's tip down to the pin's eye.
	// The mast stands inside the car's width, so it is up only while a docked car is worked: it comes up out of the end
	// wall with the boom upright and sinks back, the boom's tip under the rails (dev164: always up, a train would run
	// through it, and the parked boom stood out above the cars).
	constexpr double PostX = 779.0, PostHalfX = 7.0, PostY = 190.0, PostHalfY = 8.0, BoomZ = 330.0, BoomHalf = 4.0;
	constexpr double PostSunkZ = PitTopZ - PostY - BoomHalf * 2.0 - 10.0;   // the boom's pivot, sunk (-268): its upright tip at -78
	constexpr double HookHalf = 1.5, HookClawHalfX = 5.0, HookClawHeight = 3.0;

	// ---- The timeline (seconds at full speed; a shorter way runs all of it faster) ----
	// The puller: mast up, boom in, hook down onto the eye, pin up, hook up, boom back, mast down (the car starts down
	// meanwhile: the boom turns in the gap between the cars, the mast beside them).
	constexpr double PostUp0 = 0.0, PostUp1 = 0.9;
	constexpr double BoomIn0 = 0.9, BoomIn1 = 1.5, HookDown0 = 1.5, HookDown1 = 1.8, PinUp0 = 1.8, PinUp1 = 2.1;
	constexpr double HookUp0 = 2.1, HookUp1 = 2.3, BoomOut0 = 2.3, BoomOut1 = 2.9, PostDown0 = 2.9, PostDown1 = 3.8;
	// Down 55, stop: knuckle opens, pull back, fold down; on down. Covers shut, the load changes hands, covers open.
	constexpr double Clear0 = 2.4, Clear1 = 3.4, KnuckleOpen0 = 3.45, KnuckleOpen1 = 3.9, Pull0 = 3.9, Pull1 = 4.15;
	constexpr double Fold0 = 4.15, Fold1 = 4.75, Down0 = 4.8, Down1 = 7.3;
	constexpr double Shut0 = 7.4, Shut1 = 8.3, SwapAt = 8.7, Open0 = 9.1, Open1 = 10.0;
	// Up to 55, stop: fold up, push in, knuckle shuts; up into place; the pin drops.
	constexpr double Up0 = 10.7, Up1 = 13.2, Unfold0 = 13.25, Unfold1 = 13.85, Push0 = 13.85, Push1 = 14.1;
	constexpr double KnuckleShut0 = 14.15, KnuckleShut1 = 14.6, Home0 = 14.65, Home1 = 15.65, PinDrop0 = 15.7, PinDrop1 = 15.85;
	constexpr double UnderHalf = 15.9;

	double UnderRamp(double Time, double From, double To)
	{
		return Ease((Time - From) / (To - From));
	}

	/**
	 * Fits a plain block mesh (a vanilla wall or foundation) into Min..Max: its thinnest, middle and longest sides onto the
	 * box's, so a wall stands or lies whichever way its mesh was modelled. Bounds-based, so no size is assumed.
	 */
	FTransform FitBlock(const UStaticMesh* Mesh, const FVector& Min, const FVector& Max)
	{
		const FBoxSphereBounds Bounds = Mesh->GetBounds();
		const FVector MeshSize = (Bounds.BoxExtent * 2.0).ComponentMax(FVector(1.0));
		const FVector Size = (Max - Min).ComponentMax(FVector(0.1));
		const auto Order = [](const FVector& V)
		{
			TArray<int32> Axes = { 0, 1, 2 };
			Axes.StableSort([&V](int32 A, int32 B) { return V[A] < V[B]; });
			return Axes;
		};
		const TArray<int32> From = Order(MeshSize), To = Order(Size);
		// Row a of the matrix: where the mesh's axis a goes (UE matrices multiply row vectors).
		FVector Rows[3];
		FVector Scale;
		for (int32 K = 0; K < 3; ++K)
		{
			Rows[From[K]] = FVector::ZeroVector;
			Rows[From[K]][To[K]] = 1.0;
			Scale[From[K]] = Size[To[K]] / MeshSize[From[K]];
		}
		if ((Rows[0] ^ Rows[1]) != Rows[2])
		{
			Rows[From[0]] = -Rows[From[0]];   // keep it a rotation: turn the thinnest side over instead of mirroring
		}
		const FQuat Rotation(FMatrix(FPlane(Rows[0], 0.0), FPlane(Rows[1], 0.0), FPlane(Rows[2], 0.0), FPlane(0.0, 0.0, 0.0, 1.0)));
		return FTransform(Rotation, (Min + Max) * 0.5 - Rotation.RotateVector(Scale * Bounds.Origin), Scale);
	}

	/** Fits a mesh into Min..Max as it is (no turn): the lift deck from the crane's lid, the covers' planks. */
	FTransform FitAsIs(const UStaticMesh* Mesh, const FVector& Min, const FVector& Max)
	{
		const FBoxSphereBounds Bounds = Mesh->GetBounds();
		const FVector Scale = (Max - Min).ComponentMax(FVector(0.1)) / (Bounds.BoxExtent * 2.0).ComponentMax(FVector(1.0));
		return FTransform(FQuat::Identity, (Min + Max) * 0.5 - Scale * Bounds.Origin, Scale);
	}

	void SetInstances(UInstancedStaticMeshComponent* Parts, const TArray<FTransform>& Transforms)
	{
		if (!Parts)
		{
			return;
		}
		if (Parts->GetInstanceCount() != Transforms.Num())
		{
			Parts->ClearInstances();
			Parts->AddInstances(Transforms, false);
		}
		else
		{
			Parts->BatchUpdateInstancesTransforms(0, Transforms, false, true, true);
		}
	}
}

double UOSCargoSlideComponent::UnderHalfSeconds()
{
	return UnderHalf;
}

UOSCargoSlideComponent::FUnderPose UOSCargoSlideComponent::UnderPoseAt(double Seconds, bool bOut) const
{
	const double Way = FMath::Max(SlideTime, 0.01);
	const double U = FMath::Clamp(Way < UnderHalf ? Seconds * UnderHalf / Way : Seconds, 0.0, UnderHalf);
	FUnderPose Out;
	Out.Post = UnderRamp(U, PostUp0, PostUp1) - UnderRamp(U, PostDown0, PostDown1);
	Out.Boom = UnderRamp(U, BoomIn0, BoomIn1) - UnderRamp(U, BoomOut0, BoomOut1);
	Out.Hook = UnderRamp(U, HookDown0, HookDown1) - UnderRamp(U, HookUp0, HookUp1);
	// The pin drops (eased in only, like a weight let go); everything else is driven (eased both ways).
	const double Drop = FMath::Clamp((U - PinDrop0) / (PinDrop1 - PinDrop0), 0.0, 1.0);
	Out.Pin = UnderRamp(U, PinUp0, PinUp1) - Drop * Drop;
	Out.Knuckle = UnderRamp(U, KnuckleOpen0, KnuckleOpen1) - UnderRamp(U, KnuckleShut0, KnuckleShut1);
	Out.Retract = UnderRamp(U, Pull0, Pull1) - UnderRamp(U, Push0, Push1);
	Out.Droop = CouplerDroopDeg * (UnderRamp(U, Fold0, Fold1) - UnderRamp(U, Unfold0, Unfold1));
	Out.Depth = UnderClearDepth * (UnderRamp(U, Clear0, Clear1) - UnderRamp(U, Home0, Home1))
		+ (UnderDepth - UnderClearDepth) * (UnderRamp(U, Down0, Down1) - UnderRamp(U, Up0, Up1));
	Out.Covers = UnderRamp(U, Shut0, Shut1) - UnderRamp(U, Open0, Open1);
	Out.bLoaded = bOut ? U >= SwapAt : U < SwapAt;
	return Out;
}

void UOSCargoSlideComponent::EnsureUnderLoader()
{
	using OpenStations::RuntimeSlice::ELoaderMesh;
	using OpenStations::RuntimeSlice::GetLoaderMesh;
	UStaticMeshComponent* Station = StationBox.Get();
	AActor* Owner = GetOwner();
	if (HasLoader() || bLoaderFailed || !Station || !Owner || !Owner->GetRootComponent() || !IsViewerWithin(LoaderBuildDistance))
	{
		return;
	}
	UStaticMesh* Lid = GetLoaderMesh(ELoaderMesh::Lid);
	UStaticMesh* Slat = GetLoaderMesh(ELoaderMesh::Slat);
	UStaticMesh* Beam = LoadObject<UStaticMesh>(nullptr, LoaderBeamPath);
	UStaticMesh* Wall = LoadObject<UStaticMesh>(nullptr, UnderWallPath);
	UStaticMesh* Floor = LoadObject<UStaticMesh>(nullptr, UnderFloorPath);
	if (!Lid || !Slat || !Beam || !Wall || !Floor)
	{
		bLoaderFailed = true;
		// The box stays in its pit and the container slides into it on its own (the bare slide).
		UE_LOG(LogOpenStations, Warning, TEXT("LIFT %s: missing meshes (lid %d, slat %d, beam %d, wall %d, floor %d), bare slide"), *GetNameSafe(Owner),
			Lid ? 1 : 0, Slat ? 1 : 0, Beam ? 1 : 0, Wall ? 1 : 0, Floor ? 1 : 0);
		return;
	}
	// The pit in place of the box, whose collision stays as the floor over it. The base's own container sits in that box
	// (vanilla shows it there once the base holds one); with the box gone it stood in the pit, and the empty car came up
	// through it (dev83). The lift's own copy (Box) carries the load instead.
	Station->SetHiddenInGame(true);
	LoaderSetHidden(StationCargo.Get(), true);
	const auto MakeInstances = [this, Owner](UStaticMesh* Mesh)
	{
		UInstancedStaticMeshComponent* Parts = NewObject<UInstancedStaticMeshComponent>(Owner, NAME_None, RF_Transient);
		LoaderSetUpPart(Parts);
		Parts->SetStaticMesh(Mesh);
		Parts->SetupAttachment(Owner->GetRootComponent());
		Parts->RegisterComponent();
		LoaderParts.Add(Parts);
		return Parts;
	};
	UnderWalls = MakeInstances(Wall);
	UnderFloor = MakeInstances(Floor);
	UnderParts = MakeInstances(Beam);
	UnderSlats = MakeInstances(Slat);
	UnderDeck = AddPart(Lid, FTransform::Identity, false);
	// The base's own track rides the lift: a property, so no friend is needed for it.
	if (const FObjectPropertyBase* Property = FindFProperty<FObjectPropertyBase>(AFGBuildableTrainPlatform::StaticClass(), TEXT("mRailroadTrack")))
	{
		UnderTrack = Cast<AActor>(Property->GetObjectPropertyValue_InContainer(Owner));
	}
	bLoaderBuilt = true;
	UnderPitX = TNumericLimits<double>::Max();
	PlaceUnderPit();
	ApplyUnderPose(FUnderPose());
	LastPaint.Reset();
	CopyPaint();
	DevStats.bLoader = true;
#if OPENSTATIONS_DEV_COMMANDS
	const AFGBuildable* Track = Cast<AFGBuildable>(UnderTrack.Get());
	UE_LOG(LogOpenStations, Log, TEXT("[Dev] LIFT %s: built, %d parts, wall mesh %s, floor mesh %s, lid %s, slat %s; track %s with %d instance(s)"),
		*GetNameSafe(Owner), LoaderParts.Num(), *(Wall->GetBounds().BoxExtent * 2.0).ToCompactString(), *(Floor->GetBounds().BoxExtent * 2.0).ToCompactString(),
		*(Lid->GetBounds().BoxExtent * 2.0).ToCompactString(), *(Slat->GetBounds().BoxExtent * 2.0).ToCompactString(),
		*GetNameSafe(Track), Track ? Track->mInstanceHandles.Num() : -1);
#endif
}

void UOSCargoSlideComponent::MeasureUnderCar()
{
	const AActor* Owner = GetOwner();
	const USkeletalMeshComponent* Car = HiddenCar.Get();
	if (!Owner || !Car)
	{
		return;
	}
	const double X = Owner->GetActorTransform().InverseTransformPosition(Car->GetComponentLocation()).X;
	UnderCarX = FMath::Clamp(X, -UnderMaxCarOffset, UnderMaxCarOffset);
	if (FMath::Abs(UnderCarX - UnderPitX) > 1.0)
	{
#if OPENSTATIONS_DEV_COMMANDS
		UE_LOG(LogOpenStations, Log, TEXT("[Dev] LIFT %s: car at X %+.1f from the middle%s; pit laid out for it"), *GetNameSafe(Owner), X,
			FMath::Abs(X) > UnderMaxCarOffset ? TEXT(" (past the limit, clamped)") : TEXT(""));
#endif
		PlaceUnderPit();
	}
}

void UOSCargoSlideComponent::PlaceUnderPit()
{
	const UStaticMesh* Wall = UnderWalls ? UnderWalls->GetStaticMesh() : nullptr;
	const UStaticMesh* Floor = UnderFloor ? UnderFloor->GetStaticMesh() : nullptr;
	if (!Wall || !Floor)
	{
		return;
	}
	UnderPitX = UnderCarX;
	const double X0 = UnderCarX - CarHalfLength - PitEndGap, X1 = UnderCarX + CarHalfLength + PitEndGap;
	// The long walls and the floor: the base's length, or further where the end walls stand past it.
	const double Left = FMath::Min(-800.0, X0 - PitEndThick), Right = FMath::Max(800.0, X1 + PitEndThick), Middle = (Left + Right) * 0.5;
	TArray<FTransform> Walls;
	for (int32 Row = 0; Row < PitRows; ++Row)
	{
		const double Z1 = PitTopZ - Row * PitRowHeight, Z0 = Z1 - PitRowHeight;
		for (const double E : { -1.0, 1.0 })
		{
			Walls.Add(FitBlock(Wall, FVector(Left, FMath::Min(E * PitWallY0, E * PitWallY1), Z0), FVector(Middle, FMath::Max(E * PitWallY0, E * PitWallY1), Z1)));
			Walls.Add(FitBlock(Wall, FVector(Middle, FMath::Min(E * PitWallY0, E * PitWallY1), Z0), FVector(Right, FMath::Max(E * PitWallY0, E * PitWallY1), Z1)));
		}
		// The end walls reach out to the long walls' ends: where the car docks off centre, the near end stands back from the
		// base's end, and a thin wall left the rest of the footprint open (dev82: the ground far below showed through).
		Walls.Add(FitBlock(Wall, FVector(Left, -PitWallY0, Z0), FVector(X0, PitWallY0, Z1)));
		Walls.Add(FitBlock(Wall, FVector(X1, -PitWallY0, Z0), FVector(Right, PitWallY0, Z1)));
	}
	SetInstances(UnderWalls, Walls);
	TArray<FTransform> Floors;
	Floors.Add(FitBlock(Floor, FVector(Left, -400.0, PitFloorZ - FloorThick), FVector(Middle, 400.0, PitFloorZ)));
	Floors.Add(FitBlock(Floor, FVector(Middle, -400.0, PitFloorZ - FloorThick), FVector(Right, 400.0, PitFloorZ)));
	SetInstances(UnderFloor, Floors);
}

void UOSCargoSlideComponent::AnimateUnder(double Seconds, bool bOut)
{
	MeasureUnderCar();
	UStaticMeshComponent* Cargo = HiddenCargo.Get();
	if (!HiddenCar.IsValid())
	{
		// No copy of this car (another mod's car): it stays up, and its container comes and goes as vanilla shows it.
		ApplyUnderPose(FUnderPose());
		LoaderSetHidden(Cargo, bCargoHiddenBefore);
		HideBox();
		return;
	}
	const FUnderPose Next = UnderPoseAt(Seconds, bOut);
#if OPENSTATIONS_DEV_COMMANDS
	const double DepthBefore = UnderPose.Depth;
#endif
	ApplyUnderPose(Next);
#if OPENSTATIONS_DEV_COMMANDS
	// Halfway up, once per way: anything else showing in the pit (the base's or the car's parts that are not the lift's).
	if (DepthBefore >= UnderDepth * 0.5 && Next.Depth < UnderDepth * 0.5)
	{
		const FBox Pit = FBox(FVector(-900.0, -380.0, PitFloorZ), FVector(900.0, 380.0, -30.0)).TransformBy(GetOwner()->GetActorTransform());
		TArray<FString> Seen;
		const AActor* const Actors[] = { GetOwner(), HiddenCar.IsValid() ? HiddenCar->GetOwner() : nullptr };
		for (const AActor* Actor : Actors)
		{
			TInlineComponentArray<UPrimitiveComponent*> Prims(Actor);
			for (const UPrimitiveComponent* Prim : Prims)
			{
				const UStaticMeshComponent* AsMesh = Cast<UStaticMeshComponent>(Prim);
				if (Prim && Prim->IsVisible() && !LoaderParts.Contains(const_cast<UPrimitiveComponent*>(Prim)) && Prim != Box.Get()
					&& !UnderCar.Contains(const_cast<UStaticMeshComponent*>(AsMesh)) && Prim->Bounds.GetBox().Intersect(Pit))
				{
					Seen.Add(FString::Printf(TEXT("%s/%s (%s, Z %.0f..%.0f)"), *GetNameSafe(Actor), *Prim->GetName(),
						AsMesh ? *GetNameSafe(AsMesh->GetStaticMesh()) : *Prim->GetClass()->GetName(),
						Prim->Bounds.GetBox().Min.Z - GetOwner()->GetActorLocation().Z, Prim->Bounds.GetBox().Max.Z - GetOwner()->GetActorLocation().Z));
				}
			}
		}
		UE_LOG(LogOpenStations, Log, TEXT("[Dev] LIFT %s: halfway up, also in the pit: %s"), *GetNameSafe(GetOwner()),
			Seen.Num() > 0 ? *FString::Join(Seen, TEXT("; ")) : TEXT("nothing"));
	}
#endif
	LoaderSetHidden(Cargo, true);
	const UStaticMesh* Mesh = Box ? Box->GetStaticMesh() : nullptr;
	if (!Next.bLoaded || !Cargo || !Mesh)
	{
		HideBox();
		return;
	}
	// The load rides the car's copy: where the car's own sits, as far down as the lift.
	const FTransform OnCar = Cargo->GetComponentTransform();
	Box->SetWorldTransform(FTransform(OnCar.GetRotation(), OnCar.GetLocation() - GetOwner()->GetActorUpVector() * Next.Depth, OnCar.GetScale3D()));
	LoaderSetHidden(Box, false);
}

void UOSCargoSlideComponent::AddUnderCues(const FUnderPose& Before, TArray<FCue>& Out) const
{
	using OpenStations::LoaderSounds::ECue;
	const auto Add = [&Out](ECue Cue, float Seconds) { Out.Emplace(static_cast<uint8>(Cue), Seconds); };
	const auto Rose = [](double Old, double New, double Level) { return Old <= Level && New > Level; };
	const auto Fell = [](double Old, double New, double Level) { return Old >= Level && New < Level; };
	const FUnderPose& Now = UnderPose;
	// The puller: the mast coming up and sinking, the boom swinging in and back, the hook taking the pin, the pin pulled
	// and dropping home.
	if (Rose(Before.Post, Now.Post, 0.0))
	{
		Add(ECue::TraverseOut, float(PostUp1 - PostUp0));
	}
	if (Fell(Before.Post, Now.Post, 1.0))
	{
		Add(ECue::TraverseIn, float(PostDown1 - PostDown0));
	}
	if (Rose(Before.Boom, Now.Boom, 0.0))
	{
		Add(ECue::TraverseOut, float(BoomIn1 - BoomIn0));
	}
	if (Fell(Before.Boom, Now.Boom, 1.0))
	{
		Add(ECue::TraverseIn, float(BoomOut1 - BoomOut0));
	}
	if (Rose(Before.Hook, Now.Hook, 1.0 - 0.01))
	{
		Add(ECue::Grip, 0.0f);
	}
	if (Rose(Before.Pin, Now.Pin, 0.0))
	{
		Add(ECue::Pickup, float(PinUp1 - PinUp0));
	}
	if (Before.Pin > 0.0 && Now.Pin <= 0.0)
	{
		Add(ECue::EndStop, 0.0f);
	}
	// The coupler: the knuckle opening and shutting, the fold coming to its stop.
	if (Rose(Before.Knuckle, Now.Knuckle, 0.0))
	{
		Add(ECue::Release, float(KnuckleOpen1 - KnuckleOpen0));
	}
	if (Before.Knuckle > 0.0 && Now.Knuckle <= 0.0)
	{
		Add(ECue::Grip, 0.0f);
	}
	if (Rose(Before.Droop, Now.Droop, CouplerDroopDeg - 0.5))
	{
		Add(ECue::EndStop, 0.0f);
	}
	if (Rose(Before.Covers, Now.Covers, 0.0))
	{
		Add(ECue::HatchClose, 0.0f);
	}
	if (Fell(Before.Covers, Now.Covers, 1.0))
	{
		Add(ECue::HatchOpen, 0.0f);
	}
	// The lift: each run down and up (the stop at the clear depth splits both), the bottom, and home.
	if (Rose(Before.Depth, Now.Depth, 0.0))
	{
		Add(ECue::TraverseOut, float(Clear1 - Clear0));
	}
	if (Rose(Before.Depth, Now.Depth, UnderClearDepth + 0.5))
	{
		Add(ECue::TraverseOut, float(Down1 - Down0));
	}
	if (Fell(Before.Depth, Now.Depth, UnderDepth))
	{
		Add(ECue::TraverseIn, float(Up1 - Up0));
	}
	if (Fell(Before.Depth, Now.Depth, UnderClearDepth - 0.5))
	{
		Add(ECue::TraverseIn, float(Home1 - Home0));
	}
	if (Rose(Before.Depth, Now.Depth, UnderDepth - 0.5))
	{
		Add(ECue::SetDown, 0.0f);
	}
	if (Before.Depth > 0.0 && Now.Depth <= 0.0)
	{
		Add(ECue::SetDown, 0.0f);
	}
}

void UOSCargoSlideComponent::ApplyUnderPose(const FUnderPose& NewPose)
{
	UnderPose = NewPose;
	const UStaticMesh* Beam = UnderParts ? UnderParts->GetStaticMesh() : nullptr;
	const UStaticMesh* Slat = UnderSlats ? UnderSlats->GetStaticMesh() : nullptr;
	const UStaticMesh* Lid = UnderDeck ? UnderDeck->GetStaticMesh() : nullptr;
	if (!Beam || !Slat || !Lid)
	{
		return;
	}
	const double D = UnderPose.Depth;
	const double X0 = UnderPitX - CarHalfLength - PitEndGap, X1 = UnderPitX + CarHalfLength + PitEndGap;
	TArray<FTransform>& Parts = UnderInstances;
	Parts.Reset();
	for (const double E : { -1.0, 1.0 })
	{
		// The covers' drums along the long rims.
		Parts.Add(LoaderFitBeam(Beam, FVector(X0, FMath::Min(E * DrumY0, E * DrumY1), DrumZ0), FVector(X1, FMath::Max(E * DrumY0, E * DrumY1), DrumZ1)));
	}
	for (const double SX : { -1.0, 1.0 })
	{
		for (const double SY : { -1.0, 1.0 })
		{
			// The rams: a sleeve on the floor, a piston up to the deck.
			const double X = UnderCarX + SX * RamX, Y = SY * RamY;
			Parts.Add(LoaderFitBeam(Beam, FVector(X - SleeveHalf, Y - SleeveHalf, PitFloorZ), FVector(X + SleeveHalf, Y + SleeveHalf, SleeveTopZ)));
			Parts.Add(LoaderFitBeam(Beam, FVector(X - PistonHalf, Y - PistonHalf, PitFloorZ + 10.0), FVector(X + PistonHalf, Y + PistonHalf, DeckZ0 - D)));
		}
	}
	AddUnderPullers(Beam, Parts);
	SetInstances(UnderParts, Parts);
	// The covers: modelled shut (the last plank of each side at the middle), drawn back toward their drums by what hasn't
	// run out yet; a plank still on its drum is rolled up and not shown (moved under the deck, out of sight).
	TArray<FTransform>& Planks = UnderSlatInstances;
	Planks.Reset();
	const double Run = CoverRun * FMath::Clamp(UnderPose.Covers, 0.0, 1.0);
	const double Width = CoverRun / CoverSlats;
	for (const double E : { -1.0, 1.0 })
	{
		for (int32 K = 0; K < CoverSlats; ++K)
		{
			const double Out0 = CoverRun - (K + 1) * Width, Out1 = CoverRun - K * Width;   // distance from the middle, shut
			const double Back = CoverRun - Run;
			const bool bShown = Out0 + Back < CoverRun - 0.5;
			const double A = E * FMath::Min(Out0 + Back, CoverRun), B = E * FMath::Min(Out1 + Back, CoverRun);
			const double Z0 = bShown ? CoverZ0 : PitFloorZ - 50.0, Z1 = bShown ? CoverZ1 : PitFloorZ - 40.0;
			Planks.Add(FitAsIs(Slat, FVector(X0 + 5.0, FMath::Min(A, B), Z0), FVector(X1 - 5.0, FMath::Max(A, B), Z1)));
		}
	}
	SetInstances(UnderSlats, Planks);
	UnderDeck->SetRelativeTransform(FitAsIs(Lid, FVector(UnderCarX - DeckHalfX, -DeckHalfY, DeckZ0 - D), FVector(UnderCarX + DeckHalfX, DeckHalfY, DeckZ1 - D)));
	SetUnderTrackDepth(D);
	PlaceUnderCar();
}

void UOSCargoSlideComponent::PlaceUnderCar()
{
	USkeletalMeshComponent* Car = HiddenCar.Get();
	if (!Car || UnderCar.Num() < 11 || !GetOwner())
	{
		return;
	}
	const bool bCopy = !UnderPose.IsHome();
	if (!bCopy)
	{
		MeasureCouplers();   // as they last showed on the car itself
	}
	LoaderSetHidden(Car, bCopy || bCarHiddenBefore);
	DevStats.bCarCopy |= bCopy;
	const FTransform At = Car->GetComponentTransform() * FTransform(-GetOwner()->GetActorUpVector() * UnderPose.Depth);
	UnderCar[0]->SetWorldTransform(At);
	UnderCar[1]->SetWorldTransform(FTransform(FVector(0.0, 0.0, LoaderStakeFootZ)) * At);
	UnderCar[2]->SetWorldTransform(FTransform(FVector(0.0, 0.0, LoaderStakeFootZ)) * At);
	for (int32 Index = 3; Index < 5; ++Index)
	{
		// Each coupler pulls back along the car and folds down (about Y, its head going down at either end).
		const double Side = Index == 3 ? 1.0 : -1.0;
		const FTransform Coupler = CouplerFrame(Side) * At;
		UnderCar[Index]->SetWorldTransform(Coupler);
		UnderCar[Index + 6]->SetWorldTransform(CouplerSlackNow(Side) * At);   // its drawbar
		// Its knuckle turns on its pin, about the coupler's own up (the back coupler is the front one turned about Z, so
		// the same angle opens both).
		UnderCar[Index + 4]->SetWorldTransform(FTransform(FQuat(FVector::ZAxisVector, FMath::DegreesToRadians(KnuckleOpenDeg * UnderPose.Knuckle)),
			FVector(Side * KnucklePinX, Side * KnucklePinY, 0.0)) * Coupler);
		// Its cap: a copy of the coupler mirrored along the car (X scale negative) and squashed to a 3 cm slab, over the
		// head's back end (the cut, car X +-740.8). Mirrored, the head's closed front face turns to the cut, so it closes
		// the hole seen from the open side with the coupler's own look. Scaled across to the drawbar's end (BarWidth x
		// BarHeight), centred on it: the whole head's outline stood out around the bar like a collar (dev102).
		if (UnderCar[Index + 2]->GetStaticMesh())
		{
			constexpr double Squash = 0.04;
			const FBox Bounds = UnderCar[Index + 2]->GetStaticMesh()->GetBoundingBox();
			const FVector Size = Bounds.GetSize().ComponentMax(FVector(1.0));
			const FVector Middle = Bounds.GetCenter();
			const double CutX = Side > 0.0 ? Bounds.Min.X : Bounds.Max.X;
			const double ScaleY = BarWidth / Size.Y, ScaleZ = BarHeight / Size.Z;
			// Centred 1.5 cm outside the cut (toward the car's end), where dev101's plate sat.
			const FVector Centre(CutX - Side * 1.5, Side * BarCentreY, BarCentreZ);
			const FTransform Cap(FQuat::Identity, Centre - FVector(-Squash * Middle.X, ScaleY * Middle.Y, ScaleZ * Middle.Z), FVector(-Squash, ScaleY, ScaleZ));
			UnderCar[Index + 2]->SetWorldTransform(Cap * Coupler);
		}
	}
	for (UStaticMeshComponent* Part : UnderCar)
	{
		LoaderSetHidden(Part, !bCopy);
	}
}

FTransform UOSCargoSlideComponent::CouplerFrame(double Side) const
{
	// In the car's frame: pulled back along the car, folded down about Y (its head going down at either end).
	return FTransform(FQuat(FVector::YAxisVector, Side * FMath::DegreesToRadians(UnderPose.Droop)),
		FVector(Side * (CouplerPivotX - CouplerRetract * UnderPose.Retract), 0.0, CouplerPivotZ)) * CouplerSlackNow(Side);
}

FTransform UOSCargoSlideComponent::CouplerSlackNow(double Side) const
{
	// Where the car's animation holds it while it's coupled; gone by the time it has pulled back, so it folds from the same
	// place on every car.
	FTransform Slack;
	Slack.Blend(CouplerSlack[Side > 0.0 ? 0 : 1], FTransform::Identity, FMath::Clamp(UnderPose.Retract, 0.0, 1.0));
	return Slack;
}

void UOSCargoSlideComponent::AddUnderPullers(const UStaticMesh* Beam, TArray<FTransform>& Parts) const
{
	const USkeletalMeshComponent* Car = HiddenCar.Get();
	const USceneComponent* Root = GetOwner() ? GetOwner()->GetRootComponent() : nullptr;
	if (!Root)
	{
		return;
	}
	const FTransform ToBase = Root->GetComponentTransform().Inverse();
	// The lock pins, on the car's copy (base frame here: the parts are the base's): only while the copy shows. Where each
	// pin's eye is, the puller at that end of the pit reaches with its hook.
	double PinTopZ[2] = { BoomZ - 40.0, BoomZ - 40.0 };   // by base end (-X, +X); used only if there's no car
	double PinX[2] = { UnderCarX - PostX, UnderCarX + PostX };   // and where it stands along the track while coupled
	const bool bCopy = Car && !UnderPose.IsHome() && UnderCar.Num() >= 11;
	for (const double Side : { -1.0, 1.0 })
	{
		if (!Car)
		{
			break;
		}
		// As PlaceUnderCar places the coupler: the car's transform, then down by the lift's depth.
		const FTransform Coupler = CouplerFrame(Side) * (Car->GetComponentTransform() * FTransform(-GetOwner()->GetActorUpVector() * UnderPose.Depth));
		const FVector Top(Side * LockPinX, 0.0, LockPinTopZ + LockPinRaise * UnderPose.Pin);
		const FTransform Pin = FTransform(FQuat::Identity, Top) * Coupler * ToBase;
		const FVector At = Pin.GetLocation();
		const int32 End = At.X > UnderCarX ? 1 : 0;
		PinTopZ[End] = At.Z;
		PinX[End] = (FTransform(FVector(Side * (CouplerPivotX + LockPinX), 0.0, CouplerPivotZ)) * CouplerSlack[Side > 0.0 ? 0 : 1]
			* Car->GetComponentTransform() * ToBase).GetLocation().X;
		if (bCopy)
		{
			// The rod and its eye, in the coupler's frame (they tilt with it when it folds: the pin is in the head).
			const FTransform Frame = Pin;
			Parts.Add(LoaderFitBeam(Beam, FVector(-LockPinHalf, -LockPinHalf, -LockPinLength), FVector(LockPinHalf, LockPinHalf, 0.0)) * FTransform(Frame.GetRotation(), At));
			Parts.Add(LoaderFitBeam(Beam, FVector(-LockEyeHalfX, -LockEyeHalfY, -LockEyeDrop), FVector(LockEyeHalfX, LockEyeHalfY, 0.0)) * FTransform(Frame.GetRotation(), At));
		}
	}
	const double PivotZ = FMath::Lerp(PostSunkZ, BoomZ, FMath::Clamp(UnderPose.Post, 0.0, 1.0));
	for (const double E : { -1.0, 1.0 })
	{
		const double X = UnderCarX + E * PostX, Y = E * PostY;
		// The mast, from the pit's floor (it slides in the end wall's face) up past the boom.
		Parts.Add(LoaderFitBeam(Beam, FVector(X - PostHalfX, Y - PostHalfY, PitFloorZ), FVector(X + PostHalfX, Y + PostHalfY, PivotZ + BoomHalf * 2.0)));
		// The boom: from the mast's top toward the middle line (Y 0), tipped up by what's left of its swing.
		const double Up = (1.0 - FMath::Clamp(UnderPose.Boom, 0.0, 1.0)) * UE_DOUBLE_HALF_PI;
		const FVector Dir(0.0, -E * FMath::Cos(Up), FMath::Sin(Up));
		// Over the pin, which a coupler's slack moves a few cm along the track, but still on the mast's side.
		const FVector Pivot(FMath::Clamp(PinX[E > 0.0 ? 1 : 0], X - PostHalfX - 2.0, X + PostHalfX + 2.0), Y, PivotZ);
		const FQuat Tip = FQuat::FindBetweenNormals(FVector::YAxisVector, Dir);
		Parts.Add(LoaderFitBeam(Beam, FVector(-BoomHalf, 0.0, -BoomHalf), FVector(BoomHalf, PostY, BoomHalf)) * FTransform(Tip, Pivot));
		// The line and hook from the boom's tip: lowered onto the pin's eye, riding up with the pin, raised back.
		const FVector End = Pivot + Dir * PostY;
		const double Rest = End.Z - BoomHalf - HookClawHeight;
		const double Bottom = Rest + FMath::Clamp(UnderPose.Hook, 0.0, 1.0) * (PinTopZ[E > 0.0 ? 1 : 0] - Rest);
		if (End.Z - BoomHalf - Bottom > 0.5)
		{
			Parts.Add(LoaderFitBeam(Beam, FVector(End.X - HookHalf, End.Y - HookHalf, Bottom), FVector(End.X + HookHalf, End.Y + HookHalf, End.Z - BoomHalf)));
		}
		Parts.Add(LoaderFitBeam(Beam, FVector(End.X - HookClawHalfX, End.Y - HookHalf, Bottom - HookClawHeight), FVector(End.X + HookClawHalfX, End.Y + HookHalf, Bottom)));
	}
}

void UOSCargoSlideComponent::SetUnderTrackDepth(double Depth)
{
	if (FMath::IsNearlyEqual(Depth, UnderTrackDepth, 0.01))
	{
		return;
	}
	AFGBuildable* Track = Cast<AFGBuildable>(UnderTrack.Get());
	const AActor* Owner = GetOwner();
	if (!Track || !Owner)
	{
		UnderTrackDepth = Depth;
		return;
	}
	TArray<FInstanceOwnerHandlePtr>& Handles = Track->mInstanceHandles;
	if (UnderTrackDepth <= 0.0)
	{
		// Leaving home: where each instance is, to put it back exactly, and what SetLocalTransform's "local" is. It is not
		// the track actor's frame (dev80: an instance set to its track-relative transform reported world (0, 0, -103)), so
		// it is measured, not assumed: set each instance to its own world transform as if "local" were world, read where
		// that put it, and keep the difference (Local * Frame = World). Identity if "local" is world space; then the
		// measuring set changes nothing. All in one call, so nothing is drawn in between.
		UnderTrackHome.Reset();
		UnderTrackFrames.Reset();
		for (const FInstanceOwnerHandlePtr& Handle : Handles)
		{
			if (Handle.IsValid() && Handle->IsInstanced())
			{
				const FTransform Home = Handle->GetWorldTransform();
				Handle->SetLocalTransform(Home);
				UnderTrackHome.Add(Home);
				UnderTrackFrames.Add(Home.Inverse() * Handle->GetWorldTransform());
			}
			else
			{
				UnderTrackHome.Add(FTransform::Identity);
				UnderTrackFrames.Add(FTransform::Identity);
			}
		}
	}
	UnderTrackDepth = Depth;
	if (UnderTrackHome.Num() != Handles.Num())
	{
		return;   // the track remade its instances meanwhile: leave them where it put them
	}
	const FVector Down = -Owner->GetActorUpVector() * Depth;
	for (int32 Index = 0; Index < Handles.Num(); ++Index)
	{
		if (Handles[Index].IsValid() && Handles[Index]->IsInstanced())
		{
			FTransform World = UnderTrackHome[Index];
			World.AddToTranslation(Down);
			Handles[Index]->SetLocalTransform(World * UnderTrackFrames[Index].Inverse());
		}
	}
#if OPENSTATIONS_DEV_COMMANDS
	// Once: the measured frame and whether the first instance went where it should.
	if (!bUnderTrackLogged && Depth > 100.0 && Handles.Num() > 0 && Handles[0].IsValid() && Handles[0]->IsInstanced())
	{
		bUnderTrackLogged = true;
		const FVector Want = UnderTrackHome[0].GetLocation() + Down;
		const FVector Got = Handles[0]->GetWorldTransform().GetLocation();
		UE_LOG(LogOpenStations, Log, TEXT("[Dev] LIFT %s: track %d instance(s) down %.0f: first wanted %s, got %s (off by %.1f); local frame %s"),
			*GetNameSafe(Owner), Handles.Num(), Depth, *Want.ToCompactString(), *Got.ToCompactString(), FVector::Dist(Want, Got),
			*UnderTrackFrames[0].GetLocation().ToCompactString());
	}
#endif
}

void UOSCargoSlideComponent::StepUnderRetreat(double DeltaSeconds)
{
	// Cut short: the covers roll up, the lift comes up to the clear depth, the coupler folds up, pushes in and its knuckle
	// shuts, the lift comes home, the pin drops and the puller parks and sinks. Each from wherever it was, in that order, so
	// the coupler never swings through the neighbour's head.
	FUnderPose Next = UnderPose;
	Next.bLoaded = false;
	const double ClearAt = (Next.Droop > 0.0 || Next.Retract > 0.0 || Next.Knuckle > 0.0) ? UnderClearDepth : 0.0;
	if (Next.Covers > 0.0)
	{
		Next.Covers = FMath::Max(0.0, Next.Covers - DeltaSeconds / 0.6);
	}
	else if (Next.Depth > ClearAt)
	{
		Next.Depth = FMath::Max(ClearAt, Next.Depth - DeltaSeconds * 300.0);
	}
	else if (Next.Droop > 0.0)
	{
		Next.Droop = FMath::Max(0.0, Next.Droop - DeltaSeconds * 160.0);
	}
	else if (Next.Retract > 0.0)
	{
		Next.Retract = FMath::Max(0.0, Next.Retract - DeltaSeconds / 0.3);
	}
	else if (Next.Knuckle > 0.0)
	{
		Next.Knuckle = FMath::Max(0.0, Next.Knuckle - DeltaSeconds / 0.45);
	}
	else if (Next.Depth > 0.0)
	{
		Next.Depth = FMath::Max(0.0, Next.Depth - DeltaSeconds * 60.0);
	}
	else if (Next.Pin > 0.0)
	{
		Next.Pin = FMath::Max(0.0, Next.Pin - DeltaSeconds / 0.15);
	}
	else if (Next.Hook > 0.0 || Next.Boom > 0.0)
	{
		Next.Hook = FMath::Max(0.0, Next.Hook - DeltaSeconds / 0.3);
		Next.Boom = FMath::Max(0.0, Next.Boom - DeltaSeconds / 0.6);
	}
	else
	{
		// Last, so the boom is upright before it goes down into the end wall.
		Next.Post = FMath::Max(0.0, Next.Post - DeltaSeconds / 0.6);
	}
	ApplyUnderPose(Next);
	if (Next.IsHome())
	{
		bRetreat = false;
		SetComponentTickInterval(IdleTickInterval);
	}
}
