#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "OSCargoSlideComponent.generated.h"

class AFGBuildableTrainPlatformCargo;
class AFGFreightWagon;
class UInstancedStaticMeshComponent;
class UPrimitiveComponent;
class USkeletalMeshComponent;
class UStaticMesh;
class UStaticMeshComponent;

/** Which loader moves a base's containers: the side loader (one-sided bases), the hoist through a hatch (over-track bases)
 * or the lift into a pit (under-track bases). */
enum class EOSCargoLoaderKind : uint8
{
	Side,
	Over,
	Under,
};

/**
 * The sideways container slide on our freight and fluid bases: the
 * car's container (a fluid car's tank) slides in
 * from the side into the base's own container box and back out, instead of the vanilla crane lifting it up and over
 * (which would pass through the lifts on the top ports). The vanilla crane is hidden on our bases, so without this the
 * container never moved and the docked car showed as a bare flatcar for the whole transfer.
 *
 * Visual only, on every machine that renders (never on dedicated servers), driven by the platform's replicated state:
 * the docking status (Loading / Unloading), the docked car, the load mode and the full load / unload flags. One cycle
 * lasts the platform's own load or unload time (mTimeToCompleteLoad / mTimeToCompleteUnload). It slides in over the
 * first seconds if the car arrived with a container, stays hidden inside the base's box, and slides back out over the
 * last seconds if the car leaves with one: a full unload only slides in, a full load only slides out, a partial
 * transfer does both. Off the car, the car's own container is hidden (bHiddenInGame; vanilla toggles Visible) and a
 * stand-in of ours moves. The cycle clock stops while the base has no power (vanilla pauses the transfer too).
 *
 * The loader does the moving: a roller shutter in the base's box opens,
 * two arms reach out over the car, their claws swing down beside the container and lift it, and the arms pull it in. The
 * way out is the same motion backwards. Meanwhile the car's station-side stakes sink out of the container's way: they are
 * part of the car's skeletal mesh and have no bone, so while they are down the car shows a static copy of itself with
 * separate stakes. Built from runtime-cut vanilla meshes (OSRuntimeSlice) once a player comes near; where a cut is missing, the container just
 * slides on its own. The moving parts never collide.
 *
 * Over-track bases (EOSCargoLoaderKind::Over, OSCargoSlideOver.cpp) hoist instead: a bi-fold hatch under the box drops open,
 * a spreader comes down on cables through it, locks onto the container, lifts it into the box, and the hatch is driven shut
 * under it; the way out does the same with the container hanging from the spreader. Same cycle, timing and hand-over.
 *
 * Under-track bases (EOSCargoLoaderKind::Under, OSCargoSlideUnder.cpp) lower the car instead: its couplers unlatch and
 * drop to hang, a lift takes a copy of the car (the real one hidden) and the base's own track down into the pit, roller covers
 * shut over it while the container goes (or comes), they open, and the car comes back up and couples again.
 */
UCLASS(Transient)
class OPENSTATIONS_API UOSCargoSlideComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	UOSCargoSlideComponent();

	/** Adds the slide to one of our cargo bases: idempotent, never on dedicated servers, only on bases with a
	 * container box (SM_DockingContainer_01, or SM_DockingContainerLiquid_01 on fluid bases). */
	static void AddTo(AFGBuildableTrainPlatformCargo* Base, EOSCargoLoaderKind Kind = EOSCargoLoaderKind::Side);

	virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

	/** Dev builds' checks: what this base's slide did so far. */
	struct FDevStats
	{
		int32 Cycles = 0;
		int32 SlidesIn = 0;
		int32 SlidesOut = 0;
		/** Cycles that ended with the car's container shown by vanilla where this predicted none, or the reverse. */
		int32 EndMismatches = 0;
		/** The loader was built / a car's copy was shown (the side loader's, with separate stakes, or the lift's; the hoist
		 * needs none). */
		bool bLoader = false;
		bool bCarCopy = false;
		/** Transfers that ended early. */
		int32 CutShort = 0;
	};
	const FDevStats& GetDevStats() const { return DevStats; }
	EOSCargoLoaderKind GetKind() const { return Kind; }

	/** The crane (OSCraneDrive) moves the containers: the loader folds away and its box shows whole. Only between cycles. */
	void SetCraneMode(bool bOn);
	/** A transfer's slide is running or winding down. */
	bool IsCycling() const { return bCycling || bHandover || bRetreat; }
	/** Under-track lift: the car's couplers are unhitching or rehitching (away from home, the lift less than 1 m down). */
	bool IsUnderHitching() const { return Kind == EOSCargoLoaderKind::Under && !UnderPose.IsHome() && UnderPose.Depth < 100.0; }
	/** World centre of a car's container (its mesh bounds); false if the car has none. */
	static bool GetCarCargoCentre(const AFGFreightWagon* Wagon, FVector& OutCentre);

	/** Dev builds: called when a slide starts (bOut: toward the car), for the showcase's mid-slide screenshots. */
	static TFunction<void(UOSCargoSlideComponent* Slide, bool bOut)> DevOnSlideStart;
	/** Dev builds: what this slide draws right now (moving box, car copy body; 1 = drawn) and whether it is cycling, for
	 * the per-frame docking log. */
	FString DevVisualState() const;

private:
	void StartCycle(AFGFreightWagon* Wagon, uint8 Status);
	void StopCycle(const TCHAR* Why);
	/** A transfer that ends this close to its full time ran its course (our clock isn't vanilla's, least of all on clients). */
	double EndSlack() const { return FMath::Min(1.5, Duration / 4.0); }
	/** Copies the container's look (mesh, materials, paint) onto the slide box; false if there is nothing to show. From the
	 * car, or (bNew) from the base, for a container the car doesn't have yet. */
	bool PrepareBox(bool bNew);
	/** Seconds into one way (in: from the start of the cycle; out: from the start of the way out). The side loader's
	 * Animate or the hoist's AnimateOver. */
	void Step(double Seconds, bool bOut);
	/** Places the slide box between the car (Alpha 0) and the base's box (Alpha 1), by the mesh's bounds centre. */
	void PlaceBox(double Alpha);
	void HideBox();

	/** Where the loader's parts are, each 0 (stowed, shut, stakes up) to 1. */
	struct FLoaderPose
	{
		double Open = 0.0;
		double Extend = 0.0;
		double Grip = 0.0;
		double Lift = 0.0;
		double Pull = 0.0;
		double Stakes = 0.0;
		/** Sideways, from the car's container (0) to the middle of the base (1), before the pull. */
		double Shift = 0.0;
		bool IsHome() const { return Open <= 0.0 && Extend <= 0.0 && Stakes <= 0.0; }
	};
	/** The pose this far into pulling a container in (the way out runs backwards). */
	static FLoaderPose PoseAt(double Seconds);
	bool HasLoader() const { return bLoaderBuilt; }
	/** Builds the loader once a player is near; nothing while its meshes are missing. */
	void EnsureLoader();
	UStaticMeshComponent* AddPart(UStaticMesh* Mesh, const FTransform& Relative, bool bInside);
	/** The container's way in, 0 (on the car) to 1 (in the base): the loader if there is one, else the bare slide. */
	void Animate(double Fraction);
	void ApplyPose(const FLoaderPose& NewPose);
	/** No container shown, loader shut. */
	void HideAll();
	/** After a transfer cut short: folds the loader up, empty. */
	void StepRetreat(double DeltaSeconds);
	/** Dresses the car's copy for this car; PlaceCarCopy swaps them. */
	void PrepareCarCopy(AFGFreightWagon* Wagon);
	void HideCarCopy();
	/** Puts the car's copy where the car is, its station-side stakes this far down; the car itself shows while they're up. */
	void PlaceCarCopy(double StakesDown);
	/** The base's paint (custom primitive data on its box) on the loader's parts. */
	void CopyPaint();
	bool IsViewerWithin(double Distance) const;

	/** The base's own container or tank box: where the slide goes to and comes from. */
	TWeakObjectPtr<UStaticMeshComponent> StationBox;
	/** The base's own (hidden) container or tank, of the kind it loads. */
	TWeakObjectPtr<UStaticMeshComponent> StationCargo;
	/** The moving container, created on the first cycle. */
	UPROPERTY(Transient)
	TObjectPtr<UStaticMeshComponent> Box;

	/** The cycle: which car and status, how far along (seconds, stops without power), and its timing. */
	TWeakObjectPtr<AFGFreightWagon> CycleWagon;
	uint8 CycleStatus = 0;
	bool bCycling = false;
	double Elapsed = 0.0;
	double Duration = 0.0;
	double SlideTime = 0.0;
	bool bSlideIn = false;
	bool bOutDecided = false;
	bool bSlideOut = false;
	/**
	 * After the transfer: our box stays on the car until vanilla's Visible flag (GetVisibleFlag; IsVisible() also
	 * reads our bHiddenInGame) matches the slide out, or a timeout, in case vanilla sets it after the status changes.
	 */
	bool bHandover = false;
	double HandoverElapsed = 0.0;
	/** Shrinks the box at the base's end so it fits inside the base's box (no flicker against its faces). */
	double FitScale = 1.0;

	/** The loader's parts. All of them (for paint and clean-up); the ones inside the box, hidden while it is shut. */
	UPROPERTY(Transient)
	TArray<TObjectPtr<UPrimitiveComponent>> LoaderParts;
	UPROPERTY(Transient)
	TArray<TObjectPtr<UStaticMeshComponent>> InsideParts;
	UPROPERTY(Transient)
	TObjectPtr<UInstancedStaticMeshComponent> Slats;
	/** Per arm (-X, +X): the arm, the tube it slides in, the sleeve that slides in; then the claws (per arm: -Y, +Y). */
	UPROPERTY(Transient)
	TArray<TObjectPtr<UStaticMeshComponent>> Arms;
	UPROPERTY(Transient)
	TArray<TObjectPtr<UStaticMeshComponent>> Claws;
	/** Where each of Arms is when reaching out, not lifted. */
	TArray<FTransform> ArmRest;
	TArray<float> LastPaint;
	bool bLoaderFailed = false;
	bool bCraneMode = false;
	bool bInsideShown = false;
	bool bRetreat = false;
	FLoaderPose Pose;
	/** Half the container's width across the track: where the claws go. */
	double CargoHalfWidth = 210.0;
	/** The arms' distance from the middle (EnsureLoader: by the box, freight or tank). */
	double ArmX = 555.0;
	/** How far along the track (base X) the docked car's container sits from the base's middle: trains don't stop exactly
	 * centred (vanilla keeps the same in AFGBuildableRailroadStation::mDockedPositionOffset for its crane). The arms reach
	 * out there and carry the container sideways to the middle before pulling it in. */
	double CarOffsetX = 0.0;
	/** The car stood further off than the arms reach (LoaderMaxCarOffset): logged once per car. */
	bool bCarOffsetClampLogged = false;

	/** The car's copy: its body, its stakes on its own +Y and -Y sides, and which of them faces the base. */
	UPROPERTY(Transient)
	TObjectPtr<UStaticMeshComponent> CarBody;
	UPROPERTY(Transient)
	TArray<TObjectPtr<UStaticMeshComponent>> CarStakes;
	int32 StationSide = 0;
	/** The cycle's car (its own mesh), which we hide and show, and its bHiddenInGame before. */
	TWeakObjectPtr<USkeletalMeshComponent> HiddenCar;
	bool bCarHiddenBefore = false;

	/** The cycle's car's container, which we hide and show, and its bHiddenInGame before. */
	TWeakObjectPtr<UStaticMeshComponent> HiddenCargo;
	bool bCargoHiddenBefore = false;

	FDevStats DevStats;

	// ---- The over-track hoist (OSCargoSlideOver.cpp) ----

	/** Where the hoist's parts are. */
	struct FOverPose
	{
		/** The hatch: the outer panels' angle below shut and the angle between each leaf's two panels (degrees), how far the
		 * folded leaves are driven up beside the box (cm), the seam hooks (0 latched .. 1 open). */
		double Fall = 0.0;
		double Fold = 0.0;
		double Slide = 0.0;
		double Hooks = 0.0;
		/** The spreader: its underside over the load's grip height (cm), the trolley from over the hatch (0) to over the car's
		 * load (1), the claws (0 open .. 1 locked), and whether the load hangs from it. */
		double Height = 0.0;
		double Travel = 0.0;
		double Grip = 0.0;
		bool bCarried = false;
		bool IsHome(double Stow) const { return Fall <= 0.0 && Slide <= 0.0 && Hooks <= 0.0 && Travel <= 0.0 && Height >= Stow - 0.5; }
	};
	/** One way's length at full speed (the fall included). The cycle gives each way at most OverShare of its time. */
	static double OverHalfSeconds();
	static constexpr double OverShare = 0.5;
	/** The pose Seconds into one way (in: the spreader goes down empty and comes up with the load; out: the reverse). */
	FOverPose OverPoseAt(double Seconds, bool bOut) const;
	FOverPose OverHome() const;
	void EnsureOverLoader();
	/** Measures the load on the car: grip height, stow height, claw spacing, the squeeze through the hatch. */
	void MeasureOverLoad();
	void AnimateOver(double Seconds, bool bOut);
	void ApplyOverPose(const FOverPose& NewPose);
	void StepOverRetreat(double DeltaSeconds);

	/** The hoist's parts made of vanilla beams (SM_Beam_01, fitted per part): the hatch's hinges, rollers and hooks, the
	 * guides, racks, spreader, cables and trolley. */
	UPROPERTY(Transient)
	TObjectPtr<UInstancedStaticMeshComponent> OverParts;
	/** The hatch's four panels, each of three planks of the hidden crane's ribbed lid (Loader_Slat). */
	UPROPERTY(Transient)
	TObjectPtr<UInstancedStaticMeshComponent> OverPanels;
	EOSCargoLoaderKind Kind = EOSCargoLoaderKind::Side;
	bool bLoaderBuilt = false;
	FOverPose OverPose;
	/** Base frame, from the box component (EnsureOverLoader): the hatch hinges' height, the trolley's underside, the lid's. */
	double OverHingeZ = 1007.0;
	double OverTrolleyZ = 1530.0;
	double OverLidZ = 1554.5;
	/** The load (MeasureOverLoad): the spreader's underside on it, how high it rises into the box, the height the trolley
	 * travels at (all of the spreader below the hatch), the claws' distance from the middle, its X scale through the hatch,
	 * and the car's load's centre (base X, Y). */
	double OverGripZ = 742.0;
	double OverStow = 735.0;
	double OverTravelHeight = 181.0;
	double OverClawY = 222.0;
	double OverSqueeze = 1.0;
	FVector2D OverCarXY = FVector2D::ZeroVector;
	bool bOverTank = false;
	TArray<FTransform> OverInstances;
	TArray<FTransform> OverPanelInstances;

	// ---- The under-track lift (OSCargoSlideUnder.cpp) ----

	/** Where the lift's parts are. */
	struct FUnderPose
	{
		/** The car's couplers: how far their heads are knocked aside and dropped (degrees), and pulled back (0..1). */
		double Swing = 0.0;
		double Droop = 0.0;
		double Retract = 0.0;
		/** How far the lift is down (cm), the roller covers (0 rolled up .. 1 shut), and whether the load is on the car. */
		double Depth = 0.0;
		double Covers = 0.0;
		bool bLoaded = false;
		bool IsHome() const { return Swing <= 0.0 && Droop <= 0.0 && Retract <= 0.0 && Depth <= 0.0 && Covers <= 0.0; }
	};
	static double UnderHalfSeconds();
	static constexpr double UnderShare = 0.5;
	/** The pose Seconds into one way (in: the car goes down loaded and comes up empty; out: the reverse). */
	FUnderPose UnderPoseAt(double Seconds, bool bOut) const;
	void EnsureUnderLoader();
	/** The docked car's offset along the track (it doesn't stop centred): the pit's end walls follow it. */
	void MeasureUnderCar();
	/** The pit's walls and floor, around the car's place. */
	void PlaceUnderPit();
	void AnimateUnder(double Seconds, bool bOut);
	void ApplyUnderPose(const FUnderPose& NewPose);
	void StepUnderRetreat(double DeltaSeconds);
	/** The car's copy (frame, stakes, couplers) where the car is, this far down; the car itself shows at home. */
	void PlaceUnderCar();
	/** Moves the base's own track's instances this far down (0: back where they were). */
	void SetUnderTrackDepth(double Depth);

	/** The lift's beams (drums, rams), the covers' planks, the deck, and the pit's concrete (walls, floor). */
	UPROPERTY(Transient)
	TObjectPtr<UInstancedStaticMeshComponent> UnderParts;
	UPROPERTY(Transient)
	TObjectPtr<UInstancedStaticMeshComponent> UnderSlats;
	UPROPERTY(Transient)
	TObjectPtr<UStaticMeshComponent> UnderDeck;
	UPROPERTY(Transient)
	TObjectPtr<UInstancedStaticMeshComponent> UnderWalls;
	UPROPERTY(Transient)
	TObjectPtr<UInstancedStaticMeshComponent> UnderFloor;
	/** The car's copy: frame, stakes (+Y, -Y), couplers (+X, -X). */
	UPROPERTY(Transient)
	TArray<TObjectPtr<UStaticMeshComponent>> UnderCar;
	FUnderPose UnderPose;
	/** The docked car's centre along the track (base X), and the one the pit was last laid out for. */
	double UnderCarX = 0.0;
	double UnderPitX = TNumericLimits<double>::Max();
	/** The base's track (mRailroadTrack) and its instances' world transforms before we moved them. */
	TWeakObjectPtr<AActor> UnderTrack;
	TArray<FTransform> UnderTrackHome;
	/** Per instance: SetLocalTransform's frame, measured when leaving home (Local * Frame = World). */
	TArray<FTransform> UnderTrackFrames;
	double UnderTrackDepth = 0.0;
	bool bUnderTrackLogged = false;
	TArray<FTransform> UnderInstances;
	TArray<FTransform> UnderSlatInstances;

	/** Dev builds, -OpenStationsCraneLog: logs vanilla's (hidden) crane skeleton through this base's first dockings, to
	 * measure where its crane travels before we drive a crane of our own from it. */
	void DevCraneLog(float DeltaTime);
	bool bCraneLogArmed = false;
	bool bCraneLogDocked = false;
	int32 CraneLogDockings = 0;
	double CraneLogClock = 0.0;
	double CraneLogNext = 0.0;
	double CraneLogUntil = 0.0;
};
