#pragma once

#include "CoreMinimal.h"
#include "Hologram/FGHologramBuildModeDescriptor.h"
#include "OSLayoutModes.generated.h"

/**
 * Cargo base I/O layouts on the build mode key. The build menu has one entry per kind and port
 * direction (Freight Base, ... (Ports Below), ... (Ports Above), and the same for fluid), always the mixed 2 in / 2 out
 * base. With one of these selected, the build mode key offers two more modes, and building in them places the
 * loading-only (4 inputs) or unloading-only (4 outputs) class of the same direction instead (OSLayoutModes.cpp). The
 * hologram, its recipe and its cost stay those of the menu entry: the layouts differ only in their ports' directions,
 * so the preview is the same, and the built base keeps the menu recipe for dismantle refunds and build gun sampling.
 */
UCLASS()
class OPENSTATIONS_API UOSBuildMode_LoadingOnly : public UFGHologramBuildModeDescriptor
{
	GENERATED_BODY()
public:
	UOSBuildMode_LoadingOnly();
};

UCLASS()
class OPENSTATIONS_API UOSBuildMode_UnloadingOnly : public UFGHologramBuildModeDescriptor
{
	GENERATED_BODY()
public:
	UOSBuildMode_UnloadingOnly();
};

namespace OpenStations::LayoutModes
{
	/** Native hooks (packaged game only): the two build modes on our cargo holograms, and the class swap at construction. */
	void Install();

	/** Loads the cargo layout classes (CargoLayoutSets) once; called with the base footprints at world construction. */
	void ResolveClasses();

	/** The class for a layout (0 mixed, 1 loading-only, 2 unloading-only) in the same set as Class, or null if Class isn't a cargo base. */
	UClass* SiblingClass(const UClass* Class, int32 Layout);

	/** The layout of a cargo base class: 0 mixed, 1 loading-only, 2 unloading-only, or -1 if it isn't one. */
	int32 LayoutOf(const UClass* Class);

	/** The build mode that builds a layout (null for mixed: the hologram's default mode). */
	TSubclassOf<UFGHologramBuildModeDescriptor> ModeFor(int32 Layout);
}
