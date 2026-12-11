#pragma once

#include "CoreMinimal.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"

/** Helpers shared by the cargo slide's side loader (OSCargoSlideComponent.cpp) and over-track hoist (OSCargoSlideOver.cpp). */
namespace OpenStations::CargoSlide
{
	/** The base's container box component (kept visible on our freight bases: the up-port posts stand on it). */
	inline const FName StationBoxName(TEXT("SM_DockingContainer_01"));
	/** The fluid bases' tank box, in the same role. */
	inline const FName StationTankName(TEXT("SM_DockingContainerLiquid_01"));
	inline const TCHAR* const LoaderBeamPath = TEXT("/Game/FactoryGame/Buildable/Building/Pillars/Mesh/SM_Beam_01.SM_Beam_01");
	/** The foot of the car's stakes (car frame; the stake slices' origin): the side loader sinks them by shrinking to it, as
	 * there's no room to slide down. */
	inline constexpr double LoaderStakeFootZ = 282.0;
	/** Tick interval while no transfer runs (the status is replicated state, polled). */
	inline constexpr float IdleTickInterval = 0.25f;
	/** The loaders are built within this distance of the viewer; animated every frame within the second one (else at the
	 * idle interval). */
	inline constexpr double LoaderBuildDistance = 30000.0;
	inline constexpr double LoaderSmoothDistance = 15000.0;

	inline void LoaderSetUpPart(UPrimitiveComponent* Part)
	{
		Part->SetMobility(EComponentMobility::Movable);
		Part->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Part->SetGenerateOverlapEvents(false);
		Part->SetCanEverAffectNavigation(false);
	}

	inline void LoaderSetHidden(USceneComponent* Part, bool bHidden)
	{
		if (Part && Part->bHiddenInGame != bHidden)
		{
			Part->SetHiddenInGame(bHidden);
		}
	}

	/** World centre of a mesh component's mesh bounds (not the component's own, which may be stale while hidden). */
	inline FVector MeshCentre(const UStaticMeshComponent* Component)
	{
		const UStaticMesh* Mesh = Component->GetStaticMesh();
		return Component->GetComponentTransform().TransformPosition(Mesh ? Mesh->GetBounds().Origin : FVector::ZeroVector);
	}

	/** Stretches a beam mesh (length along Z) to fill a box, its length along the box's longest side. */
	inline FTransform LoaderFitBeam(const UStaticMesh* Mesh, const FVector& Min, const FVector& Max)
	{
		const FVector Size = Max - Min;
		const FVector Along = Size.X >= Size.Y && Size.X >= Size.Z ? FVector::XAxisVector : Size.Y >= Size.Z ? FVector::YAxisVector : FVector::ZAxisVector;
		const FQuat Rotation = FQuat::FindBetweenNormals(FVector::ZAxisVector, Along);
		const FBoxSphereBounds Bounds = Mesh->GetBounds();
		const FVector Scale = Rotation.UnrotateVector(Size).GetAbs() / (Bounds.BoxExtent * 2.0).ComponentMax(FVector(1.0));
		return FTransform(Rotation, (Min + Max) * 0.5 - Rotation.RotateVector(Scale * Bounds.Origin), Scale);
	}

	inline double Ease(double Alpha)
	{
		Alpha = FMath::Clamp(Alpha, 0.0, 1.0);
		return Alpha * Alpha * (3.0 - 2.0 * Alpha);
	}
}
