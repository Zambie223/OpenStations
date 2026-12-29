#include "OSStationPiece.h"

#include "OSAttachmentPointTypes.h"
#include "OSBaseHooks.h"
#include "OSPieceRegistry.h"
#include "OSStationPieceHologram.h"
#include "OpenStationsConfiguration.h"
#include "OpenStationsConstants.h"
#include "OpenStationsLog.h"

#include "Components/LightComponent.h"
#include "Materials/MaterialInstanceDynamic.h"

#include "Buildables/FGBuildableRailroadStation.h"
#include "Buildables/FGBuildableTrainPlatform.h"
#include "Buildables/FGBuildableTrainPlatformCargo.h"
#include "Buildables/FGBuildableTrainPlatformEmpty.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "FGAttachmentPointComponent.h"
#include "FGBuildableSubsystem.h"
#include "FGCharacterPlayer.h"
#include "FGInventoryComponent.h"
#include "FGLadderComponent.h"
#include "FGPipeConnectionComponent.h"
#include "FGRecipe.h"
#include "FGPowerConnectionComponent.h"
#include "FGTrainPlatformConnection.h"
#include "Net/UnrealNetwork.h"
#include "TimerManager.h"
#include "UObject/UnrealType.h"

namespace
{
	/** Two attachment points closer than this are the same mount. */
	constexpr double OSAttachTolerance = 30.0;
	/** Candidates further than this from the piece aren't considered (pieces are at most ~20 m from their mount). */
	constexpr double OSCandidateRadius = 5000.0;

	TSubclassOf<UFGAttachmentPointType> OSSocketTypeFor(const EOSPieceKind Kind)
	{
		switch (Kind)
		{
		case EOSPieceKind::Gantry: return UOSAttach_GantrySocket::StaticClass();
		case EOSPieceKind::Walkway: return UOSAttach_WalkwaySocket::StaticClass();
		case EOSPieceKind::Bridge: return UOSAttach_BridgeSocket::StaticClass();
		case EOSPieceKind::Stairs: return UOSAttach_StairsSocket::StaticClass();
		case EOSPieceKind::Link: return UOSAttach_LinkSocket::StaticClass();
		case EOSPieceKind::Ground: return UOSAttach_GroundSocket::StaticClass();
		case EOSPieceKind::Screen: return UOSAttach_ScreenSocket::StaticClass();
		default: return UOSAttach_MiddleSocket::StaticClass();
		}
	}

	TSubclassOf<UFGAttachmentPointType> OSSlotTypeFor(const EOSPieceKind Kind)
	{
		switch (Kind)
		{
		case EOSPieceKind::Gantry: return UOSAttach_BaseGantrySlot::StaticClass();
		case EOSPieceKind::Walkway: return UOSAttach_GantryTopSlot::StaticClass();
		case EOSPieceKind::Bridge: return UOSAttach_WalkwayBridgeSlot::StaticClass();
		case EOSPieceKind::Stairs: return UOSAttach_WalkwayStairsSlot::StaticClass();
		case EOSPieceKind::Link: return UOSAttach_WalkwayLinkSlot::StaticClass();
		case EOSPieceKind::Ground: return UOSAttach_WalkwayGroundSlot::StaticClass();
		case EOSPieceKind::Screen: return UOSAttach_BaseScreenSlot::StaticClass();
		default: return UOSAttach_GantryMiddleSlot::StaticClass();
		}
	}

	/** What a piece that doesn't sit on a base sits on. */
	EOSPieceKind OSParentKindFor(const EOSPieceKind Kind)
	{
		return Kind == EOSPieceKind::Walkway || Kind == EOSPieceKind::Span ? EOSPieceKind::Gantry : EOSPieceKind::Walkway;
	}

	const FName OSKitTagS(TEXT("OSKit_S"));
	const FName OSKitTagC(TEXT("OSKit_C"));
	const FName OSKitTagK(TEXT("OSKit_K"));
	const FName OSKitTagF(TEXT("OSKit_F"));
	const FName OSKitTagW(TEXT("OSKit_W"));
	const FName OSKitTagT(TEXT("OSKit_T"));
	const FName OSAllKitTags[] = { OSKitTagS, OSKitTagC, OSKitTagK, OSKitTagF, OSKitTagW, OSKitTagT };
	bool IsKitPart(const UActorComponent* Component)
	{
		for (const FName& Tag : OSAllKitTags)
		{
			if (Component->ComponentHasTag(Tag))
			{
				return true;
			}
		}
		return false;
	}
	/** Of two gantries facing each other, the one that shows the other half: facing is the way its tower stands from its
	 * track (actor +Y), and exactly one of two opposite directions passes. */
	bool OSTakesFarHalf(const FVector& Facing)
	{
		return FMath::Abs(Facing.X) > 0.01 ? Facing.X > 0.0 : Facing.Y > 0.0;
	}
	/** A gantry's beam end parts and the end railing of a footbridge or connecting stairs (create_assets.py BEAM_END_TAG). */
	const FName OSBeamEndTag(TEXT("OSBeamEnd"));
	/** The beam tip is this far from the middle slot, back toward the gantry (gantry frame +Y; create_assets.py). */
	constexpr double OSTipFromMiddleSlot = 400.0;
	/** Two beam tips closer than this meet (back-to-back gantries' tips are at the same pair midpoint). */
	constexpr double OSTipsMeet = 100.0;
	/** Back-to-back bases: tracks this far apart (OpenStations::PairTrackPitch), matched to this tolerance. */
	constexpr double OSPartnerTolerance = 50.0;
	/** Seconds after a build before its pair is completed, so pieces placed together (a Blueprint) all exist first. */
	constexpr float OSCompletePairDelay = 1.0f;
	/** Light fixtures and spot lights (create_assets.py LIGHT_TAG). */
	const FName OSLightTag(TEXT("OSLight"));
	/** The vanilla fixture material's glow parameter (MI_CeilingLight_01; the misspelling is the game's) and its value. */
	const FName OSFixtureEmissiveParameter(TEXT("Emissive Strenght"));
	constexpr float OSFixtureEmissiveOn = 2.5f;

	/** Object-name prefixes of converted Modular Stations Middle Gantries (they keep their old names in the save). */
	const TCHAR* const OSConvertedMiddleGantryPrefixes[] = { TEXT("Build_TrainGantryMiddle_C_"), TEXT("Build_TrainGantryMiddle_RELEASE_C_") };

	bool OSIsOurBase(const AActor* Actor)
	{
		return Cast<AFGBuildableTrainPlatform>(Actor) && OpenStations::IsOurs(Actor);
	}
}

AOSStationPiece::AOSStationPiece(const FObjectInitializer& ObjectInitializer) : Super(ObjectInitializer)
{
	mVisualMesh = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("VisualMesh"));
	mVisualMesh->SetupAttachment(RootComponent);
	mVisualMesh->SetCollisionProfileName(TEXT("BlockAllExceptCamera"));
	// Default (movable) mobility on purpose: ApplyVariant swaps the mesh at runtime, which static components refuse.

	mHiddenPower = CreateDefaultSubobject<UFGPowerConnectionComponent>(TEXT("HiddenPower"));
	mHiddenPower->SetupAttachment(RootComponent);
	mHiddenPower->SetIsHidden(true);
	// No wires on the hidden connection; mMaxNumConnectionLinks is protected, so set it by reflection.
	if (FIntProperty* MaxLinks = FindFProperty<FIntProperty>(UFGCircuitConnectionComponent::StaticClass(), TEXT("mMaxNumConnectionLinks")))
	{
		MaxLinks->SetPropertyValue_InContainer(mHiddenPower, 0);
	}

	mHologramClass = AOSStationPieceHologram::StaticClass();
}

void AOSStationPiece::PostLoad()
{
	Super::PostLoad();
	ApplyPieceClearance();
}

bool AOSStationPiece::ApplyPieceClearance()
{
	if (mClearanceData.Num() > 0 || mPieceClearanceBoxes.Num() == 0)
	{
		return false;
	}
	for (const FBox& Box : mPieceClearanceBoxes)
	{
		FFGClearanceData Data;
		Data.ClearanceBox = Box;
		AddClearanceData(Data);
	}
	return true;
}

bool AOSStationPiece::TrySetupClearanceData()
{
	return ApplyPieceClearance() || Super::TrySetupClearanceData();
}

void AOSStationPiece::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(AOSStationPiece, mBase);
	DOREPLIFETIME(AOSStationPiece, mParentPiece);
	DOREPLIFETIME(AOSStationPiece, mLightsLit);
	DOREPLIFETIME(AOSStationPiece, bFreePartner);
}

void AOSStationPiece::BeginPlay()
{
	Super::BeginPlay();
	if (bFreePartner && HasAuthority() && GetBlueprintBuildEffectID() != INDEX_NONE)
	{
		bFreePartner = false;   // a blueprint copy of a free partner gantry: the blueprint charged for it
	}
	OpenStations::EnsureAttachmentPoints(this);
	if (UOSPieceRegistry* Registry = UOSPieceRegistry::Get(GetWorld()))
	{
		Registry->Register(this);
	}
	ApplyVariant();
	if (!HasAuthority())
	{
		return;
	}
	// Next tick: during a load the base (or gantry) may begin play after us.
	GetWorldTimerManager().SetTimerForNextTick(FTimerDelegate::CreateWeakLambda(this, [this]()
	{
		const bool bLinked = SitsOnBase() ? IsValid(mBase) : IsValid(mParentPiece);
		if (AActor* Target = PendingTarget.Get(); !bLinked && Target)
		{
			AttachTo(Target, TEXT("hologram snap"));
		}
		if (!(SitsOnBase() ? IsValid(mBase) : IsValid(mParentPiece)))
		{
			ResolveAttachment(TEXT("BeginPlay"));
		}
		RefreshPowerLinks();
	}));
	// A freshly built gantry (not a loaded one: only construction sets a build instigator) completes its back-to-back pair.
	if (mKind == EOSPieceKind::Gantry)
	{
		if (APawn* Builder = Cast<APawn>(mBuildEffectInstignator.Get()))
		{
			FTimerHandle Unused;
			GetWorldTimerManager().SetTimer(Unused, FTimerDelegate::CreateWeakLambda(this, [this, WeakBuilder = TWeakObjectPtr<APawn>(Builder)]()
			{
				CompletePair(GetBase(), WeakBuilder.Get(), TEXT("gantry built"));
			}), OSCompletePairDelay, false);
		}
	}
}

void AOSStationPiece::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	if (UOSPieceRegistry* Registry = UOSPieceRegistry::Get(GetWorld()))
	{
		Registry->Unregister(this);
	}
	if (HasAuthority() && mHiddenPower)
	{
		mHiddenPower->ClearHiddenConnections();
	}
	Super::EndPlay(EndPlayReason);
}

AFGBuildable* AOSStationPiece::GetBase() const
{
	if (SitsOnBase())
	{
		return IsValid(mBase) ? mBase.Get() : nullptr;
	}
	return IsValid(mParentPiece) ? mParentPiece->GetBase() : nullptr;
}

EOSBaseKind AOSStationPiece::GetBaseKind(const AActor* Base)
{
	if (!Base)
	{
		return EOSBaseKind::None;
	}
	if (Cast<AFGBuildableRailroadStation>(Base))
	{
		return EOSBaseKind::Station;
	}
	if (Cast<AFGBuildableTrainPlatformCargo>(Base))
	{
		TInlineComponentArray<UFGPipeConnectionComponentBase*> Pipes(Base);
		return Pipes.Num() > 0 ? EOSBaseKind::Fluid : EOSBaseKind::Freight;
	}
	if (Cast<AFGBuildableTrainPlatformEmpty>(Base))
	{
		return EOSBaseKind::Empty;
	}
	return EOSBaseKind::None;
}

bool AOSStationPiece::HasGantrySlot(const AFGBuildable* Base)
{
	TArray<FTransform> Slots;
	GetPointWorldTransforms(Base, UOSAttach_BaseGantrySlot::StaticClass(), Slots);
	return Slots.Num() > 0;
}

void AOSStationPiece::GetPointWorldTransforms(const AFGBuildable* Buildable, const TSubclassOf<UFGAttachmentPointType> Type, TArray<FTransform>& Out)
{
	if (!Buildable)
	{
		return;
	}
	TArray<const FFGAttachmentPoint*> Points;
	Buildable->GetAttachmentPoints(Points);
	for (const FFGAttachmentPoint* Point : Points)
	{
		if (Point && Point->Type == Type)
		{
			Out.Add(Point->RelativeTransform * Buildable->GetActorTransform());
		}
	}
}

bool AOSStationPiece::AttachTo(AActor* Target, const TCHAR* Reason)
{
	if (!HasAuthority() || !Target || Target == this)
	{
		return false;
	}
	if (SitsOnBase())
	{
		if (!OSIsOurBase(Target))
		{
			return false;
		}
		mBase = Cast<AFGBuildable>(Target);
		mParentPiece = nullptr;
	}
	else
	{
		AOSStationPiece* Parent = Cast<AOSStationPiece>(Target);
		if (!Parent || Parent->GetKind() != OSParentKindFor(mKind))
		{
			return false;
		}
		mParentPiece = Parent;
		mBase = nullptr;
	}
	UE_LOG(LogOpenStations, Verbose, TEXT("%s attached to %s (%s)"), *GetName(), *Target->GetName(), Reason);
	ForceNetUpdate();
	OnRep_Attachment();
	RefreshPowerLinks();
	if (mKind == EOSPieceKind::Span)
	{
		// Not from inside the attach (it may replace and destroy this actor).
		GetWorldTimerManager().SetTimerForNextTick(FTimerDelegate::CreateWeakLambda(this, [this]() { MatchConvertedSpanStyle(); }));
	}
	return true;
}

bool AOSStationPiece::MatchConvertedSpanStyle()
{
	if (!HasAuthority() || mKind != EOSPieceKind::Span || !IsValid(mParentPiece) || IsActorBeingDestroyed())
	{
		return false;
	}
	const FString OwnName = GetName();
	bool bConverted = false;
	for (const TCHAR* Prefix : OSConvertedMiddleGantryPrefixes)
	{
		bConverted |= OwnName.StartsWith(Prefix);
	}
	if (!bConverted)
	{
		return false;
	}
	// Build_OS_Gantry_<Style>_C -> Build_OS_Span_<Style>_C
	FString Style = mParentPiece->GetClass()->GetName();
	if (!Style.RemoveFromStart(TEXT("Build_OS_Gantry_")) || !Style.RemoveFromEnd(TEXT("_C")))
	{
		UE_LOG(LogOpenStations, Warning, TEXT("%s: its gantry %s has no span style; staying %s"), *OwnName, *mParentPiece->GetName(), *GetClass()->GetName());
		return false;
	}
	const FString Wanted = FString::Printf(TEXT("Build_OS_Span_%s"), *Style);
	if (GetClass()->GetName() == Wanted + TEXT("_C"))
	{
		return false;
	}
	UClass* NewClass = LoadClass<AFGBuildable>(nullptr, *FString::Printf(TEXT("/OpenStations/Buildable/Pieces/%s.%s_C"), *Wanted, *Wanted));
	UClass* Recipe = LoadClass<UFGRecipe>(nullptr, *FString::Printf(TEXT("/OpenStations/Buildable/Pieces/Recipe_OS_Span_%s.Recipe_OS_Span_%s_C"), *Style, *Style));
	AFGBuildableSubsystem* Buildables = AFGBuildableSubsystem::Get(GetWorld());
	if (!NewClass || !Recipe || !Buildables)
	{
		UE_LOG(LogOpenStations, Warning, TEXT("%s: can't make a %s (class %s, recipe %s); staying %s"), *OwnName, *Wanted,
			NewClass ? TEXT("ok") : TEXT("missing"), Recipe ? TEXT("ok") : TEXT("missing"), *GetClass()->GetName());
		return false;
	}
	const FTransform Transform = GetActorTransform();
	AFGBuildable* Replacement = Buildables->BeginSpawnBuildable(NewClass, Transform);
	if (!Replacement)
	{
		UE_LOG(LogOpenStations, Warning, TEXT("%s: spawning its %s replacement failed"), *OwnName, *Wanted);
		return false;
	}
	Replacement->SetBuiltWithRecipe(Recipe);
	if (AOSStationPiece* Piece = Cast<AOSStationPiece>(Replacement))
	{
		Piece->SetPendingTarget(mParentPiece);
	}
	Replacement->FinishSpawning(Transform);
	Replacement->SetCustomizationData_Native(GetCustomizationData_Native());
	UE_LOG(LogOpenStations, Log, TEXT("Converted middle gantry %s matched to its gantry %s: replaced by %s"), *OwnName, *mParentPiece->GetName(), *Replacement->GetName());
	Destroy();
	return true;
}

bool AOSStationPiece::ResolveAttachment(const TCHAR* Reason)
{
	if (!HasAuthority())
	{
		return false;
	}
	TArray<FTransform> Sockets;
	GetPointWorldTransforms(this, OSSocketTypeFor(mKind), Sockets);
	if (Sockets.Num() == 0)
	{
		UE_LOG(LogOpenStations, Warning, TEXT("%s has no %s attachment point; can't find what it sits on"), *GetName(), *OSSocketTypeFor(mKind)->GetName());
		return false;
	}
	const TSubclassOf<UFGAttachmentPointType> SlotType = OSSlotTypeFor(mKind);
	auto Matches = [&](const AFGBuildable* Candidate)
	{
		TArray<FTransform> Slots;
		GetPointWorldTransforms(Candidate, SlotType, Slots);
		for (const FTransform& Slot : Slots)
		{
			for (const FTransform& Socket : Sockets)
			{
				if (FVector::Dist(Slot.GetLocation(), Socket.GetLocation()) <= OSAttachTolerance)
				{
					return true;
				}
			}
		}
		return false;
	};

	const FVector Here = GetActorLocation();
	if (SitsOnBase())
	{
		for (TActorIterator<AFGBuildableTrainPlatform> It(GetWorld()); It; ++It)
		{
			if (OSIsOurBase(*It) && !It->IsActorBeingDestroyed() && FVector::Dist(It->GetActorLocation(), Here) <= OSCandidateRadius && Matches(*It))
			{
				return AttachTo(*It, Reason);
			}
		}
	}
	else if (const UOSPieceRegistry* Registry = UOSPieceRegistry::Get(GetWorld()))
	{
		TArray<AOSStationPiece*> All;
		Registry->GetAll(All);
		for (AOSStationPiece* Candidate : All)
		{
			if (Candidate != this && Candidate->GetKind() == OSParentKindFor(mKind) && !Candidate->IsActorBeingDestroyed()
				&& FVector::Dist(Candidate->GetActorLocation(), Here) <= OSCandidateRadius && Matches(Candidate))
			{
				return AttachTo(Candidate, Reason);
			}
		}
	}
	UE_LOG(LogOpenStations, Log, TEXT("%s (%s): nothing to attach to yet"), *GetName(), Reason);
	return false;
}

void AOSStationPiece::OnRep_Attachment()
{
	ApplyVariant();
	if (UOSPieceRegistry* Registry = UOSPieceRegistry::Get(GetWorld()))
	{
		Registry->RequestBeamEndRefresh();   // a piece found what it sits on
	}
}

void AOSStationPiece::ApplyVariant()
{
	const EOSBaseKind Kind = GetBaseKind(GetBase());
	if (bAppliedOnce && Kind == mAppliedKind)
	{
		return;
	}
	bAppliedOnce = true;
	mAppliedKind = Kind;
	const TObjectPtr<UStaticMesh>* Variant = mVariantMeshes.Find(Kind);
	UStaticMesh* Mesh = Variant && *Variant ? Variant->Get() : mDefaultMesh.Get();
	if (mVisualMesh && Mesh && mVisualMesh->GetStaticMesh() != Mesh)
	{
		mVisualMesh->SetStaticMesh(Mesh);
	}
	ApplyKitSet(WantedKitTag());
	UpdateLights();
	if (UOSPieceRegistry* Registry = UOSPieceRegistry::Get(GetWorld()))
	{
		Registry->RequestBeamEndRefresh();   // the kit set moves the beam tip
	}
	OnAttachmentChanged(Kind);
}

bool AOSStationPiece::HasLights() const
{
	// create_assets.py gives lights to gantries and middle spans only (verify_assets.py checks the counts).
	return mKind == EOSPieceKind::Gantry || mKind == EOSPieceKind::Span;
}

void AOSStationPiece::SetLightsLit(const bool bLit)
{
	if (!HasAuthority() || mLightsLit == bLit)
	{
		return;
	}
	mLightsLit = bLit;
	ForceNetUpdate();  // buildables are net-dormant; this flushes it
	UpdateLights();
}

void AOSStationPiece::OnRep_LightsLit()
{
	UpdateLights();
}

void AOSStationPiece::UpdateLights()
{
	if (IsNetMode(NM_DedicatedServer))
	{
		return;
	}
	const bool bOn = mLightsLit && UOpenStationsModConfiguration::AreStationLightsEnabled(GetGameInstance());
	const FName Active = mAppliedKitTag.IsNone() ? OSKitTagS : mAppliedKitTag;
	TInlineComponentArray<USceneComponent*> Scenes(this);
	for (USceneComponent* Scene : Scenes)
	{
		if (!Scene || !Scene->ComponentHasTag(OSLightTag))
		{
			continue;
		}
		const bool bInSet = !IsKitPart(Scene) || Scene->ComponentHasTag(Active);
		if (ULightComponent* Light = Cast<ULightComponent>(Scene))
		{
			Light->SetVisibility(bOn && bInSet);
		}
		else if (UStaticMeshComponent* Fixture = Cast<UStaticMeshComponent>(Scene); Fixture && bInSet)
		{
			// The vanilla fixture material glows by default; a per-fixture instance sets its glow on or off.
			if (UMaterialInstanceDynamic* Material = Fixture->CreateDynamicMaterialInstance(0))
			{
				Material->SetScalarParameterValue(OSFixtureEmissiveParameter, bOn ? OSFixtureEmissiveOn : 0.0f);
			}
		}
	}
}

bool AOSStationPiece::GetBeamTip(FVector& OutTip) const
{
	if (mKind != EOSPieceKind::Gantry)
	{
		return false;
	}
	const FName Active = mAppliedKitTag.IsNone() ? OSKitTagS : mAppliedKitTag;
	AOSStationPiece* MutableThis = const_cast<AOSStationPiece*>(this);
	TInlineComponentArray<UFGAttachmentPointComponent*> Components(MutableThis);
	for (const UFGAttachmentPointComponent* Component : Components)
	{
		if (Component && Component->ComponentHasTag(Active)
			&& Component->CreateAttachmentPoint(MutableThis).Type == UOSAttach_GantryMiddleSlot::StaticClass())
		{
			OutTip = GetActorTransform().TransformPosition(Component->GetRelativeLocation() + FVector(0.0, OSTipFromMiddleSlot, 0.0));
			return true;
		}
	}
	return false;
}

void AOSStationPiece::UpdateBeamEnd(const TArray<FVector>& OtherTips)
{
	if (mKind != EOSPieceKind::Gantry)
	{
		return;
	}
	bool bContinued = false;
	if (const UOSPieceRegistry* Registry = UOSPieceRegistry::Get(GetWorld()))
	{
		TArray<AOSStationPiece*> ChildPieces;
		Registry->GetChildrenOf(this, ChildPieces);
		bContinued = ChildPieces.ContainsByPredicate([](const AOSStationPiece* Child) { return Child && Child->GetKind() == EOSPieceKind::Span; });
	}
	FVector Tip;
	if (!bContinued && GetBeamTip(Tip))
	{
		bContinued = OtherTips.ContainsByPredicate([&Tip](const FVector& Other) { return FVector::DistSquared(Other, Tip) < OSTipsMeet * OSTipsMeet; });
	}
	SetEndShown(!bContinued);
}

void AOSStationPiece::SetEndShown(const bool bShown)
{
	bBeamEndShown = bShown;
	const FName Active = mAppliedKitTag.IsNone() ? OSKitTagS : mAppliedKitTag;
	TInlineComponentArray<UPrimitiveComponent*> Parts(this);
	for (UPrimitiveComponent* Part : Parts)
	{
		if (Part && Part->ComponentHasTag(OSBeamEndTag))
		{
			const bool bOn = bBeamEndShown && Part->ComponentHasTag(Active);
			Part->SetVisibility(bOn);
			Part->SetCollisionEnabled(bOn ? ECollisionEnabled::QueryAndPhysics : ECollisionEnabled::NoCollision);
		}
	}
}

bool AOSStationPiece::GetBridgeTip(FVector& OutTip) const
{
	return mKind == EOSPieceKind::Bridge && GetEndPlace(OutTip);
}

bool AOSStationPiece::GetEndPlace(FVector& Out) const
{
	// The end railing's own place (create_assets.py): the end of the deck, at floor height.
	const FName Active = mAppliedKitTag.IsNone() ? OSKitTagS : mAppliedKitTag;
	TInlineComponentArray<UPrimitiveComponent*> Parts(this);
	for (const UPrimitiveComponent* Part : Parts)
	{
		if (Part && Part->ComponentHasTag(OSBeamEndTag) && Part->ComponentHasTag(Active))
		{
			Out = Part->GetComponentLocation();
			return true;
		}
	}
	return false;
}

void AOSStationPiece::UpdateBridgeEnd(const TArray<FVector>& OtherTips)
{
	FVector Tip;
	if (GetBridgeTip(Tip))
	{
		// In height too: a footbridge over a station base ends 4.5 m below one over a freight or fluid base.
		SetEndShown(!OtherTips.ContainsByPredicate([&Tip](const FVector& Other) { return FVector::DistSquared(Other, Tip) < OSTipsMeet * OSTipsMeet; }));
	}
}

void AOSStationPiece::UpdateLinkEnd(const TArray<AOSStationPiece*>& Others)
{
	FVector Top;
	if (mKind == EOSPieceKind::Link && GetEndPlace(Top))
	{
		SetEndShown(!Others.ContainsByPredicate([&Top](const AOSStationPiece* Other) { return Other && !Other->IsActorBeingDestroyed() && Other->HasHighEndAt(Top); }));
	}
}

bool AOSStationPiece::HasHighEndAt(const FVector& Place) const
{
	if (mKind != EOSPieceKind::Walkway || mAppliedKitTag != OSKitTagC)
	{
		return false;
	}
	// The wide catwalk: X +-800, Y -171 (its front edge) to 592, floor top Z 651; the stairs are 2 m wide.
	const FVector Local = GetActorTransform().InverseTransformPosition(Place);
	return FMath::Abs(FMath::Abs(Local.X) - 800.0) < 20.0 && Local.Y > -71.0 && Local.Y < 492.0 && FMath::Abs(Local.Z - 651.0) < 20.0;
}

bool AOSStationPiece::HasClearBack(const AFGBuildable* Base)
{
	// FreightBelow, FluidInBelow, ...: class names are ours and never change (they are in saves).
	return Base && Base->GetClass()->GetName().Contains(TEXT("Below"));
}

void AOSStationPiece::UpdateRailOpenings()
{
	if (mKind != EOSPieceKind::Walkway || mOpenMeshes.Num() == 0)
	{
		return;
	}
	bBridgeOpen = false;
	bBackOpen = false;
	if (const UOSPieceRegistry* Registry = UOSPieceRegistry::Get(GetWorld()))
	{
		TArray<AOSStationPiece*> ChildPieces;
		Registry->GetChildrenOf(this, ChildPieces);
		for (const AOSStationPiece* Child : ChildPieces)
		{
			if (Child && !Child->IsActorBeingDestroyed())
			{
				bBridgeOpen |= Child->GetKind() == EOSPieceKind::Bridge;
				bBackOpen |= Child->GetKind() == EOSPieceKind::Ground;
			}
		}
	}
	SwapKitMeshes(mOpenMeshes, bBridgeOpen);
	SwapKitMeshes(mBackOpenMeshes, bBackOpen);
}

void AOSStationPiece::SwapKitMeshes(const TMap<TObjectPtr<UStaticMesh>, TObjectPtr<UStaticMesh>>& Swaps, const bool bAlternate)
{
	TInlineComponentArray<UStaticMeshComponent*> Parts(this);
	for (UStaticMeshComponent* Part : Parts)
	{
		if (!Part || !IsKitPart(Part))
		{
			continue;
		}
		for (const TPair<TObjectPtr<UStaticMesh>, TObjectPtr<UStaticMesh>>& Swap : Swaps)
		{
			const UStaticMesh* Shown = Part->GetStaticMesh();
			UStaticMesh* Wanted = bAlternate ? Swap.Value.Get() : Swap.Key.Get();
			if (Wanted && Shown != Wanted && (Shown == Swap.Key.Get() || Shown == Swap.Value.Get()))
			{
				Part->SetStaticMesh(Wanted);   // same vanilla materials; paint (custom primitive data) stays on the component
			}
		}
	}
}

AFGBuildable* AOSStationPiece::FindBackToBackPartner(const AFGBuildable* Base)
{
	const OpenStations::FBaseFootprint* Mine = Base ? OpenStations::BaseHooks::FindFootprint(Base->GetClass()) : nullptr;
	UWorld* World = Base ? Base->GetWorld() : nullptr;
	if (!Mine || !World || Mine->Placement != OpenStations::EOSBasePlacement::Side)
	{
		return nullptr;   // over/under bases have no back-to-back partner (and no gantry)
	}
	const FTransform BaseTransform = Base->GetActorTransform();
	const double MySign = Mine->bDeckOnMinusY ? -1.0 : 1.0;
	const FVector Wanted = BaseTransform.TransformPosition(FVector(0.0, -MySign * OpenStations::PairTrackPitch, 0.0));
	const FVector MyDeck = BaseTransform.TransformVectorNoScale(FVector(0.0, MySign, 0.0));
	for (TActorIterator<AFGBuildableTrainPlatform> It(World); It; ++It)
	{
		AFGBuildableTrainPlatform* Other = *It;
		const OpenStations::FBaseFootprint* Theirs = Other && Other != Base ? OpenStations::BaseHooks::FindFootprint(Other->GetClass()) : nullptr;
		if (!Theirs || !IsValid(Other) || FVector::DistSquared(Other->GetActorLocation(), Wanted) > OSPartnerTolerance * OSPartnerTolerance)
		{
			continue;
		}
		// Back to back: the decks face away from each other.
		const FVector TheirDeck = Other->GetActorTransform().TransformVectorNoScale(FVector(0.0, Theirs->bDeckOnMinusY ? -1.0 : 1.0, 0.0));
		if (FVector::DotProduct(MyDeck, TheirDeck) < -0.9)
		{
			return Other;
		}
	}
	return nullptr;
}

AOSStationPiece* AOSStationPiece::CompletePair(AFGBuildable* Base, APawn* Builder, const TCHAR* Reason)
{
	UOSPieceRegistry* Registry = Base ? UOSPieceRegistry::Get(Base->GetWorld()) : nullptr;
	if (!Registry || !Base->HasAuthority() || !IsValid(Base))
	{
		return nullptr;
	}
	AFGBuildable* Partner = FindBackToBackPartner(Base);
	if (!Partner)
	{
		return nullptr;
	}
	// Counting gantries spawned this frame too (they link to their base on their first tick): two completions in one
	// frame (a base and its gantry built together, say) must not both see an empty side.
	TArray<AOSStationPiece*> OnBase, OnPartner;
	Registry->GetGantriesOn(Base, OnBase, true);
	Registry->GetGantriesOn(Partner, OnPartner, true);
	if ((OnBase.Num() > 0) == (OnPartner.Num() > 0))
	{
		return nullptr;   // both have one, or neither
	}
	AOSStationPiece* Source = OnBase.Num() > 0 ? OnBase[0] : OnPartner[0];
	AFGBuildable* Target = OnBase.Num() > 0 ? Partner : Base;
	const TSubclassOf<UFGRecipe> Recipe = Source->GetBuiltWithRecipe();
	TArray<FTransform> Slots;
	GetPointWorldTransforms(Target, UOSAttach_BaseGantrySlot::StaticClass(), Slots);
	if (Slots.Num() == 0)
	{
		// A base with ports above takes no gantry: the gantry's beam end closes by itself.
		UE_LOG(LogOpenStations, Log, TEXT("Pair %s / %s (%s): %s takes no gantry"), *Base->GetName(), *Partner->GetName(), Reason, *Target->GetName());
		return nullptr;
	}
	AFGBuildableSubsystem* Buildables = AFGBuildableSubsystem::Get(Base->GetWorld());
	if (!Recipe || Slots.Num() == 0 || !Buildables)
	{
		UE_LOG(LogOpenStations, Warning, TEXT("Pair %s / %s (%s): can't add the partner gantry (recipe %s, slots %d)"), *Base->GetName(),
			*Partner->GetName(), Reason, Recipe ? TEXT("ok") : TEXT("missing"), Slots.Num());
		return nullptr;
	}

	// Free. It used to be charged to the builder, and when they couldn't pay nothing was built
	// and nothing told them; with No Build Cost on it was charged anyway (the check read only the old session cheat flag,
	// not the per-player Advanced Game Setting). Free gantries refund nothing (GetDismantleRefund).

	// The gantry faces against its slot (attachment snapping turns a piece by 180 degrees; see create_assets.py SAME_WAY).
	const FTransform Transform = FTransform(FRotator(0.0, 180.0, 0.0)) * Slots[0];
	AFGBuildable* Made = Buildables->BeginSpawnBuildable(Source->GetClass(), Transform);
	AOSStationPiece* Gantry = Cast<AOSStationPiece>(Made);
	if (!Gantry)
	{
		UE_LOG(LogOpenStations, Warning, TEXT("Pair %s / %s (%s): spawning the partner gantry failed"), *Base->GetName(), *Partner->GetName(), Reason);
		return nullptr;
	}
	Gantry->SetBuiltWithRecipe(Recipe);   // for sampling; the refund is suppressed by bFreePartner
	Gantry->bFreePartner = true;
	Gantry->SetPendingTarget(Target);
	if (Builder)
	{
		Gantry->SetBuildEffectInstigator(Builder);
	}
	Gantry->FinishSpawning(Transform);
	Gantry->SetCustomizationData_Native(Source->GetCustomizationData_Native());
	UE_LOG(LogOpenStations, Log, TEXT("Pair %s / %s (%s): built %s on %s (free partner)"), *Base->GetName(), *Partner->GetName(), Reason,
		*Gantry->GetName(), *Target->GetName());
	return Gantry;
}

void AOSStationPiece::UpdateHalf(const TArray<AOSStationPiece*>& Others)
{
	FVector Tip;
	if (mKind != EOSPieceKind::Gantry || mFarHalfMeshes.Num() == 0 || !GetBeamTip(Tip))
	{
		return;
	}
	const FVector Facing = GetActorQuat().GetAxisY();
	const bool bPaired = Others.ContainsByPredicate([&](const AOSStationPiece* Other)
	{
		FVector Theirs;
		return Other && Other != this && Other->GetClass() == GetClass() && Other->GetBeamTip(Theirs)
			&& FVector::DistSquared(Theirs, Tip) < OSTipsMeet * OSTipsMeet && (Other->GetActorQuat().GetAxisY() | Facing) < -0.9;
	});
	bFarHalf = bPaired && OSTakesFarHalf(Facing);
	SwapKitMeshes(mFarHalfMeshes, bFarHalf);
	// Its catwalk goes with the tower.
	if (const UOSPieceRegistry* Registry = UOSPieceRegistry::Get(GetWorld()))
	{
		TArray<AOSStationPiece*> ChildPieces;
		Registry->GetChildrenOf(this, ChildPieces);
		for (AOSStationPiece* Child : ChildPieces)
		{
			if (Child && Child->GetKind() == EOSPieceKind::Walkway)
			{
				Child->ApplyKitSet(Child->WantedKitTag());
			}
		}
	}
}

TConstArrayView<FName> AOSStationPiece::AllKitTags()
{
	return OSAllKitTags;
}

FName AOSStationPiece::ScreenKitTagFor(const AActor* Base)
{
	const OpenStations::FBaseFootprint* Footprint = Base ? OpenStations::BaseHooks::FindFootprint(Base->GetClass()) : nullptr;
	return Footprint && Footprint->Placement != OpenStations::EOSBasePlacement::Side ? OSKitTagT : OSKitTagW;
}

FName AOSStationPiece::WantedKitTag() const
{
	if (mKind == EOSPieceKind::Screen)
	{
		return ScreenKitTagFor(GetBase());
	}
	const AOSStationPiece* Gantry = mKind == EOSPieceKind::Walkway && IsValid(mParentPiece) ? mParentPiece.Get() : nullptr;
	return KitTagFor(GetBaseKind(GetBase()), Gantry && Gantry->CarriesCrane(), Gantry && Gantry->IsFarHalf());
}

FName AOSStationPiece::KitTagFor(const EOSBaseKind Kind, const bool bCraneWalkway, const bool bFarHalfWalkway)
{
	if (Kind == EOSBaseKind::Freight || Kind == EOSBaseKind::Fluid)
	{
		return bCraneWalkway ? OSKitTagK : OSKitTagC;
	}
	return bFarHalfWalkway ? OSKitTagF : OSKitTagS;
}

void AOSStationPiece::ApplyKitSet(const FName ActiveTag)
{
	if (ActiveTag == mAppliedKitTag)
	{
		return;
	}
	mAppliedKitTag = ActiveTag;
	TInlineComponentArray<UPrimitiveComponent*> Parts(this);
	for (UPrimitiveComponent* Part : Parts)
	{
		if (!Part || !IsKitPart(Part))
		{
			continue;
		}
		const bool bOn = Part->ComponentHasTag(ActiveTag);
		Part->SetVisibility(bOn);
		// Light fixtures never collide (they hang under the roof); UpdateLights handles their lights. A ladder is an
		// overlap volume (the player grabs it): queries only.
		if (!Part->ComponentHasTag(OSLightTag))
		{
			const ECollisionEnabled::Type On = Part->IsA<UFGLadderComponent>() ? ECollisionEnabled::QueryOnly : ECollisionEnabled::QueryAndPhysics;
			Part->SetCollisionEnabled(bOn ? On : ECollisionEnabled::NoCollision);
		}
	}
}

bool AOSStationPiece::IsPointActive(const FFGAttachmentPoint& Point) const
{
	if (Point.Type == UOSAttach_WalkwayGroundSlot::StaticClass() && !HasClearBack(GetBase()))
	{
		return false;
	}
	const FName Active = mAppliedKitTag.IsNone() ? OSKitTagS : mAppliedKitTag;
	AOSStationPiece* MutableThis = const_cast<AOSStationPiece*>(this);
	TInlineComponentArray<UFGAttachmentPointComponent*> Components(MutableThis);
	bool bInOtherSet = false;
	for (const UFGAttachmentPointComponent* Component : Components)
	{
		if (!Component)
		{
			continue;
		}
		// The point list is made from these components; match by type and place.
		const FFGAttachmentPoint Made = Component->CreateAttachmentPoint(MutableThis);
		if (Made.Type == Point.Type && Made.RelativeTransform.GetLocation().Equals(Point.RelativeTransform.GetLocation(), 1.0))
		{
			// Two sets can have a point in the same place (a walkway's footbridge slot in S and F): either will do.
			if (!IsKitPart(Component) || Component->ComponentHasTag(Active))
			{
				return true;
			}
			bInOtherSet = true;
		}
	}
	return !bInOtherSet;
}

void AOSStationPiece::RefreshPowerLinks()
{
	if (!HasAuthority() || !mHiddenPower)
	{
		return;
	}
	auto Link = [this](UFGCircuitConnectionComponent* Other)
	{
		if (Other && Other != mHiddenPower && !mHiddenPower->HasHiddenConnection(Other))
		{
			mHiddenPower->AddHiddenConnection(Other);
		}
	};

	if (mKind != EOSPieceKind::Gantry)
	{
		if (IsValid(mParentPiece))   // a screen has none, and needs no power
		{
			Link(mParentPiece->mHiddenPower);
		}
		return;
	}
	AFGBuildable* Base = GetBase();
	if (!Base)
	{
		return;
	}
	// The base's own power connection. A station's takes a wire; vanilla freight/fluid platforms have a hidden one
	// (they are powered through the platform chain), which is fine: a hidden link only needs one side hidden.
	TInlineComponentArray<UFGPowerConnectionComponent*> BasePower(Base);
	for (UFGPowerConnectionComponent* Connection : BasePower)
	{
		if (Connection)
		{
			Link(Connection);
			break;
		}
	}
	// Gantries on the platforms docked to ours (the platform chain along the track).
	const UOSPieceRegistry* Registry = UOSPieceRegistry::Get(GetWorld());
	TInlineComponentArray<UFGTrainPlatformConnection*> Ends(Base);
	for (const UFGTrainPlatformConnection* End : Ends)
	{
		const UFGTrainPlatformConnection* Other = End ? End->GetConnectedTo() : nullptr;
		AActor* Neighbour = Other ? Other->GetOwner() : nullptr;
		if (!Registry || !Neighbour)
		{
			continue;
		}
		TArray<AOSStationPiece*> Gantries;
		Registry->GetGantriesOn(Neighbour, Gantries);
		for (AOSStationPiece* Gantry : Gantries)
		{
			Link(Gantry->mHiddenPower);
		}
	}
}

AActor* AOSStationPiece::GetUseTarget() const
{
	return GetBase();
}

void AOSStationPiece::UpdateUseState_Implementation(AFGCharacterPlayer* ByCharacter, const FVector& AtLocation, UPrimitiveComponent* ComponentHit, FUseState& OutUseState)
{
	if (AActor* Target = GetUseTarget())
	{
		IFGUseableInterface::Execute_UpdateUseState(Target, ByCharacter, AtLocation, ComponentHit, OutUseState);
		return;
	}
	Super::UpdateUseState_Implementation(ByCharacter, AtLocation, ComponentHit, OutUseState);
}

void AOSStationPiece::OnUse_Implementation(AFGCharacterPlayer* ByCharacter, const FUseState& State)
{
	if (AActor* Target = GetUseTarget())
	{
		IFGUseableInterface::Execute_OnUse(Target, ByCharacter, State);
		return;
	}
	Super::OnUse_Implementation(ByCharacter, State);
}

void AOSStationPiece::OnUseStop_Implementation(AFGCharacterPlayer* ByCharacter, const FUseState& State)
{
	if (AActor* Target = GetUseTarget())
	{
		IFGUseableInterface::Execute_OnUseStop(Target, ByCharacter, State);
		return;
	}
	Super::OnUseStop_Implementation(ByCharacter, State);
}

bool AOSStationPiece::IsUseable_Implementation() const
{
	const AActor* Target = GetUseTarget();
	return Target && IFGUseableInterface::Execute_IsUseable(Target);
}

void AOSStationPiece::StartIsLookedAt_Implementation(AFGCharacterPlayer* ByCharacter, const FUseState& State)
{
	if (AActor* Target = GetUseTarget())
	{
		IFGUseableInterface::Execute_StartIsLookedAt(Target, ByCharacter, State);
		return;
	}
	Super::StartIsLookedAt_Implementation(ByCharacter, State);
}

FText AOSStationPiece::GetLookAtDecription_Implementation(AFGCharacterPlayer* ByCharacter, const FUseState& State) const
{
	if (const AActor* Target = GetUseTarget())
	{
		return IFGUseableInterface::Execute_GetLookAtDecription(Target, ByCharacter, State);
	}
	return Super::GetLookAtDecription_Implementation(ByCharacter, State);
}

void AOSStationPiece::StopIsLookedAt_Implementation(AFGCharacterPlayer* ByCharacter, const FUseState& State)
{
	if (AActor* Target = GetUseTarget())
	{
		IFGUseableInterface::Execute_StopIsLookedAt(Target, ByCharacter, State);
		return;
	}
	Super::StopIsLookedAt_Implementation(ByCharacter, State);
}

void AOSStationPiece::RegisterInteractingPlayer_Implementation(AFGCharacterPlayer* Player)
{
	if (AActor* Target = GetUseTarget())
	{
		IFGUseableInterface::Execute_RegisterInteractingPlayer(Target, Player);
		return;
	}
	Super::RegisterInteractingPlayer_Implementation(Player);
}

void AOSStationPiece::UnregisterInteractingPlayer_Implementation(AFGCharacterPlayer* Player)
{
	if (AActor* Target = GetUseTarget())
	{
		IFGUseableInterface::Execute_UnregisterInteractingPlayer(Target, Player);
		return;
	}
	Super::UnregisterInteractingPlayer_Implementation(Player);
}

void AOSStationPiece::GetDismantleRefund_Implementation(TArray<FInventoryStack>& out_refund, bool noBuildCostEnabled) const
{
	if (!bFreePartner)
	{
		Super::GetDismantleRefund_Implementation(out_refund, noBuildCostEnabled);
	}
}

void AOSStationPiece::GetChildDismantleActors_Implementation(TArray<AActor*>& OutChildDismantleActors) const
{
	Super::GetChildDismantleActors_Implementation(OutChildDismantleActors);
	if (const UOSPieceRegistry* Registry = UOSPieceRegistry::Get(GetWorld()))
	{
		TArray<AOSStationPiece*> Above;
		Registry->GetAllAbove(this, Above);
		for (AOSStationPiece* Child : Above)
		{
			OutChildDismantleActors.AddUnique(Child);
		}
	}
}
