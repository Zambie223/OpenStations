#include "OSStationPieceHologram.h"

#include "OSAttachmentPointTypes.h"
#include "OSPieceRegistry.h"
#include "OSStationPiece.h"
#include "OpenStationsConstants.h"
#include "OpenStationsLog.h"

#include "Buildables/FGBuildableRailroadTrack.h"
#include "Buildables/FGBuildableTrainPlatform.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Engine/SCS_Node.h"
#include "Engine/SimpleConstructionScript.h"
#include "EngineUtils.h"
#include "FGAttachmentPointComponent.h"
#include "UObject/UnrealType.h"

UOSCDMustSnapToStation::UOSCDMustSnapToStation()
{
	mDisqfualifyingText = NSLOCTEXT("OpenStations", "MustSnapToStation", "Aim at an Open Stations base (gantries; status screens on a freight or fluid one), at a gantry (walkways and middle spans) or at a walkway (footbridges and stairs)");
}

void AOSStationPieceHologram::CheckValidPlacement()
{
	Super::CheckValidPlacement();
	if (!mSnappedAttachmentPoint)
	{
		AddConstructDisqualifier(UOSCDMustSnapToStation::StaticClass());
	}
}

AOSStationPieceHologram::AOSStationPieceHologram()
{
	mCanSnapWithAttachmentPoints = true;
	mMustSnapToAttachmentPoint = true;
	// Rotating around the snapped point flips a gantry to the other side of the track.
	mCanRotateAroundAttachmentPoint = true;
	// Generous snap reach: a walkway's slot sits at its gantry's foot, metres from the gantry surface the player aims
	// at (showcase #8: the walkway hologram never snapped while end slots on the surface did).
	mAttachmentPointSnapDistanceThreshold = 2500.0f;
	mNeedsValidFloor = false;
}

void AOSStationPieceHologram::BeginPlay()
{
	Super::BeginPlay();
	// Every piece is one-sided (cut from half of a vanilla gantry: a turned gantry would reach over its own deck, a turned
	// span or walkway would face the wrong way), so no turning it around the point.
	mCanRotateAroundAttachmentPoint = false;
	// Our assets are made headlessly, so the piece class ships without its attachment point list (the editor UI
	// normally fills it). Build the hologram's own points from the Blueprint's component templates: its socket only.
	// The piece's slots are for other pieces; offered here they let e.g. a gantry snap its end or middle slot onto an
	// existing span, placing the gantry without a base.
	if (mCachedAttachmentPoints.Num() > 0)
	{
		return;
	}
	for (UClass* Class = GetBuildClass(); Class; Class = Class->GetSuperClass())
	{
		const UBlueprintGeneratedClass* Generated = Cast<UBlueprintGeneratedClass>(Class);
		if (!Generated || !Generated->SimpleConstructionScript)
		{
			continue;
		}
		for (const USCS_Node* Node : Generated->SimpleConstructionScript->GetAllNodes())
		{
			if (const UFGAttachmentPointComponent* Point = Node ? Cast<UFGAttachmentPointComponent>(Node->ComponentTemplate) : nullptr)
			{
				FFGAttachmentPoint Made = Point->CreateAttachmentPoint(this);
				if (OpenStations::IsSocketType(Made.Type))
				{
					mCachedAttachmentPoints.Add(Made);
				}
			}
		}
	}
}

AActor* AOSStationPieceHologram::FindTrackOf(const AActor* Base)
{
	// A property, so no friend is needed for it (as in OSCargoSlideUnder.cpp).
	static const FObjectPropertyBase* Property = FindFProperty<FObjectPropertyBase>(AFGBuildableTrainPlatform::StaticClass(), TEXT("mRailroadTrack"));
	return Property && Cast<AFGBuildableTrainPlatform>(Base) ? Cast<AActor>(Property->GetObjectPropertyValue_InContainer(Base)) : nullptr;
}

AActor* AOSStationPieceHologram::FindBaseOfTrack(const AActor* Track)
{
	if (!Track || !Track->GetWorld())
	{
		return nullptr;
	}
	for (TActorIterator<AFGBuildableTrainPlatform> It(Track->GetWorld()); It; ++It)
	{
		if (OpenStations::IsOurs(*It) && FindTrackOf(*It) == Track)
		{
			return *It;
		}
	}
	return nullptr;
}

FHitResult AOSStationPieceHologram::SeenAs(const FHitResult& Hit) const
{
	const AOSStationPiece* Built = GetDefault<AOSStationPiece>(GetBuildClass().Get());
	AActor* Aimed = Hit.GetActor();
	AActor* Base = nullptr;
	if (!Built || !Built->SitsOnBase() || !Aimed)
	{
		return Hit;
	}
	if (const AOSStationPiece* Other = Cast<AOSStationPiece>(Aimed))
	{
		Base = Other->SitsOnBase() && Other->GetKind() != Built->GetKind() ? Other->GetBase() : nullptr;
	}
	else if (const AFGBuildableRailroadTrack* Track = Cast<AFGBuildableRailroadTrack>(Aimed); Track && Built->GetKind() == EOSPieceKind::Screen)
	{
		if (mLastTrack.Get() != Track)
		{
			mLastTrack = Track;
			mLastTrackBase = FindBaseOfTrack(Track);
		}
		Base = mLastTrackBase.Get();
	}
	if (!Base)
	{
		return Hit;
	}
	FHitResult OnBase = Hit;
	OnBase.HitObjectHandle = FActorInstanceHandle(Base);
	return OnBase;
}

bool AOSStationPieceHologram::IsValidHitResult(const FHitResult& hitResult) const
{
	return Super::IsValidHitResult(SeenAs(hitResult));
}

bool AOSStationPieceHologram::TrySnapToActor(const FHitResult& hitResult)
{
	return Super::TrySnapToActor(SeenAs(hitResult));
}

void AOSStationPieceHologram::FilterAttachmentPoints(TArray<const FFGAttachmentPoint*>& Points, AFGBuildable* pBuildable, const FHitResult& HitResult) const
{
	Super::FilterAttachmentPoints(Points, pBuildable, HitResult);
	Points.RemoveAll([this](const FFGAttachmentPoint* Target)
	{
		if (!Target)
		{
			return true;
		}
		// A gantry carries the slots of both kit sets; only the set for its base kind is real.
		if (const AOSStationPiece* Piece = Cast<AOSStationPiece>(Target->Owner.Get()); Piece && !Piece->IsPointActive(*Target))
		{
			return true;
		}
		for (const FFGAttachmentPoint& Own : mCachedAttachmentPoints)
		{
			if (Own.CanAttachTo(Target))
			{
				return false;
			}
		}
		return true;
	});
}

AActor* AOSStationPieceHologram::GetSnappedOwner() const
{
	return mSnappedAttachmentPoint ? mSnappedAttachmentPoint->Owner.Get() : nullptr;
}

USceneComponent* AOSStationPieceHologram::SetupComponent(USceneComponent* attachParent, UActorComponent* componentTemplate, const FName& componentName, const FName& attachSocketName)
{
	USceneComponent* Made = Super::SetupComponent(attachParent, componentTemplate, componentName, attachSocketName);
	// Meshes only: a copied spot light must stay off in the preview.
	if (Cast<UPrimitiveComponent>(Made) && componentTemplate)
	{
		for (const FName& Tag : AOSStationPiece::AllKitTags())
		{
			if (componentTemplate->ComponentHasTag(Tag))
			{
				mKitParts.Emplace(Made, Tag);
			}
		}
	}
	return Made;
}

void AOSStationPieceHologram::PostHologramPlacement(const FHitResult& hitResult, const bool callForChildren)
{
	Super::PostHologramPlacement(hitResult, callForChildren);
	if (mKitParts.Num() == 0)
	{
		return;
	}
	// The base under it: what it snapped to, or that gantry's base. Station-base set when it isn't snapped.
	AActor* SnapOwner = GetSnappedOwner();
	const AOSStationPiece* Gantry = Cast<AOSStationPiece>(SnapOwner);   // a footbridge's or stairs' is a walkway: neither crane nor half
	// A walkway on a crane gantry: the narrow catwalk; on one showing the other half: that half's (only walkways have those).
	const AOSStationPiece* Built = GetDefault<AOSStationPiece>(GetBuildClass().Get());
	const FName Wanted = Built && Built->GetKind() == EOSPieceKind::Screen ? AOSStationPiece::ScreenKitTagFor(SnapOwner)
		: AOSStationPiece::KitTagFor(AOSStationPiece::GetBaseKind(Gantry ? Gantry->GetBase() : SnapOwner), Gantry && Gantry->CarriesCrane(),
		Gantry && Gantry->IsFarHalf());
	if (Wanted == mShownKitTag)
	{
		return;
	}
	mShownKitTag = Wanted;
	for (const TPair<TWeakObjectPtr<USceneComponent>, FName>& Part : mKitParts)
	{
		if (USceneComponent* Component = Part.Key.Get())
		{
			Component->SetVisibility(Part.Value == Wanted);
		}
	}
}

void AOSStationPieceHologram::GetIgnoredClearanceActors(TSet<AActor*>& IgnoredActors) const
{
	Super::GetIgnoredClearanceActors(IgnoredActors);
	// A piece sits on/in what it snapped to, and also over what that stands on, down to the base.
	if (AActor* SnappedOwner = GetSnappedOwner())
	{
		IgnoredActors.Add(SnappedOwner);
		// A gantry and a status screen share a base: the gantry's box reaches past its foot, over the screen's place. Not
		// another of the same kind: that is what keeps a base from getting two.
		const AOSStationPiece* Built = GetDefault<AOSStationPiece>(GetBuildClass().Get());
		if (const UOSPieceRegistry* Registry = UOSPieceRegistry::Get(GetWorld()); Registry && Built && Built->SitsOnBase())
		{
			TArray<AOSStationPiece*> Sitting;
			Registry->GetSittingOn(SnappedOwner, Sitting, true);
			for (AOSStationPiece* Piece : Sitting)
			{
				if (Piece->GetKind() != Built->GetKind())
				{
					IgnoredActors.Add(Piece);
				}
			}
		}
		for (AOSStationPiece* Under = Cast<AOSStationPiece>(SnappedOwner); Under; Under = Under->GetParentPiece())
		{
			IgnoredActors.Add(Under);
			if (AActor* Base = Under->GetBase())
			{
				IgnoredActors.Add(Base);
			}
		}
	}
}

void AOSStationPieceHologram::OnClearanceOverlapResultChanged(AActor* Actor, const EClearanceOverlapResult OverlapResult)
{
	Super::OnClearanceOverlapResultChanged(Actor, OverlapResult);
#if OPENSTATIONS_DEV_COMMANDS
	UE_LOG(LogOpenStations, Log, TEXT("[Dev] %s clearance overlap with %s [%s]: result %d"), *GetName(), *GetNameSafe(Actor),
		Actor ? *Actor->GetClass()->GetName() : TEXT("-"), static_cast<int32>(OverlapResult));
#endif
}

void AOSStationPieceHologram::ConfigureActor(AFGBuildable* InBuildable) const
{
	Super::ConfigureActor(InBuildable);
	if (AOSStationPiece* Piece = Cast<AOSStationPiece>(InBuildable))
	{
#if OPENSTATIONS_DEV_COMMANDS
		UE_LOG(LogOpenStations, Log, TEXT("[Dev] %s preview kit set %s (%d parts) on %s"), *GetName(), *mShownKitTag.ToString(), mKitParts.Num(),
			*GetNameSafe(GetSnappedOwner()));
#endif
		// Fast path only: the piece re-resolves from attachment point positions if this is missing (e.g. on a server
		// replaying a client's placement, or for Blueprint placement, which doesn't snap).
		Piece->SetPendingTarget(GetSnappedOwner());
	}
}
