#pragma once

#include "CoreMinimal.h"
#include "OSStationPiece.h"
#include "Templates/SubclassOf.h"

#include <atomic>

#include "OSStatusScreen.generated.h"

class SWidget;
class UFGInventoryComponent;
class UFGItemDescriptor;
class UMaterialInstanceDynamic;
class UTextureRenderTarget2D;

/** One line of the screen. */
USTRUCT()
struct FOSScreenItem
{
	GENERATED_BODY()

	UPROPERTY()
	TSubclassOf<UFGItemDescriptor> Item;

	/** Items, or litres of a fluid (as the inventory counts them). */
	UPROPERTY()
	int32 Amount = 0;

	bool operator==(const FOSScreenItem& Other) const { return Item == Other.Item && Amount == Other.Amount; }
};

/** Everything the screen shows. Made by the server and replicated: a platform's own inventory and rates only reach players who
 * have its window open. */
USTRUCT()
struct FOSScreenData
{
	GENERATED_BODY()

	/** The largest amounts, largest first (AOSStatusScreen::MaxItems at most). */
	UPROPERTY()
	TArray<FOSScreenItem> Items;

	/** Kinds of item in the platform that Items has no room for. */
	UPROPERTY()
	uint8 MoreKinds = 0;

	UPROPERTY()
	uint8 FillPercent = 0;

	/** Through the belts or pipes, not the trains: items or cubic metres per minute. */
	UPROPERTY()
	int32 InPerMinute = 0;

	UPROPERTY()
	int32 OutPerMinute = 0;

	UPROPERTY()
	bool bLoadsTrains = false;

	UPROPERTY()
	bool bFluid = false;

	/** False until the screen knows its platform. */
	UPROPERTY()
	bool bValid = false;

	bool operator==(const FOSScreenData& Other) const
	{
		return Items == Other.Items && MoreKinds == Other.MoreKinds && FillPercent == Other.FillPercent && InPerMinute == Other.InPerMinute
			&& OutPerMinute == Other.OutPerMinute && bLoadsTrains == Other.bLoadsTrains && bFluid == Other.bFluid && bValid == Other.bValid;
	}
};

/**
 * Freight status screen: on a freight or fluid base, over its outer wall (or on the frame of an over- or under-track one).
 * Shows whether the platform loads or unloads trains, how full it is, its three largest items and what its belts or pipes
 * bring in and take out.
 *
 * - The server reads the platform every SamplePeriod and replicates a small summary (mData) when it changed. Bases without a
 *   screen send nothing.
 * - The game's own transfer rate counts what trains move, not belts, so the server counts the items itself, from the
 *   inventory's added and removed events outside a train's loading. Pipes: the game's flow rates.
 * - Each machine that draws paints the summary into a texture when it changed, only while the player is near, and lets go of the
 *   texture when they are far away.
 */
UCLASS(Abstract)
class OPENSTATIONS_API AOSStatusScreen : public AOSStationPiece
{
	GENERATED_BODY()

public:
	AOSStatusScreen(const FObjectInitializer& ObjectInitializer);

	static constexpr int32 MaxItems = 3;

	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

	const FOSScreenData& GetData() const { return mData; }
	/** Whether this machine shows a painted texture now (the player is near). */
	bool IsPainted() const { return mTarget != nullptr; }
	/** What it shows, in one line (tests and logs). */
	FString Describe() const;

protected:
	UFUNCTION()
	void OnRep_Data();

	UPROPERTY(ReplicatedUsing = OnRep_Data)
	FOSScreenData mData;

private:
	/** Server: reads the platform into mData. */
	void Sample();
	/** Server: listens to this inventory's added and removed events (null: to none). */
	void ListenTo(UFGInventoryComponent* Inventory);

	/** The platform moves items on worker threads: these only add to a counter. */
	UFUNCTION()
	void OnItemsAdded(TSubclassOf<UFGItemDescriptor> ItemClass, int32 NumAdded, UFGInventoryComponent* SourceInventory);
	UFUNCTION()
	void OnItemsRemoved(TSubclassOf<UFGItemDescriptor> ItemClass, int32 NumRemoved, UFGInventoryComponent* TargetInventory);
	bool IsTrainTransfer() const;

	/** Machines that draw: paints, or lets go of the texture, by the player's distance. */
	void UpdateView();
	void Paint();
	void ReleaseTarget();
	TSharedRef<SWidget> MakeContent(TArray<TSharedRef<struct FSlateBrush>>& OutIcons) const;

	/** The base's inventory we listen to. */
	TWeakObjectPtr<UFGInventoryComponent> mListening;
	std::atomic<int32> mAddedSinceSample { 0 };
	std::atomic<int32> mRemovedSinceSample { 0 };
	/** The last samples' counts, a ring (WindowSamples long). */
	TArray<TPair<int32, int32>> mWindow;
	int32 mWindowNext = 0;

	UPROPERTY(Transient)
	TObjectPtr<UTextureRenderTarget2D> mTarget;
	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> mFaceMaterial;
	bool bRepaint = true;

	FTimerHandle mSampleTimer;
	FTimerHandle mViewTimer;
};
