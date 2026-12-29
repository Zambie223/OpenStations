#pragma once

#include "CoreMinimal.h"
#include "Buildables/FGBuildable.h"
#include "OSStationPiece.generated.h"

class UFGPowerConnectionComponent;
class UStaticMesh;
class UStaticMeshComponent;

UENUM(BlueprintType)
enum class EOSPieceKind : uint8
{
	Gantry,
	Walkway,
	/** Middle span: bridges the 8 m over a through track from a gantry's tip (on the gantry's middle slot). */
	Span,
	/** Footbridge: from a walkway's front over the track to the pair midpoint, where the partner's meets it. */
	Bridge,
	/** Stairs: from a walkway's back down to the deck of a station or empty base. */
	Stairs,
	/** Connecting stairs: along a station or empty base's walkway up to the higher one of the next base (freight, fluid). */
	Link,
	/** Ground stairs: from the wide walkway of a freight or fluid base with ports below, down behind the base to the ground. */
	Ground,
	/** Freight status screen (AOSStatusScreen): sits on a freight or fluid base, as a gantry does. */
	Screen
};

/** What a gantry sits on; decides which model it shows. */
UENUM(BlueprintType)
enum class EOSBaseKind : uint8
{
	None,
	Station,
	Freight,
	Fluid,
	Empty
};

/**
 * A gantry, walkway, footbridge, flight of stairs, middle span or status screen of an Open Stations platform.
 *
 * - Snaps with attachment points (see OSAttachmentPointTypes.h): a gantry onto a base, a walkway onto a gantry, a span
 *   onto a gantry's middle slot (over the next track), a footbridge onto a walkway's front, stairs onto its back,
 *   connecting stairs onto its floor, ground stairs onto the back of a freight or fluid base's, a status screen onto
 *   a freight or fluid base.
 * - A footbridge reaches the pair midpoint and closes its end with a railing while no other footbridge's end is there at
 *   the same height; its walkway opens its front railing for it.
 * - A gantry closes its beam with the vanilla beam end while nothing continues it (no span on its middle slot, no other
 *   gantry's beam tip at its own), and building one on a base with a back-to-back partner base builds the matching
 *   gantry on the partner too, for free.
 * - Two kit sets: a gantry's pivot is where Modular Stations put theirs (so converted gantries resolve by position),
 *   which is a different spot on station/empty bases (deck kind S) than on freight/fluid bases (C). Kit components
 *   tagged OSKit_S / OSKit_C are shown for the base kind (untagged ones always), and only the active set's attachment
 *   points are offered for snapping. Every gantry reaches the pair midpoint and tops out at the same height either way.
 * - Using it opens its base: every use/look-at call is forwarded to the base station or platform, so players don't
 *   have to aim at the base.
 * - Follows its base: the link is re-resolved from attachment point positions whenever it is missing (after a load,
 *   a Blueprint placement, or when the base was replaced), and the model is re-chosen for the base's kind.
 * - Carries power: a hidden connection joins it to its base and to the gantries on neighbouring bases, so one power
 *   line can feed a row of platforms.
 */
UCLASS(Abstract)
class OPENSTATIONS_API AOSStationPiece : public AFGBuildable
{
	GENERATED_BODY()

public:
	AOSStationPiece(const FObjectInitializer& ObjectInitializer);

	/** Set by the hologram before BeginPlay: what it snapped to (resolved again from positions if missing). */
	void SetPendingTarget(AActor* Target) { PendingTarget = Target; }
	/** What it was built onto, until it links to it on its first tick. */
	AActor* GetPendingTarget() const { return PendingTarget.Get(); }

	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

	// IFGUseableInterface: forwarded to the base.
	virtual void UpdateUseState_Implementation(class AFGCharacterPlayer* ByCharacter, const FVector& AtLocation, class UPrimitiveComponent* ComponentHit, FUseState& OutUseState) override;
	virtual void OnUse_Implementation(class AFGCharacterPlayer* ByCharacter, const FUseState& State) override;
	virtual void OnUseStop_Implementation(class AFGCharacterPlayer* ByCharacter, const FUseState& State) override;
	virtual bool IsUseable_Implementation() const override;
	virtual void StartIsLookedAt_Implementation(class AFGCharacterPlayer* ByCharacter, const FUseState& State) override;
	virtual FText GetLookAtDecription_Implementation(class AFGCharacterPlayer* ByCharacter, const FUseState& State) const override;
	virtual void StopIsLookedAt_Implementation(class AFGCharacterPlayer* ByCharacter, const FUseState& State) override;
	virtual void RegisterInteractingPlayer_Implementation(class AFGCharacterPlayer* Player) override;
	virtual void UnregisterInteractingPlayer_Implementation(class AFGCharacterPlayer* Player) override;

	virtual void PostLoad() override;

	// IFGDismantleInterface: a gantry takes everything on it with it, a walkway its footbridge and stairs.
	virtual void GetChildDismantleActors_Implementation(TArray<AActor*>& OutChildDismantleActors) const override;
	/** A free partner gantry (see CompletePair) refunds nothing: it cost nothing. */
	virtual void GetDismantleRefund_Implementation(TArray<FInventoryStack>& out_refund, bool noBuildCostEnabled) const override;
	/** True for a gantry the mod added for free to complete a back-to-back pair. */
	bool IsFreePartner() const { return bFreePartner; }

	EOSPieceKind GetKind() const { return mKind; }
	/** True for gantries and status screens (they sit on a base); every other piece sits on a gantry, or a footbridge or stairs
	 * on a walkway. */
	bool SitsOnBase() const { return mKind == EOSPieceKind::Gantry || mKind == EOSPieceKind::Screen; }
	/** A gantry that brings the vanilla crane to the freight or fluid base it stands on (OSCraneDrive). */
	bool CarriesCrane() const { return mCarriesCrane; }
	/** Whether a base has a gantry slot (bases with ports above have none). */
	static bool HasGantrySlot(const AFGBuildable* Base);
	/** The base platform this piece belongs to (for the others: that of the piece they sit on). */
	AFGBuildable* GetBase() const;
	/** The piece this one sits on (its gantry, or the walkway of a footbridge or stairs), or null for a gantry or a screen. */
	AOSStationPiece* GetParentPiece() const { return mParentPiece; }

	/** Kit set tag for a base kind: OSKit_C for freight/fluid, OSKit_S otherwise; OSKit_K (the narrow catwalk) for a walkway
	 * on a crane gantry over a freight/fluid base; OSKit_F for a walkway on a gantry showing the other half (IsFarHalf) over
	 * a station or empty base. */
	static FName KitTagFor(EOSBaseKind Kind, bool bCraneWalkway = false, bool bFarHalfWalkway = false);
	/** A status screen's legs: OSKit_W clamps it to the outer wall of a base beside the track, OSKit_T stands it on the frame
	 * of an over- or under-track one. */
	static FName ScreenKitTagFor(const AActor* Base);
	/** Every kit set tag there is. */
	static TConstArrayView<FName> AllKitTags();

	/**
	 * Whether one of this piece's attachment points belongs to its active kit set (untagged points always do). The
	 * point list keeps both sets (it is never rebuilt, so a hologram's pointer into it stays valid); holograms and the
	 * dev aim skip the inactive set's points with this. A walkway's slot for ground stairs also needs a clear back (HasClearBack).
	 */
	bool IsPointActive(const struct FFGAttachmentPoint& Point) const;

	/** Server: finds what this piece sits on from attachment point positions, links to it and refreshes power. */
	bool ResolveAttachment(const TCHAR* Reason);
	/** Server: links to an explicit target (from the hologram's snap). Returns false if it isn't a valid target. */
	bool AttachTo(AActor* Target, const TCHAR* Reason);

	static EOSBaseKind GetBaseKind(const AActor* Base);

	/** Whether this piece carries lights (gantries and middle spans; components tagged OSLight). */
	bool HasLights() const;
	/** Server: whether the lights should be on (night, and the base's station has power). Replicated. */
	void SetLightsLit(bool bLit);
	bool AreLightsLit() const { return mLightsLit; }
	/** The kit set shown now (OSKit_S / OSKit_C; none before the first ApplyVariant). */
	FName GetAppliedKitTag() const { return mAppliedKitTag; }
	/**
	 * Machines that draw (not dedicated servers): shows the active kit set's lights and makes their fixtures glow while
	 * lit and the "Station lights" Mod Option is on; otherwise turns them off. Cheap; safe to call any time.
	 */
	void UpdateLights();

	/** Gantries: where the beam ends (the pair midpoint over the track, world space). False for other pieces. */
	bool GetBeamTip(FVector& OutTip) const;
	/** Gantries, every machine: shows the beam end parts (tagged OSBeamEnd) of the active kit set only while nothing
	 * continues the beam. Continued = a span on this gantry, or another gantry's tip at ours (see OtherTips). */
	void UpdateBeamEnd(const TArray<FVector>& OtherTips);
	/**
	 * Gantries, every machine: a back-to-back pair of the same lopsided style (the station's) is one vanilla gantry, so one
	 * of the two shows the other half (mFarHalfMeshes). Which one follows from the way the two face, the same on every
	 * machine and after a load: nothing is saved or replicated. Others: the gantries nearby.
	 */
	void UpdateHalf(const TArray<AOSStationPiece*>& Others);
	bool IsFarHalf() const { return bFarHalf; }
	/** Every machine: re-picks the model if the kind of base has become known or changed since (the base can arrive after
	 * this piece linked to its parent, on load and on clients). Cheap when nothing changed. */
	void RefreshVariant() { ApplyVariant(); }

	/** Footbridges: where the deck ends (world space, floor height). False for other pieces. */
	bool GetBridgeTip(FVector& OutTip) const;
	/** Footbridges, every machine: shows the end railing (parts tagged OSBeamEnd) only while no other footbridge ends here. */
	void UpdateBridgeEnd(const TArray<FVector>& OtherTips);
	/** Walkways, every machine: shows the catwalk with an opening in its front railing while it has a footbridge, and in its back
	 * railing while it has ground stairs. */
	void UpdateRailOpenings();
	bool IsBridgeOpen() const { return bBridgeOpen; }
	bool IsBackOpen() const { return bBackOpen; }
	/** Whether nothing leaves a freight or fluid base at its back: its ports face down (Ports Below). Ground stairs need that. */
	static bool HasClearBack(const AFGBuildable* Base);
	/** Connecting stairs, every machine: shows the end railing only while no walkway of a freight or fluid base is at their top. */
	void UpdateLinkEnd(const TArray<AOSStationPiece*>& Others);
	/** Walkways: whether this place (world space) is at an end of the wide catwalk on a freight or fluid base, at floor height,
	 * with room for the connecting stairs. */
	bool HasHighEndAt(const FVector& Place) const;
	/** Whether the beam end (gantries) or end railing (footbridges, connecting stairs) shows now (for tests and logs). */
	bool IsBeamEndShown() const { return bBeamEndShown; }

	/** The base back to back with this one (tracks 8 m apart, decks facing away from each other), or null. */
	static AFGBuildable* FindBackToBackPartner(const AFGBuildable* Base);
	/**
	 * Server: if exactly one of Base and its back-to-back partner has a gantry, builds the matching gantry (same style
	 * and paint) on the other, for free (the two halves read as one gantry spanning both
	 * tracks). The new gantry is marked as a free partner, so it refunds nothing. Returns the new gantry, or null.
	 */
	static AOSStationPiece* CompletePair(AFGBuildable* Base, APawn* Builder, const TCHAR* Reason);

protected:
	UFUNCTION()
	void OnRep_Attachment();

	UFUNCTION()
	void OnRep_LightsLit();

	/** Lights on (server's decision; not saved, recomputed every few seconds). */
	UPROPERTY(ReplicatedUsing = OnRep_LightsLit)
	bool mLightsLit = false;

	/** Picks the model for the current base kind (mVariantMeshes, falling back to mDefaultMesh) and the kit set. */
	void ApplyVariant();

	/** The kit set for the current base kind and gantry. */
	FName WantedKitTag() const;

	/** Where the active kit set's end part is (world space): the end of a footbridge or of connecting stairs, at floor height. */
	bool GetEndPlace(FVector& Out) const;

	/** Shows or hides the active kit set's end parts (tagged OSBeamEnd), with their collision. */
	void SetEndShown(bool bShown);

	/** Kit parts showing one mesh of a pair in Swaps switch to the pair's other mesh (bAlternate: key -> value). */
	void SwapKitMeshes(const TMap<TObjectPtr<UStaticMesh>, TObjectPtr<UStaticMesh>>& Swaps, bool bAlternate);

	/** Shows the kit components of one set and hides the other's (and turns off its collision). */
	void ApplyKitSet(FName ActiveTag);

	/**
	 * Server: a Modular Stations Middle Gantry is converted to a Freight span; once it knows its gantry, it is replaced by
	 * the span of that gantry's style. Only pieces still carrying the Modular Stations object
	 * name qualify, so it happens once. Returns true if it replaced itself.
	 */
	bool MatchConvertedSpanStyle();

	/** Server: hidden power links to the base (gantries) or the parent piece, and to neighbouring gantries. */
	void RefreshPowerLinks();

	/** Blueprint hook after the base or base kind changed (also on clients). */
	UFUNCTION(BlueprintImplementableEvent, Category = "Open Stations")
	void OnAttachmentChanged(EOSBaseKind BaseKind);

	UPROPERTY(EditDefaultsOnly, Category = "Open Stations")
	EOSPieceKind mKind = EOSPieceKind::Gantry;

	/** Freight/Fluid Platform gantries: the base's crane runs instead of the side loader (set by Tools/create_assets.py). */
	UPROPERTY(EditDefaultsOnly, Category = "Open Stations")
	bool mCarriesCrane = false;

	/** Model per base kind; the default mesh is used for kinds not listed. Phase 4 fills these in. */
	UPROPERTY(EditDefaultsOnly, Category = "Open Stations")
	TMap<EOSBaseKind, TObjectPtr<UStaticMesh>> mVariantMeshes;

	UPROPERTY(EditDefaultsOnly, Category = "Open Stations")
	TObjectPtr<UStaticMesh> mDefaultMesh;

	/** Kit mesh -> the other half's (see UpdateHalf; set by Tools/create_assets.py). Empty for styles whose halves match. */
	UPROPERTY(EditDefaultsOnly, Category = "Open Stations")
	TMap<TObjectPtr<UStaticMesh>, TObjectPtr<UStaticMesh>> mFarHalfMeshes;

	/** Walkways: catwalk mesh -> the one with an opening for a footbridge (set by Tools/create_assets.py). */
	UPROPERTY(EditDefaultsOnly, Category = "Open Stations")
	TMap<TObjectPtr<UStaticMesh>, TObjectPtr<UStaticMesh>> mOpenMeshes;

	/** The same for the opening in the back railing (ground stairs). Each map also has the meshes with the other opening. */
	UPROPERTY(EditDefaultsOnly, Category = "Open Stations")
	TMap<TObjectPtr<UStaticMesh>, TObjectPtr<UStaticMesh>> mBackOpenMeshes;

	/**
	 * Clearance boxes (piece space). Copied into the game's mClearanceData when that is empty: Python can't fill
	 * FFGClearanceData on a Blueprint default (its members are edit-on-defaults-only inside a struct value), but it
	 * can fill this plain array.
	 */
	UPROPERTY(EditDefaultsOnly, Category = "Open Stations")
	TArray<FBox> mPieceClearanceBoxes;

	virtual bool TrySetupClearanceData() override;
	/** Fills mClearanceData from mPieceClearanceBoxes if it is empty. Returns true if it added anything. */
	bool ApplyPieceClearance();

	/** Shows the model; collision on it is what players walk on and aim at. */
	UPROPERTY(VisibleAnywhere, Category = "Open Stations")
	TObjectPtr<UStaticMeshComponent> mVisualMesh;

	/** Hidden power connection (no wires attach to it). */
	UPROPERTY(VisibleAnywhere, Category = "Open Stations")
	TObjectPtr<UFGPowerConnectionComponent> mHiddenPower;

	/** For a gantry or a screen: its base. For every other piece: null (see mParentPiece). */
	UPROPERTY(SaveGame, ReplicatedUsing = OnRep_Attachment)
	TObjectPtr<AFGBuildable> mBase;

	/** For a walkway or span: the gantry it sits on; for a footbridge or stairs: the walkway. */
	UPROPERTY(SaveGame, ReplicatedUsing = OnRep_Attachment)
	TObjectPtr<AOSStationPiece> mParentPiece;

	/** Built for free by CompletePair: no refund. Replicated for the dismantle preview on clients. A copy built from a
	 * blueprint was paid for, so BeginPlay clears it there. */
	UPROPERTY(SaveGame, Replicated)
	bool bFreePartner = false;

	EOSBaseKind mAppliedKind = EOSBaseKind::None;
	bool bAppliedOnce = false;
	FName mAppliedKitTag;
	bool bBeamEndShown = true;
	bool bFarHalf = false;
	bool bBridgeOpen = false;
	bool bBackOpen = false;

private:
	/** The actor whose use/look-at calls we forward to (the base), or null. */
	AActor* GetUseTarget() const;

	/** World transforms of this buildable's attachment points of the given type (both kit sets: a child resolves by
	 * position, possibly before its gantry knows its base kind). */
	static void GetPointWorldTransforms(const AFGBuildable* Buildable, TSubclassOf<class UFGAttachmentPointType> Type, TArray<FTransform>& Out);

	TWeakObjectPtr<AActor> PendingTarget;
};
