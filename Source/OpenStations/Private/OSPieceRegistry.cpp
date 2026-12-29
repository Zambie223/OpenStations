#include "OSPieceRegistry.h"

#include "Configuration/Properties/ConfigPropertyBool.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "OSStationPiece.h"
#include "OpenStationsConfiguration.h"
#include "OpenStationsDevCommands.h"
#include "TimerManager.h"

UOSPieceRegistry* UOSPieceRegistry::Get(const UWorld* World)
{
	return World ? World->GetSubsystem<UOSPieceRegistry>() : nullptr;
}

void UOSPieceRegistry::OnWorldBeginPlay(UWorld& InWorld)
{
	Super::OnWorldBeginPlay(InWorld);
	OpenStations::Dev::OnClientWorldReady(&InWorld);  // dev builds: the client watch (empty otherwise)
	if (InWorld.IsNetMode(NM_DedicatedServer))
	{
		return;
	}
	if (UConfigPropertyBool* Option = UOpenStationsModConfiguration::GetStationLightsProperty(InWorld.GetGameInstance()))
	{
		LightsOption = Option;
		Option->OnPropertyValueChanged.AddUniqueDynamic(this, &UOSPieceRegistry::OnStationLightsOptionChanged);
	}
}

void UOSPieceRegistry::Deinitialize()
{
	if (UConfigPropertyBool* Option = LightsOption.Get())
	{
		Option->OnPropertyValueChanged.RemoveDynamic(this, &UOSPieceRegistry::OnStationLightsOptionChanged);
	}
	LightsOption.Reset();
	Super::Deinitialize();
}

void UOSPieceRegistry::OnStationLightsOptionChanged()
{
	for (const TWeakObjectPtr<AOSStationPiece>& Entry : Pieces)
	{
		if (AOSStationPiece* Piece = Entry.Get())
		{
			Piece->UpdateLights();
		}
	}
}

void UOSPieceRegistry::Register(AOSStationPiece* Piece)
{
	if (Piece)
	{
		Pieces.AddUnique(Piece);
		RequestBeamEndRefresh();
	}
}

void UOSPieceRegistry::Unregister(AOSStationPiece* Piece)
{
	Pieces.RemoveAll([Piece](const TWeakObjectPtr<AOSStationPiece>& Entry) { return !Entry.IsValid() || Entry.Get() == Piece; });
	RequestBeamEndRefresh();
}

void UOSPieceRegistry::RequestBeamEndRefresh()
{
	UWorld* World = GetWorld();
	if (bBeamEndRefreshPending || !World || World->bIsTearingDown)
	{
		return;
	}
	bBeamEndRefreshPending = true;
	World->GetTimerManager().SetTimerForNextTick(FTimerDelegate::CreateUObject(this, &UOSPieceRegistry::RefreshBeamEnds));
}

void UOSPieceRegistry::RefreshBeamEnds()
{
	bBeamEndRefreshPending = false;
	// First the models: a piece can link to its parent before the parent knows its base (on load and on clients). Snapshot
	// the list: a change of model calls the Blueprint event.
	TArray<AOSStationPiece*> All;
	GetAll(All);
	for (AOSStationPiece* Piece : All)
	{
		if (Piece && !Piece->IsActorBeingDestroyed() && !Piece->SitsOnBase())
		{
			Piece->RefreshVariant();
		}
	}
	TArray<AOSStationPiece*> Gantries;
	TArray<FVector> Tips;
	for (const TWeakObjectPtr<AOSStationPiece>& Entry : Pieces)
	{
		AOSStationPiece* Piece = Entry.Get();
		FVector Tip;
		if (Piece && !Piece->IsActorBeingDestroyed() && Piece->GetBeamTip(Tip))
		{
			Gantries.Add(Piece);
			Tips.Add(Tip);
		}
	}
	TArray<FVector> Others;
	TArray<AOSStationPiece*> Nearby;
	for (int32 Index = 0; Index < Gantries.Num(); ++Index)
	{
		// Only the tips near this one matter; the list is short per gantry (pairs meet at one point).
		Others.Reset();
		Nearby.Reset();
		for (int32 Other = 0; Other < Tips.Num(); ++Other)
		{
			if (Other != Index && FVector::DistSquared(Tips[Other], Tips[Index]) < 1000.0 * 1000.0)
			{
				Others.Add(Tips[Other]);
				Nearby.Add(Gantries[Other]);
			}
		}
		Gantries[Index]->UpdateBeamEnd(Others);
		Gantries[Index]->UpdateHalf(Nearby);
	}
	// Footbridges and connecting stairs: end railings, and the openings in walkways' railings.
	TArray<AOSStationPiece*> Bridges;
	TArray<FVector> BridgeTips;
	for (AOSStationPiece* Piece : All)
	{
		if (!Piece || Piece->IsActorBeingDestroyed())
		{
			continue;
		}
		Piece->UpdateRailOpenings();
		Piece->UpdateLinkEnd(All);
		FVector Tip;
		if (Piece->GetBridgeTip(Tip))
		{
			Bridges.Add(Piece);
			BridgeTips.Add(Tip);
		}
	}
	for (int32 Index = 0; Index < Bridges.Num(); ++Index)
	{
		Others = BridgeTips;
		Others.RemoveAt(Index);
		Bridges[Index]->UpdateBridgeEnd(Others);
	}
}

void UOSPieceRegistry::GetGantriesOn(const AActor* Base, TArray<AOSStationPiece*>& Out, const bool bIncludeUnlinked) const
{
	TArray<AOSStationPiece*> Sitting;
	GetSittingOn(Base, Sitting, bIncludeUnlinked);
	Out.Append(Sitting.FilterByPredicate([](const AOSStationPiece* Piece) { return Piece->GetKind() == EOSPieceKind::Gantry; }));
}

void UOSPieceRegistry::GetSittingOn(const AActor* Base, TArray<AOSStationPiece*>& Out, const bool bIncludeUnlinked) const
{
	for (const TWeakObjectPtr<AOSStationPiece>& Entry : Pieces)
	{
		AOSStationPiece* Piece = Entry.Get();
		if (!Piece || !Base || !Piece->SitsOnBase())
		{
			continue;
		}
		const AFGBuildable* On = Piece->GetBase();
		if (On == Base || (bIncludeUnlinked && !IsValid(On) && Piece->GetPendingTarget() == Base))
		{
			Out.Add(Piece);
		}
	}
}

bool UOSPieceRegistry::ClaimPairCheck(const AActor* Base)
{
	bool bAlready = false;
	PairChecks.Add(FObjectKey(Base), &bAlready);
	return !bAlready;
}

void UOSPieceRegistry::ReleasePairCheck(const AActor* Base)
{
	PairChecks.Remove(FObjectKey(Base));
}

void UOSPieceRegistry::GetChildrenOf(const AOSStationPiece* Parent, TArray<AOSStationPiece*>& Out) const
{
	for (const TWeakObjectPtr<AOSStationPiece>& Entry : Pieces)
	{
		AOSStationPiece* Piece = Entry.Get();
		if (Piece && Parent && Piece->GetParentPiece() == Parent)
		{
			Out.Add(Piece);
		}
	}
}

void UOSPieceRegistry::GetAllAbove(const AOSStationPiece* Piece, TArray<AOSStationPiece*>& Out) const
{
	TArray<AOSStationPiece*> Children;
	GetChildrenOf(Piece, Children);
	for (AOSStationPiece* Child : Children)
	{
		if (!Out.Contains(Child))
		{
			Out.Add(Child);
			GetAllAbove(Child, Out);
		}
	}
}

void UOSPieceRegistry::GetOrphans(TArray<AOSStationPiece*>& Out) const
{
	for (const TWeakObjectPtr<AOSStationPiece>& Entry : Pieces)
	{
		AOSStationPiece* Piece = Entry.Get();
		if (!Piece || Piece->IsActorBeingDestroyed())
		{
			continue;
		}
		const bool bLinked = Piece->SitsOnBase() ? IsValid(Piece->GetBase()) : IsValid(Piece->GetParentPiece());
		if (!bLinked)
		{
			Out.Add(Piece);
		}
	}
}

void UOSPieceRegistry::GetAll(TArray<AOSStationPiece*>& Out) const
{
	for (const TWeakObjectPtr<AOSStationPiece>& Entry : Pieces)
	{
		if (AOSStationPiece* Piece = Entry.Get())
		{
			Out.Add(Piece);
		}
	}
}
