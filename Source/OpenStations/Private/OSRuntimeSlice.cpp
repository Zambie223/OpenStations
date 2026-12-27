#include "OSRuntimeSlice.h"

#include "OpenStationsConstants.h"
#include "OpenStationsLog.h"

#include "Algo/Reverse.h"
#include "Containers/Ticker.h"
#include "Engine/Engine.h"
#include "Engine/StaticMesh.h"
#include "HAL/PlatformMemory.h"
#include "HAL/PlatformTime.h"
#include "MeshDescription.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/CoreDelegates.h"
#include "Misc/PackageName.h"
#include "Misc/PackagePath.h"
#include "Misc/Parse.h"
#include "Misc/ScopeLock.h"
#include "PhysicsEngine/BodySetup.h"
#include "StaticMeshAttributes.h"
#include "StaticMeshResources.h"
#include "UObject/Package.h"
#include "UObject/UObjectArray.h"
#include "UObject/UObjectGlobals.h"
#include "Patching/NativeHookManager.h"

#include <atomic>

namespace
{
	constexpr int32 NumSources = 9;
	const TCHAR* const SourcePaths[NumSources] = {
		TEXT("/Game/FactoryGame/Buildable/Factory/Train/Station/Mesh/SM_TrainPlatformEmpty"),
		TEXT("/Game/FactoryGame/Buildable/Factory/Train/Station/Mesh/SM_DockingPlatform_01"),
		TEXT("/Game/FactoryGame/Buildable/Factory/Train/Station/Mesh/SM_DockingPlatform_02"),
		TEXT("/Game/FactoryGame/Buildable/Factory/Train/Station/Mesh/SM_Trainstation_01"),
		TEXT("/Game/FactoryGame/Buildable/Factory/Train/Station/Mesh/SM_DockingContainer_01"),
		TEXT("/Game/FactoryGame/Buildable/Factory/Train/Station/Mesh/SM_DockingContainerLiquid_01"),
		TEXT("/Game/FactoryGame/Buildable/Factory/Train/Station/Mesh/SM_DockingPlatform_SKProxy_01"),
		TEXT("/Game/FactoryGame/Buildable/Vehicle/Train/Wagon/Mesh/SM_Derailed_Freight_Wagon_Hologram"),
		TEXT("/Game/FactoryGame/Buildable/Factory/FactoryInputs/Mesh/SM_Input_01"),
	};
	constexpr int32 SrcEmpty = 0, SrcFreight = 1, SrcFluid = 2, SrcStation = 3;
	constexpr int32 SrcFreightBox = 4, SrcFluidBox = 5, SrcCrane = 6, SrcCar = 7;   // the cargo loader's
	constexpr int32 SrcBeltPort = 8;

	struct FSliceCut
	{
		int32 Axis;        // 0 X, 1 Y, 2 Z
		bool bKeepAbove;   // keep >= Value, else keep <= Value
		float Value;
	};

	/** An axis-aligned box (min, max). */
	struct FSliceBox
	{
		FVector3f Min;
		FVector3f Max;
		bool Contains(const FVector3f& P) const
		{
			return P.X >= Min.X && P.X <= Max.X && P.Y >= Min.Y && P.Y <= Max.Y && P.Z >= Min.Z && P.Z <= Max.Z;
		}
	};

	/**
	 * One piece of a vanilla mesh. In the vanilla mesh's frame, triangles with every corner in a drop box (or, if there are
	 * keep boxes, without every corner in one of them) and triangles whose centroid lies in an exclude box are
	 * dropped, the carve boxes are cut out exactly, and the rest are clipped by the cuts. Then, in this order: + Shift;
	 * turned 180 degrees about Z (bTurn: x and y negated; a turn, not a mirror, so decals still read right); X scaled by
	 * ScaleX; Y mirrored (bMirrorY). The mesh's collision boxes go the same way (CutBoxes).
	 */
	struct FSlicePart
	{
		int32 Source = SrcEmpty;
		TArray<FSliceCut> Cuts;
		TArray<FSliceBox> Excludes;
		TArray<FSliceBox> Carves;
		TArray<FSliceBox> DropInside;
		TArray<FSliceBox> KeepInside;
		FVector3f Shift = FVector3f::ZeroVector;
		bool bTurn = false;
		float ScaleX = 1.f;
		bool bMirrorY = false;
	};

	struct FSliceRecipe
	{
		/** Also the asset: /OpenStations/Meshes/SM_OS_<Name> (a plain box of ours; its data is replaced at load). */
		const TCHAR* Name;
		TArray<FSlicePart> Parts;     // all from one source (the mesh takes that source's materials)
		/** Collision boxes in the result's frame. Empty: the vanilla mesh's own boxes, cut like each part (CutBoxes). */
		TArray<FSliceBox> OwnBoxes;
	};

	FString PlaceholderPath(const TCHAR* Name)
	{
		return FString::Printf(TEXT("/OpenStations/Meshes/SM_OS_%s.SM_OS_%s"), Name, Name);
	}

	// ---- Gantry pieces (design: plan "Look pass before 0.1"; numbers measured on the vanilla meshes) ----
	// A gantry is one half of a vanilla platform's gantry: the -Y tower and the beam up to the centre, turned so the
	// tower stands on our base's gantry slot (the piece's origin) and the beam reaches over the track (-Y) to the pair
	// midpoint. The beam keeps its vanilla height, so every piece lines up on every base kind. Exception: freight/fluid
	// gantries on cargo bases carry the crane, so they are the crane-side (+Y) half, not turned (CraneShiftY).
	constexpr float Big = 100000.f;
	constexpr float TowerY = 1376.f;          // vanilla Y of the -Y tower's centre (foot Y -1469..-1284)
	constexpr float CutTipS = -4.f;           // tip at piece Y -1372 (station/empty bases, slot Y 972)
	constexpr float CutTipC = 119.f;          // tip at piece Y -1495 (freight/fluid bases, slot Y 1095); base Y -400 both
	constexpr float CargoTop = 857.f;         // the cargo box top (base Z): cargo gantries start there
	constexpr float KitZC = 740.f;            // the cargo bases' gantry slot height
	constexpr float StationCentreX = 76.05f;  // centres the station top (vanilla X -943..791)...
	constexpr float StationFitX = 1600.f / 1734.1f;  // ...and fits it to the 16 m base, so neighbours don't overlap
	constexpr float StationColumnX = -218.5f; // centres the station's column (vanilla X -102..539); cargo bases only
	constexpr float MiddleZ = 1850.f;         // beam ends and spans: origin on the gantry's middle slot (base Z)
	// The freight/fluid beam is mirror-symmetric about vanilla X +5 (99% / 97% of its surface; the two halves are exact Y
	// mirrors of each other). Centred on it, a turned beam matches an unturned one, so the halves of back-to-back gantries
	// (one turned against the other) meet without the ~10 cm step. The station's top has no such axis (its awning).
	constexpr float BeamAxisX = OpenStations::FreightBeamAxisX;
	// Crane gantries: vanilla's crane-side (+Y) half, not turned. Vanilla Y 0 (the platform's middle, over its track) lands
	// on the tip (piece Y -1495 = base Y -400), so tower, beam and the base's crane skeleton (moved -400 with the deck) sit
	// as on the vanilla platform. Its tower (vanilla Y 1417..1585) is not the catwalk-side one (-1390..-1363).
	constexpr float CraneShiftY = -1495.f;

	enum class EStyle : uint8 { Station, Freight, Fluid };
	int32 SourceOf(const EStyle Style) { return Style == EStyle::Station ? SrcStation : Style == EStyle::Freight ? SrcFreight : SrcFluid; }
	float CentreXOf(const EStyle Style) { return Style == EStyle::Station ? StationCentreX : -BeamAxisX; }
	float FitXOf(const EStyle Style) { return Style == EStyle::Station ? StationFitX : 1.f; }

	FSliceBox MakeBox(float X0, float X1, float Y0, float Y1, float Z0, float Z1) { return { FVector3f(X0, Y0, Z0), FVector3f(X1, Y1, Z1) }; }

	/** The tower's catwalk (that is the walkway piece), vanilla -Y half. Carved, not excluded: whole triangles left spikes
	 * and teeth along the tower. Its near edge just clears the tower's foot (Y -1469..-1284). */
	constexpr float CatwalkEdgeY = -1283.f;
	FSliceBox CatwalkBox() { return MakeBox(-Big, Big, CatwalkEdgeY, -780.f, 300.f, 1450.f); }

	FSliceBox MirrorY(const FSliceBox& Box) { return MakeBox(Box.Min.X, Box.Max.X, -Box.Max.Y, -Box.Min.Y, Box.Min.Z, Box.Max.Z); }

	/** What a gantry leaves out besides its catwalk (CatwalkBox): the vanilla deck slab and its relief (except under the
	 * tower's foot) and, on the station, the name sign and its cable under the beam. */
	TArray<FSliceBox> GantryExcludes(const EStyle Style)
	{
		const FSliceBox Foot = Style == EStyle::Station ? MakeBox(-260.f, 700.f, -1480.f, -1270.f, 105.f, 200.f) : MakeBox(-365.f, 365.f, -1480.f, -1270.f, 105.f, 200.f);
		TArray<FSliceBox> Out = {
			MakeBox(-Big, Big, -Big, Big, -Big, 105.f),
			MakeBox(-Big, Foot.Min.X, -Big, Big, 105.f, 200.f),
			MakeBox(Foot.Max.X, Big, -Big, Big, 105.f, 200.f),
			MakeBox(Foot.Min.X, Foot.Max.X, -Big, Foot.Min.Y, 105.f, 200.f),
			MakeBox(Foot.Min.X, Foot.Max.X, Foot.Max.Y, Big, 105.f, 200.f),
		};
		if (Style == EStyle::Station)
		{
			Out.Add(MakeBox(-Big, Big, -1250.f, Big, 1300.f, 1755.f));
		}
		return Out;
	}

	/** The foot of the ladder up to a gantry's catwalk (vanilla -Y half, up to Z 555; the rest is inside CatwalkBox): it goes with
	 * the walkway piece, not the gantry, so a gantry without a walkway keeps no stub. Its rails and rungs are parts of their
	 * own: 238 triangles, X 372.5..453.2 (station) or 72.5..153.2 (freight and fluid), Y -1252..-1236, Z 92..555. */
	FSliceBox LadderFootBox(const EStyle Style)
	{
		const float X = Style == EStyle::Station ? 370.f : 70.f;
		return MakeBox(X, X + 85.f, -1256.f, -1234.f, 85.f, 556.f);
	}

	FSlicePart Turned(const int32 Source, TArray<FSliceCut> Cuts, TArray<FSliceBox> Excludes, const FVector3f Shift, const float ScaleX)
	{
		FSlicePart Part;
		Part.Source = Source;
		Part.Cuts = MoveTemp(Cuts);
		Part.Excludes = MoveTemp(Excludes);
		Part.Shift = Shift;
		Part.bTurn = true;
		Part.ScaleX = ScaleX;
		return Part;
	}

	/** A part of the vanilla gantry's +Y half, not turned: the half that continues a Turned one (see FarGantryRecipe). */
	FSlicePart Unturned(const int32 Source, TArray<FSliceCut> Cuts, TArray<FSliceBox> Excludes, const FVector3f Shift, const float ScaleX)
	{
		FSlicePart Part = Turned(Source, MoveTemp(Cuts), MoveTemp(Excludes), Shift, ScaleX);
		Part.bTurn = false;
		return Part;
	}

	FSliceRecipe GantryRecipe(const TCHAR* Name, const EStyle Style, const bool bCargo)
	{
		FSliceRecipe Recipe;
		Recipe.Name = Name;
		const float Tip = bCargo ? CutTipC : CutTipS;
		const float ShiftZ = bCargo ? -KitZC : 0.f;
		const int32 Source = SourceOf(Style);
		if (Style == EStyle::Station && bCargo)
		{
			// Cargo bases: the column centred (the top ports' lifts stand on either side of it), the top as everywhere.
			Recipe.Parts.Add(Turned(Source, { { 1, false, Tip }, { 2, true, CargoTop }, { 2, false, 1300.f } }, GantryExcludes(Style), FVector3f(StationColumnX, TowerY, ShiftZ), StationFitX));
			Recipe.Parts.Add(Turned(Source, { { 1, false, Tip }, { 2, true, 1300.f } }, GantryExcludes(Style), FVector3f(StationCentreX, TowerY, ShiftZ), StationFitX));
		}
		else if (bCargo)
		{
			// Crane gantry: nothing to leave out above the cargo box top (the catwalk is on the other tower).
			FSlicePart& Part = Recipe.Parts.AddDefaulted_GetRef();
			Part.Source = Source;
			Part.Cuts = { { 1, true, 0.f }, { 2, true, CargoTop } };
			Part.Shift = FVector3f(-BeamAxisX, CraneShiftY, ShiftZ);
		}
		else
		{
			Recipe.Parts.Add(Turned(Source, { { 1, false, Tip } }, GantryExcludes(Style), FVector3f(CentreXOf(Style), TowerY, ShiftZ), FitXOf(Style)));
		}
		if (Style == EStyle::Station || !bCargo)
		{
			for (FSlicePart& Part : Recipe.Parts)
			{
				Part.Carves.Add(CatwalkBox());
				Part.DropInside.Add(LadderFootBox(Style));
			}
		}
		return Recipe;
	}

	/**
	 * The station gantry's other half, for one gantry of a back-to-back pair (AOSStationPiece::UpdateHalf). The station's
	 * roof is lopsided along the track (awning and raised box), so two copies of one half, turned against each other, met
	 * 25 cm apart on average and over 1 m at worst. Vanilla's +Y half, not turned, continues the turned -Y half: the two
	 * are one mesh (about 1 cm apart at the join, on every mix of base kinds). Its tower
	 * stands as far to the other side of the middle (X -24..567, not -567..24). On cargo bases only what is above the
	 * column changes: the column is centred there already. What a gantry leaves out is the same in both halves (measured),
	 * mirrored in Y.
	 */
	FSliceRecipe FarGantryRecipe(const TCHAR* Name, const bool bCargo)
	{
		FSliceRecipe Recipe = GantryRecipe(Name, EStyle::Station, bCargo);
		const float Tip = bCargo ? CutTipC : CutTipS;
		const float ShiftZ = bCargo ? -KitZC : 0.f;
		TArray<FSliceBox> Excludes = GantryExcludes(EStyle::Station);
		for (FSliceBox& Box : Excludes)
		{
			Box = MirrorY(Box);
		}
		TArray<FSliceCut> Cuts = { { 1, true, -Tip } };
		if (bCargo)
		{
			Cuts.Add({ 2, true, 1300.f });
		}
		// The last part is the one above the column (cargo) or the whole gantry.
		Recipe.Parts.Last() = Unturned(SrcStation, MoveTemp(Cuts), MoveTemp(Excludes), FVector3f(StationCentreX, -TowerY, ShiftZ), StationFitX);
		Recipe.Parts.Last().Carves.Add(MirrorY(CatwalkBox()));
		Recipe.Parts.Last().DropInside.Add(MirrorY(LadderFootBox(EStyle::Station)));
		return Recipe;
	}

	/** Middle span: the next 8 m of the same beam (vanilla Y -4..796); origin on the middle slot, +Y toward the gantry. */
	FSliceRecipe SpanRecipe(const TCHAR* Name, const EStyle Style)
	{
		FSliceRecipe Recipe;
		Recipe.Name = Name;
		TArray<FSliceBox> Excludes;
		if (Style == EStyle::Station)
		{
			Excludes.Add(MakeBox(-Big, Big, -Big, Big, -Big, 1755.f));   // the name sign and its cable
		}
		Recipe.Parts.Add(Turned(SourceOf(Style), { { 1, true, -4.f }, { 1, false, 796.f }, { 2, true, 1300.f } }, MoveTemp(Excludes),
			FVector3f(CentreXOf(Style), -396.f, -MiddleZ), FitXOf(Style)));
		return Recipe;
	}

	/** Beam end (shown by a gantry while nothing continues its beam): the vanilla +Y end, turned like the gantry so its
	 * sides match, without the tower under it. Same frame as a span.
	 * The station's top has an awning on one side (vanilla Y -640..640), with a raised box on its middle (Y -364..388). Its
	 * end starts inside the awning; starting it past the awning (Y 700, before 0.1) left the gantry's awning cut open,
	 * plates in mid-air. The box is closed by its own end wall, moved to the tip. The tower
	 * is cut off at Z 1700, not left out by a box: that keeps whole triangles, which hung down as spikes. */
	FSliceRecipe CapRecipe(const TCHAR* Name, const EStyle Style)
	{
		FSliceRecipe Recipe;
		Recipe.Name = Name;
		if (Style == EStyle::Station)
		{
			// Shift Y: the part's first vanilla Y lands on the gantry's tip (-400 before the turn).
			Recipe.Parts.Add(Turned(SrcStation, { { 1, true, 550.f }, { 1, false, 1250.f }, { 2, true, 1300.f } },
				{ MakeBox(-Big, Big, -Big, 1250.f, 1300.f, 1755.f) }, FVector3f(StationCentreX, -950.f, -MiddleZ), StationFitX));
			Recipe.Parts.Add(Turned(SrcStation, { { 1, true, 1250.f }, { 2, true, 1700.f } }, {}, FVector3f(StationCentreX, -950.f, -MiddleZ), StationFitX));
			Recipe.Parts.Add(Turned(SrcStation, { { 1, true, 300.f }, { 1, false, 392.f }, { 0, false, -485.f }, { 2, true, 1800.f } }, {},
				FVector3f(StationCentreX, -700.f, -MiddleZ), StationFitX));
		}
		else
		{
			Recipe.Parts.Add(Turned(SourceOf(Style), { { 1, true, 1250.f }, { 2, true, 1600.f } }, {}, FVector3f(CentreXOf(Style), -1650.f, -MiddleZ), 1.f));
		}
		return Recipe;
	}

	/** The cargo catwalks' ladder from the ground, up the base's back wall at this X, on the crane's narrow catwalk also at
	 * the other end (create_assets.py BACK_LADDERS): the back railing leaves a gap of +-BackLadderGap over each, from post to
	 * post (vanilla X -661..-655 and -551..-545; 551..557 and 661..667). */
	constexpr float BackLadderX = -606.f;
	constexpr float BackLadderGap = 48.f;
	constexpr float BackRailShiftY = 1383.f;

	/** The stretches of the back railing between and beside the ladders' gaps (X from, to). */
	TArray<FVector2f> BackRailRuns(const bool bBothEnds)
	{
		TArray<FVector2f> Runs = { FVector2f(-800.f, BackLadderX - BackLadderGap) };
		if (bBothEnds)
		{
			Runs.Add(FVector2f(BackLadderX + BackLadderGap, -BackLadderX - BackLadderGap));
			Runs.Add(FVector2f(-BackLadderX + BackLadderGap, 800.f));
		}
		else
		{
			Runs.Add(FVector2f(BackLadderX + BackLadderGap, 800.f));
		}
		return Runs;
	}

	/** The cargo catwalks' back railing: the catwalk's railing (vanilla Y -931..-811, above its floor top Z 790.9: the
	 * floor under it is the main strip's, and a second copy z-fought), not turned, on the back edge (vanilla Y -811 lands on
	 * base Y 1295), in parts either side of the ladders' gaps. */
	void AddBackRail(FSliceRecipe& Recipe, const float ShiftZ, const bool bBothEnds)
	{
		for (const FVector2f& Run : BackRailRuns(bBothEnds))
		{
			FSlicePart& Rail = Recipe.Parts.AddDefaulted_GetRef();
			Rail.Source = SrcStation;
			Rail.Cuts = { { 1, true, -931.f }, { 1, false, -811.f }, { 2, true, 792.f }, { 2, false, 1450.f }, { 0, true, Run.X }, { 0, false, Run.Y } };
			Rail.Shift = FVector3f(0.f, BackRailShiftY, ShiftZ);
		}
	}

	/** The catwalk's floor top and its railing's collision (vanilla's own box: Y -877..-861, up to Z 896). */
	constexpr float FloorTop = 791.f, RailY0 = -877.f, RailY1 = -861.f, RailTop = 896.f;

	/** The front railing of a catwalk turned with this shift. */
	void AddRailBox(FSliceRecipe& Recipe, const float ShiftY, const float ShiftZ)
	{
		Recipe.OwnBoxes.Add(MakeBox(-800.f, 800.f, -(RailY1 + ShiftY), -(RailY0 + ShiftY), FloorTop + ShiftZ, RailTop + ShiftZ));
	}

	/** The back railing (AddBackRail), either side of the ladders' gaps. */
	void AddBackRailBoxes(FSliceRecipe& Recipe, const float ShiftZ, const bool bBothEnds)
	{
		for (const FVector2f& Run : BackRailRuns(bBothEnds))
		{
			Recipe.OwnBoxes.Add(MakeBox(Run.X, Run.Y, RailY0 + BackRailShiftY, RailY1 + BackRailShiftY, FloorTop + ShiftZ, RailTop + ShiftZ));
		}
	}

	/** Walkway: the tower's catwalk with its railing and, on station bases, ladder (station mesh) in the walkway's frame (its
	 * pivot is 3.72 m from the gantry's, toward the track). On cargo bases it is raised 6 m, over the container's path, and reaches out to
	 * the base's back wall (base Y 1009..1315, around the gantry's column), where the ladder from the ground arrives: two
	 * floor-only strips of the catwalk (vanilla Y -1131..-931 and -1131..-1025, inside its railing) and the back railing. */
	FSliceRecipe WalkwayRecipe(const TCHAR* Name, const bool bCargo)
	{
		FSliceRecipe Recipe;
		Recipe.Name = Name;
		const float ShiftZ = bCargo ? 600.f - KitZC : 0.f;
		// From the tower's edge: 7 cm further in, a slice of the tower's legs came along and stood beside the gantry's own.
		Recipe.Parts.Add(Turned(SrcStation, { { 1, true, CatwalkEdgeY }, { 1, false, -780.f }, { 2, true, 300.f }, { 2, false, 1450.f } }, {},
			FVector3f(0.f, TowerY - 372.f, ShiftZ), 1.f));
		if (bCargo)
		{
			Recipe.Parts.Add(Turned(SrcStation, { { 1, true, -1131.f }, { 1, false, -931.f }, { 2, true, 300.f }, { 2, false, 1450.f } }, {},
				FVector3f(0.f, TowerY - 372.f - 465.f, ShiftZ), 1.f));   // base Y 1115..1315
			Recipe.Parts.Add(Turned(SrcStation, { { 1, true, -1131.f }, { 1, false, -1025.f }, { 2, true, 300.f }, { 2, false, 1450.f } }, {},
				FVector3f(0.f, 739.f, ShiftZ), 1.f));                    // base Y 1009..1115
			AddBackRail(Recipe, ShiftZ, false);
			// No ladder here: vanilla's would end on the box's roof (the way up is the one at the back). Its hatch (the hole and
			// its rim, vanilla X 345..479, Y -1265..-1103) is cut out and filled with the same floor from beside it.
			const float X0 = 344.f, X1 = 480.f, From = -139.f, Y0 = -1270.f, Y1 = -1100.f, Z0 = 740.f, Z1 = 900.f;
			Recipe.Parts[0].DropInside.Add(MakeBox(370.f, 455.f, -1260.f, -1204.f, 85.f, 871.f));
			Recipe.Parts[0].Carves.Add(MakeBox(X0, X1, Y0, Y1, Z0, Z1));
			Recipe.Parts.Add(Turned(SrcStation, { { 0, true, X0 + From }, { 0, false, X1 + From }, { 1, true, Y0 }, { 1, false, Y1 }, { 2, true, Z0 }, { 2, false, Z1 } }, {},
				FVector3f(-From, TowerY - 372.f, ShiftZ), 1.f));
			Recipe.OwnBoxes.Add(MakeBox(-800.f, 800.f, -180.f, 592.f, 740.f + ShiftZ, FloorTop + ShiftZ));   // the floor
			AddRailBox(Recipe, TowerY - 372.f, ShiftZ);
			AddBackRailBoxes(Recipe, ShiftZ, false);
			return Recipe;
		}
		// The ladder's foot, down to the deck (LadderFootBox).
		Recipe.Parts.Add(Turned(SrcStation, { { 2, false, 300.f } }, {}, FVector3f(0.f, TowerY - 372.f, 0.f), 1.f));
		Recipe.Parts.Last().KeepInside.Add(LadderFootBox(EStyle::Station));
		// The catwalk floor, with the hatch the ladder comes up through (create_assets.py WALKWAY_LADDERS: the ladder box at
		// X -410, Y 211, its wall toward +Y; a climber's capsule is 40 cm). One solid box roofed the ladder over: the
		// climber's head hit it at U +280 beside the visible opening (dev89, with the backstop holding them on the line).
		const float FloorY1 = 284.f, FloorZ0 = 740.f, FloorZ1 = FloorTop;
		const float HatchX0 = -467.f, HatchX1 = -354.f, HatchY0 = 129.f;   // the vanilla catwalk's own opening (dev90 log)
		Recipe.OwnBoxes.Add(MakeBox(-800.f, HatchX0, -180.f, FloorY1, FloorZ0, FloorZ1));
		Recipe.OwnBoxes.Add(MakeBox(HatchX1, 800.f, -180.f, FloorY1, FloorZ0, FloorZ1));
		Recipe.OwnBoxes.Add(MakeBox(HatchX0, HatchX1, -180.f, HatchY0, FloorZ0, FloorZ1));
		AddRailBox(Recipe, TowerY - 372.f, ShiftZ);
		return Recipe;
	}

	/** The catwalk of the station gantry's other half (FarGantryRecipe): vanilla's +Y one, not turned, so Walkway_S mirrored
	 * along the track. Its ladder and hatch are at X +410, against that half's tower. */
	FSliceRecipe FarWalkwayRecipe(const TCHAR* Name)
	{
		FSliceRecipe Recipe = WalkwayRecipe(Name, false);
		Recipe.Parts.Reset();
		Recipe.Parts.Add(Unturned(SrcStation, { { 1, true, 780.f }, { 1, false, -CatwalkEdgeY }, { 2, true, 300.f }, { 2, false, 1450.f } }, {},
			FVector3f(0.f, 372.f - TowerY, 0.f), 1.f));
		Recipe.Parts.Add(Unturned(SrcStation, { { 2, false, 300.f } }, {}, FVector3f(0.f, 372.f - TowerY, 0.f), 1.f));
		Recipe.Parts.Last().KeepInside.Add(MirrorY(LadderFootBox(EStyle::Station)));
		for (FSliceBox& Box : Recipe.OwnBoxes)
		{
			Box = MakeBox(-Box.Max.X, -Box.Min.X, Box.Min.Y, Box.Max.Y, Box.Min.Z, Box.Max.Z);
		}
		return Recipe;
	}

	/** Narrow catwalk for a walkway on a crane gantry, whose crane runs through Walkway_C's front (base Y 543..1007, up to
	 * 1012): the catwalk's track-side 3.2 m (its railing and floor; vanilla Y -1131..-811) moved 4.65 m out, to base Y
	 * 995..1315 around the tower, and the back railing (with the gap over the ladder from the ground). Same pivot and
	 * height as Walkway_C. */
	FSliceRecipe CraneWalkwayRecipe(const TCHAR* Name)
	{
		FSliceRecipe Recipe;
		Recipe.Name = Name;
		const float ShiftZ = 600.f - KitZC;
		const TArray<FSliceCut> Height = { { 2, true, 300.f }, { 2, false, 1450.f } };
		TArray<FSliceCut> Strip = { { 1, true, -1131.f }, { 1, false, -811.f } };
		Strip.Append(Height);
		Recipe.Parts.Add(Turned(SrcStation, MoveTemp(Strip), {}, FVector3f(0.f, TowerY - 372.f - 465.f, ShiftZ), 1.f));
		AddBackRail(Recipe, ShiftZ, true);
		Recipe.OwnBoxes.Add(MakeBox(-800.f, 800.f, 272.f, 592.f, 740.f + ShiftZ, FloorTop + ShiftZ));   // the floor, base Y 995..1315
		AddRailBox(Recipe, TowerY - 372.f - 465.f, ShiftZ);
		AddBackRailBoxes(Recipe, ShiftZ, true);
		return Recipe;
	}

	/** The board of the vanilla station's name sign (hung under its gantry), origin in its middle (NameSignCentre); a station
	 * base shows it at a smaller scale on its deck. The screens on it are the game's own (OSBaseHooks.cpp). */
	FSliceRecipe NameSignRecipe(const TCHAR* Name)
	{
		FSliceRecipe Recipe;
		Recipe.Name = Name;
		FSlicePart& Part = Recipe.Parts.AddDefaulted_GetRef();
		Part.Source = SrcStation;
		Part.KeepInside.Add(MakeBox(-395.f, -340.f, -575.f, 575.f, 1450.f, 1637.f));   // the board: X -389..-345, Y +-572, Z 1452..1636
		Part.Shift = FVector3f(-OpenStations::NameSignCentre);
		Recipe.OwnBoxes.Add(MakeBox(-22.f, 22.f, -572.f, 572.f, -92.f, 92.f));
		return Recipe;
	}

	/** The dark back panel of vanilla's belt port housing alone (Y -100.5, X +-98, Z 78..273; the output's is the same), moved to
	 * Y 0: closes the belt housings on the over/under-track side bases just in front of the wall behind them (port_frames in
	 * Tools/create_assets.py). */
	FSliceRecipe PortBackRecipe(const TCHAR* Name)
	{
		FSliceRecipe Recipe;
		Recipe.Name = Name;
		FSlicePart& Part = Recipe.Parts.AddDefaulted_GetRef();
		Part.Source = SrcBeltPort;
		Part.KeepInside.Add(MakeBox(-110.f, 110.f, -102.f, -99.f, 50.f, 290.f));
		Part.Shift = FVector3f(0.f, 100.5f, 0.f);
		Recipe.OwnBoxes.Add(MakeBox(-98.f, 98.f, -1.f, 1.f, 78.f, 273.f));
		return Recipe;
	}

	/** The vanilla cargo platforms' four side ports (vanilla frame): each housing is a set of closed parts of its own in front of
	 * a finished wall (Y 1595.8), measured X +-171..429, Z 30..290 and 430..689, Y 1539..1714. The box takes the wall's ribs
	 * between the housings too (AddBlankWallRibs puts them back, all the way down). */
	TArray<FSliceBox> SidePortBoxes()
	{
		return { MakeBox(-430.f, -170.f, 1530.f, 1716.f, 29.f, 690.5f), MakeBox(170.f, 430.f, 1530.f, 1716.f, 29.f, 690.5f) };
	}

	/** The ribs under the pipes at the top of the wall, on one side (Side -1 or 1: X +-247..353, Y 1600.4..1611.6): vanilla's run
	 * only between the upper and lower port (Z RibZ0..RibZ1). Without ports, copies of that piece end to end, from the wall's
	 * foot (Z 100) up into the pipes (their ends show at Z 678). */
	void AddBlankWallRibs(FSliceRecipe& Recipe, const float Side, const float RibZ0, const float RibZ1)
	{
		constexpr float Foot = 100.f, Pipes = 680.f;
		for (float Bottom = Foot; Bottom < Pipes; Bottom += RibZ1 - RibZ0)
		{
			FSlicePart Part;
			Part.Source = Recipe.Parts[0].Source;
			Part.KeepInside.Add(MakeBox(Side > 0.f ? 246.f : -354.f, Side > 0.f ? 354.f : -246.f, 1599.f, 1612.5f, RibZ0 - 1.f, RibZ1 + 1.f));
			Part.Shift = Recipe.Parts[0].Shift + FVector3f(0.f, 0.f, Bottom - RibZ0);
			if (Bottom + RibZ1 - RibZ0 > Pipes)
			{
				Part.Cuts.Add({ 2, false, Pipes - (Bottom - RibZ0) });
			}
			Recipe.Parts.Add(MoveTemp(Part));
		}
	}

	const TArray<FSliceRecipe>& Recipes()
	{
		static const TArray<FSliceRecipe> List = []
		{
			TArray<FSliceRecipe> Out;
			// Decks: the outer strip of each vanilla platform. All shifted by the same 400: the vanilla platforms' edges are the
			// same profile, so decks of any two kinds meet flush (the station's was shifted 385, a 15 cm step at the joint).
			auto Deck = [&Out](const TCHAR* Name, const int32 Source, TArray<FSliceCut> Cuts, const float ShiftY, const bool bMirror) -> FSliceRecipe&
			{
				FSliceRecipe Recipe;
				Recipe.Name = Name;
				FSlicePart Part;
				Part.Source = Source;
				Part.Cuts = MoveTemp(Cuts);
				Part.Shift = FVector3f(0.f, ShiftY, 0.f);
				Part.bMirrorY = bMirror;
				Recipe.Parts.Add(MoveTemp(Part));
				return Out.Add_GetRef(MoveTemp(Recipe));
			};
			Deck(TEXT("Deck_Station"), SrcEmpty, { { 1, true, 800.f }, { 1, false, 1714.f } }, -400.f, false);
			Deck(TEXT("Deck_StationRight"), SrcEmpty, { { 1, true, 800.f }, { 1, false, 1714.f } }, -400.f, true);
			// Cargo decks: vanilla's own boxes cover their outer wall (deck Y 1194.5; the visible wall 1168..1204) and its ports.
			// Never fill the wall out to the ports' rims (Y 1300): that made an invisible wall 1 m off the real one.
			// Blank: the same platform without side ports, for the bases with ports below or above.
			for (const bool bBlank : { false, true })
			{
				const TArray<FSliceCut> Cuts = { { 1, true, 800.f }, { 2, false, CargoTop }, { 1, false, 1714.f } };
				for (int32 Kind = 0; Kind < 2; ++Kind)
				{
					const bool bFluid = Kind == 1;
					FSliceRecipe& Recipe = Deck(bFluid ? (bBlank ? TEXT("Deck_FluidBlank") : TEXT("Deck_Fluid")) : (bBlank ? TEXT("Deck_FreightBlank") : TEXT("Deck_Freight")),
						bFluid ? SrcFluid : SrcFreight, Cuts, -400.f, false);
					if (bBlank)
					{
						Recipe.Parts[0].DropInside = SidePortBoxes();
						AddBlankWallRibs(Recipe, -1.f, bFluid ? 236.7f : 289.9f, bFluid ? 484.3f : 430.3f);
						AddBlankWallRibs(Recipe, 1.f, bFluid ? 240.1f : 289.9f, bFluid ? 484.3f : 430.3f);
					}
				}
			}
			Out.Add(GantryRecipe(TEXT("Gantry_Station_S"), EStyle::Station, false));
			Out.Add(GantryRecipe(TEXT("Gantry_Station_C"), EStyle::Station, true));
			Out.Add(FarGantryRecipe(TEXT("Gantry_Station_S_Far"), false));
			Out.Add(FarGantryRecipe(TEXT("Gantry_Station_C_Far"), true));
			Out.Add(GantryRecipe(TEXT("Gantry_Freight_S"), EStyle::Freight, false));
			Out.Add(GantryRecipe(TEXT("Gantry_Freight_C"), EStyle::Freight, true));
			Out.Add(GantryRecipe(TEXT("Gantry_Fluid_S"), EStyle::Fluid, false));
			Out.Add(GantryRecipe(TEXT("Gantry_Fluid_C"), EStyle::Fluid, true));
			Out.Add(SpanRecipe(TEXT("Span_Station"), EStyle::Station));
			Out.Add(SpanRecipe(TEXT("Span_Freight"), EStyle::Freight));
			Out.Add(SpanRecipe(TEXT("Span_Fluid"), EStyle::Fluid));
			Out.Add(CapRecipe(TEXT("BeamEnd_Station"), EStyle::Station));
			Out.Add(CapRecipe(TEXT("BeamEnd_Freight"), EStyle::Freight));
			Out.Add(CapRecipe(TEXT("BeamEnd_Fluid"), EStyle::Fluid));
			Out.Add(WalkwayRecipe(TEXT("Walkway_S"), false));
			Out.Add(WalkwayRecipe(TEXT("Walkway_C"), true));
			Out.Add(FarWalkwayRecipe(TEXT("Walkway_F")));
			Out.Add(CraneWalkwayRecipe(TEXT("Walkway_K")));
			Out.Add(NameSignRecipe(TEXT("NameSign")));
			Out.Add(PortBackRecipe(TEXT("PortBack")));
			return Out;
		}();
		return List;
	}

	// ---- The cargo loader (UOSCargoSlideComponent): visual only ----

	/** A cargo base's container box with a doorway in its track side, X -726..726 and base Z 303..876, cut back to BackY
	 * (the fluid box's front curves in), and without its recessed roof panel: the lifted tank's hatch needs the height, so
	 * the loader adds a flush one. Cut by planes, not by dropping triangles, so the doorway's edges are clean. Box frame =
	 * base - (0, 711, 860). */
	FSliceRecipe LoaderBoxRecipe(const TCHAR* Name, const int32 Source, const float BackY)
	{
		constexpr float X = 726.f, Z0 = 303.f - 860.f, Z1 = 876.f - 860.f;
		FSliceRecipe Recipe;
		Recipe.Name = Name;
		const TArray<TArray<FSliceCut>> Around = {
			{ { 2, true, Z1 } },
			{ { 2, false, Z0 } },
			{ { 2, true, Z0 }, { 2, false, Z1 }, { 0, false, -X } },
			{ { 2, true, Z0 }, { 2, false, Z1 }, { 0, true, X } },
			{ { 2, true, Z0 }, { 2, false, Z1 }, { 0, true, -X }, { 0, false, X }, { 1, true, BackY - 711.f } },
		};
		for (const TArray<FSliceCut>& Cuts : Around)
		{
			FSlicePart& Part = Recipe.Parts.AddDefaulted_GetRef();
			Part.Source = Source;
			Part.Cuts = Cuts;
			Part.DropInside.Add(MakeBox(-760.f, 760.f, -290.f, 295.f, -33.f, -27.f));
		}
		return Recipe;
	}

	/** One part: the triangles wholly inside Keep (or not inside Drop), cut and moved. */
	FSliceRecipe LoaderPartRecipe(const TCHAR* Name, const int32 Source, TArray<FSliceBox> Keep, TArray<FSliceBox> Drop, TArray<FSliceCut> Cuts, const FVector3f Shift)
	{
		FSliceRecipe Recipe;
		Recipe.Name = Name;
		FSlicePart& Part = Recipe.Parts.AddDefaulted_GetRef();
		Part.Source = Source;
		Part.KeepInside = MoveTemp(Keep);
		Part.DropInside = MoveTemp(Drop);
		Part.Cuts = MoveTemp(Cuts);
		Part.Shift = Shift;
		return Recipe;
	}

	/** The freight car's four stakes on one side (car frame; measured X 205..237 and 455..487, |Y| 202..246, Z 282..472). */
	TArray<FSliceBox> CarStakeBoxes(const float Side)
	{
		TArray<FSliceBox> Out;
		for (const float X : { -471.f, -221.f, 221.f, 471.f })
		{
			Out.Add(MakeBox(X - 18.f, X + 18.f, Side > 0.f ? 200.f : -248.f, Side > 0.f ? 248.f : -200.f, 281.f, 480.f));
		}
		return Out;
	}

	using OpenStations::RuntimeSlice::ELoaderMesh;

	TArray<TPair<ELoaderMesh, FSliceRecipe>> LoaderRecipes()
	{
		const FSliceBox CraneLid = MakeBox(-730.f, 730.f, 855.f, 1366.f, 828.f, 872.f);
		const FSliceBox CraneClaw = MakeBox(384.f, 449.f, -292.f, -230.f, 1238.f, 1425.f);
		TArray<FSliceBox> BothSides = CarStakeBoxes(1.f);
		BothSides.Append(CarStakeBoxes(-1.f));
		TArray<TPair<ELoaderMesh, FSliceRecipe>> Out;
		Out.Emplace(ELoaderMesh::FreightBox, LoaderBoxRecipe(TEXT("Loader_FreightBox"), SrcFreightBox, 470.f));
		Out.Emplace(ELoaderMesh::FluidBox, LoaderBoxRecipe(TEXT("Loader_FluidBox"), SrcFluidBox, 600.f));
		Out.Emplace(ELoaderMesh::Lid, LoaderPartRecipe(TEXT("Loader_Lid"), SrcCrane, { CraneLid }, {}, {}, FVector3f(0.f, -1110.5f, -833.f)));
		// One whole plank of it (Y 960.4..1010.4), a closed box: cut anywhere else it's a hollow shell one can see through.
		Out.Emplace(ELoaderMesh::Slat, LoaderPartRecipe(TEXT("Loader_Slat"), SrcCrane, { CraneLid }, {}, { { 1, true, 960.3f }, { 1, false, 1010.5f } }, FVector3f(0.f, -960.4f, -833.f)));
		Out.Emplace(ELoaderMesh::Claw, LoaderPartRecipe(TEXT("Loader_Claw"), SrcCrane, { CraneClaw }, {}, {}, FVector3f(-416.5f, 262.f, -1410.f)));
		Out.Emplace(ELoaderMesh::CarStakesRight, LoaderPartRecipe(TEXT("Loader_CarStakesRight"), SrcCar, CarStakeBoxes(1.f), {}, {}, FVector3f(0.f, 0.f, -282.f)));
		Out.Emplace(ELoaderMesh::CarStakesLeft, LoaderPartRecipe(TEXT("Loader_CarStakesLeft"), SrcCar, CarStakeBoxes(-1.f), {}, {}, FVector3f(0.f, 0.f, -282.f)));
		// The over-track bases' box: the container is hoisted up through its bottom, so its ribbed floor goes (110 triangles,
		// box frame X -729..737, Y -261..289, Z -556..-552, measured; the end walls' brackets beside it stay), and so does the
		// recessed roof panel (as in LoaderBoxRecipe): a lifted tank's dome reaches above it. The loader adds a flush lid.
		// The freight box on fluid bases too: the fluid box's front curves in to 3.9 m wide at the bottom, narrower than a tank.
		Out.Emplace(ELoaderMesh::OverBox, LoaderPartRecipe(TEXT("Loader_OverBox"), SrcFreightBox, {},
			{ MakeBox(-735.f, 740.f, -263.f, 291.f, -557.f, -551.f), MakeBox(-760.f, 760.f, -290.f, 295.f, -33.f, -27.f) }, {}, FVector3f::ZeroVector));
		// The loaders' car: the car without its stakes or couplers. The couplers are apart because a car's animation slides
		// them along it (OSCargoSlideComponent.cpp, MeasureCouplers): whole for the side loader; for the under-track lift the
		// head on its own, its origin on the pivot it swings and retracts about, and the drawbar. Heads measured on the car
		// (car frame): X +-740.8..814.3, |Y| <= 36.9, Z 214..261 (the stake tops at 472 put the car frame 29.3 below the
		// exports this came from); the car body ends at 754.
		const FSliceBox CouplerFront = MakeBox(738.f, 822.f, -42.f, 42.f, 205.f, 270.f);
		const FSliceBox CouplerBack = MakeBox(-822.f, -738.f, -42.f, 42.f, 205.f, 270.f);
		// The drawbar, measured: X +-681.3..743.7, |Y| <= 20.3, Z 220.5..254.9. It runs through a plate (X 675..727) whose
		// triangles all reach |Y| 32, so this narrow box leaves the plate on the frame.
		const FSliceBox DrawbarFront = MakeBox(680.f, 746.f, -21.5f, 21.5f, 219.f, 256.f);
		const FSliceBox DrawbarBack = MakeBox(-746.f, -680.f, -21.5f, 21.5f, 219.f, 256.f);
		TArray<FSliceBox> FrameDrops = BothSides;
		FrameDrops.Append({ CouplerFront, CouplerBack, DrawbarFront, DrawbarBack });
		Out.Emplace(ELoaderMesh::CarWholeCouplerFront, LoaderPartRecipe(TEXT("Loader_CarWholeCouplerFront"), SrcCar, { CouplerFront, DrawbarFront }, {}, {}, FVector3f::ZeroVector));
		Out.Emplace(ELoaderMesh::CarWholeCouplerBack, LoaderPartRecipe(TEXT("Loader_CarWholeCouplerBack"), SrcCar, { CouplerBack, DrawbarBack }, {}, {}, FVector3f::ZeroVector));
		Out.Emplace(ELoaderMesh::CarDrawbarFront, LoaderPartRecipe(TEXT("Loader_CarDrawbarFront"), SrcCar, { DrawbarFront }, { CouplerFront }, {}, FVector3f::ZeroVector));
		Out.Emplace(ELoaderMesh::CarDrawbarBack, LoaderPartRecipe(TEXT("Loader_CarDrawbarBack"), SrcCar, { DrawbarBack }, { CouplerBack }, {}, FVector3f::ZeroVector));
		Out.Emplace(ELoaderMesh::CarFrame, LoaderPartRecipe(TEXT("Loader_CarFrame"), SrcCar, {}, FrameDrops, {}, FVector3f::ZeroVector));
		// The knuckle: the hook on the head's +X end, +Y side (front coupler, top view: X 783..814, Y -8.5..26), turning on its
		// pin at X 800, Y 18 (the small square post in the plot); the back coupler's is the same turned about Z. Split by whole
		// triangles (all corners inside: the knuckle; any outside: the head), so the two pieces leave no gap between them.
		const FSliceBox KnuckleFront = MakeBox(783.f, 822.f, -8.5f, 42.f, 205.f, 270.f);
		const FSliceBox KnuckleBack = MakeBox(-822.f, -783.f, -42.f, 8.5f, 205.f, 270.f);
		Out.Emplace(ELoaderMesh::CarCouplerFront, LoaderPartRecipe(TEXT("Loader_CarCouplerFront"), SrcCar, { CouplerFront }, { KnuckleFront }, {}, FVector3f(-750.f, 0.f, -237.f)));
		Out.Emplace(ELoaderMesh::CarCouplerBack, LoaderPartRecipe(TEXT("Loader_CarCouplerBack"), SrcCar, { CouplerBack }, { KnuckleBack }, {}, FVector3f(750.f, 0.f, -237.f)));
		Out.Emplace(ELoaderMesh::CarKnuckleFront, LoaderPartRecipe(TEXT("Loader_CarKnuckleFront"), SrcCar, { KnuckleFront }, {}, {}, FVector3f(-800.f, -18.f, -237.f)));
		Out.Emplace(ELoaderMesh::CarKnuckleBack, LoaderPartRecipe(TEXT("Loader_CarKnuckleBack"), SrcCar, { KnuckleBack }, {}, {}, FVector3f(800.f, 18.f, -237.f)));
		return Out;
	}

	constexpr int32 MaxUVs = 4;

	struct FCapturedLOD
	{
		TArray<FVector3f> Positions;
		TArray<FVector3f> TangentX;
		TArray<FVector4f> TangentZ;   // W: binormal sign
		TArray<FVector2f> UVs;        // NumUVs per vertex
		int32 NumUVs = 0;
		TArray<FColor> Colors;        // empty when the LOD has none
		TArray<uint32> Indices;
		struct FSection { int32 MaterialIndex; uint32 FirstIndex; uint32 NumTriangles; };
		TArray<FSection> Sections;
		float ScreenSize = 0.f;
		FString Missing;              // why this LOD has no data (empty when it has)
	};

	struct FCapture
	{
		bool bSeen = false;
		bool bHadRenderData = false;
		float BoundsRadius = 0.f;   // the source's bounding sphere: LOD screen sizes are measured against it
		TArray<FCapturedLOD> LODs;
		double CopyMs = 0.0;
		uint32 ThreadId = 0;
		bool bGameThread = false;
		bool bAsyncLoadingThread = false;
		uint64 Bytes = 0;
	};

	// Written on the game thread before GArmed is set (release) and only read while it is set (acquire).
	std::atomic<bool> GArmed{ false };
	FName GCopyNames[NumSources];
	// Filled on whichever thread serializes the copies; read on the game thread after FlushAsyncLoading.
	FCriticalSection GCaptureLock;
	FCapture GCaptures[NumSources];
	// Hook cost: calls that didn't capture (the filter every other mesh load pays) and their cycles.
	std::atomic<uint64> GHookCalls{ 0 };
	std::atomic<uint64> GHookCycles{ 0 };
	std::atomic<uint64> GHookCaptures{ 0 };

	// Game thread only.
	int32 GRebuilt = 0;
	TWeakObjectPtr<UPackage> GCopyPackages[NumSources];
	TWeakObjectPtr<UStaticMesh> GCopyMeshes[NumSources];
	int32 GLoadResults[NumSources] = { -1, -1, -1, -1, -1, -1, -1, -1, -1 };   // EAsyncLoadingResult (4: succeeded)
	UStaticMesh* GLoaderMeshes[int32(ELoaderMesh::Count)] = {};   // rooted

	double Mb(uint64 Bytes) { return double(Bytes) / (1024.0 * 1024.0); }

	void CaptureFrom(UStaticMesh* Mesh, int32 Source)
	{
		const double Start = FPlatformTime::Seconds();
		FCapture Capture;
		Capture.bSeen = true;
		Capture.ThreadId = FPlatformTLS::GetCurrentThreadId();
		Capture.bGameThread = IsInGameThread();
		Capture.bAsyncLoadingThread = IsInAsyncLoadingThread();
		const FStaticMeshRenderData* RenderData = Mesh->GetRenderData();
		Capture.bHadRenderData = RenderData != nullptr;
		if (RenderData)
		{
			Capture.BoundsRadius = RenderData->Bounds.SphereRadius;
			for (int32 LODIndex = 0; LODIndex < RenderData->LODResources.Num(); ++LODIndex)
			{
				const FStaticMeshLODResources& LOD = RenderData->LODResources[LODIndex];
				FCapturedLOD& Out = Capture.LODs.AddDefaulted_GetRef();
				Out.ScreenSize = RenderData->ScreenSize[LODIndex].Default;
				const FPositionVertexBuffer& Positions = LOD.VertexBuffers.PositionVertexBuffer;
				const FStaticMeshVertexBuffer& Vertices = LOD.VertexBuffers.StaticMeshVertexBuffer;
				const FColorVertexBuffer& Colors = LOD.VertexBuffers.ColorVertexBuffer;
				const uint32 NumVertices = Positions.GetNumVertices();
				if (NumVertices == 0 || !Positions.GetVertexData() || !Vertices.GetTangentData() || !Vertices.GetTexCoordData()
					|| Vertices.GetNumVertices() != NumVertices || LOD.IndexBuffer.GetIndexDataSize() == 0)
				{
					Out.Missing = FString::Printf(TEXT("no CPU data (vertices %u, positions %s, tangents %s, UVs %s, index bytes %d)"), NumVertices,
						Positions.GetVertexData() ? TEXT("yes") : TEXT("no"), Vertices.GetTangentData() ? TEXT("yes") : TEXT("no"),
						Vertices.GetTexCoordData() ? TEXT("yes") : TEXT("no"), LOD.IndexBuffer.GetIndexDataSize());
					continue;
				}
				Out.NumUVs = FMath::Min<int32>(Vertices.GetNumTexCoords(), MaxUVs);
				Out.Positions.SetNumUninitialized(NumVertices);
				Out.TangentX.SetNumUninitialized(NumVertices);
				Out.TangentZ.SetNumUninitialized(NumVertices);
				Out.UVs.SetNumUninitialized(NumVertices * Out.NumUVs);
				for (uint32 V = 0; V < NumVertices; ++V)
				{
					Out.Positions[V] = Positions.VertexPosition(V);
					Out.TangentX[V] = FVector3f(Vertices.VertexTangentX(V));
					Out.TangentZ[V] = Vertices.VertexTangentZ(V);
					for (int32 Channel = 0; Channel < Out.NumUVs; ++Channel)
					{
						Out.UVs[V * Out.NumUVs + Channel] = Vertices.GetVertexUV(V, Channel);
					}
				}
				if (Colors.GetNumVertices() == NumVertices && Colors.GetVertexData())
				{
					Out.Colors.SetNumUninitialized(NumVertices);
					for (uint32 V = 0; V < NumVertices; ++V)
					{
						Out.Colors[V] = Colors.VertexColor(V);
					}
				}
				LOD.IndexBuffer.GetCopy(Out.Indices);
				for (const FStaticMeshSection& Section : LOD.Sections)
				{
					Out.Sections.Add({ Section.MaterialIndex, Section.FirstIndex, Section.NumTriangles });
				}
				Capture.Bytes += Out.Positions.GetAllocatedSize() + Out.TangentX.GetAllocatedSize() + Out.TangentZ.GetAllocatedSize()
					+ Out.UVs.GetAllocatedSize() + Out.Colors.GetAllocatedSize() + Out.Indices.GetAllocatedSize();
			}
		}
		Capture.CopyMs = (FPlatformTime::Seconds() - Start) * 1000.0;
		FScopeLock Lock(&GCaptureLock);
		GCaptures[Source] = MoveTemp(Capture);
	}

	/** After every UStaticMesh::Serialize: one atomic load unless the capture is armed (only during the startup flush). */
	void OnMeshSerialized(UStaticMesh* Mesh, FArchive& Ar)
	{
		const uint64 Start = FPlatformTime::Cycles64();
		if (GArmed.load(std::memory_order_acquire) && Ar.IsLoading())
		{
			const FName Package = Mesh->GetPackage()->GetFName();
			for (int32 Source = 0; Source < NumSources; ++Source)
			{
				if (Package == GCopyNames[Source])
				{
					CaptureFrom(Mesh, Source);
					GHookCaptures.fetch_add(1, std::memory_order_relaxed);
					return;
				}
			}
		}
		GHookCalls.fetch_add(1, std::memory_order_relaxed);
		GHookCycles.fetch_add(FPlatformTime::Cycles64() - Start, std::memory_order_relaxed);
	}

	// ---- Collision: the vanilla mesh's simple boxes, cut like the visible parts ----

	struct FBoxStats
	{
		int32 Vanilla = 0, Kept = 0, Clipped = 0, Straddling = 0, Dropped = 0;
		double MaxOverhang = 0.0;
	};

	/** The station's roof has one convex shape besides its boxes (its rounded corners, vanilla X -699..-244, Z 1768..1917);
	 * a convex would have to be cooked, so four strips stand in for it (at most 1.5 m off its rounded edge). */
	void AddStationRoofStrips(TArray<FKBoxElem>& Boxes)
	{
		constexpr float Z0 = 1767.6f, Z1 = 1917.f;
		for (const FSliceBox& Strip : { MakeBox(-699.f, -608.f, -870.f, 909.f, Z0, Z1), MakeBox(-608.f, -517.f, -1096.f, 1119.f, Z0, Z1),
			MakeBox(-517.f, -380.f, -1270.f, 1289.f, Z0, Z1), MakeBox(-380.f, -243.75f, -1393.f, 1418.f, Z0, Z1) })
		{
			const FVector3f Size = Strip.Max - Strip.Min;
			Boxes.Emplace_GetRef(Size.X, Size.Y, Size.Z).Center = FVector((Strip.Min + Strip.Max) * 0.5f);
		}
	}

	enum class EBoxCut : uint8 { Whole, Clipped, Straddling, Dropped };

	/** One cut plane through a (rotated) box. */
	EBoxCut CutBox(FKBoxElem& Box, const FSliceCut& Cut, FBoxStats& Stats)
	{
		constexpr double Tolerance = 0.5;
		const FQuat Rotation = Box.Rotation.Quaternion();
		const FVector Axes[3] = { Rotation.GetAxisX(), Rotation.GetAxisY(), Rotation.GetAxisZ() };
		const double Half[3] = { Box.X * 0.5, Box.Y * 0.5, Box.Z * 0.5 };
		double Components[3];
		double Reach = 0.0;
		int32 Aligned = INDEX_NONE;
		for (int32 K = 0; K < 3; ++K)
		{
			Components[K] = FMath::Abs(Axes[K][Cut.Axis]);
			Reach += Components[K] * Half[K];
			if (Components[K] > 0.99)   // within ~8 degrees
			{
				Aligned = K;
			}
		}
		const double Lo = Box.Center[Cut.Axis] - Reach;
		const double Hi = Box.Center[Cut.Axis] + Reach;
		if (Cut.bKeepAbove ? Lo >= Cut.Value - Tolerance : Hi <= Cut.Value + Tolerance)
		{
			return EBoxCut::Whole;
		}
		if (Cut.bKeepAbove ? Hi <= Cut.Value + Tolerance : Lo >= Cut.Value - Tolerance)
		{
			return EBoxCut::Dropped;
		}
		if (Aligned != INDEX_NONE)
		{
			// Shrink the box along its (nearly) aligned axis so it ends on the plane, moving its centre along that
			// axis, so a slightly tilted box (vanilla wall panels, ~5 degrees) keeps its line. The other axes' reach
			// stays within the new extent.
			const double NewLo = Cut.bKeepAbove ? Cut.Value : Lo;
			const double NewHi = Cut.bKeepAbove ? Hi : Cut.Value;
			const double Others = Reach - Components[Aligned] * Half[Aligned];
			const double NewHalf = ((NewHi - NewLo) * 0.5 - Others) / Components[Aligned];
			if (NewHalf <= 1.0)
			{
				return EBoxCut::Dropped;
			}
			const double Travel = ((NewLo + NewHi) * 0.5 - Box.Center[Cut.Axis]) / Axes[Aligned][Cut.Axis];
			Box.Center += Axes[Aligned] * Travel;
			(Aligned == 0 ? Box.X : Aligned == 1 ? Box.Y : Box.Z) = float(NewHalf * 2.0);
			return EBoxCut::Clipped;
		}
		// A diagonal box (vanilla corner braces): can't be cut as a box; keep it only if it is mostly on our side.
		if (Cut.bKeepAbove ? Box.Center[Cut.Axis] < Cut.Value : Box.Center[Cut.Axis] > Cut.Value)
		{
			return EBoxCut::Dropped;
		}
		Stats.MaxOverhang = FMath::Max(Stats.MaxOverhang, Cut.bKeepAbove ? Cut.Value - Lo : Hi - Cut.Value);
		return EBoxCut::Straddling;
	}

	/** What an exclude or carve box leaves of a collision box: nothing if it holds the box's centre; else, if they overlap,
	 * the box is cut back at the face that costs it least. */
	EBoxCut CarveBox(FKBoxElem& Box, const FSliceBox& Carve, FBoxStats& Stats)
	{
		if (Carve.Contains(FVector3f(Box.Center)))
		{
			return EBoxCut::Dropped;
		}
		constexpr double Tolerance = 0.5;
		const FBox Bounds = Box.CalcAABB(FTransform::Identity, 1.f);
		FSliceCut Best{ INDEX_NONE, false, 0.f };
		double BestTrim = 0.0;
		for (int32 Axis = 0; Axis < 3; ++Axis)
		{
			const double Min = Carve.Min[Axis], Max = Carve.Max[Axis];
			if (Bounds.Max[Axis] <= Min + Tolerance || Bounds.Min[Axis] >= Max - Tolerance)
			{
				return EBoxCut::Whole;
			}
			const bool bBelow = Box.Center[Axis] < Min, bAbove = Box.Center[Axis] > Max;
			const double Trim = bBelow ? Bounds.Max[Axis] - Min : Max - Bounds.Min[Axis];
			if ((bBelow || bAbove) && (Best.Axis == INDEX_NONE || Trim < BestTrim))
			{
				Best = { Axis, bAbove, float(bAbove ? Max : Min) };
				BestTrim = Trim;
			}
		}
		return CutBox(Box, Best, Stats);
	}

	/** A mesh's collision boxes, cut, moved, turned and scaled like one visible part (see FSlicePart). */
	TArray<FKBoxElem> CutBoxes(const TArray<FKBoxElem>& Boxes, const FSlicePart& Part, FBoxStats& Stats)
	{
		TArray<FKBoxElem> Result;
		for (const FKBoxElem& Original : Boxes)
		{
			++Stats.Vanilla;
			FKBoxElem Box = Original;
			const FVector3f Centre(Box.Center);
			auto Holds = [&Centre](const FSliceBox& Slice) { return Slice.Contains(Centre); };
			bool bClipped = false, bStraddling = false;
			bool bDropped = Part.DropInside.ContainsByPredicate(Holds) || (Part.KeepInside.Num() > 0 && !Part.KeepInside.ContainsByPredicate(Holds));
			auto Apply = [&](const EBoxCut Cut)
			{
				bDropped |= Cut == EBoxCut::Dropped;
				bClipped |= Cut == EBoxCut::Clipped;
				bStraddling |= Cut == EBoxCut::Straddling;
			};
			for (const TArray<FSliceBox>* Carves : { &Part.Excludes, &Part.Carves })
			{
				for (int32 Index = 0; Index < Carves->Num() && !bDropped; ++Index)
				{
					Apply(CarveBox(Box, (*Carves)[Index], Stats));
				}
			}
			for (int32 Index = 0; Index < Part.Cuts.Num() && !bDropped; ++Index)
			{
				Apply(CutBox(Box, Part.Cuts[Index], Stats));
			}
			if (bDropped)
			{
				++Stats.Dropped;
				continue;
			}
			Stats.Kept += 1;
			Stats.Clipped += bClipped ? 1 : 0;
			Stats.Straddling += bStraddling ? 1 : 0;
			Box.Center += FVector(Part.Shift);
			if (Part.bTurn)
			{
				Box.Center = FVector(-Box.Center.X, -Box.Center.Y, Box.Center.Z);
				Box.Rotation = (FQuat(FVector::ZAxisVector, UE_DOUBLE_PI) * Box.Rotation.Quaternion()).Rotator();
			}
			if (Part.ScaleX != 1.f)
			{
				// Each side by how much its own axis is stretched: exact for upright boxes, close for the towers' slanted legs.
				const FQuat Rotation = Box.Rotation.Quaternion();
				const FVector Stretch(Part.ScaleX, 1.0, 1.0);
				Box.Center.X *= Part.ScaleX;
				Box.X *= float((Rotation.GetAxisX() * Stretch).Size());
				Box.Y *= float((Rotation.GetAxisY() * Stretch).Size());
				Box.Z *= float((Rotation.GetAxisZ() * Stretch).Size());
			}
			if (Part.bMirrorY)
			{
				// Mirror the axes, then flip one so the frame stays right-handed (a box is symmetric along each axis).
				Box.Center.Y = -Box.Center.Y;
				const FQuat Rotation = Box.Rotation.Quaternion();
				auto Mirror = [](const FVector& V) { return FVector(V.X, -V.Y, V.Z); };
				Box.Rotation = FMatrix(Mirror(Rotation.GetAxisX()), -Mirror(Rotation.GetAxisY()), Mirror(Rotation.GetAxisZ()), FVector::ZeroVector).Rotator();
			}
			Result.Add(Box);
		}
		return Result;
	}

	/** Capsules centred inside every cut (vanilla has one: the fluid platform's tank, well inside). */
	TArray<FKSphylElem> KeepCapsules(const TArray<FKSphylElem>& Capsules, const FSlicePart& Recipe)
	{
		TArray<FKSphylElem> Result;
		for (FKSphylElem Capsule : Capsules)
		{
			bool bKeep = true;
			for (const FSliceCut& Cut : Recipe.Cuts)
			{
				bKeep &= Cut.bKeepAbove ? Capsule.Center[Cut.Axis] >= Cut.Value : Capsule.Center[Cut.Axis] <= Cut.Value;
			}
			if (bKeep && !Recipe.bMirrorY)   // no mirrored recipe has capsules; a tilted one would need its axis mirrored
			{
				Capsule.Center += FVector(Recipe.Shift.X, Recipe.Shift.Y, Recipe.Shift.Z);
				Result.Add(Capsule);
			}
		}
		return Result;
	}

	void SetUpBody(UBodySetup* Body, const TArray<FKBoxElem>& Boxes, const TArray<FKSphylElem>& Capsules)
	{
		Body->AggGeom.BoxElems = Boxes;
		Body->AggGeom.SphylElems = Capsules;
		Body->CollisionTraceFlag = CTF_UseSimpleAsComplex;
		Body->bNeverNeedsCookedCollisionData = true;   // boxes and capsules only: nothing to cook
		Body->InvalidatePhysicsData();
		Body->CreatePhysicsMeshes();
	}

	// ---- Visuals: clip the captured triangles, keeping every vertex attribute ----

	struct FCorner
	{
		FVector3f Position;
		FVector3f TangentX;
		FVector4f TangentZ;
		FVector2f UVs[MaxUVs];
		FLinearColor Color;
		int32 Source;   // the captured vertex, or INDEX_NONE for a point a cut made
	};
	using FPolygon = TArray<FCorner, TInlineAllocator<12>>;

	FCorner LerpCorner(const FCorner& A, const FCorner& B, float T, int32 NumUVs)
	{
		FCorner C;
		C.Position = FMath::Lerp(A.Position, B.Position, T);
		C.TangentX = FMath::Lerp(A.TangentX, B.TangentX, T).GetSafeNormal();
		C.TangentZ = FVector4f(FMath::Lerp(FVector3f(A.TangentZ), FVector3f(B.TangentZ), T).GetSafeNormal(), A.TangentZ.W);
		for (int32 Channel = 0; Channel < NumUVs; ++Channel)
		{
			C.UVs[Channel] = FMath::Lerp(A.UVs[Channel], B.UVs[Channel], T);
		}
		C.Color = A.Color + (B.Color - A.Color) * T;
		C.Source = INDEX_NONE;
		return C;
	}

	void ClipPolygon(FPolygon& Polygon, const FSliceCut& Cut, int32 NumUVs)
	{
		auto Inside = [&Cut](const FCorner& C) { return Cut.bKeepAbove ? C.Position[Cut.Axis] >= Cut.Value : C.Position[Cut.Axis] <= Cut.Value; };
		FPolygon Out;
		for (int32 I = 0; I < Polygon.Num(); ++I)
		{
			const FCorner& Current = Polygon[I];
			const FCorner& Next = Polygon[(I + 1) % Polygon.Num()];
			const bool bCurrent = Inside(Current);
			if (bCurrent)
			{
				Out.Add(Current);
			}
			if (bCurrent != Inside(Next))
			{
				const float T = (Cut.Value - Current.Position[Cut.Axis]) / (Next.Position[Cut.Axis] - Current.Position[Cut.Axis]);
				Out.Add(LerpCorner(Current, Next, T, NumUVs));
			}
		}
		Polygon = MoveTemp(Out);
	}

	/** Replaces Pieces with what of them lies outside Box: up to six convex pieces each, or the piece itself if it misses. */
	void CarveBox(TArray<FPolygon>& Pieces, const FSliceBox& Box, int32 NumUVs)
	{
		constexpr float Touch = 0.01f;   // a corner on the box's face is not outside it
		TArray<FPolygon> Out;
		for (const FPolygon& Piece : Pieces)
		{
			FPolygon Rest = Piece;
			TArray<FPolygon> Outside;
			for (int32 Side = 0; Side < 6 && Rest.Num() >= 3; ++Side)
			{
				const int32 Axis = Side / 2;
				const bool bAbove = Side % 2 == 1;
				const float Value = bAbove ? Box.Max[Axis] : Box.Min[Axis];
				if (!Rest.ContainsByPredicate([&](const FCorner& C) { return bAbove ? C.Position[Axis] > Value + Touch : C.Position[Axis] < Value - Touch; }))
				{
					continue;
				}
				FPolygon Beyond = Rest;
				ClipPolygon(Beyond, { Axis, bAbove, Value }, NumUVs);
				if (Beyond.Num() >= 3)
				{
					Outside.Add(MoveTemp(Beyond));
				}
				ClipPolygon(Rest, { Axis, !bAbove, Value }, NumUVs);
			}
			if (Rest.Num() >= 3)
			{
				Out.Append(MoveTemp(Outside));
			}
			else
			{
				Out.Add(Piece);   // it never reached the box: whole, not in slivers
			}
		}
		Pieces = MoveTemp(Out);
	}

	void TransformCorner(FCorner& C, const FSlicePart& Recipe)
	{
		C.Position += Recipe.Shift;
		if (Recipe.bTurn)
		{
			// A turn keeps the handedness: no binormal flip, no winding change.
			C.Position.X = -C.Position.X;
			C.Position.Y = -C.Position.Y;
			C.TangentX.X = -C.TangentX.X;
			C.TangentX.Y = -C.TangentX.Y;
			C.TangentZ.X = -C.TangentZ.X;
			C.TangentZ.Y = -C.TangentZ.Y;
		}
		if (Recipe.ScaleX != 1.f)
		{
			// Non-uniform scale: tangents scale with the geometry, normals with its inverse.
			C.Position.X *= Recipe.ScaleX;
			C.TangentX = FVector3f(C.TangentX.X * Recipe.ScaleX, C.TangentX.Y, C.TangentX.Z).GetSafeNormal();
			const FVector3f Normal = FVector3f(C.TangentZ.X / Recipe.ScaleX, C.TangentZ.Y, C.TangentZ.Z).GetSafeNormal();
			C.TangentZ = FVector4f(Normal, C.TangentZ.W);
		}
		if (Recipe.bMirrorY)
		{
			C.Position.Y = -C.Position.Y;
			C.TangentX.Y = -C.TangentX.Y;
			C.TangentZ.Y = -C.TangentZ.Y;
			C.TangentZ.W = -C.TangentZ.W;   // a mirror flips the tangent frame's handedness
		}
	}

	bool IsImposterSlot(const TArray<FStaticMaterial>& Materials, int32 MaterialIndex)
	{
		return Materials.IsValidIndex(MaterialIndex) && Materials[MaterialIndex].MaterialSlotName.ToString().Contains(TEXT("Imposter"));
	}

	/** Adds one part's triangles of one LOD to the description. -> triangles written (0: nothing survives the cuts). */
	int32 SliceLOD(const FCapturedLOD& LOD, const FSlicePart& Recipe, const TArray<FStaticMaterial>& Materials, FMeshDescription& Description, int32& OutSkippedImposter)
	{
		FStaticMeshAttributes Attributes(Description);
		Attributes.Register();   // safe to repeat: registering an existing attribute keeps it
		TVertexAttributesRef<FVector3f> Positions = Attributes.GetVertexPositions();
		TVertexInstanceAttributesRef<FVector3f> Normals = Attributes.GetVertexInstanceNormals();
		TVertexInstanceAttributesRef<FVector3f> Tangents = Attributes.GetVertexInstanceTangents();
		TVertexInstanceAttributesRef<float> Signs = Attributes.GetVertexInstanceBinormalSigns();
		TVertexInstanceAttributesRef<FVector4f> Colors = Attributes.GetVertexInstanceColors();
		TVertexInstanceAttributesRef<FVector2f> UVs = Attributes.GetVertexInstanceUVs();
		UVs.SetNumChannels(FMath::Max(LOD.NumUVs, 1));
		TPolygonGroupAttributesRef<FName> SlotNames = Attributes.GetPolygonGroupMaterialSlotNames();

		// Polygon groups by material slot name: a second part adds to the groups the first one made.
		TMap<int32, FPolygonGroupID> Groups;
		for (const FPolygonGroupID Existing : Description.PolygonGroups().GetElementIDs())
		{
			for (int32 Index = 0; Index < Materials.Num(); ++Index)
			{
				if (Materials[Index].MaterialSlotName == SlotNames[Existing])
				{
					Groups.Add(Index, Existing);
				}
			}
		}
		TMap<int32, FVertexInstanceID> Reused;   // uncut vertices keep sharing, like the source
		auto MakeCorner = [&LOD](uint32 V)
		{
			FCorner C;
			C.Position = LOD.Positions[V];
			C.TangentX = LOD.TangentX[V];
			C.TangentZ = LOD.TangentZ[V];
			for (int32 Channel = 0; Channel < LOD.NumUVs; ++Channel)
			{
				C.UVs[Channel] = LOD.UVs[V * LOD.NumUVs + Channel];
			}
			C.Color = LOD.Colors.Num() > 0 ? FLinearColor(LOD.Colors[V]) : FLinearColor::White;
			C.Source = int32(V);
			return C;
		};
		auto Emit = [&](const FCorner& C) -> FVertexInstanceID
		{
			if (C.Source != INDEX_NONE)
			{
				if (const FVertexInstanceID* Found = Reused.Find(C.Source))
				{
					return *Found;
				}
			}
			const FVertexID Vertex = Description.CreateVertex();
			Positions[Vertex] = C.Position;
			const FVertexInstanceID Instance = Description.CreateVertexInstance(Vertex);
			Normals[Instance] = FVector3f(C.TangentZ);
			Tangents[Instance] = C.TangentX;
			Signs[Instance] = C.TangentZ.W < 0.f ? -1.f : 1.f;
			Colors[Instance] = FVector4f(C.Color);
			for (int32 Channel = 0; Channel < LOD.NumUVs; ++Channel)
			{
				UVs.Set(Instance, Channel, C.UVs[Channel]);
			}
			if (C.Source != INDEX_NONE)
			{
				Reused.Add(C.Source, Instance);
			}
			return Instance;
		};

		int32 Triangles = 0;
		for (const FCapturedLOD::FSection& Section : LOD.Sections)
		{
			if (IsImposterSlot(Materials, Section.MaterialIndex))
			{
				++OutSkippedImposter;
				continue;
			}
			for (uint32 T = 0; T < Section.NumTriangles; ++T)
			{
				FPolygon Whole;
				for (int32 K = 0; K < 3; ++K)
				{
					Whole.Add(MakeCorner(LOD.Indices[Section.FirstIndex + T * 3 + K]));
				}
				const auto WhollyIn = [&Whole](const FSliceBox& Box)
				{
					return Box.Contains(Whole[0].Position) && Box.Contains(Whole[1].Position) && Box.Contains(Whole[2].Position);
				};
				if (Recipe.DropInside.ContainsByPredicate(WhollyIn) || (Recipe.KeepInside.Num() > 0 && !Recipe.KeepInside.ContainsByPredicate(WhollyIn)))
				{
					continue;
				}
				if (Recipe.Excludes.Num() > 0)
				{
					const FVector3f Centroid = (Whole[0].Position + Whole[1].Position + Whole[2].Position) / 3.f;
					if (Recipe.Excludes.ContainsByPredicate([&Centroid](const FSliceBox& Excluded) { return Excluded.Contains(Centroid); }))
					{
						continue;
					}
				}
				TArray<FPolygon> Pieces = { MoveTemp(Whole) };
				for (const FSliceBox& Carve : Recipe.Carves)
				{
					CarveBox(Pieces, Carve, LOD.NumUVs);
				}
				for (FPolygon& Polygon : Pieces)
				{
					for (const FSliceCut& Cut : Recipe.Cuts)
					{
						ClipPolygon(Polygon, Cut, LOD.NumUVs);
						if (Polygon.Num() < 3)
						{
							break;
						}
					}
					if (Polygon.Num() < 3)
					{
						continue;
					}
					for (FCorner& C : Polygon)
					{
						TransformCorner(C, Recipe);
					}
					if (Recipe.bMirrorY)
					{
						Algo::Reverse(Polygon);   // a mirror flips the winding; reverse it back
					}
					FPolygonGroupID Group;
					if (const FPolygonGroupID* Found = Groups.Find(Section.MaterialIndex))
					{
						Group = *Found;
					}
					else
					{
						Group = Description.CreatePolygonGroup();
						SlotNames[Group] = Materials.IsValidIndex(Section.MaterialIndex) ? Materials[Section.MaterialIndex].MaterialSlotName : NAME_None;
						Groups.Add(Section.MaterialIndex, Group);
					}
					TArray<FVertexInstanceID, TInlineAllocator<12>> Instances;
					for (const FCorner& C : Polygon)
					{
						Instances.Add(Emit(C));
					}
					for (int32 K = 1; K + 1 < Instances.Num(); ++K)
					{
						const FVertexInstanceID Triangle[3] = { Instances[0], Instances[K], Instances[K + 1] };
						Description.CreateTriangle(Group, MakeArrayView(Triangle, 3));
						++Triangles;
					}
				}
			}
		}
		return Triangles;
	}

	UStaticMesh* LoadVanilla(int32 Source)
	{
		const FString Path = FString(SourcePaths[Source]) + TEXT(".") + FPackageName::GetShortName(SourcePaths[Source]);
		return LoadObject<UStaticMesh>(nullptr, *Path);
	}

	/**
	 * Replaces the shipped placeholder mesh data (a plain box of ours) with the cut vanilla geometry, in the asset
	 * object itself: every Blueprint template, hologram and placed base references that object, so they all follow.
	 * Returns false when it kept the placeholder's box visual (the collision is replaced either way, see RebuildMeshes).
	 */
	bool RebuildVisual(UStaticMesh* Deck, UStaticMesh* Vanilla, const FSliceRecipe& Recipe, const FCapture& Capture, FString& OutReport)
	{
		const double SliceStart = FPlatformTime::Seconds();
		TArray<FMeshDescription> Descriptions;
		Descriptions.Reserve(Capture.LODs.Num());
		TArray<FString> LODNotes;
		int32 SkippedImposter = 0;
		for (int32 LODIndex = 0; LODIndex < Capture.LODs.Num(); ++LODIndex)
		{
			const FCapturedLOD& LOD = Capture.LODs[LODIndex];
			if (!LOD.Missing.IsEmpty())
			{
				LODNotes.Add(FString::Printf(TEXT("LOD%d %s"), LODIndex, *LOD.Missing));
				break;
			}
			FMeshDescription& Description = Descriptions.AddDefaulted_GetRef();
			int32 Triangles = 0;
			for (const FSlicePart& Part : Recipe.Parts)
			{
				Triangles += SliceLOD(LOD, Part, Vanilla->GetStaticMaterials(), Description, SkippedImposter);
			}
			if (Triangles == 0)
			{
				Descriptions.Pop();
				LODNotes.Add(FString::Printf(TEXT("LOD%d: nothing left (imposter only?), stop"), LODIndex));
				break;
			}
			LODNotes.Add(FString::Printf(TEXT("LOD%d %d tris / %d verts / %d UV / %s colours"), LODIndex, Triangles,
				Description.Vertices().Num(), LOD.NumUVs, LOD.Colors.Num() > 0 ? TEXT("with") : TEXT("no")));
		}
		const double SliceMs = (FPlatformTime::Seconds() - SliceStart) * 1000.0;
		if (Descriptions.Num() == 0)
		{
			OutReport = FString::Printf(TEXT("the cuts left nothing (%s)"), *FString::Join(LODNotes, TEXT("; ")));
			return false;
		}

		const double BuildStart = FPlatformTime::Seconds();
		Deck->SetStaticMaterials(Vanilla->GetStaticMaterials());   // the vanilla material instances, matched by slot name
		TArray<const FMeshDescription*> Pointers;
		for (const FMeshDescription& Description : Descriptions)
		{
			Pointers.Add(&Description);
		}
		UStaticMesh::FBuildMeshDescriptionsParams Params;
		Params.bFastBuild = true;
		Params.bCommitMeshDescription = false;
		Params.bMarkPackageDirty = false;
		Params.bBuildSimpleCollision = false;
		if (!Deck->BuildFromMeshDescriptions(Pointers, Params) || !Deck->GetRenderData())
		{
			OutReport = TEXT("BuildFromMeshDescriptions failed");
			return false;
		}
		// A screen size is the bounding sphere's share of the screen, so a cut keeping the source's numbers swaps LODs
		// as much nearer as it is smaller: a 0.7 m coupler cut from the 15 m car showed its 38-triangle LOD2 in a
		// close-up (dev85). Scaled by the radii, every cut swaps where the whole source mesh would.
		const FBoxSphereBounds Bounds = Deck->GetBounds();
		const float LODScale = Capture.BoundsRadius > 0.f ? FMath::Clamp(float(Bounds.SphereRadius) / Capture.BoundsRadius, 0.01f, 1.f) : 1.f;
		for (int32 LODIndex = 0; LODIndex < Descriptions.Num(); ++LODIndex)
		{
			Deck->GetRenderData()->ScreenSize[LODIndex].Default = Capture.LODs[LODIndex].ScreenSize * LODScale;
		}
		OutReport = FString::Printf(TEXT("%d LODs [%s], %d imposter sections skipped, bounds %s..%s, LOD screen sizes x%.3f; slice %.2f ms, build %.2f ms"),
			Descriptions.Num(), *FString::Join(LODNotes, TEXT("; ")), SkippedImposter,
			*(Bounds.Origin - Bounds.BoxExtent).ToCompactString(), *(Bounds.Origin + Bounds.BoxExtent).ToCompactString(), LODScale,
			SliceMs, (FPlatformTime::Seconds() - BuildStart) * 1000.0);
		return true;
	}

	/** Each piece mesh asset (decks, gantries, spans, beam ends, walkways): collision on every machine, the cut visual
	 * where anything renders. */
	void RebuildMeshes(bool bForceMissing)
	{
		const bool bCanRender = FApp::CanEverRender();
		for (const FSliceRecipe& Recipe : Recipes())
		{
			const int32 Source = Recipe.Parts.Num() > 0 ? Recipe.Parts[0].Source : INDEX_NONE;
			if (Source == INDEX_NONE || Recipe.Parts.ContainsByPredicate([Source](const FSlicePart& Part) { return Part.Source != Source; }))
			{
				UE_LOG(LogOpenStations, Error, TEXT("Mesh %s: needs parts from one source mesh; it keeps its placeholder"), Recipe.Name);
				continue;
			}
			UStaticMesh* Deck = LoadObject<UStaticMesh>(nullptr, *PlaceholderPath(Recipe.Name));
			UStaticMesh* Vanilla = LoadVanilla(Source);
			if (!Deck || !Vanilla)
			{
				UE_LOG(LogOpenStations, Error, TEXT("Mesh %s: %s; it keeps its placeholder"), Recipe.Name,
					!Deck ? TEXT("the placeholder asset did not load") : TEXT("the vanilla mesh did not load"));
				continue;
			}
			// Never unloaded again: a reload would bring the placeholder's own mesh data back.
			Deck->AddToRoot();

			const double CollisionStart = FPlatformTime::Seconds();
			FBoxStats Stats;
			TArray<FKBoxElem> Boxes;
			TArray<FKSphylElem> Capsules;
			if (Recipe.OwnBoxes.Num() > 0)
			{
				for (const FSliceBox& Own : Recipe.OwnBoxes)
				{
					const FVector3f Size = Own.Max - Own.Min;
					FKBoxElem& Made = Boxes.Emplace_GetRef(Size.X, Size.Y, Size.Z);
					Made.Center = FVector((Own.Min + Own.Max) * 0.5f);
				}
				Stats.Kept = Boxes.Num();
			}
			else if (const UBodySetup* VanillaBody = Vanilla->GetBodySetup())
			{
				TArray<FKBoxElem> Vanillas = VanillaBody->AggGeom.BoxElems;
				if (Recipe.Parts[0].Source == SrcStation)
				{
					AddStationRoofStrips(Vanillas);
				}
				for (const FSlicePart& Part : Recipe.Parts)
				{
					Boxes.Append(CutBoxes(Vanillas, Part, Stats));
				}
				if (!Recipe.Parts[0].bTurn)
				{
					Capsules = KeepCapsules(VanillaBody->AggGeom.SphylElems, Recipe.Parts[0]);
				}
			}
			const double CollisionMs = (FPlatformTime::Seconds() - CollisionStart) * 1000.0;
#if OPENSTATIONS_DEV_COMMANDS
			// The vanilla station's own collision around its -Y ladder's top (box at vanilla (410, -1215, 460), Z 108..812;
			// the catwalk floor at Z 740..800), to check the walkway's hatch against the original's opening.
			if (FCString::Strcmp(Recipe.Name, TEXT("Walkway_S")) == 0)
			{
				if (const UBodySetup* StationBody = Vanilla->GetBodySetup())
				{
					const FBox Around(FVector(250.0, -1380.0, 600.0), FVector(570.0, -1050.0, 900.0));
					TArray<FString> Seen;
					for (const FKBoxElem& Elem : StationBody->AggGeom.BoxElems)
					{
						const FVector Half(Elem.X * 0.5, Elem.Y * 0.5, Elem.Z * 0.5);
						const FBox Bounds = FBox(-Half, Half).TransformBy(FTransform(Elem.Rotation, Elem.Center));
						if (Bounds.Intersect(Around))
						{
							Seen.Add(FString::Printf(TEXT("X %.0f..%.0f Y %.0f..%.0f Z %.0f..%.0f%s"), Bounds.Min.X, Bounds.Max.X, Bounds.Min.Y, Bounds.Max.Y,
								Bounds.Min.Z, Bounds.Max.Z, Elem.Rotation.IsNearlyZero() ? TEXT("") : TEXT(" (turned)")));
						}
					}
					UE_LOG(LogOpenStations, Log, TEXT("[Dev] Walkway_S: vanilla station collision around its ladder top (X 250..570, Y -1380..-1050, Z 600..900): %d box(es): %s"),
						Seen.Num(), *FString::Join(Seen, TEXT("; ")));
				}
			}
#endif

			const FCapture& Capture = GCaptures[Source];   // disarmed by now: nothing writes it any more
			FString Visual;
			bool bRebuilt = false;
			if (!bCanRender)
			{
				Visual = TEXT("none (dedicated server)");
			}
			else if (bForceMissing || Capture.LODs.Num() == 0 || !Capture.LODs[0].Missing.IsEmpty())
			{
				Visual = FString::Printf(TEXT("the placeholder box (%s)"), bForceMissing ? TEXT("forced by -OpenStationsSliceForceMissing")
					: !Capture.bSeen ? TEXT("the source copy was never captured")
					: !Capture.bHadRenderData ? TEXT("the source copy had no render data") : TEXT("the source copy had no CPU vertices"));
			}
			else
			{
				bRebuilt = RebuildVisual(Deck, Vanilla, Recipe, Capture, Visual);
				GRebuilt += bRebuilt ? 1 : 0;
				Visual = FString(bRebuilt ? TEXT("cut from the vanilla mesh: ") : TEXT("the placeholder box: ")) + Visual;
			}

			// After the visual: BuildFromMeshDescriptions (re)creates the body setup.
			UBodySetup* Body = Deck->GetBodySetup();
			if (!Body)
			{
				Deck->CreateBodySetup();
				Body = Deck->GetBodySetup();
			}
			if (Body && Boxes.Num() > 0)
			{
				SetUpBody(Body, Boxes, Capsules);
			}
			FKAggregateGeom Geometry;
			Geometry.BoxElems = Boxes;
			Geometry.SphylElems = Capsules;
			const FBox BoxBounds = Geometry.CalcAABB(FTransform::Identity);
			const TCHAR* const Verdict = !bCanRender ? TEXT("server") : bRebuilt ? TEXT("OK") : TEXT("FALLBACK");
			UE_LOG(LogOpenStations, Log, TEXT("Mesh %s [%s]: visual %s; collision %d vanilla boxes -> %d (clipped %d, straddling %d, worst overhang %.0f cm, dropped %d) + %d capsules, bounds %s..%s, %.2f ms"),
				Recipe.Name, Verdict, *Visual, Stats.Vanilla, Stats.Kept, Stats.Clipped, Stats.Straddling, Stats.MaxOverhang, Stats.Dropped, Capsules.Num(),
				*BoxBounds.Min.ToCompactString(), *BoxBounds.Max.ToCompactString(), CollisionMs);
			if (bCanRender && !bRebuilt)
			{
				UE_LOG(LogOpenStations, Warning, TEXT("Mesh %s: no cut visual, showing the placeholder box"), Recipe.Name);
			}
		}
	}

	/** The cargo loader's meshes: new objects, since no asset refers to them; without one, the loader isn't built. */
	void BuildLoaderMeshes(bool bForceMissing)
	{
		if (!FApp::CanEverRender())
		{
			return;
		}
		for (const TPair<ELoaderMesh, FSliceRecipe>& Entry : LoaderRecipes())
		{
			const FSliceRecipe& Recipe = Entry.Value;
			const int32 Source = Recipe.Parts[0].Source;
			const FCapture& Capture = GCaptures[Source];
			UStaticMesh* Vanilla = LoadVanilla(Source);
			FString Report = TEXT("the source wasn't captured");
			UStaticMesh* Mesh = nullptr;
			if (!bForceMissing && Vanilla && Capture.LODs.Num() > 0 && Capture.LODs[0].Missing.IsEmpty())
			{
				Mesh = NewObject<UStaticMesh>(GetTransientPackage(), FName(*FString::Printf(TEXT("SM_OS_%s"), Recipe.Name)), RF_Transient);
				if (RebuildVisual(Mesh, Vanilla, Recipe, Capture, Report))
				{
					Mesh->AddToRoot();
					GLoaderMeshes[int32(Entry.Key)] = Mesh;
				}
				else
				{
					Mesh = nullptr;
				}
			}
			if (Mesh)
			{
				UE_LOG(LogOpenStations, Log, TEXT("Mesh %s [OK]: %s"), Recipe.Name, *Report);
			}
			else
			{
				UE_LOG(LogOpenStations, Warning, TEXT("Mesh %s [MISSING]: %s; the cargo loader does without it"), Recipe.Name, *Report);
			}
		}
	}

	void LogHookCost(const TCHAR* When)
	{
		const uint64 Calls = GHookCalls.load(std::memory_order_relaxed);
		const double Microseconds = FPlatformTime::ToMilliseconds64(GHookCycles.load(std::memory_order_relaxed)) * 1000.0;
		UE_LOG(LogOpenStations, Log, TEXT("Runtime slice: Serialize hook %s: %llu calls passed through (%.1f us in our handler, %.1f ns per call; the hook trampoline itself isn't counted), %llu captures"),
			When, Calls, Microseconds, Calls > 0 ? Microseconds * 1000.0 / double(Calls) : 0.0, GHookCaptures.load(std::memory_order_relaxed));
	}

	void StartReleaseCheck(uint64 MemoryAtStart)
	{
		if (GEngine)
		{
			GEngine->ForceGarbageCollection(true);
		}
		TSharedRef<double> Elapsed = MakeShared<double>(0.0);
		TSharedRef<int32> LastAlive = MakeShared<int32>(-1);
		FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([Elapsed, LastAlive, MemoryAtStart](float DeltaTime)
		{
			*Elapsed += DeltaTime;
			int32 Alive = 0;
			for (int32 Source = 0; Source < NumSources; ++Source)
			{
				Alive += GCopyPackages[Source].IsValid() || GCopyMeshes[Source].IsValid() ? 1 : 0;
			}
			const bool bDone = Alive == 0 || *Elapsed >= 180.0;
			if (Alive != *LastAlive || bDone)
			{
				const uint64 Used = FPlatformMemory::GetStats().UsedPhysical;
				UE_LOG(LogOpenStations, Log, TEXT("Runtime slice: %.0f s after the build, %d of %d source copies still loaded; process memory %.1f MB (%+.1f MB since the capture started)"),
					*Elapsed, Alive, NumSources, Mb(Used), Mb(Used) - Mb(MemoryAtStart));
				*LastAlive = Alive;
			}
			if (bDone)
			{
				LogHookCost(TEXT("at the release check"));
				if (Alive > 0)
				{
					UE_LOG(LogOpenStations, Warning, TEXT("Runtime slice: source copies NOT released after %.0f s"), *Elapsed);
				}
			}
			return !bDone;
		}), 5.0f);
	}

	/** Loads each source mesh a second time under a /Temp name; the Serialize hook copies its vertices on the way. */
	void CaptureSources()
	{
		for (int32 Source = 0; Source < NumSources; ++Source)
		{
			GCopyNames[Source] = FName(*(FString(TEXT("/Temp/OpenStationsSliceSource/")) + FPackageName::GetShortName(SourcePaths[Source])));
		}
		GArmed.store(true, std::memory_order_release);
		const double LoadStart = FPlatformTime::Seconds();
		TArray<int32> Requests;
		for (int32 Source = 0; Source < NumSources; ++Source)
		{
			Requests.Add(LoadPackageAsync(FPackagePath::FromPackageNameChecked(FStringView(SourcePaths[Source])), GCopyNames[Source],
				FLoadPackageAsyncDelegate::CreateLambda([Source](const FName&, UPackage* Package, EAsyncLoadingResult::Type Result)
				{
					GLoadResults[Source] = int32(Result);
					GCopyPackages[Source] = Package;
					if (Package)
					{
						GCopyMeshes[Source] = FindObject<UStaticMesh>(Package, *FPackageName::GetShortName(SourcePaths[Source]));
					}
				})));
		}
		FlushAsyncLoading(Requests);
		GArmed.store(false, std::memory_order_release);
		const double LoadMs = (FPlatformTime::Seconds() - LoadStart) * 1000.0;

		for (int32 Source = 0; Source < NumSources; ++Source)
		{
			FScopeLock Lock(&GCaptureLock);
			const FCapture& Capture = GCaptures[Source];
			TArray<FString> LODs;
			for (int32 LODIndex = 0; LODIndex < Capture.LODs.Num(); ++LODIndex)
			{
				const FCapturedLOD& LOD = Capture.LODs[LODIndex];
				LODs.Add(LOD.Missing.IsEmpty() ? FString::Printf(TEXT("%d"), LOD.Positions.Num()) : LOD.Missing);
			}
			UE_LOG(LogOpenStations, Log, TEXT("Runtime slice: %s (copy %s): load result %d (4: succeeded), captured %s on %s thread %u, render data %s, vertices per LOD [%s], copied in %.2f ms (%.2f MB)"),
				*FPackageName::GetShortName(SourcePaths[Source]), GCopyMeshes[Source].IsValid() ? TEXT("found") : TEXT("MISSING"), GLoadResults[Source],
				Capture.bSeen ? TEXT("yes") : TEXT("NO"), Capture.bGameThread ? TEXT("game") : Capture.bAsyncLoadingThread ? TEXT("async loading") : TEXT("other"),
				Capture.ThreadId, Capture.bHadRenderData ? TEXT("yes") : TEXT("none"), *FString::Join(LODs, TEXT(", ")), Capture.CopyMs, Mb(Capture.Bytes));
		}
		UE_LOG(LogOpenStations, Log, TEXT("Runtime slice: loading the %d renamed source copies took %.1f ms"), NumSources, LoadMs);
	}

	void RunAtEngineStart()
	{
		const double Start = FPlatformTime::Seconds();
		const uint64 MemoryAtStart = FPlatformMemory::GetStats().UsedPhysical;
		const bool bForceMissing = FParse::Param(FCommandLine::Get(), TEXT("OpenStationsSliceForceMissing"));
		UE_LOG(LogOpenStations, Log, TEXT("Runtime slice: starting (%s, can render %d, disregard-for-GC pool open %d%s)"),
			IsRunningDedicatedServer() ? TEXT("dedicated server") : TEXT("client"), FApp::CanEverRender() ? 1 : 0,
			GUObjectArray.IsOpenForDisregardForGC() ? 1 : 0, bForceMissing ? TEXT(", forced missing") : TEXT(""));
		// A dedicated server attaches no render data to any mesh, so it has nothing to capture; it only needs collision.
		if (FApp::CanEverRender() && !bForceMissing)
		{
			CaptureSources();
		}
		RebuildMeshes(bForceMissing);
		BuildLoaderMeshes(bForceMissing);
		{
			FScopeLock Lock(&GCaptureLock);   // the captured arrays are only needed for the build
			for (FCapture& Capture : GCaptures)
			{
				Capture = FCapture();
			}
		}
		UE_LOG(LogOpenStations, Log, TEXT("Runtime slice: %d of %d meshes rebuilt, %.1f ms in total"), GRebuilt, Recipes().Num(), (FPlatformTime::Seconds() - Start) * 1000.0);
		if (FApp::CanEverRender())
		{
			StartReleaseCheck(MemoryAtStart);
		}
	}

	/** Compiled in editor builds too (never called there), so the editor step catches mistakes in the hook. */
	[[maybe_unused]] void InstallSerializeHook()
	{
		// Explicit signature: Serialize is overloaded (UObject also has Serialize(FStructuredArchive::FRecord)).
		SUBSCRIBE_METHOD_EXPLICIT_VIRTUAL_AFTER(void(UStaticMesh::*)(FArchive&), UStaticMesh::Serialize, GetMutableDefault<UStaticMesh>(),
			[](UStaticMesh* Self, FArchive& Ar) { OnMeshSerialized(Self, Ar); });
	}
}

UStaticMesh* OpenStations::RuntimeSlice::GetLoaderMesh(ELoaderMesh Mesh)
{
	return Mesh < ELoaderMesh::Count ? GLoaderMeshes[int32(Mesh)] : nullptr;
}

void OpenStations::RuntimeSlice::Install()
{
#if !WITH_EDITOR
	if (!IsRunningDedicatedServer())
	{
		InstallSerializeHook();
	}
	if (GEngine && GEngine->IsInitialized())
	{
		RunAtEngineStart();
	}
	else
	{
		FCoreDelegates::OnPostEngineInit.AddStatic(&RunAtEngineStart);
	}
	UE_LOG(LogOpenStations, Log, TEXT("Runtime slice: installed (%s); the piece meshes are rebuilt at engine start"),
		IsRunningDedicatedServer() ? TEXT("server: collision only, no hook") : TEXT("Serialize hook"));
#endif
}
