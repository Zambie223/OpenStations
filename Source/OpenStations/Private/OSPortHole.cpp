#include "OSPortHole.h"

#include "OpenStationsConstants.h"
#include "OpenStationsLog.h"

#include "Buildables/FGBuildableTrainPlatform.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "FGBuildableSubsystem.h"
#include "FGFactoryConnectionComponent.h"
#include "UObject/UnrealType.h"

namespace
{
	/** The vanilla conveyor lift floor hole, whose look the port holes copy. */
	const TCHAR* const VanillaLiftHolePath =
		TEXT("/Game/FactoryGame/Buildable/Factory/FoundationPassthrough/Build_FoundationPassthrough_Lift.Build_FoundationPassthrough_Lift_C");

	/**
	 * The hole settings copied from the vanilla class (AFGBuildablePassthroughBase / AFGBuildablePassthrough defaults).
	 * Not the saved or replicated state (thickness, snapped connections) nor the generated mesh list.
	 */
	const TCHAR* const CopiedProperties[] = {
		TEXT("mMidMeshLength"), TEXT("mGenerateTunnelCollision"), TEXT("mCapMesh"), TEXT("mMidMesh"), TEXT("mEndCapRotation"),
		TEXT("mMidMeshRotation"), TEXT("mEndCapTranslation"), TEXT("mClearanceHeightMin"), TEXT("mClearanceThickness"),
		TEXT("mCostSegmentLength"), TEXT("mConnectionComponentClass"), TEXT("mDisplayName"), TEXT("mDescription"),
	};

	/** A vertical belt port: faces up or down in the world. */
	bool IsVerticalPort(const UFGFactoryConnectionComponent* Port)
	{
		return Port && FMath::Abs(Port->GetComponentRotation().Vector().Z) >= 0.5;
	}
}

AOSPortHole::AOSPortHole()
{
	// The class the lift hologram checks against its own; the vanilla value is copied again at BeginPlay.
	mConnectionComponentClass = UFGFactoryConnectionComponent::StaticClass();
}

void AOSPortHole::CopyVanillaLook()
{
	const UClass* Vanilla = StaticLoadClass(AFGBuildablePassthrough::StaticClass(), nullptr, VanillaLiftHolePath);
	const UObject* VanillaDefaults = Vanilla ? Vanilla->GetDefaultObject() : nullptr;
	if (!VanillaDefaults)
	{
		UE_LOG(LogOpenStations, Warning, TEXT("Port hole %s: the vanilla lift floor hole class didn't load; the hole has no meshes"), *GetName());
		return;
	}
	int32 Copied = 0;
	for (const TCHAR* Name : CopiedProperties)
	{
		// Declared on AFGBuildable or the passthrough classes, all of which this class and the vanilla one share.
		if (const FProperty* Property = FindFProperty<FProperty>(AFGBuildablePassthrough::StaticClass(), Name))
		{
			Property->CopyCompleteValue_InContainer(this, VanillaDefaults);
			++Copied;
		}
	}
	if (Copied != UE_ARRAY_COUNT(CopiedProperties))
	{
		UE_LOG(LogOpenStations, Warning, TEXT("Port hole %s: copied %d of %d vanilla hole settings"), *GetName(), Copied,
			static_cast<int32>(UE_ARRAY_COUNT(CopiedProperties)));
	}
}

void AOSPortHole::BeginPlay()
{
	CopyVanillaLook();
	Super::BeginPlay();
	if (HasAuthority())
	{
		if (Station)
		{
			Station->OnDestroyed.AddUniqueDynamic(this, &AOSPortHole::OnStationDestroyed);
		}
		else
		{
			// A save whose station didn't come back (or a hole copied without its station): nothing to serve.
			UE_LOG(LogOpenStations, Log, TEXT("Port hole %s has no station; removed"), *GetName());
			SetLifeSpan(0.1f);
		}
	}
}

void AOSPortHole::OnStationDestroyed(AActor* DestroyedActor)
{
	if (!IsActorBeingDestroyed())
	{
		UE_LOG(LogOpenStations, Log, TEXT("Port hole %s removed with its station %s"), *GetName(), *GetNameSafe(DestroyedActor));
		Destroy();
	}
}

bool AOSPortHole::CanDismantle_Implementation() const
{
	return false;
}

void AOSPortHole::GetChildDismantleActors_Implementation(TArray<AActor*>& OutChildren) const
{
	// Not the vanilla hole's (both sides' owners: the station and the lift).
}

bool AOSPortHole::ShouldBlockDismantleSample_Implementation() const
{
	return true;
}

bool AOSPortHole::CanSample_Implementation() const
{
	return false;
}

UFGFactoryConnectionComponent* AOSPortHole::GetPort() const
{
	AOSPortHole* Self = const_cast<AOSPortHole*>(this);
	for (UFGFactoryConnectionComponent* Side : { Self->GetTopSnappedConnection<UFGFactoryConnectionComponent>(),
		Self->GetBottomSnappedConnection<UFGFactoryConnectionComponent>() })
	{
		if (Side && Station && Side->GetOwner() == Station)
		{
			return Side;
		}
	}
	return nullptr;
}

void AOSPortHole::EnsureFor(AFGBuildableTrainPlatform* Base)
{
	if (!Base || !Base->HasAuthority() || !OpenStations::IsOurs(Base))
	{
		return;
	}
	UWorld* World = Base->GetWorld();
	AFGBuildableSubsystem* Buildables = World ? AFGBuildableSubsystem::Get(World) : nullptr;
	if (!Buildables)
	{
		return;
	}

	// The holes a save already has for this base.
	TSet<const UFGFactoryConnectionComponent*> Served;
	for (TActorIterator<AOSPortHole> It(World); It; ++It)
	{
		if (It->Station == Base && !It->IsActorBeingDestroyed())
		{
			if (const UFGFactoryConnectionComponent* Port = It->GetPort())
			{
				Served.Add(Port);
			}
		}
	}

	TInlineComponentArray<UFGFactoryConnectionComponent*> Ports(Base);
	int32 Made = 0;
	for (UFGFactoryConnectionComponent* Port : Ports)
	{
		if (!IsVerticalPort(Port) || Served.Contains(Port))
		{
			continue;
		}
		// The hole reaches from the port away from the station; the port is its far side (the side facing the station),
		// so lifts come in from the open side. Upright (GetValidAttachDirection works in world up/down), turned with the base.
		const bool bFacesDown = Port->GetComponentRotation().Vector().Z < 0.0;
		const FVector Centre = Port->GetComponentLocation() + FVector(0.0, 0.0, bFacesDown ? -0.5 * Thickness : 0.5 * Thickness);
		const FTransform Transform(FRotator(0.0, Base->GetActorRotation().Yaw, 0.0), Centre);
		AOSPortHole* Hole = Cast<AOSPortHole>(Buildables->BeginSpawnBuildable(AOSPortHole::StaticClass(), Transform));
		if (!Hole)
		{
			UE_LOG(LogOpenStations, Warning, TEXT("Port hole for %s.%s: spawning failed"), *Base->GetName(), *Port->GetName());
			continue;
		}
		Hole->Station = Base;
		Hole->SetSnappedBuildingThickness_BeforeBeginPlay(Thickness);
		Hole->FinishSpawning(Transform);
		if (bFacesDown)
		{
			Hole->SetTopSnappedConnection(Port);
		}
		else
		{
			Hole->SetBottomSnappedConnection(Port);
		}
		++Made;
		UE_LOG(LogOpenStations, Log, TEXT("Port hole %s for %s.%s (faces %s) at %s"), *Hole->GetName(), *Base->GetName(), *Port->GetName(),
			bFacesDown ? TEXT("down") : TEXT("up"), *Centre.ToCompactString());
	}
	if (Made > 0 || Served.Num() > 0)
	{
		UE_LOG(LogOpenStations, Log, TEXT("Port holes for %s: %d kept, %d made"), *Base->GetName(), Served.Num(), Made);
	}
}
