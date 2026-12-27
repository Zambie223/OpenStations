#pragma once

#include "CoreMinimal.h"

class UStaticMesh;

/**
 * Cuts the piece visuals from the vanilla station meshes in the player's own game, so the mod ships no Coffee Stain
 * geometry: the base decks, and the gantries, middle spans, beam ends and walkways (halves and sections of the vanilla
 * station, freight and fluid platform gantries). The shipped SM_OS_* assets are plain boxes; at engine start their mesh
 * data is replaced in place, so Blueprint templates, holograms and placed pieces all follow.
 *
 * Cooked meshes free their CPU vertex copy when the render thread creates the GPU buffers (bAllowCPUAccess is off on
 * the vanilla station meshes). Right after UStaticMesh::Serialize the arrays still exist, so an after-hook copies them
 * from second copies of the source meshes loaded under /Temp names, which are garbage afterwards.
 *
 * Collision on every machine: decks keep the vanilla mesh's own simple shapes, cut to the planes; the other pieces get
 * our own boxes. Dedicated servers attach no render data to any mesh, so they do only that. If the capture fails, the
 * placeholder box stays visible and the log says so (-OpenStationsSliceForceMissing forces that).
 */
namespace OpenStations::RuntimeSlice
{
	/** Installs the Serialize hook (not on servers) and schedules the rebuild for engine start (packaged game only). */
	void Install();

	/** The cargo loader's meshes (UOSCargoSlideComponent), cut like the pieces but visual only: no assets, no collision. */
	enum class ELoaderMesh : uint8
	{
		FreightBox,      // the cargo bases' container box with a doorway on the track side (the box component's frame)
		FluidBox,
		Lid,             // the hidden crane's ribbed lid: 14.5 x 5 m, 31 cm thick, centred, its top up
		Slat,            // a 72 cm strip of it, along +Y from the origin
		Claw,            // one of the hidden crane's claws, hanging from the origin, its hook toward +Y
		CarStakesRight,  // the four stakes on its +Y side; the origin is at their foot
		CarStakesLeft,   // and on its -Y side
		OverBox,         // the freight box without its floor or recessed roof panel: the over-track bases' (both kinds), hoisted through
		CarFrame,        // the vanilla freight car without its stakes, couplers or drawbars (the car mesh's frame)
		CarWholeCouplerFront, // its coupler at +X with its drawbar, one piece (the car mesh's frame): the side loader's
		CarWholeCouplerBack,  // and at -X
		CarDrawbarFront, // the drawbar alone, up to the head's back end (the car mesh's frame): the under-track lift's
		CarDrawbarBack,
		CarCouplerFront, // the head alone, at +X, the origin on the pivot it turns and retracts about (car frame X 750, Z 237)
		CarCouplerBack,  // and at -X (X -750)
		CarKnuckleFront, // the front coupler's knuckle (the hook that opens), the origin on its pin (car frame X 800, Y 18, Z 237)
		CarKnuckleBack,  // and the back one's (X -800, Y -18: the back coupler is the front one turned about Z)
		Count
	};

	/** Null where nothing renders, in the editor, and when the cut failed. */
	UStaticMesh* GetLoaderMesh(ELoaderMesh Mesh);
}
