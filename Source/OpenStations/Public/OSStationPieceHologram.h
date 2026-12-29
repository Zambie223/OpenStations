#pragma once

#include "CoreMinimal.h"
#include "FGConstructDisqualifier.h"
#include "Hologram/FGBuildableHologram.h"
#include "OSStationPieceHologram.generated.h"

/** Shown when a gantry, walkway or span isn't snapped to what it must sit on. */
UCLASS()
class OPENSTATIONS_API UOSCDMustSnapToStation : public UFGConstructDisqualifier
{
	GENERATED_BODY()

public:
	UOSCDMustSnapToStation();
};

/**
 * Hologram for every Open Stations piece: the game's standard buildable hologram, required to snap with an attachment
 * point (a gantry can only go on an Open Stations base, a walkway on a gantry, a span on a gantry's middle
 * slot). Records what it snapped to for the built piece, and lets the piece overlap what
 * it sits on. The preview shows the kit set of the base it is snapped to (directly, or through a gantry).
 */
UCLASS()
class OPENSTATIONS_API AOSStationPieceHologram : public AFGBuildableHologram
{
	GENERATED_BODY()

public:
	AOSStationPieceHologram();

	virtual void BeginPlay() override;
	virtual void GetIgnoredClearanceActors(TSet<AActor*>& IgnoredActors) const override;
	/** Keep only the target's points that one of ours can attach to. The game picks the target point nearest the aim
	 * first and only then looks for a compatible point of ours, so an incompatible nearer point (e.g. a gantry's own
	 * foot socket, 3.7 m from its walkway slot) made walkways fail to snap (showcase #7). */
	virtual void FilterAttachmentPoints(TArray<const FFGAttachmentPoint*>& Points, AFGBuildable* pBuildable, const FHitResult& HitResult) const override;
	/** Aiming at what belongs to a base counts as aiming at the base (see SeenAs). */
	virtual bool IsValidHitResult(const FHitResult& hitResult) const override;
	virtual bool TrySnapToActor(const FHitResult& hitResult) override;
	/** Our base whose own track this is, or null; and a base's own track. */
	static AActor* FindBaseOfTrack(const AActor* Track);
	static AActor* FindTrackOf(const AActor* Base);
	/** Shows the preview's kit set for what it snapped to (the hologram's parts are copies, so the piece can't). */
	virtual void PostHologramPlacement(const FHitResult& hitResult, bool callForChildren) override;

protected:
	/** Records which preview parts belong to a kit set (copies of the Blueprint's tagged components). */
	virtual USceneComponent* SetupComponent(USceneComponent* attachParent, UActorComponent* componentTemplate, const FName& componentName, const FName& attachSocketName) override;
	virtual void ConfigureActor(AFGBuildable* InBuildable) const override;
	/** The game only enforces mMustSnapToAttachmentPoint when the aim hits a buildable; on terrain a piece would
	 * place unattached (showcase #6), so refuse any placement that isn't snapped. */
	virtual void CheckValidPlacement() override;
	/** Dev builds: logs which actor a clearance overlap is with (the disqualifier alone doesn't say). */
	virtual void OnClearanceOverlapResultChanged(AActor* Actor, EClearanceOverlapResult OverlapResult) override;

private:
	AActor* GetSnappedOwner() const;
	/**
	 * The hit as if it were on the base, where something of the base's hides the base itself. A status screen: the base's own
	 * track (nearly all there is to aim at on an under-track base, whose rims lie level with the ground) and its gantry. A
	 * gantry: the base's status screen, which stands in front of its slot. Anything else is returned as it is.
	 */
	FHitResult SeenAs(const FHitResult& Hit) const;

	/** Preview parts of a kit set and their set's tag. */
	TArray<TPair<TWeakObjectPtr<USceneComponent>, FName>> mKitParts;
	/** The set shown now (none until the first placement update). */
	FName mShownKitTag;
	/** The track looked up last and its base: the aim rests on one track for many frames. */
	mutable TWeakObjectPtr<const AActor> mLastTrack;
	mutable TWeakObjectPtr<AActor> mLastTrackBase;
};
