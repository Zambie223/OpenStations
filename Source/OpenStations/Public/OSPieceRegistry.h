#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "UObject/ObjectKey.h"
#include "OSPieceRegistry.generated.h"

class AActor;
class AOSStationPiece;

/**
 * Every live Open Stations piece in this world (server and clients), so bases can find their gantries and gantries
 * their walkways and spans without scanning the world. Pieces register in BeginPlay and leave in EndPlay.
 */
UCLASS()
class OPENSTATIONS_API UOSPieceRegistry : public UWorldSubsystem
{
	GENERATED_BODY()

public:
	static UOSPieceRegistry* Get(const UWorld* World);

	void Register(AOSStationPiece* Piece);
	void Unregister(AOSStationPiece* Piece);

	/**
	 * Gantries whose base is this actor; with bIncludeUnlinked also the ones built onto it that link to it only on their
	 * first tick (a gantry spawned this frame).
	 */
	void GetGantriesOn(const AActor* Base, TArray<AOSStationPiece*>& Out, bool bIncludeUnlinked = false) const;
	/** Everything that sits right on a base: its gantry and its status screen. */
	void GetSittingOn(const AActor* Base, TArray<AOSStationPiece*>& Out, bool bIncludeUnlinked = false) const;
	/**
	 * True the first time it's asked for this base until ReleasePairCheck: a base's BeginPlay runs through two of our
	 * hooks (platform and station or cargo), and only one of them may schedule its pair completion.
	 */
	bool ClaimPairCheck(const AActor* Base);
	void ReleasePairCheck(const AActor* Base);
	/** Pieces sitting on this one: walkways and spans on a gantry, a footbridge on a walkway. */
	void GetChildrenOf(const AOSStationPiece* Parent, TArray<AOSStationPiece*>& Out) const;
	/** Those, and what sits on them in turn. */
	void GetAllAbove(const AOSStationPiece* Piece, TArray<AOSStationPiece*>& Out) const;
	/** Pieces whose link is missing (base or parent gone), e.g. after their base was replaced. */
	void GetOrphans(TArray<AOSStationPiece*>& Out) const;
	/** Every live piece. */
	void GetAll(TArray<AOSStationPiece*>& Out) const;

	/** Re-decides every beam end, footbridge end and railing opening on the next tick (coalesced: a loading save asks once per piece). */
	void RequestBeamEndRefresh();
	/** Shows each gantry's beam end unless a span or another gantry's tip continues its beam, each footbridge's end railing
	 * unless another footbridge meets it, and opens the railings of walkways with a footbridge. */
	void RefreshBeamEnds();

	// Re-applies every piece's lights when the "Station lights" Mod Option changes (this machine's own setting).
	virtual void OnWorldBeginPlay(UWorld& InWorld) override;
	virtual void Deinitialize() override;

private:
	UFUNCTION()
	void OnStationLightsOptionChanged();

	TArray<TWeakObjectPtr<AOSStationPiece>> Pieces;
	TWeakObjectPtr<class UConfigPropertyBool> LightsOption;
	bool bBeamEndRefreshPending = false;
	TSet<FObjectKey> PairChecks;
};
