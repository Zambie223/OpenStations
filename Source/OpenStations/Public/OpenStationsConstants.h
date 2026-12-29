#pragma once

#include "CoreMinimal.h"

/**
 * Asset and class paths. Assets are created by Tools/create_assets.py.
 * Class paths are written into save files: renaming any Build_/Desc_/Recipe_/Schematic_ asset breaks existing saves.
 */
namespace OpenStations
{
	/** Must match the plugin name. SML also uses it as the config file name (Configs/OpenStations.cfg). */
	inline constexpr const TCHAR* ModReference = TEXT("OpenStations");

	/** Prefix shared by every buildable class of this mod, used to recognise our buildings cheaply in hooks. */
	inline constexpr const TCHAR* BuildPackagePrefix = TEXT("/OpenStations/");

	/** Whether a cargo base's load/unload mode is fixed by its I/O layout. */
	enum class EOSLoadLock : uint8
	{
		None,
		Load,
		Unload,
	};

	/** Where a base's working part sits: beside the track (deck on one side), over it or under it (8 m wide bases). */
	enum class EOSBasePlacement : uint8
	{
		Side,
		Over,
		Under,
	};

	/** One unlock rule: our schematic is granted as soon as the vanilla recipe it mirrors is available. */
	struct FUnlockRule
	{
		const TCHAR* Schematic;
		const TCHAR* VanillaRecipe;
	};

	/**
	 * Each piece unlocks together with its vanilla counterpart, whatever unlocks that (the Monorail Train Technology
	 * milestone in vanilla, or another schematic when a content mod such as Satisfactory Plus moves trains elsewhere).
	 */
	inline constexpr FUnlockRule UnlockRules[] = {
		{ TEXT("/OpenStations/Schematics/Schematic_OS_Station.Schematic_OS_Station_C"),
		  TEXT("/Game/FactoryGame/Buildable/Factory/Train/Station/Recipe_TrainStation.Recipe_TrainStation_C") },
		{ TEXT("/OpenStations/Schematics/Schematic_OS_Freight.Schematic_OS_Freight_C"),
		  TEXT("/Game/FactoryGame/Buildable/Factory/Train/Station/Recipe_TrainDockingStation.Recipe_TrainDockingStation_C") },
		{ TEXT("/OpenStations/Schematics/Schematic_OS_Fluid.Schematic_OS_Fluid_C"),
		  TEXT("/Game/FactoryGame/Buildable/Factory/Train/Station/Recipe_TrainDockingStationLiquid.Recipe_TrainDockingStationLiquid_C") },
		{ TEXT("/OpenStations/Schematics/Schematic_OS_Empty.Schematic_OS_Empty_C"),
		  TEXT("/Game/FactoryGame/Buildable/Factory/Train/Station/Recipe_TrainPlatformEmpty.Recipe_TrainPlatformEmpty_C") },
		// Gantries, walkway and spans come with the station.
		{ TEXT("/OpenStations/Schematics/Schematic_OS_Pieces.Schematic_OS_Pieces_C"),
		  TEXT("/Game/FactoryGame/Buildable/Factory/Train/Station/Recipe_TrainStation.Recipe_TrainStation_C") },
	};

	/** A base piece: short name used by the dev commands, and its recipe. */
	struct FPieceInfo
	{
		const TCHAR* Name;
		const TCHAR* Recipe;
	};

	/**
	 * Every base with a build menu entry (its recipe). Cargo bases: <Freight|Fluid><''|Below|Up> by port direction, always the
	 * mixed I/O layout; the loading-only and unloading-only layouts come from the build mode key (CargoLayoutSets).
	 */
	inline constexpr FPieceInfo BasePieces[] = {
		{ TEXT("Station"),         TEXT("/OpenStations/Buildable/Base/Recipe_OS_Station.Recipe_OS_Station_C") },
		{ TEXT("StationRight"),    TEXT("/OpenStations/Buildable/Base/Recipe_OS_StationRight.Recipe_OS_StationRight_C") },
		{ TEXT("Freight"),         TEXT("/OpenStations/Buildable/Base/Recipe_OS_Freight.Recipe_OS_Freight_C") },
		{ TEXT("FreightBelow"),    TEXT("/OpenStations/Buildable/Base/Recipe_OS_FreightBelow.Recipe_OS_FreightBelow_C") },
		{ TEXT("FreightUp"),       TEXT("/OpenStations/Buildable/Base/Recipe_OS_FreightUp.Recipe_OS_FreightUp_C") },
		{ TEXT("Fluid"),           TEXT("/OpenStations/Buildable/Base/Recipe_OS_Fluid.Recipe_OS_Fluid_C") },
		{ TEXT("FluidBelow"),      TEXT("/OpenStations/Buildable/Base/Recipe_OS_FluidBelow.Recipe_OS_FluidBelow_C") },
		{ TEXT("FluidUp"),         TEXT("/OpenStations/Buildable/Base/Recipe_OS_FluidUp.Recipe_OS_FluidUp_C") },
		{ TEXT("FreightOver"),     TEXT("/OpenStations/Buildable/Base/Recipe_OS_FreightOver.Recipe_OS_FreightOver_C") },
		{ TEXT("FreightUnder"),    TEXT("/OpenStations/Buildable/Base/Recipe_OS_FreightUnder.Recipe_OS_FreightUnder_C") },
		{ TEXT("FluidOver"),       TEXT("/OpenStations/Buildable/Base/Recipe_OS_FluidOver.Recipe_OS_FluidOver_C") },
		{ TEXT("FluidUnder"),      TEXT("/OpenStations/Buildable/Base/Recipe_OS_FluidUnder.Recipe_OS_FluidUnder_C") },
		{ TEXT("Empty"),           TEXT("/OpenStations/Buildable/Base/Recipe_OS_Empty.Recipe_OS_Empty_C") },
		{ TEXT("FreightOverSide"), TEXT("/OpenStations/Buildable/Base/Recipe_OS_FreightOverSide.Recipe_OS_FreightOverSide_C") },
		{ TEXT("FreightUnderSide"), TEXT("/OpenStations/Buildable/Base/Recipe_OS_FreightUnderSide.Recipe_OS_FreightUnderSide_C") },
		{ TEXT("FluidOverSide"),   TEXT("/OpenStations/Buildable/Base/Recipe_OS_FluidOverSide.Recipe_OS_FluidOverSide_C") },
		{ TEXT("FluidUnderSide"),  TEXT("/OpenStations/Buildable/Base/Recipe_OS_FluidUnderSide.Recipe_OS_FluidUnderSide_C") },
		{ TEXT("StationOver"),     TEXT("/OpenStations/Buildable/Base/Recipe_OS_StationOver.Recipe_OS_StationOver_C") },
		{ TEXT("StationUnder"),    TEXT("/OpenStations/Buildable/Base/Recipe_OS_StationUnder.Recipe_OS_StationUnder_C") },
		{ TEXT("EmptyOver"),       TEXT("/OpenStations/Buildable/Base/Recipe_OS_EmptyOver.Recipe_OS_EmptyOver_C") },
		{ TEXT("EmptyUnder"),      TEXT("/OpenStations/Buildable/Base/Recipe_OS_EmptyUnder.Recipe_OS_EmptyUnder_C") },
	};

	/**
	 * A cargo base's three I/O layouts, by base name (Build_OS_<name>): the menu's mixed base (2 in, 2 out) and the
	 * loading-only (4 inputs) and unloading-only (4 outputs) classes the build mode key places instead (OSLayoutModes.cpp).
	 */
	struct FCargoLayoutSet
	{
		const TCHAR* Layouts[3];  // mixed, loading-only, unloading-only
	};
	inline constexpr FCargoLayoutSet CargoLayoutSets[] = {
		{ { TEXT("Freight"), TEXT("FreightIn"), TEXT("FreightOut") } },
		{ { TEXT("FreightBelow"), TEXT("FreightInBelow"), TEXT("FreightOutBelow") } },
		{ { TEXT("FreightUp"), TEXT("FreightInUp"), TEXT("FreightOutUp") } },
		{ { TEXT("Fluid"), TEXT("FluidIn"), TEXT("FluidOut") } },
		{ { TEXT("FluidBelow"), TEXT("FluidInBelow"), TEXT("FluidOutBelow") } },
		{ { TEXT("FluidUp"), TEXT("FluidInUp"), TEXT("FluidOutUp") } },
		{ { TEXT("FreightOver"), TEXT("FreightInOver"), TEXT("FreightOutOver") } },
		{ { TEXT("FreightUnder"), TEXT("FreightInUnder"), TEXT("FreightOutUnder") } },
		{ { TEXT("FluidOver"), TEXT("FluidInOver"), TEXT("FluidOutOver") } },
		{ { TEXT("FluidUnder"), TEXT("FluidInUnder"), TEXT("FluidOutUnder") } },
		{ { TEXT("FreightOverSide"), TEXT("FreightInOverSide"), TEXT("FreightOutOverSide") } },
		{ { TEXT("FreightUnderSide"), TEXT("FreightInUnderSide"), TEXT("FreightOutUnderSide") } },
		{ { TEXT("FluidOverSide"), TEXT("FluidInOverSide"), TEXT("FluidOutOverSide") } },
		{ { TEXT("FluidUnderSide"), TEXT("FluidInUnderSide"), TEXT("FluidOutUnderSide") } },
	};

	/** Gantries, walkway, footbridge, stairs, status screen and middle spans (AOSStationPiece Blueprints). */
	inline constexpr FPieceInfo StationPieces[] = {
		{ TEXT("Gantry_Station"),  TEXT("/OpenStations/Buildable/Pieces/Recipe_OS_Gantry_Station.Recipe_OS_Gantry_Station_C") },
		{ TEXT("Gantry_Freight"),  TEXT("/OpenStations/Buildable/Pieces/Recipe_OS_Gantry_Freight.Recipe_OS_Gantry_Freight_C") },
		{ TEXT("Gantry_Fluid"),    TEXT("/OpenStations/Buildable/Pieces/Recipe_OS_Gantry_Fluid.Recipe_OS_Gantry_Fluid_C") },
		{ TEXT("Walkway"),         TEXT("/OpenStations/Buildable/Pieces/Recipe_OS_Walkway.Recipe_OS_Walkway_C") },
		{ TEXT("Bridge"),          TEXT("/OpenStations/Buildable/Pieces/Recipe_OS_Bridge.Recipe_OS_Bridge_C") },
		{ TEXT("Stairs"),          TEXT("/OpenStations/Buildable/Pieces/Recipe_OS_Stairs.Recipe_OS_Stairs_C") },
		{ TEXT("Link"),            TEXT("/OpenStations/Buildable/Pieces/Recipe_OS_Link.Recipe_OS_Link_C") },
		{ TEXT("Ground"),          TEXT("/OpenStations/Buildable/Pieces/Recipe_OS_Ground.Recipe_OS_Ground_C") },
		{ TEXT("Screen"),          TEXT("/OpenStations/Buildable/Pieces/Recipe_OS_Screen.Recipe_OS_Screen_C") },
		{ TEXT("Span_Station"),    TEXT("/OpenStations/Buildable/Pieces/Recipe_OS_Span_Station.Recipe_OS_Span_Station_C") },
		{ TEXT("Span_Freight"),    TEXT("/OpenStations/Buildable/Pieces/Recipe_OS_Span_Freight.Recipe_OS_Span_Freight_C") },
		{ TEXT("Span_Fluid"),      TEXT("/OpenStations/Buildable/Pieces/Recipe_OS_Span_Fluid.Recipe_OS_Span_Fluid_C") },
	};

	/**
	 * One-sided bases (Modular Stations 2.0 geometry): the deck runs from the track's edge outward on one side, so two
	 * bases back to back put their tracks 8 m apart. Their clearance is set to this footprint at load
	 * (OpenStations::ApplyBaseFootprints); the vanilla parent's clearance is the full 34 m two-sided platform.
	 */
	struct FBaseFootprint
	{
		const TCHAR* BuildClass;
		bool bDeckOnMinusY;
		/** Clearance height over the deck (cm): low decks for stations/empty, the loading block for cargo bases. */
		double DeckClearanceHeight;
		/** Cargo bases with inputs only always load, outputs only always unload (OSBaseHooks.cpp). */
		EOSLoadLock LoadLock = EOSLoadLock::None;
		/** Stations: the name sign and power outlet on the deck (Tools/create_assets.py add_station_sign). */
		bool bNameSign = false;
		/** Over/under bases: one 8 m footprint around the track instead of the track envelope and a deck. */
		EOSBasePlacement Placement = EOSBasePlacement::Side;
		/** Under bases: whether there is a pit (cargo) or just the frame on the ground (station, empty). Without one they
		 * claim nothing below the ground, so they sit on foundations like any base. */
		bool bPit = true;
	};
	/** The freight/fluid gantry beam's mirror axis in vanilla X (its two halves are exact Y mirrors; 99% / 97% symmetric about
	 * this). Our cuts are centred on it (OSRuntimeSlice.cpp); the crane's trolley follows (OSCraneDrive.cpp). */
	inline constexpr float FreightBeamAxisX = 5.f;
	/** The middle of the vanilla station's name sign board, in the station's frame (OSRuntimeSlice.cpp, OSBaseHooks.cpp). */
	inline const FVector NameSignCentre(-367.0, 0.0, 1544.0);
	/** Clearance of a station's name sign with its outlet, for a deck on +Y (mirrored: X and Y negated). Matches SIGN_* and
	 * OUTLET_* in Tools/create_assets.py: board X 263..777, legs and outlet at Y 1170, outlet tip Z 512. */
	inline const FBox NameSignClearance(FVector(260.0, 1140.0, 0.0), FVector(780.0, 1200.0, 515.0));
	inline constexpr FBaseFootprint OneSidedBases[] = {
		{ TEXT("/OpenStations/Buildable/Base/Build_OS_Station.Build_OS_Station_C"), false, 300.0, EOSLoadLock::None, true },
		{ TEXT("/OpenStations/Buildable/Base/Build_OS_StationRight.Build_OS_StationRight_C"), true, 300.0, EOSLoadLock::None, true },
		{ TEXT("/OpenStations/Buildable/Base/Build_OS_Empty.Build_OS_Empty_C"), false, 300.0, EOSLoadLock::None },
		{ TEXT("/OpenStations/Buildable/Base/Build_OS_Freight.Build_OS_Freight_C"), false, 900.0, EOSLoadLock::None },
		{ TEXT("/OpenStations/Buildable/Base/Build_OS_FreightBelow.Build_OS_FreightBelow_C"), false, 900.0, EOSLoadLock::None },
		{ TEXT("/OpenStations/Buildable/Base/Build_OS_FreightUp.Build_OS_FreightUp_C"), false, 900.0, EOSLoadLock::None },
		{ TEXT("/OpenStations/Buildable/Base/Build_OS_FreightIn.Build_OS_FreightIn_C"), false, 900.0, EOSLoadLock::Load },
		{ TEXT("/OpenStations/Buildable/Base/Build_OS_FreightInBelow.Build_OS_FreightInBelow_C"), false, 900.0, EOSLoadLock::Load },
		{ TEXT("/OpenStations/Buildable/Base/Build_OS_FreightInUp.Build_OS_FreightInUp_C"), false, 900.0, EOSLoadLock::Load },
		{ TEXT("/OpenStations/Buildable/Base/Build_OS_FreightOut.Build_OS_FreightOut_C"), false, 900.0, EOSLoadLock::Unload },
		{ TEXT("/OpenStations/Buildable/Base/Build_OS_FreightOutBelow.Build_OS_FreightOutBelow_C"), false, 900.0, EOSLoadLock::Unload },
		{ TEXT("/OpenStations/Buildable/Base/Build_OS_FreightOutUp.Build_OS_FreightOutUp_C"), false, 900.0, EOSLoadLock::Unload },
		{ TEXT("/OpenStations/Buildable/Base/Build_OS_Fluid.Build_OS_Fluid_C"), false, 900.0, EOSLoadLock::None },
		{ TEXT("/OpenStations/Buildable/Base/Build_OS_FluidBelow.Build_OS_FluidBelow_C"), false, 900.0, EOSLoadLock::None },
		{ TEXT("/OpenStations/Buildable/Base/Build_OS_FluidUp.Build_OS_FluidUp_C"), false, 900.0, EOSLoadLock::None },
		{ TEXT("/OpenStations/Buildable/Base/Build_OS_FluidIn.Build_OS_FluidIn_C"), false, 900.0, EOSLoadLock::Load },
		{ TEXT("/OpenStations/Buildable/Base/Build_OS_FluidInBelow.Build_OS_FluidInBelow_C"), false, 900.0, EOSLoadLock::Load },
		{ TEXT("/OpenStations/Buildable/Base/Build_OS_FluidInUp.Build_OS_FluidInUp_C"), false, 900.0, EOSLoadLock::Load },
		{ TEXT("/OpenStations/Buildable/Base/Build_OS_FluidOut.Build_OS_FluidOut_C"), false, 900.0, EOSLoadLock::Unload },
		{ TEXT("/OpenStations/Buildable/Base/Build_OS_FluidOutBelow.Build_OS_FluidOutBelow_C"), false, 900.0, EOSLoadLock::Unload },
		{ TEXT("/OpenStations/Buildable/Base/Build_OS_FluidOutUp.Build_OS_FluidOutUp_C"), false, 900.0, EOSLoadLock::Unload },
		{ TEXT("/OpenStations/Buildable/Base/Build_OS_FreightOver.Build_OS_FreightOver_C"), false, 900.0, EOSLoadLock::None, false, EOSBasePlacement::Over },
		{ TEXT("/OpenStations/Buildable/Base/Build_OS_FreightUnder.Build_OS_FreightUnder_C"), false, 900.0, EOSLoadLock::None, false, EOSBasePlacement::Under },
		{ TEXT("/OpenStations/Buildable/Base/Build_OS_FreightInOver.Build_OS_FreightInOver_C"), false, 900.0, EOSLoadLock::Load, false, EOSBasePlacement::Over },
		{ TEXT("/OpenStations/Buildable/Base/Build_OS_FreightInUnder.Build_OS_FreightInUnder_C"), false, 900.0, EOSLoadLock::Load, false, EOSBasePlacement::Under },
		{ TEXT("/OpenStations/Buildable/Base/Build_OS_FreightOutOver.Build_OS_FreightOutOver_C"), false, 900.0, EOSLoadLock::Unload, false, EOSBasePlacement::Over },
		{ TEXT("/OpenStations/Buildable/Base/Build_OS_FreightOutUnder.Build_OS_FreightOutUnder_C"), false, 900.0, EOSLoadLock::Unload, false, EOSBasePlacement::Under },
		{ TEXT("/OpenStations/Buildable/Base/Build_OS_FluidOver.Build_OS_FluidOver_C"), false, 900.0, EOSLoadLock::None, false, EOSBasePlacement::Over },
		{ TEXT("/OpenStations/Buildable/Base/Build_OS_FluidUnder.Build_OS_FluidUnder_C"), false, 900.0, EOSLoadLock::None, false, EOSBasePlacement::Under },
		{ TEXT("/OpenStations/Buildable/Base/Build_OS_FluidInOver.Build_OS_FluidInOver_C"), false, 900.0, EOSLoadLock::Load, false, EOSBasePlacement::Over },
		{ TEXT("/OpenStations/Buildable/Base/Build_OS_FluidInUnder.Build_OS_FluidInUnder_C"), false, 900.0, EOSLoadLock::Load, false, EOSBasePlacement::Under },
		{ TEXT("/OpenStations/Buildable/Base/Build_OS_FluidOutOver.Build_OS_FluidOutOver_C"), false, 900.0, EOSLoadLock::Unload, false, EOSBasePlacement::Over },
		{ TEXT("/OpenStations/Buildable/Base/Build_OS_FluidOutUnder.Build_OS_FluidOutUnder_C"), false, 900.0, EOSLoadLock::Unload, false, EOSBasePlacement::Under },
		// Side-port over/under variants (ports on the box's +Y side at the lane's edge).
		{ TEXT("/OpenStations/Buildable/Base/Build_OS_FreightOverSide.Build_OS_FreightOverSide_C"), false, 900.0, EOSLoadLock::None, false, EOSBasePlacement::Over },
		{ TEXT("/OpenStations/Buildable/Base/Build_OS_FreightUnderSide.Build_OS_FreightUnderSide_C"), false, 900.0, EOSLoadLock::None, false, EOSBasePlacement::Under },
		{ TEXT("/OpenStations/Buildable/Base/Build_OS_FreightInOverSide.Build_OS_FreightInOverSide_C"), false, 900.0, EOSLoadLock::Load, false, EOSBasePlacement::Over },
		{ TEXT("/OpenStations/Buildable/Base/Build_OS_FreightInUnderSide.Build_OS_FreightInUnderSide_C"), false, 900.0, EOSLoadLock::Load, false, EOSBasePlacement::Under },
		{ TEXT("/OpenStations/Buildable/Base/Build_OS_FreightOutOverSide.Build_OS_FreightOutOverSide_C"), false, 900.0, EOSLoadLock::Unload, false, EOSBasePlacement::Over },
		{ TEXT("/OpenStations/Buildable/Base/Build_OS_FreightOutUnderSide.Build_OS_FreightOutUnderSide_C"), false, 900.0, EOSLoadLock::Unload, false, EOSBasePlacement::Under },
		{ TEXT("/OpenStations/Buildable/Base/Build_OS_FluidOverSide.Build_OS_FluidOverSide_C"), false, 900.0, EOSLoadLock::None, false, EOSBasePlacement::Over },
		{ TEXT("/OpenStations/Buildable/Base/Build_OS_FluidUnderSide.Build_OS_FluidUnderSide_C"), false, 900.0, EOSLoadLock::None, false, EOSBasePlacement::Under },
		{ TEXT("/OpenStations/Buildable/Base/Build_OS_FluidInOverSide.Build_OS_FluidInOverSide_C"), false, 900.0, EOSLoadLock::Load, false, EOSBasePlacement::Over },
		{ TEXT("/OpenStations/Buildable/Base/Build_OS_FluidInUnderSide.Build_OS_FluidInUnderSide_C"), false, 900.0, EOSLoadLock::Load, false, EOSBasePlacement::Under },
		{ TEXT("/OpenStations/Buildable/Base/Build_OS_FluidOutOverSide.Build_OS_FluidOutOverSide_C"), false, 900.0, EOSLoadLock::Unload, false, EOSBasePlacement::Over },
		{ TEXT("/OpenStations/Buildable/Base/Build_OS_FluidOutUnderSide.Build_OS_FluidOutUnderSide_C"), false, 900.0, EOSLoadLock::Unload, false, EOSBasePlacement::Under },
		// Frame-only over/under station and empty bases. Their name sign stands inside the 8 m lane, so it needs no box.
		{ TEXT("/OpenStations/Buildable/Base/Build_OS_StationOver.Build_OS_StationOver_C"), false, 300.0, EOSLoadLock::None, false, EOSBasePlacement::Over },
		{ TEXT("/OpenStations/Buildable/Base/Build_OS_StationUnder.Build_OS_StationUnder_C"), false, 300.0, EOSLoadLock::None, false, EOSBasePlacement::Under, false },
		{ TEXT("/OpenStations/Buildable/Base/Build_OS_EmptyOver.Build_OS_EmptyOver_C"), false, 300.0, EOSLoadLock::None, false, EOSBasePlacement::Over },
		{ TEXT("/OpenStations/Buildable/Base/Build_OS_EmptyUnder.Build_OS_EmptyUnder_C"), false, 300.0, EOSLoadLock::None, false, EOSBasePlacement::Under, false },
	};
	/** Over/under bases (8 m wide): half the clearance lane's width, and how high the over-track frame / how deep the pit
	 * reaches. 5 cm short of the 8 m, so side by side at 8 m two lanes don't touch: touching lanes are an exact-zero
	 * overlap test (dev74: a base aimed 8 m beside another overlapped after a 1 m snap; with no margin, any snap drift
	 * blocks the neighbour). */
	inline constexpr double VerticalHalfWidth = 395.0;
	/** The over-track frame's top (VERTICAL_FRAME_Z in Tools/create_assets.py: box Z 966..1599; the top ports at the port housings' mouths, Z 1624 belts / 1639 pipes). */
	inline constexpr double OverFrameTop = 1680.0;
	inline constexpr double UnderPitBottom = -1000.0;
	/**
	 * Footprint in the base's frame (cm): the track envelope's half width (= the back edge), the deck's far edge, half
	 * the length, and the train envelope's height. Nothing is claimed above these, so gantries can reach over a
	 * neighbouring track (showcase #12: a 20 m tall box blocked a piece next to a mirrored station).
	 */
	inline constexpr double DeckBackEdge = 290.0;
	inline constexpr double DeckFarEdge = 1314.0;
	inline constexpr double BaseHalfLength = 800.0;
	inline constexpr double TrackClearanceHeight = 800.0;
	/** Track to track in a back-to-back pair (Modular Stations 2.0, survey s2). */
	inline constexpr double PairTrackPitch = 800.0;
	/** Same-handed bases snap back to back when the aim is within this far of the target's track (base Y; its deck's
	 * inner part runs from DeckBackEdge) and within BackToBackAimHalfLength of its middle; elsewhere they chain. */
	inline constexpr double BackToBackAimDeckY = 700.0;
	inline constexpr double BackToBackAimHalfLength = 600.0;

	/** True if this object's class was made by this mod (its package lives under /OpenStations/). */
	inline bool IsOurs(const UObject* Object)
	{
		return Object && Object->GetClass()->GetPathName().StartsWith(BuildPackagePrefix);
	}
}
