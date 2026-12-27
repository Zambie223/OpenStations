// The over-track bases' hoist (EOSCargoLoaderKind::Over): a bi-fold hatch under the box, a spreader on cables from a
// trolley under the box's lid. The cycle (when each way runs, the hand-over to vanilla) is UOSCargoSlideComponent's.
//
// Geometry (base frame, cm), measured on the vanilla meshes, the box raised to Z 966..1599 (Tools/create_assets.py):
// - The box (SM_DockingContainer_01; the freight one on fluid bases too, see OSRuntimeSlice.cpp) without its floor or
//   recessed roof panel. Its bottom side rails end at Z 1007 (box frame -553), outside |Y| 269..276; its end walls come
//   down to Z 966 from |X| 707. Inside (|X| < 700) it is clear from Y -276 to 269 up to Z 1260, -269..264 to 1360, and
//   -266..235 at Z 1520..1540 (a lip only a tank's dome reaches, |Y| < 23 there).
// - The hatch: a bi-fold leaf on each side, hinged at Y +-342 just outside the bottom rails at their underside, so the
//   shut hatch closes against them. Each leaf is an outer panel on the hinge and an inner panel on a fold hinge, both
//   171 wide and 2 x 694 long (clear of the end walls); the inner panels' tips run in a guide channel under each end wall
//   (X +-702..712). Released, a leaf folds down into a V under gravity (simulated below) with its tip rolling out along
//   the channel, the panels clap together, and the folded pair swings out and back on its hinge. Then carriages on a
//   rack at each end post drive the folded leaves up beside the box, out of the way.
// - The spreader: a ring (open in the middle, so a tank's dome and walkway stand up through it), claws at its corners,
//   on four cables from the trolley. It comes down on the load's top edge (the container's roof, the tank's rim).
// - Loads: the freight container X +-670, Y +-210, Z 283..740 on the car; the tank X +-722 (only an end flange past
//   +-698, Z 590..609), Y +-252 (Z 575..600), Z 287..804 (the dome, |X|,|Y| < 118). Through the hatch the tank is drawn
//   3% shorter (OverSqueeze), so its end flanges pass inside the guide channels.

#include "OSCargoSlideComponent.h"

#include "OpenStationsLog.h"
#include "OSCargoSlideShared.h"
#include "OSLoaderSounds.h"
#include "OSRuntimeSlice.h"

#include "Buildables/FGBuildableTrainPlatformCargo.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"

using namespace OpenStations::CargoSlide;

namespace
{
	// ---- The hatch (base frame, cm; Z from the box: OverHingeZ) ----
	constexpr double HingeY = 342.0;
	constexpr double HalfLeaf = 171.0;       // each panel's width: two of them span the hinge to the seam
	constexpr double LeafX = 694.0;          // half the leaves' length: clear of the end walls (|X| >= 707 below the rails)
	constexpr double PanelThick = 14.0;
	constexpr double ChannelX0 = 702.0, ChannelX1 = 712.0, ChannelDepth = 20.0;
	constexpr double RackX = 742.0;          // the carriages' racks, on the frame posts' inner corners (posts X 740..800)
	/** The box's own frame (the box component's origin), for its bottom rails' underside, the trolley and the lid. */
	constexpr double BoxRailsZ = -553.0;
	constexpr double BoxTrolleyZ = -30.0;    // the trolley's underside: just under the lid
	constexpr double BoxLidZ = -5.5;         // the lid's underside (its centre at 10, 31 thick)
	const FVector BoxLidAt(3.0, 3.0, 10.0);  // as the side loader's lid (OSCargoSlideComponent.cpp), in the box's frame
	const FVector BoxLidScale(1.008, 1.11, 1.0);

	// ---- The spreader (its frame: the underside, at the middle) ----
	constexpr double SpreaderHalfX = 700.0;  // 2 cm inside the guide channels
	constexpr double SpreaderTop = 52.0;     // the cable sheaves' top
	constexpr double ClawHang = 70.0;        // a claw reaches this far below its pivot (20 over the underside)
	constexpr double TrolleyHeight = 22.0;
	/** The spreader's underside on a tank: its rim under the ring (the dome and walkway stand inside the ring). */
	constexpr double TankGripOverBottom = 431.0;
	constexpr double TankClawY = 205.0;
	/** Clear of the shut hatch under a stowed load; of the guide channels over a travelling spreader. */
	constexpr double StowOverHatch = 10.0;
	constexpr double TravelUnderChannels = 12.0;
	/** Through the hatch, a load no longer than this (half, along the track): inside the guide channels. */
	constexpr double SqueezeHalfX = ChannelX0 - 4.0;

	// ---- The timeline (seconds at full speed; OverPoseAt stretches the powered parts to the cycle) ----
	constexpr double HooksOpen0 = 0.25, HooksOpen1 = 0.5;
	constexpr double FallStart = 0.5;
	constexpr double SwayDeg = 14.0, SwayOmega = 2.94, SwayZeta = 0.22;   // the folded pair's pendulum (1.71 m): ~2.1 s period
	constexpr double SettleToSlide = 2.4, SlideSeconds = 1.7, SlideToCrane = 1.9, CraneSeconds = 6.5, CraneToClose = 1.6;
	constexpr double CloseSeconds = 1.5, HooksShut = 1.8, CloseToEnd = 2.0;

	/**
	 * A released leaf, simulated: the outer panel (length L) on the fixed hinge, the inner panel (L) on the fold, its tip
	 * rolling in the channel at hinge height. Panel angle th below horizontal: kinetic energy 1/2 m L^2 th'^2 (2/3 + 2 sin^2 th),
	 * potential -m g L sin th, light roller friction. Degrees every millisecond until th = 90 (0.98 s for 1.71 m).
	 */
	struct FOverFall
	{
		TArray<float> Degrees;
		double Seconds = 0.0;

		FOverFall()
		{
			const double L = HalfLeaf / 100.0, G = 9.81, Dt = 1e-4;
			double Th = 0.0, W = 0.0, T = 0.0;
			int32 Step = 0;
			Degrees.Add(0.0f);
			while (Th < UE_DOUBLE_HALF_PI && T < 5.0)
			{
				const double F = 2.0 / 3.0 + 2.0 * FMath::Square(FMath::Sin(Th));
				const double Fp = 4.0 * FMath::Sin(Th) * FMath::Cos(Th);
				W += ((G / L * FMath::Cos(Th) - 0.5 * Fp * W * W) / F - 0.6 * W) * Dt;
				Th += W * Dt;
				T += Dt;
				if (++Step % 10 == 0)
				{
					Degrees.Add(static_cast<float>(FMath::Min(90.0, FMath::RadiansToDegrees(Th))));
				}
			}
			Degrees.Add(90.0f);
			Seconds = (Degrees.Num() - 1) * 1e-3;
		}

		double At(double Time) const
		{
			if (Time <= 0.0)
			{
				return 0.0;
			}
			const double Index = Time * 1000.0;
			const int32 I = FMath::FloorToInt(Index);
			return I + 1 >= Degrees.Num() ? 90.0 : FMath::Lerp(Degrees[I], Degrees[I + 1], Index - I);
		}
	};

	const FOverFall& Fall()
	{
		static const FOverFall Instance;
		return Instance;
	}

	/** One way's milestones (seconds at full speed). */
	struct FOverTimes
	{
		double Settled, SlideStart, CraneStart, CraneEnd, CloseStart, Half;
		FOverTimes()
		{
			Settled = FallStart + Fall().Seconds;
			SlideStart = Settled + SettleToSlide;
			CraneStart = SlideStart + SlideToCrane;
			CraneEnd = CraneStart + CraneSeconds;
			CloseStart = CraneEnd + CraneToClose;
			Half = CloseStart + CloseToEnd;
		}
	};

	const FOverTimes& Times()
	{
		static const FOverTimes Instance;
		return Instance;
	}

	double OverRamp(double Time, double From, double To)
	{
		return Ease((Time - From) / (To - From));
	}

	/** Appends one vanilla beam filling Min..Max (each pair in either order) in Frame, its length along the longest side. */
	void AddBox(TArray<FTransform>& Out, const UStaticMesh* Beam, const FTransform& Frame, double X0, double X1, double Y0, double Y1, double Z0, double Z1)
	{
		const FVector Min(FMath::Min(X0, X1), FMath::Min(Y0, Y1), FMath::Min(Z0, Z1));
		const FVector Max(FMath::Max(X0, X1), FMath::Max(Y0, Y1), FMath::Max(Z0, Z1));
		Out.Add(LoaderFitBeam(Beam, Min, Max + FVector(0.1)) * Frame);
	}

	/**
	 * Appends a hatch panel filling Min..Max in Frame: PanelSlats planks of the hidden crane's ribbed lid (Loader_Slat)
	 * side by side across it, ribs down (shut, they face the track; hanging, outward).
	 */
	constexpr int32 PanelSlats = 3;
	void AddPanel(TArray<FTransform>& Out, const UStaticMesh* Slat, const FTransform& Frame, double X0, double X1, double Y0, double Y1, double Z0, double Z1)
	{
		const FQuat RibsDown(FVector::XAxisVector, UE_DOUBLE_PI);
		const FBoxSphereBounds Bounds = Slat->GetBounds();
		const FVector MeshSize = (Bounds.BoxExtent * 2.0).ComponentMax(FVector(1.0));
		for (int32 Index = 0; Index < PanelSlats; ++Index)
		{
			const double A = FMath::Lerp(Y0, Y1, double(Index) / PanelSlats), B = FMath::Lerp(Y0, Y1, double(Index + 1) / PanelSlats);
			const FVector Min(FMath::Min(X0, X1), FMath::Min(A, B), FMath::Min(Z0, Z1));
			const FVector Max(FMath::Max(X0, X1), FMath::Max(A, B), FMath::Max(Z0, Z1));
			const FVector Scale = (Max - Min).ComponentMax(FVector(0.1)) / MeshSize;   // a half turn about X keeps the axes
			Out.Add(FTransform(RibsDown, (Min + Max) * 0.5 - RibsDown.RotateVector(Scale * Bounds.Origin), Scale) * Frame);
		}
	}
}

double UOSCargoSlideComponent::OverHalfSeconds()
{
	return Times().Half;
}

UOSCargoSlideComponent::FOverPose UOSCargoSlideComponent::OverHome() const
{
	FOverPose Home;
	Home.Height = OverStow;
	return Home;
}

UOSCargoSlideComponent::FOverPose UOSCargoSlideComponent::OverPoseAt(double Seconds, bool bOut) const
{
	const FOverTimes& T = Times();
	// A shorter way stretches the powered parts (the hatch's drive, the trolley and hoist); the fall and the sway keep
	// their own time. A very short one (another mod's settings) runs all of it faster.
	const double Way = FMath::Max(SlideTime, 0.01);
	double Speed = 1.0;
	double U = Seconds;
	if (Way < T.Half && Way >= T.Settled + 1.0)
	{
		Speed = (T.Half - T.Settled) / (Way - T.Settled);
		U = Seconds <= T.Settled ? Seconds : T.Settled + (Seconds - T.Settled) * Speed;
	}
	else if (Way < T.Half)
	{
		Speed = T.Half / Way;
		U = Seconds * Speed;
	}
	U = FMath::Clamp(U, 0.0, T.Half);
	const double Tau = FMath::Max(0.0, (U - T.Settled) / Speed);   // seconds since the panels clapped together

	FOverPose Out;
	// The hatch, the same both ways: the hooks drop, the leaves fall and fold, clap shut with a small rebound, and the
	// momentum swings the folded pair out on its hinge (damped). Closing: driven down, then folded open under power with
	// the tips rolling back in along the channels; the hooks catch.
	Out.Hooks = OverRamp(U, HooksOpen0, HooksOpen1) - OverRamp(U, T.CloseStart + CloseSeconds, T.CloseStart + HooksShut);
	if (U < T.Settled)
	{
		Out.Fall = Fall().At(U - FallStart);
		Out.Fold = 2.0 * Out.Fall;
	}
	else if (U < T.CloseStart)
	{
		const double Damped = SwayOmega * FMath::Sqrt(1.0 - SwayZeta * SwayZeta);
		Out.Fall = 90.0 + SwayDeg * FMath::Exp(-SwayZeta * SwayOmega * Tau) * FMath::Sin(Damped * Tau);
		Out.Fold = 180.0 - 9.0 * FMath::Exp(-5.0 * Tau) * FMath::Abs(FMath::Sin(UE_DOUBLE_PI * Tau / 0.17));
	}
	else
	{
		Out.Fall = 90.0 * (1.0 - OverRamp(U, T.CloseStart, T.CloseStart + CloseSeconds));
		Out.Fold = 2.0 * Out.Fall;
	}
	Out.Slide = HalfLeaf * (OverRamp(U, T.SlideStart, T.SlideStart + SlideSeconds) - OverRamp(U, T.CraneEnd + 0.1, T.CraneEnd + 1.5));

	// The spreader: down to the travel height (all of it under the hatch), over to the car's load (a car may stop off the
	// middle), down onto it, the claws, up to the travel height (the load clear of the car), back over the hatch, up into
	// the box. Out: the same, with the load hanging from it until the claws let go on the car.
	const double C = U - T.CraneStart;
	const double Stow = OverStow, Low = OverTravelHeight;
	Out.Height = Stow - (Stow - Low) * OverRamp(C, 0.0, 1.5) - Low * OverRamp(C, 2.0, 2.6) + Low * OverRamp(C, 3.3, 3.9) + (Stow - Low) * OverRamp(C, 4.6, 6.5);
	Out.Travel = OverRamp(C, 1.5, 2.1) - OverRamp(C, 3.9, 4.6);
	const double Hold = OverRamp(C, 2.7, 3.2);
	Out.Grip = bOut ? 1.0 - Hold : Hold;
	Out.bCarried = bOut ? Hold <= 0.0 : Hold >= 1.0;
	return Out;
}

void UOSCargoSlideComponent::EnsureOverLoader()
{
	using OpenStations::RuntimeSlice::ELoaderMesh;
	using OpenStations::RuntimeSlice::GetLoaderMesh;
	UStaticMeshComponent* Station = StationBox.Get();
	AActor* Owner = GetOwner();
	if (HasLoader() || bLoaderFailed || !Station || !Owner || !Owner->GetRootComponent() || !IsViewerWithin(LoaderBuildDistance))
	{
		return;
	}
	bOverTank = Station->GetFName() == StationTankName;
	UStaticMesh* BoxMesh = GetLoaderMesh(ELoaderMesh::OverBox);
	UStaticMesh* Lid = GetLoaderMesh(ELoaderMesh::Lid);
	UStaticMesh* Slat = GetLoaderMesh(ELoaderMesh::Slat);
	UStaticMesh* Beam = LoadObject<UStaticMesh>(nullptr, LoaderBeamPath);
	if (!BoxMesh || !Lid || !Slat || !Beam)
	{
		bLoaderFailed = true;
		// The box keeps its floor and the container slides up into it on its own (the bare slide).
		UE_LOG(LogOpenStations, Warning, TEXT("HOIST %s: missing meshes (box %d, lid %d, slat %d, beam %d), bare slide"), *GetNameSafe(Owner),
			BoxMesh ? 1 : 0, Lid ? 1 : 0, Slat ? 1 : 0, Beam ? 1 : 0);
		return;
	}
	// The box without its floor in place of the whole one, which stays as collision; a flush lid for the dropped roof panel.
	const FTransform BoxFrame = Station->GetComponentTransform().GetRelativeTransform(Owner->GetRootComponent()->GetComponentTransform());
	AddPart(BoxMesh, BoxFrame, false);
	AddPart(Lid, FTransform(FQuat::Identity, BoxLidAt, BoxLidScale) * BoxFrame, false);
	Station->SetHiddenInGame(true);
	OverHingeZ = BoxFrame.GetLocation().Z + BoxRailsZ;
	OverTrolleyZ = BoxFrame.GetLocation().Z + BoxTrolleyZ;
	OverLidZ = BoxFrame.GetLocation().Z + BoxLidZ;
	if (bOverTank)
	{
		// Until the first load is measured: the vanilla tank on the car (Z 287..804).
		OverGripZ = 287.0 + TankGripOverBottom;
		OverClawY = TankClawY;
		OverStow = 737.5;
		OverTravelHeight = FMath::Max(0.0, OverHingeZ - ChannelDepth - TravelUnderChannels - SpreaderTop - OverGripZ);
	}

	// The moving parts: vanilla beams (as the frame's posts) and, for the hatch's panels, the crane lid's ribbed planks.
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
	OverParts = MakeInstances(Beam);
	OverPanels = MakeInstances(Slat);
	bLoaderBuilt = true;
	ApplyOverPose(OverHome());
	LastPaint.Reset();
	CopyPaint();
	DevStats.bLoader = true;
#if OPENSTATIONS_DEV_COMMANDS
	UE_LOG(LogOpenStations, Log, TEXT("[Dev] HOIST %s: built, %d parts + %d beams + %d planks, box at %s rot %s, hinges Z %.0f, trolley Z %.0f, lid Z %.0f, %s"),
		*GetNameSafe(Owner), LoaderParts.Num(), OverParts->GetInstanceCount(), OverPanels->GetInstanceCount(), *BoxFrame.GetLocation().ToCompactString(),
		*BoxFrame.Rotator().ToCompactString(), OverHingeZ, OverTrolleyZ, OverLidZ, bOverTank ? TEXT("tank") : TEXT("container"));
#endif
}

void UOSCargoSlideComponent::MeasureOverLoad()
{
	const UStaticMeshComponent* Cargo = HiddenCargo.Get();
	const UStaticMesh* Mesh = Box && Box->GetStaticMesh() ? Box->GetStaticMesh() : Cargo ? Cargo->GetStaticMesh() : nullptr;
	const AActor* Owner = GetOwner();
	if (!Cargo || !Mesh || !Owner)
	{
		return;
	}
	// The load as it sits on the car, in the base's frame (freight and tank meshes share an origin, so a container the car
	// doesn't have yet measures where vanilla will show it).
	const FBox Load = Mesh->GetBoundingBox().TransformBy(Cargo->GetComponentTransform().GetRelativeTransform(Owner->GetActorTransform()));
	OverCarXY = FVector2D(Load.GetCenter());
	OverGripZ = bOverTank ? Load.Min.Z + TankGripOverBottom : Load.Max.Z + 2.0;
	OverClawY = bOverTank ? TankClawY : Load.GetExtent().Y + 12.0;
	OverSqueeze = Load.GetExtent().X > SqueezeHalfX ? SqueezeHalfX / Load.GetExtent().X : 1.0;
	// Stowed: its bottom over the shut hatch, the spreader's sheaves under the trolley, its top under the lid.
	const double Lowest = OverHingeZ + StowOverHatch - Load.Min.Z;
	const double Highest = FMath::Min(OverTrolleyZ - SpreaderTop - OverGripZ, OverLidZ - 5.0 - Load.Max.Z);
	const double Stow = Lowest <= Highest ? (Lowest + Highest) * 0.5 : Lowest;
	const double Travel = FMath::Clamp(OverHingeZ - ChannelDepth - TravelUnderChannels - SpreaderTop - OverGripZ, 0.0, Stow);
#if OPENSTATIONS_DEV_COMMANDS
	if (FMath::Abs(Stow - OverStow) > 0.5 || FMath::Abs(Travel - OverTravelHeight) > 0.5)
	{
		UE_LOG(LogOpenStations, Log, TEXT("[Dev] HOIST %s: load %s..%s, grip Z %.0f, stow +%.1f (room %.1f..%.1f), travel +%.0f, claws Y %.0f, squeeze %.3f"),
			*GetNameSafe(Owner), *Load.Min.ToCompactString(), *Load.Max.ToCompactString(), OverGripZ, Stow, Lowest, Highest, Travel, OverClawY, OverSqueeze);
	}
#endif
	OverStow = Stow;
	OverTravelHeight = Travel;
}

void UOSCargoSlideComponent::AnimateOver(double Seconds, bool bOut)
{
	MeasureOverLoad();
	const FOverPose Next = OverPoseAt(Seconds, bOut);
	ApplyOverPose(Next);
	UStaticMeshComponent* Cargo = HiddenCargo.Get();
	const UStaticMesh* Mesh = Box ? Box->GetStaticMesh() : nullptr;
	// On the car, the car's own container shows if vanilla has it there (as in Animate).
	if (!Next.bCarried && Cargo && Cargo->GetVisibleFlag())
	{
		LoaderSetHidden(Cargo, bCargoHiddenBefore);
		HideBox();
		return;
	}
	LoaderSetHidden(Cargo, true);
	if (!Cargo || !Mesh)
	{
		HideBox();
		return;
	}
	// From where the car's load sits: with the spreader (up, and over the hatch's middle), drawn shorter through the hatch.
	const double Lift = Next.bCarried ? Next.Height : 0.0;
	const double Away = Next.bCarried ? 1.0 - Next.Travel : 0.0;
	const double Squeeze = FMath::Lerp(1.0, OverSqueeze, FMath::Clamp(Lift / FMath::Max(OverTravelHeight, 1.0), 0.0, 1.0));
	const FTransform Base = GetOwner()->GetActorTransform();
	const FTransform OnCar = Cargo->GetComponentTransform();
	FVector Scale = OnCar.GetScale3D();
	const FVector Along = Base.GetUnitAxis(EAxis::X);
	Scale[FMath::Abs(Along | OnCar.GetUnitAxis(EAxis::X)) >= FMath::Abs(Along | OnCar.GetUnitAxis(EAxis::Y)) ? 0 : 1] *= Squeeze;
	const FVector Origin = Mesh->GetBounds().Origin;
	const FVector Centre = OnCar.TransformPosition(Origin) + Base.TransformVectorNoScale(FVector(-OverCarXY.X * Away, -OverCarXY.Y * Away, Lift));
	const FQuat Rotation = OnCar.GetRotation();
	Box->SetWorldTransform(FTransform(Rotation, Centre - Rotation.RotateVector(Scale * Origin), Scale));
	LoaderSetHidden(Box, false);
}

void UOSCargoSlideComponent::AddOverCues(const FOverPose& Before, TArray<FCue>& Out)
{
	using OpenStations::LoaderSounds::ECue;
	const auto Add = [&Out](ECue Cue, float Seconds) { Out.Emplace(static_cast<uint8>(Cue), Seconds); };
	const auto Rose = [](double Old, double New, double Level) { return Old <= Level && New > Level; };
	const auto Fell = [](double Old, double New, double Level) { return Old >= Level && New < Level; };
	const FOverPose& Now = OverPose;
	// The hatch: the hooks let go, the leaves clap shut once (they sway across shut after it), driven up beside the box
	// and back, and the hooks catch at the end.
	if (Rose(Before.Hooks, Now.Hooks, 0.0))
	{
		Add(ECue::HatchOpen, 0.0f);
	}
	if (Now.Fall <= 0.0)
	{
		bOverClapped = false;
	}
	else if (!bOverClapped && Before.Fall < 89.0 && Now.Fall >= 89.0)
	{
		bOverClapped = true;
		Add(ECue::EndStop, 0.0f);
	}
	if (Rose(Before.Slide, Now.Slide, 0.0))
	{
		Add(ECue::TraverseIn, static_cast<float>(SlideSeconds));
	}
	if (Before.Slide > Now.Slide && Before.Slide >= HalfLeaf - 0.5 && Now.Slide < HalfLeaf - 0.5)
	{
		Add(ECue::TraverseOut, 1.4f);
	}
	if (Fell(Before.Hooks, Now.Hooks, 1.0))
	{
		Add(ECue::HatchClose, 0.0f);
	}
	// The spreader: over to the car and back, the claws, the load lifted off the car or set down on it, up into the box.
	if (Rose(Before.Travel, Now.Travel, 0.0))
	{
		Add(ECue::TraverseOut, 0.6f);
	}
	if (Fell(Before.Travel, Now.Travel, 1.0))
	{
		Add(ECue::TraverseIn, 0.7f);
	}
	if (Rose(Before.Grip, Now.Grip, 0.0))
	{
		Add(ECue::Grip, 0.0f);
	}
	if (Fell(Before.Grip, Now.Grip, 1.0))
	{
		Add(ECue::Release, 0.0f);
	}
	if (Now.bCarried && Rose(Before.Height, Now.Height, 0.5))
	{
		Add(ECue::Pickup, 0.0f);
	}
	if (Before.bCarried && Fell(Before.Height, Now.Height, 0.5))
	{
		Add(ECue::SetDown, 0.0f);
	}
	if (Rose(Before.Height, Now.Height, OverStow - 0.5))
	{
		Add(ECue::EndStop, 0.0f);
	}
}

void UOSCargoSlideComponent::ApplyOverPose(const FOverPose& NewPose)
{
	OverPose = NewPose;
	const UStaticMesh* Beam = OverParts ? OverParts->GetStaticMesh() : nullptr;
	const UStaticMesh* Slat = OverPanels ? OverPanels->GetStaticMesh() : nullptr;
	if (!Beam || !Slat)
	{
		return;
	}
	TArray<FTransform>& Out = OverInstances;
	TArray<FTransform>& Panels = OverPanelInstances;
	Out.Reset();
	Panels.Reset();
	const FTransform Root = FTransform::Identity;
	// The fixed parts: a guide channel under each end wall, a rack with its teeth on each post's inner corner.
	for (const double SideX : { -1.0, 1.0 })
	{
		AddBox(Out, Beam, Root, SideX * ChannelX0, SideX * ChannelX1, -HingeY, HingeY, OverHingeZ - ChannelDepth, OverHingeZ);
		for (const double SideY : { -1.0, 1.0 })
		{
			const double X = SideX * RackX, Y = SideY * HingeY;
			AddBox(Out, Beam, Root, X - 5.0, X + 5.0, Y - 6.0, Y + 6.0, OverHingeZ - 187.0, OverHingeZ + 193.0);
			for (double Z = OverHingeZ - 177.0; Z <= OverHingeZ + 187.0; Z += 24.0)
			{
				AddBox(Out, Beam, Root, X - 7.0, X + 7.0, SideY * (HingeY - 8.0), SideY * (HingeY - 4.0), Z, Z + 10.0);
			}
		}
	}
	// The leaves: each on its hinge (carried up by the carriages), its inner panel on the fold hinge.
	const double FallRad = FMath::DegreesToRadians(OverPose.Fall);
	const double FoldRad = FMath::DegreesToRadians(OverPose.Fold);
	for (const double E : { -1.0, 1.0 })
	{
		const FTransform Leaf(FQuat(FVector::XAxisVector, E * FallRad), FVector(0.0, E * HingeY, OverHingeZ + OverPose.Slide));
		const FTransform Fold = FTransform(FQuat(FVector::XAxisVector, -E * FoldRad), FVector(0.0, -E * HalfLeaf, 0.0)) * Leaf;
		AddPanel(Panels, Slat, Leaf, -LeafX, LeafX, 0.0, -E * HalfLeaf, -PanelThick, 0.0);  // outer panel
		AddBox(Out, Beam, Leaf, -736.0, 736.0, -5.0, 5.0, -12.0, -2.0);                 // hinge axle, to the carriages
		for (const double SideX : { -1.0, 1.0 })
		{
			AddBox(Out, Beam, Leaf, SideX * 736.0 - 8.0, SideX * 736.0 + 8.0, -6.0, 6.0, -10.0, 4.0);   // carriage
			AddBox(Out, Beam, Leaf, SideX * 736.0 - 6.0, SideX * 736.0 + 6.0, -9.0, 9.0, -12.0, 6.0);   // pinion on the rack
		}
		AddPanel(Panels, Slat, Fold, -LeafX, LeafX, 0.0, -E * HalfLeaf, -PanelThick, 0.0);  // inner panel
		for (const double X : { -600.0, -300.0, 0.0, 300.0, 600.0 })
		{
			AddBox(Out, Beam, Fold, X - 40.0, X + 40.0, -9.0, 9.0, -16.0, 2.0);         // fold hinge knuckles
		}
		for (const double SideX : { -1.0, 1.0 })
		{
			const double X = SideX * (LeafX + 5.0);
			AddBox(Out, Beam, Fold, X - 6.0, X + 6.0, -E * HalfLeaf - 8.0, -E * HalfLeaf + 8.0, -15.0, 1.0);   // tip roller, in the channel
		}
		if (E > 0.0)
		{
			// The seam hooks on this leaf's tip catch under the other leaf; open, they swing down out of its way.
			for (const double X : { -460.0, 0.0, 460.0 })
			{
				const FVector Pivot(X, -HalfLeaf + 14.0, -14.0);
				const FTransform Hook = FTransform(FQuat(FVector::XAxisVector, FMath::DegreesToRadians(85.0) * OverPose.Hooks), Pivot) * Fold;
				AddBox(Out, Beam, Hook, -22.0, 22.0, -40.0, 0.0, -8.0, 0.0);
			}
		}
	}
	// The spreader on its cables, and the trolley they hang from (under the lid).
	const double TX = OverPose.Travel * OverCarXY.X, TY = OverPose.Travel * OverCarXY.Y;
	const double Underside = OverGripZ + OverPose.Height;
	const FTransform Spreader(FVector(TX, TY, Underside));
	for (const double E : { -1.0, 1.0 })
	{
		AddBox(Out, Beam, Spreader, -SpreaderHalfX, SpreaderHalfX, E * 155.0, E * 190.0, 0.0, 40.0);   // side beams
		AddBox(Out, Beam, Spreader, E * 650.0, E * SpreaderHalfX, -155.0, 155.0, 0.0, 40.0);           // end beams
	}
	for (const double X : { -520.0, 520.0 })
	{
		for (const double Y : { -172.0, 172.0 })
		{
			AddBox(Out, Beam, Spreader, X - 14.0, X + 14.0, Y - 14.0, Y + 14.0, 40.0, SpreaderTop);      // cable sheave
			AddBox(Out, Beam, Root, TX + X - 3.0, TX + X + 3.0, TY + Y - 3.0, TY + Y + 3.0, Underside + SpreaderTop,
				FMath::Max(OverTrolleyZ, Underside + SpreaderTop + 1.0));                            // cable
		}
	}
	for (const double X : { -610.0, 610.0 })
	{
		for (const double E : { -1.0, 1.0 })
		{
			// Locked, a claw hangs beside the load; open, it swings out.
			const FVector Pivot(X, E * OverClawY, 20.0);
			const FTransform Claw = FTransform(FQuat(FVector::XAxisVector, E * (1.0 - OverPose.Grip) * FMath::DegreesToRadians(75.0)), Pivot) * Spreader;
			AddBox(Out, Beam, Claw, -22.0, 22.0, -10.0, 10.0, -ClawHang, 10.0);
		}
	}
	for (const double E : { -1.0, 1.0 })
	{
		AddBox(Out, Beam, Root, TX - 560.0, TX + 560.0, TY + E * 165.0, TY + E * 180.0, OverTrolleyZ, OverTrolleyZ + TrolleyHeight);
	}
	for (const double X : { -520.0, 520.0 })
	{
		AddBox(Out, Beam, Root, TX + X - 10.0, TX + X + 10.0, TY - 180.0, TY + 180.0, OverTrolleyZ, OverTrolleyZ + TrolleyHeight);
	}
	for (const TPair<UInstancedStaticMeshComponent*, const TArray<FTransform>*> Set : { TPair<UInstancedStaticMeshComponent*, const TArray<FTransform>*>(OverParts, &Out),
		TPair<UInstancedStaticMeshComponent*, const TArray<FTransform>*>(OverPanels, &Panels) })
	{
		if (Set.Key->GetInstanceCount() != Set.Value->Num())
		{
			Set.Key->ClearInstances();
			Set.Key->AddInstances(*Set.Value, false);
		}
		else
		{
			Set.Key->BatchUpdateInstancesTransforms(0, *Set.Value, false, true, true);
		}
	}
}

void UOSCargoSlideComponent::StepOverRetreat(double DeltaSeconds)
{
	// Cut short: let go, back over the hatch, up into the box, the leaves down, shut. Each from wherever it was.
	FOverPose Next = OverPose;
	Next.bCarried = false;
	if (Next.Grip > 0.0)
	{
		Next.Grip = FMath::Max(0.0, Next.Grip - DeltaSeconds / 0.4);
	}
	else if (Next.Travel > 0.0)
	{
		Next.Travel = FMath::Max(0.0, Next.Travel - DeltaSeconds / 0.7);
	}
	else if (Next.Height < OverStow)
	{
		Next.Height = FMath::Min(OverStow, Next.Height + DeltaSeconds * 250.0);
	}
	else if (Next.Slide > 0.0)
	{
		Next.Slide = FMath::Max(0.0, Next.Slide - DeltaSeconds * 120.0);
	}
	else if (Next.Fall > 0.0)
	{
		Next.Fall = FMath::Max(0.0, Next.Fall - DeltaSeconds * 60.0);
		Next.Fold = FMath::Min(180.0, 2.0 * Next.Fall);
	}
	else
	{
		Next.Hooks = FMath::Max(0.0, Next.Hooks - DeltaSeconds / 0.3);
	}
	ApplyOverPose(Next);
	if (Next.IsHome(OverStow) && Next.Grip <= 0.0)
	{
		ApplyOverPose(OverHome());
		bRetreat = false;
		SetComponentTickInterval(IdleTickInterval);
	}
}
