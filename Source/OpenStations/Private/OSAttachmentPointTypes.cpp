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

UOSAttach_WalkwayBridgeSlot::UOSAttach_WalkwayBridgeSlot()
{
	mAllowedAttachmentPointSnapTypes.Add(UOSAttach_BridgeSocket::StaticClass());
}

UOSAttach_BridgeSocket::UOSAttach_BridgeSocket()
{
	mAllowedAttachmentPointSnapTypes.Add(UOSAttach_WalkwayBridgeSlot::StaticClass());
}

UOSAttach_WalkwayStairsSlot::UOSAttach_WalkwayStairsSlot()
{
	mAllowedAttachmentPointSnapTypes.Add(UOSAttach_StairsSocket::StaticClass());
}

UOSAttach_StairsSocket::UOSAttach_StairsSocket()
{
	mAllowedAttachmentPointSnapTypes.Add(UOSAttach_WalkwayStairsSlot::StaticClass());
}

UOSAttach_WalkwayLinkSlot::UOSAttach_WalkwayLinkSlot()
{
	mAllowedAttachmentPointSnapTypes.Add(UOSAttach_LinkSocket::StaticClass());
}

UOSAttach_LinkSocket::UOSAttach_LinkSocket()
{
	mAllowedAttachmentPointSnapTypes.Add(UOSAttach_WalkwayLinkSlot::StaticClass());
}

UOSAttach_WalkwayGroundSlot::UOSAttach_WalkwayGroundSlot()
{
	mAllowedAttachmentPointSnapTypes.Add(UOSAttach_GroundSocket::StaticClass());
}

UOSAttach_GroundSocket::UOSAttach_GroundSocket()
{
	mAllowedAttachmentPointSnapTypes.Add(UOSAttach_WalkwayGroundSlot::StaticClass());
}

UOSAttach_BaseScreenSlot::UOSAttach_BaseScreenSlot()
{
	mAllowedAttachmentPointSnapTypes.Add(UOSAttach_ScreenSocket::StaticClass());
}

UOSAttach_ScreenSocket::UOSAttach_ScreenSocket()
{
	mAllowedAttachmentPointSnapTypes.Add(UOSAttach_BaseScreenSlot::StaticClass());
}

bool OpenStations::IsSocketType(const TSubclassOf<UFGAttachmentPointType> Type)
{
	return Type == UOSAttach_GantrySocket::StaticClass() || Type == UOSAttach_WalkwaySocket::StaticClass()
		|| Type == UOSAttach_MiddleSocket::StaticClass() || Type == UOSAttach_BridgeSocket::StaticClass()
		|| Type == UOSAttach_StairsSocket::StaticClass() || Type == UOSAttach_LinkSocket::StaticClass()
		|| Type == UOSAttach_GroundSocket::StaticClass() || Type == UOSAttach_ScreenSocket::StaticClass();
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
