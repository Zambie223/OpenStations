#pragma once

#include "CoreMinimal.h"
#include "FGAttachmentPoint.h"

class AFGBuildable;
#include "OSAttachmentPointTypes.generated.h"

/**
 * Attachment point types for snapping Open Stations pieces together with the game's own attachment point system
 * (UFGAttachmentPointComponent + AFGBuildableHologram). Each "socket" type on a piece snaps only to its matching "slot"
 * type on what it sits on:
 *   base   OSAttach_BaseGantrySlot  <- OSAttach_GantrySocket     gantry
 *   gantry OSAttach_GantryTopSlot   <- OSAttach_WalkwaySocket    walkway
 *   gantry OSAttach_GantryMiddleSlot <- OSAttach_MiddleSocket    middle span (over the next track)
 * Same-type snapping (which the game allows by default) is turned off, so e.g. a gantry never snaps to another
 * gantry's socket.
 */
UCLASS(Abstract)
class OPENSTATIONS_API UOSAttachmentPointTypeBase : public UFGAttachmentPointType
{
	GENERATED_BODY()

public:
	virtual bool CanAttach_Implementation(const FFGAttachmentPoint& Point, const FFGAttachmentPoint& TargetPoint) const override;
};

UCLASS()
class OPENSTATIONS_API UOSAttach_BaseGantrySlot : public UOSAttachmentPointTypeBase
{
	GENERATED_BODY()
public:
	UOSAttach_BaseGantrySlot();
};

UCLASS()
class OPENSTATIONS_API UOSAttach_GantrySocket : public UOSAttachmentPointTypeBase
{
	GENERATED_BODY()
public:
	UOSAttach_GantrySocket();
};

UCLASS()
class OPENSTATIONS_API UOSAttach_GantryTopSlot : public UOSAttachmentPointTypeBase
{
	GENERATED_BODY()
public:
	UOSAttach_GantryTopSlot();
};

UCLASS()
class OPENSTATIONS_API UOSAttach_WalkwaySocket : public UOSAttachmentPointTypeBase
{
	GENERATED_BODY()
public:
	UOSAttach_WalkwaySocket();
};

UCLASS()
class OPENSTATIONS_API UOSAttach_GantryMiddleSlot : public UOSAttachmentPointTypeBase
{
	GENERATED_BODY()
public:
	UOSAttach_GantryMiddleSlot();
};

UCLASS()
class OPENSTATIONS_API UOSAttach_MiddleSocket : public UOSAttachmentPointTypeBase
{
	GENERATED_BODY()
public:
	UOSAttach_MiddleSocket();
};

namespace OpenStations
{
	/**
	 * Fills a buildable's attachment point list from its UFGAttachmentPointComponents if it is empty. The game fills
	 * that list when a Blueprint is edited in the editor UI; our assets are made by a headless script, so they ship
	 * with it empty and nothing would snap. Called in BeginPlay on every machine (bases and pieces).
	 * Returns how many points it added.
	 */
	OPENSTATIONS_API int32 EnsureAttachmentPoints(AFGBuildable* Buildable);

	/** True for the types a piece sits on something with (its own socket), false for slots that others snap to. */
	OPENSTATIONS_API bool IsSocketType(TSubclassOf<UFGAttachmentPointType> Type);
}
