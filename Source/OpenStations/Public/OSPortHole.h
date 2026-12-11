#pragma once

#include "CoreMinimal.h"
#include "Buildables/FGBuildablePassthrough.h"
#include "OSPortHole.generated.h"

class AFGBuildableTrainPlatform;
class UFGFactoryConnectionComponent;

/**
 * A conveyor lift floor hole wired to one of a station base's vertical belt ports (ports above/below, and the over- and
 * under-track bases' top/bottom ports), so conveyor lifts can connect to them.
 *
 * Why (decompiled, CL 520140): a lift end connects only to a connection facing it head-on, and lift ends face sideways,
 * except through a floor hole. AFGConveyorLiftHologram::TrySnapToActor snaps a lift to an AFGBuildablePassthrough and
 * takes the hole's connection on the other side (mTopSnappedConnection or mBottomSnappedConnection) as the lift's
 * snapped connection, which the lift then connects to when it's built. GetValidAttachDirection only allows the free
 * side. So each vertical belt port gets a hole whose far side is the port itself: lifts reach it from the open side.
 *
 * The vanilla hole would also dismantle whatever is on both sides (its GetChildDismantleActors adds both connections'
 * owners), which here would be the whole station. This class never dismantles on its own and destroys itself with its
 * station instead. It looks like the vanilla lift floor hole: the look is copied from that class at BeginPlay, on every
 * machine, before the parent builds its meshes. The server spawns the holes (EnsureFor); they're saved, so lifts keep
 * their snapped hole across loads.
 */
UCLASS(NotBlueprintable)
class OPENSTATIONS_API AOSPortHole : public AFGBuildablePassthrough
{
	GENERATED_BODY()
public:
	AOSPortHole();

	virtual void BeginPlay() override;

	// IFGDismantleInterface: only through the station.
	virtual bool CanDismantle_Implementation() const override;
	virtual void GetChildDismantleActors_Implementation(TArray<AActor*>& OutChildren) const override;
	virtual bool ShouldBlockDismantleSample_Implementation() const override;
	virtual bool CanSample_Implementation() const override;

	/** The station port this hole is wired to (whichever side the station owns), or null. */
	UFGFactoryConnectionComponent* GetPort() const;

	/**
	 * Server only: gives every vertical belt port of an Open Stations base its hole, keeping the ones a save already
	 * has. Call after the base's components are set up (and after a loading save's holes have begun play). Idempotent.
	 */
	static void EnsureFor(AFGBuildableTrainPlatform* Base);

	/** Thickness of the hole: a low collar around the port (a 1 m hole looked like an open bin on the roofs). */
	static constexpr float Thickness = 25.0f;

private:
	/** Copies the vanilla lift floor hole's meshes and settings onto this instance (before the parent's BeginPlay). */
	void CopyVanillaLook();

	UFUNCTION()
	void OnStationDestroyed(AActor* DestroyedActor);

	/** The base whose port this is. Saved; the port itself is saved by the parent (top/bottom snapped connection). */
	UPROPERTY(SaveGame)
	TObjectPtr<AActor> Station;
};
