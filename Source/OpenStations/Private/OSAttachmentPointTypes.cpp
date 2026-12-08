#include "OSAttachmentPointTypes.h"

#include "Buildables/FGBuildable.h"

bool UOSAttachmentPointTypeBase::CanAttach_Implementation(const FFGAttachmentPoint& Point, const FFGAttachmentPoint& TargetPoint) const
{
	// Strict: only the socket <-> slot pairs listed in mAllowedAttachmentPointSnapTypes, never the same type, and never
	// any other kind of point (the game also makes points for e.g. belt connections; showcase #4 saw a gantry snap to
	// a freight platform's belt input while this check only refused same-type pairs).
	if (!Point.Type || !TargetPoint.Type || Point.Type == TargetPoint.Type)
	{
		return false;
	}
	const UFGAttachmentPointType* Ours = Point.Type->GetDefaultObject<UFGAttachmentPointType>();
	const UFGAttachmentPointType* Theirs = TargetPoint.Type->GetDefaultObject<UFGAttachmentPointType>();
	return (Ours && Ours->mAllowedAttachmentPointSnapTypes.Contains(TargetPoint.Type))
		|| (Theirs && Theirs->mAllowedAttachmentPointSnapTypes.Contains(Point.Type));
}

UOSAttach_BaseGantrySlot::UOSAttach_BaseGantrySlot()
{
	mAllowedAttachmentPointSnapTypes.Add(UOSAttach_GantrySocket::StaticClass());
}

UOSAttach_GantrySocket::UOSAttach_GantrySocket()
{
	mAllowedAttachmentPointSnapTypes.Add(UOSAttach_BaseGantrySlot::StaticClass());
}

UOSAttach_GantryTopSlot::UOSAttach_GantryTopSlot()
{
	mAllowedAttachmentPointSnapTypes.Add(UOSAttach_WalkwaySocket::StaticClass());
}

UOSAttach_WalkwaySocket::UOSAttach_WalkwaySocket()
{
	mAllowedAttachmentPointSnapTypes.Add(UOSAttach_GantryTopSlot::StaticClass());
}

UOSAttach_GantryMiddleSlot::UOSAttach_GantryMiddleSlot()
{
	mAllowedAttachmentPointSnapTypes.Add(UOSAttach_MiddleSocket::StaticClass());
}

UOSAttach_MiddleSocket::UOSAttach_MiddleSocket()
{
	mAllowedAttachmentPointSnapTypes.Add(UOSAttach_GantryMiddleSlot::StaticClass());
}

bool OpenStations::IsSocketType(const TSubclassOf<UFGAttachmentPointType> Type)
{
	return Type == UOSAttach_GantrySocket::StaticClass() || Type == UOSAttach_WalkwaySocket::StaticClass()
		|| Type == UOSAttach_MiddleSocket::StaticClass();
}

namespace
{
	/** Only used to name AFGBuildable's protected point list as a member pointer (legal from a derived class). */
	struct FOSBuildableAttachAccess : AFGBuildable
	{
		static TArray<FFGAttachmentPoint> AFGBuildable::* Points() { return &FOSBuildableAttachAccess::mAttachmentPoints; }
	};
}

int32 OpenStations::EnsureAttachmentPoints(AFGBuildable* Buildable)
{
	if (!Buildable)
	{
		return 0;
	}
	TArray<FFGAttachmentPoint>& Points = Buildable->*FOSBuildableAttachAccess::Points();
	if (Points.Num() > 0)
	{
		return 0;
	}
	Buildable->CreateAttachmentPointsFromComponents(Points, Buildable);
	return Points.Num();
}
