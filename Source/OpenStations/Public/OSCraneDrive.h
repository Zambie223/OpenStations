#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "OSCraneDrive.generated.h"

class AFGBuildableTrainPlatformCargo;
class UOSCargoSlideComponent;
class UPoseableMeshComponent;
class USkeletalMeshComponent;
class UStaticMeshComponent;

/**
 * The vanilla crane on a freight or fluid base that carries a crane gantry (Freight/Fluid Platform style; the Station
 * style keeps the side loader). Bases with ports above take no gantry, so never a crane.
 *
 * The base keeps vanilla's crane skeleton (MainMesh_skl, hidden; its Blueprint and anim instance drive it from the
 * platform's replicated docking state). While the crane is on, the skeleton keeps animating while hidden and a poseable
 * copy of it shows. Each frame the copy takes the skeleton's pose, with the crane's travel across the track shortened:
 * our base's track is 400 cm nearer its box than vanilla's (the deck and the skeleton moved 400 toward it), so a
 * component-space Y (0 = vanilla's track, 1104 = over the box) maps to 400 + Y * 704 / 1104. The hoist and the moving
 * container also slide along the track to the docked car's container, as vanilla does from the station's docking offset
 * (UFGAnimInstanceTrainDocking::TranslationOffset), but measured from the car itself. The base's moving container
 * (SM_Freight_Cargo, which vanilla shows and hides) rides the copy's cargo socket.
 *
 * Visual only, every machine that renders (never on dedicated servers). The loader (UOSCargoSlideComponent) stands down
 * while the crane is on; the switch happens only between transfers.
 */
UCLASS(Transient)
class OPENSTATIONS_API UOSCraneDrive : public UActorComponent
{
	GENERATED_BODY()

public:
	UOSCraneDrive();

	/** Adds the drive to one of our cargo bases next to its loader: idempotent, never on dedicated servers. */
	static void AddTo(AFGBuildableTrainPlatformCargo* Base, UOSCargoSlideComponent* Slide);

	virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

	bool IsCraneOn() const { return bOn; }

	/** Dev builds' checks, while docked with the crane on. */
	struct FDevStats
	{
		int32 Samples = 0;
		/** Closest the base's moving container came to the car's container while shown (the hand-over), cm; -1 never. */
		double Closest = -1.0;
		/** The trolley's travel, base Y (rest over the track 0, over the box 704). */
		double RailMinY = 1e9;
		double RailMaxY = -1e9;
	};
	const FDevStats& GetDevStats() const { return DevStats; }

private:
	/** A crane gantry stands on this base (and the base can have one at all). */
	bool WantsCrane() const;
	void SetOn(bool bNewOn);
	/** Docked, or a few seconds after: the skeleton animates and the copy follows it every frame. */
	void SetBusy(bool bNewBusy);
	void DrivePose();
	void CopyLook();

	TWeakObjectPtr<UOSCargoSlideComponent> Slide;
	TWeakObjectPtr<USkeletalMeshComponent> Skeleton;
	/** Vanilla's moving container, on the skeleton's cargo socket (on the copy's while the crane is on). */
	TWeakObjectPtr<UStaticMeshComponent> Cargo;
	/** The base's container box: its paint is the base's. */
	TWeakObjectPtr<UStaticMeshComponent> StationBox;
	UPROPERTY(Transient)
	TObjectPtr<UPoseableMeshComponent> Crane;

	bool bOn = false;
	bool bBusy = false;
	/** -1 unknown, else whether this base has a gantry slot (bases with ports above have none). */
	int8 HasSlot = -1;
	/** World time until which the crane counts as busy after the last docked moment. */
	double BusyUntil = 0.0;
	/** Base X of the docked car's container while one is docked (else the last one's, until the crane is home). */
	double CarOffsetX = 0.0;
	/** How much of CarOffsetX the hoist takes: eases to 1 while docked, back to 0 after. */
	float OffsetAlpha = 0.0f;
	uint8 SkeletonTickBefore = 0;
	TArray<float> LastPaint;
	FDevStats DevStats;
};
