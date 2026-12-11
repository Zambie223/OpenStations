// The under-track bases' lift (EOSCargoLoaderKind::Under): the car goes down into a pit under the track and comes back up.
// The cycle (when each way runs, the hand-over to vanilla) is UOSCargoSlideComponent's.
//
// One way (in: the car arrives loaded and leaves empty; out: the reverse):
// - The car's couplers unhitch where they are seen: a latch knock, a short pull back, the head dropping to hang from its
//   root; after the lift is up, the reverse. The neighbours' couplers stay as they are (other cars' meshes).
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
	// Unhitching where it is seen (drawn into the body, the coupler just vanished, dev80; folded aside it went under the
	// car's end deck, dev82): a latch knock, a short pull back, then the head drops and hangs from its root like a loose
	// drawbar; rehitching swings it back up into the neighbour's head, pushes in and knocks. The head is 64 long from its
	// root, -23..24 in Z about it; hanging 80 degrees down from a root pulled back 10, it spans X 716..775 (its top face
	// swings outward): clear of the neighbour's tip (786) as the car goes down and of the pit's end walls (776, 1 cm), and
	// seen below the car's end (754).
	constexpr double CouplerRetract = 10.0;                   // tip 814 -> 804, still in the neighbour's head
	constexpr double CouplerDroopDeg = 80.0;
	constexpr double CouplerKickDeg = 6.0;                    // the latch knock, aside and back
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

	// ---- The timeline (seconds at full speed; a shorter way runs all of it faster) ----
	// Unhitch: knock 0.1..0.35, pull back 0.4..0.7, drop 0.75..1.35. Rehitch after the lift is up: raise, push in, knock.
	constexpr double Knock0 = 0.1, Knock1 = 0.35, Pull0 = 0.4, Pull1 = 0.7, Drop0 = 0.75, Drop1 = 1.35;
	constexpr double Down0 = 1.5, Down1 = 5.0, Shut0 = 5.1, Shut1 = 6.0, SwapAt = 6.4, Open0 = 6.8, Open1 = 7.7;
	constexpr double Up0 = 8.4, Up1 = 11.9, Raise0 = 11.95, Raise1 = 12.45, Push0 = 12.5, Push1 = 12.85;
	constexpr double Latch0 = 12.88, Latch1 = 13.13;
	constexpr double UnderHalf = 13.2;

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
	const auto Knock = [U](double From, double To)
	{
		const double Middle = (From + To) * 0.5;
		return UnderRamp(U, From, Middle) - UnderRamp(U, Middle, To);
	};
	Out.Swing = CouplerKickDeg * (Knock(Knock0, Knock1) + Knock(Latch0, Latch1));
	// The drop falls (eased in only, like a weight let go); the raise is driven (eased both ways).
	const double Fall = FMath::Clamp((U - Drop0) / (Drop1 - Drop0), 0.0, 1.0);
	Out.Droop = CouplerDroopDeg * (Fall * Fall - UnderRamp(U, Raise0, Raise1));
	Out.Retract = UnderRamp(U, Pull0, Pull1) - UnderRamp(U, Push0, Push1);
	Out.Depth = UnderDepth * (UnderRamp(U, Down0, Down1) - UnderRamp(U, Up0, Up1));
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
	// through it (dev83, user). The lift's own copy (Box) carries the load instead.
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
	if (!Car || UnderCar.Num() < 5 || !GetOwner())
	{
		return;
	}
	const bool bCopy = !UnderPose.IsHome();
	LoaderSetHidden(Car, bCopy || bCarHiddenBefore);
	DevStats.bCarCopy |= bCopy;
	const FTransform At = Car->GetComponentTransform() * FTransform(-GetOwner()->GetActorUpVector() * UnderPose.Depth);
	UnderCar[0]->SetWorldTransform(At);
	UnderCar[1]->SetWorldTransform(FTransform(FVector(0.0, 0.0, LoaderStakeFootZ)) * At);
	UnderCar[2]->SetWorldTransform(FTransform(FVector(0.0, 0.0, LoaderStakeFootZ)) * At);
	for (int32 Index = 3; Index < 5; ++Index)
	{
		// Each coupler pulls back along the car, knocks aside (about Z) and drops (about Y, its head going down at either end).
		const double Side = Index == 3 ? 1.0 : -1.0;
		const FQuat Turn = FQuat(FVector::YAxisVector, Side * FMath::DegreesToRadians(UnderPose.Droop))
			* FQuat(FVector::ZAxisVector, Side * FMath::DegreesToRadians(UnderPose.Swing));
		UnderCar[Index]->SetWorldTransform(FTransform(Turn, FVector(Side * (CouplerPivotX - CouplerRetract * UnderPose.Retract), 0.0, CouplerPivotZ)) * At);
		// Its cap: a copy of the coupler mirrored along the car (X scale negative) and squashed to 3 cm, over the head's
		// back end, the cut at car X +-738 (the coupler's bounds from its pivot: X -9..64 front / -64..9 back, Y +-37,
		// Z -23..24; Loader_CarCouplerFront/Back in the mesh report). Mirrored, the head's closed front face turns to
		// the cut, so it closes the hole seen from the open side (the cut copy itself has no face there). Its outline in
		// Y and Z is the whole coupler's, so it covers the cut face. Hidden in the car's end while level.
		if (UnderCar.IsValidIndex(Index + 2) && UnderCar[Index + 2]->GetStaticMesh())
		{
			constexpr double Squash = 0.04;
			const FBox Bounds = UnderCar[Index + 2]->GetStaticMesh()->GetBoundingBox();
			const double CutX = Side > 0.0 ? Bounds.Min.X : Bounds.Max.X;
			// Centred 1.5 cm outside the cut (toward the car's end), where dev101's plate sat.
			const double Centre = CutX - Side * 1.5;
			const FTransform Cap(FQuat::Identity, FVector(Centre + Squash * 0.5 * (Bounds.Min.X + Bounds.Max.X), 0.0, 0.0), FVector(-Squash, 1.0, 1.0));
			UnderCar[Index + 2]->SetWorldTransform(Cap * UnderCar[Index]->GetComponentTransform());
		}
	}
	for (UStaticMeshComponent* Part : UnderCar)
	{
		LoaderSetHidden(Part, !bCopy);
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
	// Cut short: the covers roll up, the lift comes up, the couplers come out. Each from wherever it was.
	FUnderPose Next = UnderPose;
	Next.bLoaded = false;
	if (Next.Covers > 0.0)
	{
		Next.Covers = FMath::Max(0.0, Next.Covers - DeltaSeconds / 0.6);
	}
	else if (Next.Depth > 0.0)
	{
		Next.Depth = FMath::Max(0.0, Next.Depth - DeltaSeconds * 300.0);
	}
	else if (Next.Droop > 0.0)
	{
		Next.Droop = FMath::Max(0.0, Next.Droop - DeltaSeconds * 160.0);   // raised first, then pushed in
	}
	else
	{
		Next.Retract = FMath::Max(0.0, Next.Retract - DeltaSeconds / 0.3);
		Next.Swing = FMath::Max(0.0, Next.Swing - DeltaSeconds * 60.0);
	}
	ApplyUnderPose(Next);
	if (Next.IsHome())
	{
		bRetreat = false;
		SetComponentTickInterval(IdleTickInterval);
	}
}
