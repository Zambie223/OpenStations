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
 */
UCLASS(Transient)
class OPENSTATIONS_API UOSCargoSlideComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	UOSCargoSlideComponent();

	/** Adds the slide to one of our cargo bases: idempotent, never on dedicated servers, only on bases with a
	 * container box (SM_DockingContainer_01, or SM_DockingContainerLiquid_01 on fluid bases). */
	static void AddTo(AFGBuildableTrainPlatformCargo* Base);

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
		/** The loader was built / a car's copy with separate stakes was shown. */
		bool bLoader = false;
		bool bCarCopy = false;
		/** Transfers that ended early. */
		int32 CutShort = 0;
	};
	const FDevStats& GetDevStats() const { return DevStats; }

	/** The crane (OSCraneDrive) moves the containers: the loader folds away and its box shows whole. Only between cycles. */
	void SetCraneMode(bool bOn);
	/** A transfer's slide is running or winding down. */
	bool IsCycling() const { return bCycling || bHandover || bRetreat; }
	/** World centre of a car's container (its mesh bounds); false if the car has none. */
	static bool GetCarCargoCentre(const AFGFreightWagon* Wagon, FVector& OutCentre);

	/** Dev builds: called when a slide starts (bOut: toward the car), for the showcase's mid-slide screenshots. */
	static TFunction<void(UOSCargoSlideComponent* Slide, bool bOut)> DevOnSlideStart;

private:
	void StartCycle(AFGFreightWagon* Wagon, uint8 Status);
	void StopCycle(const TCHAR* Why);
	/** A transfer that ends this close to its full time ran its course (our clock isn't vanilla's, least of all on clients). */
	double EndSlack() const { return FMath::Min(1.5, Duration / 4.0); }
	/** Copies the container's look (mesh, materials, paint) onto the slide box; false if there is nothing to show. From the
	 * car, or (bNew) from the base, for a container the car doesn't have yet. */
	bool PrepareBox(bool bNew);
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
	bool HasLoader() const { return Slats != nullptr; }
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
