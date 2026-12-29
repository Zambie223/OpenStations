"""Creates or updates every Open Stations content asset, headlessly.

Run from the project root with the editor closed:
  UnrealEditor-Cmd.exe FactoryGame.uproject -run=pythonscript -script="<this file>" -unattended -nullrhi -nosplash

Phase 2 assets (class paths are saved in save files: never rename them once a release is out):
  /OpenStations/Buildable/Menu/BC_OpenStations, SC_OS_<Section>   own build menu tab and its sections
  /OpenStations/Buildable/Menu/QSG_OS_<Group>                     quick-switch groups (cycle within a group)
  /OpenStations/Buildable/Base/Build_OS_<Piece>                   Blueprint child of the matching vanilla piece
  /OpenStations/Buildable/Base/Desc_OS_<Piece>, Recipe_OS_<Piece> descriptor and build gun recipe
  /OpenStations/Schematics/Schematic_OS_<Group>                   hidden custom schematics, granted in code when the
                                                                  vanilla counterpart's recipe is available
Phase 3 assets:
  /OpenStations/Buildable/Pieces/Build_OS_<Piece>                 gantries, walkway, footbridge, stairs, middle spans
                                                                  (AOSStationPiece), with Desc_/Recipe_ and the
                                                                  Schematic_OS_Pieces unlock
  Every base also gets an OS_GantrySlot attachment point (what gantries snap to).

The bases still use the vanilla meshes (placeholders until the remix in Phase 4). Vanilla assets are only
referenced, never copied. Everything is updated in place, so re-running is safe.
"""
import builtins
import math
import os

import unreal

MOD = "OpenStations"
ROOT = f"/{MOD}"
LOG_TAG = f"[{MOD}]"

GAME = "/Game/FactoryGame"
TRAIN = f"{GAME}/Buildable/Factory/Train/Station"
BUILD_GUN = f"{GAME}/Equipment/BuildGun/BP_BuildGun.BP_BuildGun_C"
BC_VEHICLES = f"{GAME}/Interface/UI/InGame/BuildMenu/BuildCategories/BC_Vehicles.BC_Vehicles_C"
SC_TRAINS = f"{GAME}/Interface/UI/InGame/BuildMenu/BuildCategories/Sub_Transport/SC_Trains.SC_Trains_C"
SCHEMATIC_CATEGORY = f"{GAME}/Schematics/SchematicCategories/SC_Logistics.SC_Logistics_C"
UNLOCK_RECIPE = f"{GAME}/Unlocks/BP_UnlockRecipe.BP_UnlockRecipe_C"


def vanilla(name):
    return f"{TRAIN}/{name}.{name}_C"


# Cargo bases come in every combination of an I/O layout and a port direction. Class names are saved in save files:
# the first four (Freight, FreightBelow, Fluid, FluidBelow) predate the others and keep their names.
#
# The build menu has the mixed layout only, one entry per kind and port direction; the build mode key turns it into the
# loading-only or unloading-only class of the same direction at construction (OSLayoutModes.cpp).
# Those classes get no recipe: built ones keep the menu recipe (refunds, sampling), and the menu stays at 3 per kind.
#
# I/O layouts: whether each of the four ports is an input (True). AFGBuildableTrainPlatformCargo::BeginPlay sorts a
# platform's ports by their direction (belts: mDirection, pipes: mPipeConnectionType), not by name (disassembled,
# game CL 520140): belt inputs go into mStorageInputConnections and belt outputs get the platform's
# inventory; pipe consumers go into mPipeInputConnections and producers into mPipeOutputConnections. So a layout only
# changes the inherited ports' directions. Loading-only and unloading-only bases have their mode locked
# (OSBaseHooks.cpp, from LoadLock in OpenStations::OneSidedBases).
CARGO_LAYOUTS = {"": (True, True, False, False), "In": (True, True, True, True), "Out": (False, False, False, False)}
# Port directions. Side: vanilla's ports on the deck's outer face (moved with the cut strip, SIDE_PORT_Y). Below: under
# the deck, facing down, so lifts and pipes come up from below and platforms can sit side by side. Up: facing up.
CARGO_DIRECTIONS = ("", "Below", "Up", "Over", "Under", "OverSide", "UnderSide")
# Over/under bases: 8 m wide (one foundation), the box centred over the track on a frame or under it in a pit, ports on
# top / underneath. The box hangs from the crane skeleton, so the skeleton moves: unmoved (with the one-sided bases'
# -400) the box is at base Y 390..1062, Z 266..899; these put it at Y -336..336 and Z 966..1599 (over) or Z -654..-21
# (under). Over: the cargo loader's hatch shuts against the box's bottom rails (Z 1007), and the hatch's folded leaves
# and the hoisted container clear every train below (OSCargoSlideComponent.cpp).
# The Side variants (OverSide, UnderSide) have their ports on the box's +Y side instead (VERTICAL_SIDE_PORT_*).
VERTICAL_DIRECTIONS = ("Over", "Under", "OverSide", "UnderSide")


def vertical_level(direction):
    """"Over" or "Under" for an over/under port direction (the box's level; the Side variants share it)."""
    return "Over" if direction.startswith("Over") else "Under"


VERTICAL_SKELETON = {"Over": (0.0, -1126.0, 700.0), "Under": (0.0, -1126.0, -920.0)}
# Top/bottom ports along the track: the port housings (2.27 m along X here) stay on the box's lid (|X| < 730) with 14 cm
# between neighbours (dev93: at +-686 the outer ones reached +-799 and hung off the box's ends).
VERTICAL_PORT_X = (-600.0, -360.0, 360.0, 600.0)
# The surfaces the top/bottom ports come through (without them nothing marked the ports, the
# over ones floated 55 cm above the box and the under ones hung inside the pit, where the lowered car goes): the over
# box's lid top (OSCargoSlideOver.cpp: box frame Z 1560, lid centre +10, 31 thick) and the pit floor's underside
# (OSCargoSlideUnder.cpp: PitFloorZ -1000, FloorThick 100). The port housing's origin plane goes there, the port at
# its mouth (PORT_MOUTH out).
VERTICAL_PORT_Z = {"Over": 1585.5, "Under": -1100.0}
VERTICAL_HALF_WIDTH = 400.0
# Side ports: all four on the box's +Y side, facing out (the vanilla ports' own facing, as on the side-port bases), at
# the mouth of a port housing on the box's side or the pit's long wall (Y 340..380), at the 8 m lane's edge. A
# neighbouring over/under base fills that edge, so these only work at the end of a row or next to a gap (turn the base
# around for the other side). X clear of the frame's posts; Z: the over box's lower part / the pit's.
VERTICAL_SIDE_PORT_X = (-600.0, -300.0, 300.0, 600.0)
# The housings' origin plane (PORT_HOUSINGS): their backs reach 1 m in, so 16 cm out from the box's side face (Y 336:
# the back at 252, a stowed tank's side) and 5 cm out from the pit wall's outer face (Y 380: the back at 285, clear of
# the lowered car's side at 280). Ports at the mouth, up to 38 cm past the lane edge (side variants: row ends only).
VERTICAL_SIDE_PORT_Y = {"Over": 352.0, "Under": 385.0}
VERTICAL_SIDE_PORT_Z = {"Over": 1200.0, "Under": -400.0}
# Port housings (they replace the earlier hole frames): vanilla's factory port meshes,
# as on machines, by reference, no collision. Belts: SM_Input_01 / SM_Output_01 by the port's direction (their paint
# areas tell inputs from outputs); pipes: SM_Pipe_InPut_01 (vanilla has one pipe port mesh). Measured (OSAssetTool):
# the belt housings are 2.18 m wide, Z 55..282 over their origin, Y -100..38 (the mouth at +Y, the back 1 m behind the
# origin plane); the pipe port a 2 m ring around its origin, Y -84..53. The housing's origin plane goes on the surface,
# the port at its mouth; a belt runs 35 cm under the opening's middle (as vanilla's conveyor wall hole), a lift or pipe
# through the middle.
PORT_HOUSINGS = {"Freight": ("/Game/FactoryGame/Buildable/Factory/FactoryInputs/Mesh/SM_Input_01",
                             "/Game/FactoryGame/Buildable/Factory/FactoryInputs/Mesh/SM_Output_01"),
                 "Fluid": ("/Game/FactoryGame/Buildable/Factory/FactoryInputs/Mesh/SM_Pipe_InPut_01",
                           "/Game/FactoryGame/Buildable/Factory/FactoryInputs/Mesh/SM_Pipe_InPut_01")}
PORT_MOUTH = {"Freight": 38.0, "Fluid": 53.0}
PIT_FLOOR_Z, PIT_FLOOR_THICK = -1000.0, 100.0        # OSCargoSlideUnder.cpp PitFloorZ, FloorThick       # the mouth's distance in front of the origin plane (local +Y)
PORT_OPENING_Z = {"Freight": 168.5, "Fluid": 0.0}   # the opening's middle over the origin (local Z)
# The over-track fluid base's rings stand this much further out than the roof plate: its ribs reach 19 cm over the plate and
# covered the ring's dark disc (at the origin plane), so the roof showed inside the ring. The ports stay where they are.
OVER_RING_LIFT = 22.0
# Side belt ports of the over/under-track bases: only the housing's bumper reaches PORT_MOUTH; its frame ends 5 cm in front of
# the origin plane. With that plane at VERTICAL_SIDE_PORT_Y (to dev178) the under-track frames sat almost flush in the pit's wall
# and the over-track belts ended well short of the frame. Here the origin plane is 3 cm behind the port, so the frame stands
# around the belt's end (the ports stay: belts are built on them); the bumper reaches Y 458 at most, inside a neighbouring
# base's pit wall (420..460). The wall behind crosses the housing in front of its own dark back, so a cut of that back alone
# (OSRuntimeSlice.cpp, PortBackRecipe) closes the opening just in front of the wall: the pit's outer face (Y 380), or the
# container box's side behind the ports (Y 304 at most; the housing's back end, solid all round, is at 287).
SIDE_BELT_HOUSING_BEHIND_PORT = 3.0
SIDE_BELT_BACK_Y = {"Over": 307.0, "Under": 382.0}
BELT_DROP = 35.0                                    # a sideways belt's connection under the opening's middle
# The frame (spike: whole vanilla beams by reference, SM_Beam_01 = 1 m square): posts at the corners of the 8 m x 16 m
# footprint, beams along the track on top (over) or at the pit's rim (under). 60 cm thick (VERTICAL_BEAM_SCALE), so the
# posts stay inside the footprint (X 740..800, Y 340..400): the spike's 1.5 m posts reached X 845, into the next base's.
VERTICAL_POST_X = 770.0
VERTICAL_POST_Y = 370.0
VERTICAL_BEAM_SCALE = 0.6
VERTICAL_FRAME_Z = {"Over": (0.0, 1680.0), "Under": (-950.0, 0.0)}
VERTICAL_POWER = {"Over": (VERTICAL_POST_X, VERTICAL_POST_Y, 300.0), "Under": (VERTICAL_POST_X, VERTICAL_POST_Y, 40.0)}
SIDE_PORT_Y = 1200.0  # vanilla's side ports sit at Y 1600 facing +Y; they move with the cut strip (shifted -400)
BELOW_Z = -100.0
BELOW_ROWS_Y = (700.0, 1100.0)  # inside the one-sided deck (Y 290..1314); inputs at X -300, outputs at X +300 (as vanilla)
FACING_DOWN = dict(roll=0.0, pitch=-90.0, yaw=0.0)  # keywords: unreal.Rotator's positional order is roll, pitch, yaw
FACING_UP = dict(roll=0.0, pitch=90.0, yaw=0.0)
# Up ports, from the vanilla freight and fluid platform meshes as our deck cuts them (measured): a raised block
# up to Z 857 over base X -575..575, Y 1000..1200; on the outer strip, the vanilla port housings at X -400..-200 and
# 200..400 up to Z 665. A lift's end is about 2.2 m square (SM_ConveyorLift_Bottom_01: extent 107 x 112, reaching 65 cm
# below its connection). Lifts sit fully on the deck (Y 1088..1312, deck edge 1314), with their
# bottoms 18 cm above the block. The gantry's tower stands in the middle of that block (two
# ports on each side of it): the widest tower (station style, centred on cargo bases) reaches X +-296, so the lifts
# stand at X +-452 (340..564) and +-686 (574..798). The outer two are past the block's ends (X +-575), on housings of
# their own (UP_HOUSINGS). Under the station style's top (from base Z 1305) a lift has ~3.6 m; under the others' beams
# (from base Z ~1694) ~7.5 m. Still to be checked in game with real lifts.
UP_Y = 1200.0
UP_Z = 940.0
UP_X = (-686.0, -452.0, 452.0, 686.0)
# Housings under the outer up ports: a painted beam (whole vanilla mesh, by reference) from the deck to the block's top.
UP_HOUSING_TOP = 857.0
UP_HOUSING_BOTTOM = 102.0
UP_HOUSINGS = [("PortHousing0", -686.0), ("PortHousing1", 686.0)]
# The four ports per kind, in CARGO_LAYOUTS order (vanilla component names).
CARGO_PORTS = {"Freight": ("Input0", "Input1", "Output0", "Output1"),
               "Fluid": ("PipeFactoryInput0", "PipeFactoryInput1", "PipeFactoryOutput0", "PipeFactoryOutput1")}


def port_placement(direction, index, kind="Freight"):
    """(location, rotation) of port number <index> for a port direction, or None for side ports (Y moved only)."""
    if direction == "Below":
        return (-300.0 if index < 2 else 300.0, BELOW_ROWS_Y[index % 2], BELOW_Z), FACING_DOWN
    if direction == "Up":
        return (UP_X[index], UP_Y, UP_Z), FACING_UP
    if direction in VERTICAL_DIRECTIONS:
        level = vertical_level(direction)
        if direction.endswith("Side"):
            # At the housing's mouth, out from the surface (VERTICAL_SIDE_PORT_Y).
            return (VERTICAL_SIDE_PORT_X[index], VERTICAL_SIDE_PORT_Y[level] + PORT_MOUTH[kind], VERTICAL_SIDE_PORT_Z[level]), None  # vanilla facing
        out = PORT_MOUTH[kind] if level == "Over" else -PORT_MOUTH[kind]
        return (VERTICAL_PORT_X[index], 0.0, VERTICAL_PORT_Z[level] + out), FACING_UP if level == "Over" else FACING_DOWN
    return None


def rotator_from_yz(y_axis, z_axis):
    """Rotation keywords turning local +Y onto y_axis and +Z onto z_axis (UE's FRotationMatrix::MakeFromYZ, then
    FMatrix::Rotator, for unit, perpendicular axes)."""
    x_axis = (y_axis[1] * z_axis[2] - y_axis[2] * z_axis[1], y_axis[2] * z_axis[0] - y_axis[0] * z_axis[2], y_axis[0] * z_axis[1] - y_axis[1] * z_axis[0])
    pitch = math.atan2(x_axis[2], math.hypot(x_axis[0], x_axis[1]))
    yaw = math.atan2(x_axis[1], x_axis[0])
    y0 = (-math.sin(yaw), math.cos(yaw), 0.0)
    roll = math.atan2(sum(a * b for a, b in zip(z_axis, y0)), sum(a * b for a, b in zip(y_axis, y0)))
    return dict(roll=round(math.degrees(roll), 4), pitch=round(math.degrees(pitch), 4), yaw=round(math.degrees(yaw), 4))


def port_frames(kind, layout, direction):
    """[(component name, mesh path, location, rotation keywords, scale)] of a base's port housings (PORT_HOUSINGS): every port
    of the vertical bases (origin plane on the surface, the port at the mouth); on the shipped Below and Up bases the
    ports stay where v0.1.0 put them (belts already built on them) and the housing is fitted behind them: Below, hanging
    under the deck (its back 38 cm into it); Up, under the two middle ports, its back in the raised block (the outer two
    stand on housing posts: pipe ports with their ring on top, belt ports with their floor hole only)."""
    if direction not in VERTICAL_DIRECTIONS and direction not in ("Below", "Up"):
        return []
    out = []
    for index in range(4):
        (x, y, z), _ = port_placement(direction, index, kind)
        if direction == "Up" and abs(x) >= 575.0 and kind == "Freight":
            continue   # their floor holes (AOSPortHole) are the look; a pipe port has none, so it gets its ring (to dev170: a bare post)
        if direction.endswith("Side"):
            facing, up = (0.0, 1.0, 0.0), (0.0, 0.0, 1.0)
        elif direction in ("Over", "Up"):
            facing, up = (0.0, 0.0, 1.0), (1.0, 0.0, 0.0)
        else:
            facing, up = (0.0, 0.0, -1.0), (1.0, 0.0, 0.0)
        right = (facing[1] * up[2] - facing[2] * up[1], facing[2] * up[0] - facing[0] * up[2], facing[0] * up[1] - facing[1] * up[0])
        # The port in the housing's frame: at the mouth, in the opening (a sideways belt 35 cm under its middle).
        local = (0.0, PORT_MOUTH[kind], PORT_OPENING_Z[kind] - (BELT_DROP if kind == "Freight" and direction.endswith("Side") else 0.0))
        if kind == "Freight" and direction.endswith("Side"):
            local = (local[0], SIDE_BELT_HOUSING_BEHIND_PORT, local[2])
        if kind == "Fluid" and direction == "Over":
            local = (local[0], local[1] - OVER_RING_LIFT, local[2])
        offset = [local[0] * right[i] + local[1] * facing[i] + local[2] * up[i] for i in range(3)]
        mesh = PORT_HOUSINGS[kind][0 if CARGO_LAYOUTS[layout][index] else 1]
        out.append((f"PortMouth{index}", mesh,
                    (round(x - offset[0], 3), round(y - offset[1], 3), round(z - offset[2], 3)), rotator_from_yz(facing, up), (1.0, 1.0, 1.0)))
        if kind == "Freight" and direction.endswith("Side"):
            out.append((f"PortBack{index}", f"{MESH_DIR}/SM_OS_PortBack", (round(x - offset[0], 3), SIDE_BELT_BACK_Y[vertical_level(direction)], round(z - offset[2], 3)),
                        rotator_from_yz(facing, up), (1.0, 1.0, 1.0)))
    return out


# The pipe rings on ports facing up are solid behind their opening (Z 805..900, the port at 940), like a machine's port: the
# inner two stand past the deck's collision (it ends at Y 1194.5, the ports are at 1200), and the build gun aimed at them
# went through to the ground (dev177). Belt ports have their floor hole there, and all other ports a surface behind them.
UP_RING_SOLID_Z = (805.0, 900.0)
UP_RING_SOLID_HALF = 100.0


def port_solids(kind, layout, direction):
    """[(component name, centre, half extent)] of the invisible boxes in a base's pipe rings (UBoxComponents)."""
    if kind != "Fluid" or direction != "Up":
        return []
    low, high = UP_RING_SOLID_Z
    return [(f"PortSolid{index}", (port_placement(direction, index, kind)[0][0], port_placement(direction, index, kind)[0][1], (low + high) * 0.5),
             (UP_RING_SOLID_HALF, UP_RING_SOLID_HALF, (high - low) * 0.5)) for index in range(4)]


CARGO_VANILLA = {"Freight": ("Build_TrainDockingStation", "Desc_TrainDockingStation", "Recipe_TrainDockingStation"),
                 "Fluid": ("Build_TrainDockingStationLiquid", "Desc_TrainDockingStationLiquid", "Recipe_TrainDockingStationLiquid")}
# Names: the build menu shows two lines of about 16 characters, so a name must fit that to tell the pieces apart.
CARGO_WORDS = {"Freight": ("Freight", "freight cars", "belt"), "Fluid": ("Fluid", "fluid freight cars", "pipe")}
CARGO_MENU_ORDER = {"Freight": 1.0, "Fluid": 3.0}


def cargo_texts(kind, layout, direction):
    """(display name, description). Mixed: the menu entry, which also names the build modes."""
    noun, cars, port = CARGO_WORDS[kind]
    display = {"": f"{noun} Base", "In": f"{noun} Loading Base", "Out": f"{noun} Unloading Base"}[layout]
    display += {"": "", "Below": " (Ports Below)", "Up": " (Ports Above)", "Over": " (Over Track)", "Under": " (Under Track)",
                "OverSide": " (Over, Side)", "UnderSide": " (Under, Side)"}[direction]
    what = {"": f"Loads and unloads {cars}.",
            "In": f"Loads {cars} from four {port} inputs. Always loads: it has no outputs.",
            "Out": f"Unloads {cars} to four {port} outputs. Always unloads: it has no inputs."}[layout]
    where = {"": f"{port.capitalize()} ports on the side.",
             "Below": f"{port.capitalize()} ports underneath, so platforms can sit side by side.",
             "Up": f"{port.capitalize()} ports facing up along the outer edge, for "
                   f"{'lifts' if port == 'belt' else 'pipes'} coming down from above.",
             "Over": f"One foundation wide: the box stands over the track, {port} ports on its top.",
             "Under": f"One foundation wide: the car is lowered into a pit under the track, {port} ports underneath.",
             "OverSide": f"One foundation wide: the box stands over the track, {port} ports on one side at the base's "
                         f"edge. Only usable at the end of a row or next to a gap.",
             "UnderSide": f"One foundation wide: the car is lowered into a pit under the track, {port} ports on one side at the "
                          f"base's edge, below the floor. Only usable at the end of a row or next to a gap."}[direction]
    hint = (" Use the build mode key for a loading-only (four inputs) or unloading-only (four outputs) version."
            if layout == "" else "")
    return display, f"{what} {where}{hint}"


# piece -> (vanilla build, vanilla descriptor, vanilla recipe, display name, description,
#           cargo (kind, layout, direction) or None, menu order)
PIECES = {
    "Station": ("Build_TrainStation", "Desc_TrainStation", "Recipe_TrainStation", "Station Base",
                "The train station base of an Open Stations platform. Trains stop here and it powers the track. "
                "Gantries and walkways snap onto it.", None, 0),
    # Mirror of Station: deck on -Y (Modular Stations 2.0 has both hands for station bases; cargo/empty are one hand).
    "StationRight": ("Build_TrainStation", "Desc_TrainStation", "Recipe_TrainStation", "Station Base (Mirrored)",
                     "A station with its deck on the other side of the track, for back-to-back pairs.", None, 0.5),
}
CARGO_PIECES = {"Freight": [], "Fluid": []}  # with a recipe and menu entry (mixed layout)
LAYOUT_ONLY = []  # built through the build mode key only (no recipe)
for _kind, _vanilla in CARGO_VANILLA.items():
    for _layout_index, _layout in enumerate(CARGO_LAYOUTS):
        for _direction_index, _direction in enumerate(CARGO_DIRECTIONS):
            _name = f"{_kind}{_layout}{_direction}"
            PIECES[_name] = (*_vanilla, *cargo_texts(_kind, _layout, _direction), (_kind, _layout, _direction),
                             CARGO_MENU_ORDER[_kind] + 0.1 * _direction_index)
            (LAYOUT_ONLY if _layout else CARGO_PIECES[_kind]).append(_name)
PIECES["Empty"] = ("Build_TrainPlatformEmpty", "Desc_TrainPlatformEmpty", "Recipe_TrainPlatformEmpty", "Empty Base",
                   "A platform with no function, to fill gaps in a station.", None, 5)
# Over/under station and empty bases: the frame only (no box), one foundation wide, to line up with the over/under cargo
# bases. The station keeps its name sign and power outlet, on the frame's +Y side. The under ones have no pit (nothing to
# lower): the frame's rails lie on the ground, and they claim no room below it.
VERTICAL_PLAIN = {}
for _base, _order, _what in (("Station", 0.6, "Trains stop here and it powers the track. The name sign and power outlet "
                                              "stand at its edge."),
                             ("Empty", 5.1, "A platform with no function, to fill gaps in a station.")):
    for _index, _level in enumerate(("Over", "Under")):
        _where = ("a frame over the track, to line up with over-track bases" if _level == "Over"
                  else "a frame at the track's edges, to line up with under-track bases")
        PIECES[f"{_base}{_level}"] = (*PIECES[_base][:3], f"{PIECES[_base][3]} ({_level} Track)",
                                      f"One foundation wide: {_where}. {_what}", None, _order + 0.1 * _index)
        VERTICAL_PLAIN[f"{_base}{_level}"] = _level
CARGO = tuple(CARGO_PIECES["Freight"] + CARGO_PIECES["Fluid"] + LAYOUT_ONLY)
# Over/under bases (no side deck, no gantry): the cargo ones, then the frame-only ones.
VERTICAL_CARGO = tuple(name for name in CARGO if PIECES[name][5][2] in VERTICAL_DIRECTIONS)
VERTICAL = VERTICAL_CARGO + tuple(VERTICAL_PLAIN)


def piece_level(piece):
    """"Over" / "Under" for an over/under base."""
    return VERTICAL_PLAIN[piece] if piece in VERTICAL_PLAIN else vertical_level(PIECES[piece][5][2])


def skeleton_location(piece):
    """Where a cargo base's crane skeleton (and the box on it) sits."""
    direction = PIECES[piece][5][2]
    return VERTICAL_SKELETON[vertical_level(direction)] if direction in VERTICAL_DIRECTIONS else (0.0, CARGO_SKELETON_SHIFT_Y, 0.0)

# Our schematic -> pieces it unlocks. Must match OpenStations::UnlockRules (OpenStationsConstants.h).
SCHEMATICS = {
    "Station": ("Station Base", ["Station", "StationRight", "StationOver", "StationUnder"]),
    "Freight": ("Freight Bases", CARGO_PIECES["Freight"]),
    "Fluid": ("Fluid Bases", CARGO_PIECES["Fluid"]),
    "Empty": ("Empty Bases", ["Empty", "EmptyOver", "EmptyUnder"]),
}

# ---- Phase 3: gantries, walkway, end stops ----------------------------------------------------------------------
PIECE_CLASS = "/Script/OpenStations.OSStationPiece"
SCREEN_CLASS = "/Script/OpenStations.OSStatusScreen"  # its child: the freight status screen
ATTACH = "/Script/OpenStations.OSAttach_{}"
STEEL_BEAM = f"{GAME}/Resource/Parts/SteelPlate/Desc_SteelPlate.Desc_SteelPlate_C"  # internal name of the Steel Beam
STEEL_PIPE = f"{GAME}/Resource/Parts/SteelPipe/Desc_SteelPipe.Desc_SteelPipe_C"
IRON_PLATE = f"{GAME}/Resource/Parts/IronPlate/Desc_IronPlate.Desc_IronPlate_C"
IRON_ROD = f"{GAME}/Resource/Parts/IronRod/Desc_IronRod.Desc_IronRod_C"
CABLE = f"{GAME}/Resource/Parts/Cable/Desc_Cable.Desc_Cable_C"

# Piece space (cm). A base has one gantry slot, on its deck side; a gantry's socket is its origin, at its foot. Pieces are 16 m along the track (X), like the bases.

# Kit sets. A gantry's foot (pivot) is where Modular Stations put theirs, so converted gantries resolve by position:
# (Y, Z) in base space on station/empty bases (S) and freight/fluid bases (C). The gantry and walkway Blueprints carry
# both sets (components tagged OSKit_S / OSKit_C); AOSStationPiece shows the set for its base kind. Both sets end in
# the same place in base space: the beam (the vanilla gantry's, at its vanilla height) reaches the pair midpoint (base
# Y -400), so rows of mixed bases line up and the middle pieces need one height.
KIT_SETS = {"S": (972.0, 0.0), "C": (1095.0, 740.0)}
KIT_TAG = {"S": "OSKit_S", "C": "OSKit_C", "K": "OSKit_K", "F": "OSKit_F", "W": "OSKit_W", "T": "OSKit_T"}
# The sets that show until the piece knows its base, and in the build preview.
START_KITS = (None, "S", "W")
# Walkways have two more sets: the narrow catwalk on a crane gantry (Freight/Fluid Gantry on a freight/fluid base),
# K; and the catwalk of the station gantry's other half on a station/empty base, F (S mirrored along the track).
WALKWAY_KITS = ("S", "C", "K", "F")
# Gantry styles whose roof is lopsided along the track: in a back-to-back pair one gantry shows the vanilla gantry's other
# half (AOSStationPiece::UpdateHalf), mesh Gantry_<style>_<kit>_Far.
TWO_HALVES = ("Station",)
PAIR_MID_BASE_Y = 400.0      # base space: beams reach Y -400, the midpoint between two back-to-back tracks
MIDDLE_SLOT_BASE_Z = 1850.0  # base space: Modular Stations' middle position is (0, -800, 1850) (measured in a converted save)
# Gantry styles: the vanilla gantry each is cut from (OSRuntimeSlice.cpp), and the height of its beam's underside (base
# Z; measured on the vanilla meshes): station platform, freight platform, fluid platform.
STYLES = ("Station", "Freight", "Fluid")
BEAM_UNDERSIDE = {"Station": 1760.0, "Freight": 1694.0, "Fluid": 1694.0}
# Beam end: tagged parts a gantry shows while nothing continues its beam (AOSStationPiece::UpdateBeamEnd).
BEAM_END_TAG = "OSBeamEnd"


def kit_geometry(kit):
    """(reach from the foot to the pair midpoint, middle slot location), in the gantry's frame."""
    foot_y, foot_z = KIT_SETS[kit]
    reach = foot_y + PAIR_MID_BASE_Y
    middle_slot = (0.0, -(foot_y + 2.0 * PAIR_MID_BASE_Y), MIDDLE_SLOT_BASE_Z - foot_z)
    return reach, middle_slot

# Gantry mounting points, matching Modular Stations 2.0 (measured from converted pieces in convert test t4, to +-2 cm),
# so converted gantries and walkways resolve to our slots by position: (Y on the deck, Z) per base kind, mirrored
# to -Y with yaw 180 for the other side.
BASE_GANTRY_SLOT = {"Station": (972.0, 0.0), "StationRight": (972.0, 0.0), "Empty": (972.0, 0.0),
                    **{name: (1095.0, 740.0) for name in CARGO}}


def has_gantry_slot(piece):
    """Bases with ports above take no gantry, nor do over/under bases (no deck beside the track)."""
    if piece in VERTICAL_PLAIN:
        return False
    return not (piece in PIECES and len(PIECES[piece]) > 5 and PIECES[piece][5] and PIECES[piece][5][2] in ("Up",) + VERTICAL_DIRECTIONS)


# Freight status screen: one slot per freight or fluid base. Its panel stands over the outer wall, in front of the gantry's foot
# (which ends at base Y 1188), on two legs down the wall's face (Y 1190..1205, up to Z 724) between the ports (free for
# |X| < 185, and under Z 690 not even that on fluid bases, whose pipe port is in the middle). Lifts on ports above keep
# |X| > 340 at the same Y. Over- and under-track bases have no wall: it stands on the frame's +Y rail (top Z 1680, or 0), set W
# or T of its legs (AOSStationPiece::ScreenKitTagFor).
SCREEN_WALL_SLOT = (0.0, 1205.0, 857.0)
SCREEN_STAND = 100.0         # the T legs: the slot is this far over the rail
SCREEN_PANEL = ((-150.0, 10.0, 20.0), (150.0, 22.0, 212.0))   # the painted panel, in the piece's frame (+Y in front)
SCREEN_FACE = (288.0, 180.0)                                   # the picture (OSStatusScreen.cpp TargetSize has its shape)
SCREEN_FACE_TAG = "OSScreenFace"
SCREEN_LEG_X = 130.0
SCREEN_LEGS = {"W": (-167.0, 200.0), "T": (-100.0, 130.0)}     # kit set -> (foot Z, length)


def screen_slot(piece):
    """(location, yaw) of a base's screen slot, or None (stations and empty bases)."""
    if piece not in CARGO:
        return None
    if piece in VERTICAL:
        return (0.0, VERTICAL_POST_Y, frame_rail_z(piece) + 50.0 * VERTICAL_BEAM_SCALE + SCREEN_STAND), SAME_WAY
    return SCREEN_WALL_SLOT, SAME_WAY


WALKWAY_ON_GANTRY = (0.0, -372.0, 0.0)  # a walkway's pivot relative to its gantry's pivot (Modular Stations 2.0)

# One-sided bases (Modular Stations 2.0 geometry, measured in survey s2): the track at Y=0, the deck from the track's
# edge (Y 290) out to Y 1314, on +Y, or -Y for the mirrored station. Back to back, two bases' tracks are 8 m apart.
DECK_SIDE = {"StationRight": -1.0}  # default +1
ONE_SIDED = ("Station", "StationRight", "Empty") + tuple(name for name in CARGO if name not in VERTICAL)
# Deck asset per base: the shipped slab, which OSRuntimeSlice.cpp fills at load. Already in the base's frame. Empty uses
# the station deck; cargo bases with ports below or above one without the vanilla platform's side ports (Blank).
DECK_SLICE = {"Station": "Deck_Station", "StationRight": "Deck_StationRight", "Empty": "Deck_Station",
              **{name: f"Deck_{PIECES[name][5][0]}{'Blank' if PIECES[name][5][2] in ('Below', 'Up') else ''}" for name in CARGO}}
MESH_DIR = f"{ROOT}/Meshes"
# The shipped meshes hold no game geometry: plain boxes (min, max), roughly the piece's size, which show only if the
# runtime cut fails. The cuts are in OSRuntimeSlice.cpp (same names: SM_OS_<name>).
def _deck(y0, y1):
    return ((-800.0, y0, 0.0), (800.0, y1, 101.0))


PLACEHOLDER_MESHES = {"Deck_Station": _deck(415.0, 1310.0), "Deck_StationRight": _deck(-1310.0, -415.0),
                      "Deck_Freight": _deck(400.0, 1313.0), "Deck_Fluid": _deck(400.0, 1308.0),
                      "Deck_FreightBlank": _deck(400.0, 1295.0), "Deck_FluidBlank": _deck(400.0, 1301.0)}
for _style in STYLES:
    _under = BEAM_UNDERSIDE[_style]
    for _kit, (_, _foot_z) in KIT_SETS.items():
        _reach = KIT_SETS[_kit][0] + PAIR_MID_BASE_Y
        PLACEHOLDER_MESHES[f"Gantry_{_style}_{_kit}"] = ((-225.0, -_reach, max(102.0, 857.0 * (_kit == "C")) - _foot_z),
                                                         (225.0, 110.0, 2005.0 - _foot_z))
    PLACEHOLDER_MESHES[f"Span_{_style}"] = ((-225.0, -400.0, _under - MIDDLE_SLOT_BASE_Z), (225.0, 400.0, 2005.0 - MIDDLE_SLOT_BASE_Z))
    PLACEHOLDER_MESHES[f"BeamEnd_{_style}"] = ((-225.0, -45.0, _under - MIDDLE_SLOT_BASE_Z), (225.0, 400.0, 2005.0 - MIDDLE_SLOT_BASE_Z))
# Walkway: the tower's catwalk floor (OSRuntimeSlice.cpp: raised 6 m on cargo bases).
PLACEHOLDER_MESHES["Walkway_S"] = ((-800.0, -180.0, 740.0), (800.0, 284.0, 800.0))
PLACEHOLDER_MESHES["Walkway_C"] = ((-800.0, -180.0, 600.0), (800.0, 592.0, 660.0))
PLACEHOLDER_MESHES["Walkway_K"] = ((-800.0, 272.0, 600.0), (800.0, 592.0, 660.0))
PLACEHOLDER_MESHES["Walkway_F"] = PLACEHOLDER_MESHES["Walkway_S"]
# Footbridge (OSRuntimeSlice.cpp BridgeRecipe): from the front edge of a walkway's floor (walkway Y -170.7) to the pair
# midpoint. kit set -> (walkway's floor top Z in its frame, reach, the deck's height over that floor). Station bases: steps up
# over a tank car (top base Z 775), the deck at base Z 945; freight and fluid bases: level, base Z 1391.
WALKWAY_EDGE_Y = -170.7
BRIDGE_KITS = {"S": (791.0, 829.0, 154.0), "C": (651.0, 952.0, 0.0)}
# Walkway sets a footbridge fits (S and F in the same place). Not K: its catwalk is behind the crane.
BRIDGE_SLOTS = {"S": "S", "F": "S", "C": "C"}
for _kit in BRIDGE_SLOTS:
    PLACEHOLDER_MESHES[f"Walkway_{_kit}_Open"] = PLACEHOLDER_MESHES[f"Walkway_{_kit}"]
for _kit, (_, _reach, _deck_z) in BRIDGE_KITS.items():
    PLACEHOLDER_MESHES[f"Bridge_{_kit}"] = ((-135.0, -_reach, _deck_z - 38.0), (135.0, 0.0, _deck_z))
PLACEHOLDER_MESHES["BridgeEnd"] = ((-135.0, -21.0, -38.0), (135.0, 0.0, 0.0))
# Stairs (OSRuntimeSlice.cpp StairsRecipe): from the back edge of a station or empty base's walkway down to the deck. One
# model for both halves: its landing is clear of either tower. (X, Y, Z) of the top of the flight in the walkway's frame; the
# flight runs along the base toward -X (the piece's +Y).
STAIRS_ON_WALKWAY = (575.0, 579.0, 791.0)
STAIRS_YAW = 90.0
STAIRS_SLOTS = ("S", "F")
STAIRS_DROP, STAIRS_LENGTH = 691.0, 945.0
PLACEHOLDER_MESHES["Stairs"] = ((-444.0, -200.0, -STAIRS_DROP), (100.0, 974.0, 0.0))
# Connecting stairs (OSRuntimeSlice.cpp LinkRecipe): along the same walkways up to the higher one of the next base, either way.
# The foot's (X, Y, Z) in the walkway's frame, toward +X (negate X for the other way); the piece's -Y leads up.
LINK_ON_WALKWAY = (80.0, 160.0, 791.0)
LINK_LENGTH, LINK_RISE = 720.0, 600.0
PLACEHOLDER_MESHES["Link"] = ((-100.0, -LINK_LENGTH, 0.0), (100.0, 0.0, LINK_RISE))
PLACEHOLDER_MESHES["LinkEnd"] = ((-100.0, -21.0, -38.0), (100.0, 0.0, 0.0))
# Ground stairs (OSRuntimeSlice.cpp GroundStairsRecipe): from the back of a freight or fluid base's wide walkway down to the
# ground, two flights along the base. The top's (X, Y, Z) in the walkway's frame, turned as the other stairs.
GROUND_ON_WALKWAY = (595.0, 692.0, 651.0)
GROUND_DROP = 1391.0
PLACEHOLDER_MESHES["Ground"] = ((-100.0, -200.0, -GROUND_DROP), (300.0, 1125.0, 0.0))
# The wide walkway with an opening in its back railing for them, without and with the footbridge's in its front railing.
for _open in ("Back", "OpenBack"):
    PLACEHOLDER_MESHES[f"Walkway_C_{_open}"] = PLACEHOLDER_MESHES["Walkway_C"]
for _style in TWO_HALVES:
    for _kit in KIT_SETS:
        PLACEHOLDER_MESHES[f"Gantry_{_style}_{_kit}_Far"] = PLACEHOLDER_MESHES[f"Gantry_{_style}_{_kit}"]
PLACEHOLDER_MESHES["NameSign"] = ((-22.0, -572.0, -92.0), (22.0, 572.0, 92.0))
PLACEHOLDER_MESHES["PortBack"] = ((-98.0, -1.0, 78.0), (98.0, 1.0, 273.0))
PLACEHOLDER_MATERIAL = "/Game/FactoryGame/Buildable/-Shared/Material/MI_Factory_01"
SCREEN_FACE_MESH = f"{MESH_DIR}/SM_OS_ScreenFace"   # ours, a flat picture area: not cut from anything
SEED_MESH = "/Engine/BasicShapes/Cube"  # duplicated, then rebuilt as our slab (Python has no StaticMesh factory)
# Vanilla cargo visuals to hide (kept as components: code looks some of them up). The container box stays (the cargo
# slide's target, OSCargoSlideComponent.cpp). The ladders stood outside the new footprint or inside the deck block.
CARGO_HIDE = ["FGColoredInstanceMeshProxy", "MainMesh_skl", "SkeletalMeshProxy", "BP_LadderComponent"]
# The container box hangs from the hidden crane skeleton (MainMesh_skl, pose frozen while hidden). The deck is vanilla's
# outer strip moved 400 cm toward the track, so the skeleton moves with it: unmoved, the box sat at base Y 790..1462
# (dev53 PARTS), covering the outer port housings and 1.5 m past the deck's edge. Moved, it sits
# on the deck's cradle where vanilla has it relative to its platform. Vanilla gives the box no collision (it is a crane
# part there); here it stands still on the deck, so it blocks like the deck (its mesh has one simple box).
CARGO_SKELETON_SHIFT_Y = -400.0
CARGO_BOX = {"Freight": "SM_DockingContainer_01", "Fluid": "SM_DockingContainerLiquid_01"}
POWER_ON_DECK = (0.0, 1200.0, 840.0)  # vanilla: (0, 2025, 1665) on the hidden building
# Station bases: the name sign (vanilla's own board and screens, smaller) on two legs at the deck's outer edge, beside where
# a gantry's tower stands (X -774..241), and a wall outlet standing on it for the station's power lines. Low, so a station
# without a gantry needs no headroom. On the mirrored station the positions are mirrored (X and Y negated); the rotations
# stay, so the sign faces the same actor-local way on both.
SIGN_SCALE = 0.45                      # the board: 5.2 m x 0.83 m
SIGN_LEGS_X = (320.0, 720.0)
SIGN_Y = 1170.0                        # the deck's flat top ends at Y 1235 (its edge steps down); gantry clearance to 1122
SIGN_LEG_MESH = f"{GAME}/Buildable/Factory/SignPole/Mesh/SM_SignPole_200cm"
DECK_TOP = 100.0
SIGN_LEG_HEIGHT = 240.0                # room to walk under the board
SIGN_BOARD_HALF = SIGN_SCALE * PLACEHOLDER_MESHES["NameSign"][1][2]
SIGN_CENTRE_Z = DECK_TOP + SIGN_LEG_HEIGHT + SIGN_BOARD_HALF
OUTLET_MESH = f"{GAME}/Buildable/Factory/PowerPoleWall/Mesh/SM_PowerPoleWall_MK1"
OUTLET_Z = SIGN_CENTRE_Z + SIGN_BOARD_HALF - 11.0   # its wall face is at mesh X 11; pitched up, that is its foot
OUTLET_WIRE = 80.0                     # the vanilla wall outlet's wire point, along mesh X
OUTLET_LINKS = 4                       # as the vanilla Mk.1 wall outlet (vanilla stations: 1, or 2 with daisy chaining)
# Over/under stations: the sign and its outlet stand low at the +Y edge, in line with the frame's posts (Y 340..400; a
# freight car reaches Y 280), so the outlet stays in reach: on the ground (over) or on the ground rail (under, top Z 60).
VERTICAL_SIGN_FLOOR = {"Over": 0.0, "Under": 60.0}
VERTICAL_SIGN_LEGS_X = (220.0, 620.0)  # 1 m in from the deck layout: the board (X 163..677) and outlet clear the posts (X 740)


# Slot yaw: the game's attachment snapping turns the snapping piece to face AGAINST the slot (its yaw = slot yaw + 180,
# our sockets being at yaw 0). Measured in the dev25 showcase: with slot yaw 0 every gantry came out at yaw 180 on a
# yaw-0 base, reaching out over its own deck instead of over the track, unlike Modular Stations' (and converted) gantries
# at yaw 0, and end stops, spans and caps came out turned against their gantry. So a slot whose piece should face the
# same way as its parent has yaw 180.
SAME_WAY = 180.0
OPPOSITE_WAY = 0.0


def gantry_points():
    """A gantry's attachment points: socket and walkway slot (shared), a middle slot per kit set."""
    points = [("OS_Socket", "GantrySocket", (0.0, 0.0, 0.0), 0.0, None),
              ("OS_TopSlot", "GantryTopSlot", WALKWAY_ON_GANTRY, SAME_WAY, None)]
    for kit in KIT_SETS:
        _, middle_slot = kit_geometry(kit)
        # Over the next track; a span hangs here, facing like the gantry (its +Y back at it).
        points.append((f"OS_MiddleSlot_{kit}", "GantryMiddleSlot", middle_slot, SAME_WAY, kit))
    return points


# name -> (kind, display, description, cost, clearance box (centre, size) or a list of them,
#          attachment points [(component, type, location, yaw, kit set or None)])
# Clearance (piece space): the tower only for gantries (the beam meets the partner's, spans hang off its end), the
# catwalk for walkways (S floor at Z 740..800, C at 600..660, railings ~1 m), the beam section for spans.
# Gantry tower, measured from the cut meshes (piece X): Station S -774..241, Station C -791..425, Freight/Fluid S
# -418..423, Freight/Fluid C -239..227. The box stays 10 cm inside the base's 16 m (X +-800): dev38's -820..280 reached
# 20 cm into the next base and every gantry next to a neighbour on that side failed with FGCDEncroachingClearance.
GANTRY_CLEARANCE = ((-180.0, 0.0, 900.0), (1220.0, 300.0, 1600.0))  # X -790..430
# Player-facing style names: after the game building each style comes from. The internal names
# (STYLES) are the short forms, in class and mesh names. Older builds named them Square/Round.
STYLE_NAME = {"Station": "Station", "Freight": "Freight", "Fluid": "Fluid"}
STYLE_SOURCE = {"Station": "Train Station", "Freight": "Freight Platform", "Fluid": "Fluid Freight Platform"}
STATION_PIECES = {}
# Gantries that bring the vanilla crane to a freight or fluid base (OSCraneDrive); the Station style keeps the side loader.
CRANE_GANTRIES = ("Gantry_Freight", "Gantry_Fluid")
for _style in STYLES:
    STATION_PIECES[f"Gantry_{_style}"] = (
        "GANTRY", f"{STYLE_NAME[_style]} Gantry",
        f"The gantry of the game's {STYLE_SOURCE[_style]}, over the track. Snaps onto an Open Stations base; using it opens "
        f"the station or platform below. Built on a base that has a base back to back with it, it also builds the matching "
        f"gantry on that base, for free (dismantling that one refunds nothing). Its beam end closes by itself where nothing "
        f"continues it." + (" On a freight or fluid base it brings the platform's crane, which then moves the containers over "
                            "the top instead of the side loader." if f"Gantry_{_style}" in CRANE_GANTRIES else ""),
        [(STEEL_BEAM, 6), (STEEL_PIPE, 6)],
        GANTRY_CLEARANCE,
        gantry_points())
    STATION_PIECES[f"Span_{_style}"] = (
        "SPAN", f"{STYLE_NAME[_style]} Middle Span",
        f"An 8 m section of a {STYLE_NAME[_style]} Gantry's beam over a through track, between two gantries. Snaps onto "
        f"a gantry's middle slot, over the next track; using it opens the station or platform of its gantry.",
        [(STEEL_BEAM, 4), (STEEL_PIPE, 4)],
        ((0.0, 0.0, 0.0), (1600.0, 760.0, 300.0)),
        [("OS_Socket", "MiddleSocket", (0.0, 0.0, 0.0), 0.0, None)])
STATION_PIECES["Walkway"] = (
    "WALKWAY", "Gantry Walkway", "The catwalk on a gantry's tower. Snaps onto a gantry. On a Freight or Fluid "
    "Gantry over a freight or fluid base it is a narrower one, clear of the crane.",
    [(IRON_PLATE, 4), (IRON_ROD, 4)],
    ((0.0, 52.0, 730.0), (1580.0, 460.0, 340.0)),
    [("OS_Socket", "WalkwaySocket", (0.0, 0.0, 0.0), 0.0, None)]
    + [(f"OS_BridgeSlot_{_kit}", "WalkwayBridgeSlot", (0.0, WALKWAY_EDGE_Y, BRIDGE_KITS[_set][0]), SAME_WAY, _kit) for _kit, _set in BRIDGE_SLOTS.items()]
    + [(f"OS_StairsSlot_{_kit}", "WalkwayStairsSlot", STAIRS_ON_WALKWAY, SAME_WAY + STAIRS_YAW, _kit) for _kit in STAIRS_SLOTS]
    + [(f"OS_LinkSlot{_name}_{_kit}", "WalkwayLinkSlot", (_way * LINK_ON_WALKWAY[0], *LINK_ON_WALKWAY[1:]), SAME_WAY + _way * 90.0, _kit)
       for _kit in STAIRS_SLOTS for _name, _way in (("A", 1.0), ("B", -1.0))]
    + [("OS_GroundSlot_C", "WalkwayGroundSlot", GROUND_ON_WALKWAY, SAME_WAY + STAIRS_YAW, "C")])
# Clearance: a person's height over the steps and the deck (one box for both sets), clear of the train below.
STATION_PIECES["Bridge"] = (
    "BRIDGE", "Footbridge", "A footbridge from a Gantry Walkway over the track. Snaps onto the walkway's front, not onto the "
    "narrow one beside a crane. On a station or empty base it climbs over the train, on a freight or fluid base it runs level. "
    "Built from both sides of a back-to-back pair, the two halves meet in the middle; its end closes by itself where nothing "
    "meets it.",
    [(STEEL_BEAM, 2), (IRON_PLATE, 6), (IRON_ROD, 4)],
    ((0.0, -405.0, 155.0), (300.0, 790.0, 190.0)),
    [("OS_Socket", "BridgeSocket", (0.0, 0.0, 0.0), 0.0, None)])
# Clearance: the landing, and the flight in four stretches, so what stands under it (the name sign, belts) isn't in its way.
_STRETCH, _STRETCH_DROP = STAIRS_LENGTH / 4.0, STAIRS_DROP / 4.0
STATION_PIECES["Stairs"] = (
    "STAIRS", "Walkway Stairs", "Stairs from a Gantry Walkway down to the deck. Snaps onto the back of the walkway of a station or "
    "empty base.",
    [(STEEL_BEAM, 2), (IRON_PLATE, 8), (IRON_ROD, 4)],
    [((-174.0, -100.0, 85.0), (528.0, 190.0, 200.0))]
    + [((0.0, _STRETCH * (_i + 0.5), 85.0 - _STRETCH_DROP * (_i + 0.5)), (190.0, _STRETCH, 200.0 + _STRETCH_DROP)) for _i in range(4)],
    [("OS_Socket", "StairsSocket", (0.0, 0.0, 0.0), 0.0, None)])
_LINK_STRETCH, _LINK_STRETCH_RISE = LINK_LENGTH / 4.0, LINK_RISE / 4.0
STATION_PIECES["Link"] = (
    "LINK", "Connecting Stairs", "Stairs from the Gantry Walkway of a station or empty base up to the higher walkway of the freight or "
    "fluid base next to it. Snaps onto the walkway's floor, toward either end. The higher walkway must be the wide one, on a "
    "Station Gantry; where there is none, a railing closes the top.",
    [(STEEL_BEAM, 2), (IRON_PLATE, 6), (IRON_ROD, 4)],
    [((0.0, -_LINK_STRETCH * (_i + 0.5), 105.0 + _LINK_STRETCH_RISE * (_i + 0.5)), (190.0, _LINK_STRETCH - 2.0, 180.0 + _LINK_STRETCH_RISE)) for _i in range(4)],
    [("OS_Socket", "LinkSocket", (0.0, 0.0, 0.0), 0.0, None)])
# Clearance: the top landing, the upper flight, the landing halfway with its legs, the lower flight (in the other direction).
_GROUND_STRETCH_DROP = GROUND_DROP / 8.0
STATION_PIECES["Ground"] = (
    "GROUND", "Ground Stairs", "Stairs from the Gantry Walkway of a freight or fluid base down to the ground behind it. Snaps onto the "
    "walkway's back. Only on bases with their ports below, and only on the wide walkway of a Station Gantry.",
    [(STEEL_BEAM, 6), (IRON_PLATE, 16), (IRON_ROD, 8)],
    [((-2.0, -100.0, 85.0), (190.0, 190.0, 200.0)), ((100.0, 1005.0, -GROUND_DROP / 2.0 + 85.0), (390.0, 230.0, 200.0)),
     ((100.0, 1035.0, -GROUND_DROP * 0.75 - 10.0), (386.0, 46.0, GROUND_DROP / 2.0 - 20.0))]
    + [((0.0, _STRETCH * (_i + 0.5), 85.0 - _GROUND_STRETCH_DROP * (_i + 0.5)), (190.0, _STRETCH, 200.0 + _GROUND_STRETCH_DROP)) for _i in range(4)]
    + [((200.0, STAIRS_LENGTH - _STRETCH * (_i + 0.5), 105.0 - GROUND_DROP / 2.0 - _GROUND_STRETCH_DROP * (_i + 0.5)),
        (190.0, _STRETCH, 160.0 + _GROUND_STRETCH_DROP)) for _i in range(4)],
    [("OS_Socket", "GroundSocket", (0.0, 0.0, 0.0), 0.0, None)])
# Clearance: the panel. The gantry's box reaches over it: AOSStationPieceHologram lets those two share a base.
STATION_PIECES["Screen"] = (
    "SCREEN", "Freight Status Screen", "Shows whether a freight or fluid base loads or unloads trains, how full it is, what is in it, and "
    "how much its belts or pipes bring in and take out. Snaps onto the base, over its outer wall (on an over- or under-track base, "
    "onto its frame). Needs no power.",
    [(IRON_PLATE, 4), (CABLE, 2)],
    (tuple((SCREEN_PANEL[0][_i] + SCREEN_PANEL[1][_i]) / 2.0 for _i in range(3)), (296.0, 12.0, 190.0)),
    [("OS_Socket", "ScreenSocket", (0.0, 0.0, 0.0), 0.0, None)])
STATION_PIECE_ORDER = ["Gantry_Station", "Gantry_Freight", "Gantry_Fluid", "Walkway", "Bridge", "Stairs", "Link", "Ground", "Screen", "Span_Station", "Span_Freight", "Span_Fluid"]
PIECES_SCHEMATIC = "Pieces"

# ---- Build menu: our own tab, its sections and quick-switch groups ----
# The tab sits right after the vanilla Transport tab (BC_Vehicles), with a plain white glyph like the vanilla tabs'
# (Tools/icons/Tab_OpenStations.png, drawn by Tools/make_build_icons.py). Layout-only classes have no menu place.
MENU_DIR = f"{ROOT}/Buildable/Menu"
OLD_SUBCATEGORY = f"{ROOT}/Buildable/SC_OpenStations"   # the menu before the own tab; removed so it does not ship
MENU_TAB = "BC_OpenStations"
MENU_TAB_ICON = "Tab_OpenStations"
# (asset suffix, section title, pieces in it), in menu order
MENU_SECTIONS = [
    ("Stations", "Station Bases", ["Station", "StationRight", "StationOver", "StationUnder"]),
    ("Freight", "Freight Bases", list(CARGO_PIECES["Freight"])),
    ("Fluid", "Fluid Bases", list(CARGO_PIECES["Fluid"])),
    ("Empty", "Empty Bases", ["Empty", "EmptyOver", "EmptyUnder"]),
    ("Pieces", "Gantries and Add-ons", list(STATION_PIECE_ORDER)),
]
# Quick switch (the game's key that cycles between related buildings while one is in the build gun): each base family,
# the three gantries and the three middle spans. The walkway, footbridge, stairs and screen have no relatives.
QUICK_SWITCH = {
    "Station": ["Station", "StationRight", "StationOver", "StationUnder"],
    "Freight": list(CARGO_PIECES["Freight"]),
    "Fluid": list(CARGO_PIECES["Fluid"]),
    "Empty": ["Empty", "EmptyOver", "EmptyUnder"],
    "Gantry": [n for n in STATION_PIECE_ORDER if n.startswith("Gantry_")],
    "Span": [n for n in STATION_PIECE_ORDER if n.startswith("Span_")],
}

# ---- Visuals: cut from the vanilla gantries at runtime (OSRuntimeSlice.cpp) ------------------------------------------
# Each piece shows our placeholder meshes (SM_OS_<name>, plain boxes) whose data the game replaces at engine start.
BEAM = f"{GAME}/Buildable/Building/Pillars/Mesh/SM_Beam_01"  # whole vanilla mesh by reference (top-port housings)


def placeholder(name):
    return f"{MESH_DIR}/SM_OS_{name}"


# Lights: two per gantry under its beam (over the deck and over the
# track) and two per span, on at night while their station has power (AOSStationPiece::UpdateLights; the server decides,
# AOpenStationsSubsystem::UpdateStationLights), no power draw of their own, a Mod Option turns them off. Fixture:
# vanilla's ceiling light panel by reference (SM_CeilingLights_01, 10.9 x 12 m, pivot at its top) scaled to 2.7 x 3 m
# to sit under the 4.5 m wide beams; it glows only while lit (the C++ sets its material's emissive). The light is a spot
# light pointing down from it: no shadows, culled with distance. dev33's 8000 cd / 55 degrees washed the deck white and
# lit the posts like tubes.
LIGHT_FIXTURE = f"{GAME}/Buildable/Factory/CeilingLight/Mesh/SM_CeilingLights_01"
LIGHT_FIXTURE_SCALE = (0.25, 0.25, 0.4)
LIGHT_FIXTURE_DEPTH = 34.0   # the scaled fixture reaches this far below its pivot
LIGHT_FIXTURE_TOP = 3.0      # and this far above it
LIGHT_TAG = "OSLight"
LIGHT_GANTRY_Y = {"S": (-300.0, -1000.0), "C": (-300.0, -1000.0)}  # base Y 672 / -28 (S), 795 / 95 (C)
LIGHT_SPAN_Y = (200.0, -200.0)
LIGHT_SETTINGS = dict(intensity=3000.0, attenuation_radius=2200.0, inner_cone_angle=30.0, outer_cone_angle=45.0,
                      max_draw_distance=15000.0, max_distance_fade_range=2000.0)
LIGHT_COLOR = (255, 244, 227)  # the vanilla fixture's emissive colour (MI_CeilingLight_01: FFF4E3)


def light_anchors(name):
    """[(fixture pivot location, kit set or None)]: each fixture's top 1 cm under its beam."""
    if name.startswith("Gantry_"):
        under = BEAM_UNDERSIDE[name.split("_", 1)[1]]
        return [((0.0, y, under - KIT_SETS[kit][1] - LIGHT_FIXTURE_TOP - 1.0), kit)
                for kit in KIT_SETS for y in LIGHT_GANTRY_Y[kit]]
    if name.startswith("Span_"):
        under = BEAM_UNDERSIDE[name.split("_", 1)[1]]
        return [((0.0, y, under - MIDDLE_SLOT_BASE_Z - LIGHT_FIXTURE_TOP - 1.0), None) for y in LIGHT_SPAN_Y]
    return []


def light_component_names(name):
    """(fixture name, spot light name) per anchor: Light<set><index> / LightSpot<set><index>, counted per set."""
    counts = {}
    names = []
    for _, kit in light_anchors(name):
        key = kit or ""
        index = counts.get(key, 0)
        names.append((f"Light{key}{index:02d}", f"LightSpot{key}{index:02d}"))
        counts[key] = index + 1
    return names


def light_tags(kit):
    return ([KIT_TAG[kit]] if kit else []) + [LIGHT_TAG]


def far_half_meshes(name):
    """{kit mesh: the other half's} of a gantry, for a back-to-back pair (TWO_HALVES); {} for every other piece."""
    style = name.split("_", 1)[1] if name.startswith("Gantry_") else None
    return {placeholder(f"{name}_{kit}"): placeholder(f"{name}_{kit}_Far") for kit in KIT_SETS} if style in TWO_HALVES else {}


def open_meshes(name):
    """{catwalk mesh: the one opened for a footbridge} of a walkway; {} for every other piece."""
    if name != "Walkway":
        return {}
    out = {placeholder(f"Walkway_{kit}"): placeholder(f"Walkway_{kit}_Open") for kit in BRIDGE_SLOTS}
    out[placeholder("Walkway_C_Back")] = placeholder("Walkway_C_OpenBack")
    return out


def back_open_meshes(name):
    """The same for the back railing, opened for ground stairs."""
    if name != "Walkway":
        return {}
    return {placeholder("Walkway_C"): placeholder("Walkway_C_Back"), placeholder("Walkway_C_Open"): placeholder("Walkway_C_OpenBack")}


def kit_for(name):
    """[(mesh, location, yaw, scale, kit set or None, extra tags)]"""
    if name.startswith("Gantry_"):
        style = name.split("_", 1)[1]
        parts = [(placeholder(f"Gantry_{style}_{kit}"), (0.0, 0.0, 0.0), 0.0, (1.0, 1.0, 1.0), kit, []) for kit in KIT_SETS]
        # The beam end, on the middle slot (same frame as a span), per kit set.
        parts += [(placeholder(f"BeamEnd_{style}"), kit_geometry(kit)[1], 0.0, (1.0, 1.0, 1.0), kit, [BEAM_END_TAG]) for kit in KIT_SETS]
        return parts
    if name.startswith("Span_"):
        return [(placeholder(name), (0.0, 0.0, 0.0), 0.0, (1.0, 1.0, 1.0), None, [])]
    if name in ("Stairs", "Ground"):
        return [(placeholder(name), (0.0, 0.0, 0.0), 0.0, (1.0, 1.0, 1.0), None, [])]
    if name == "Link":
        return [(placeholder("Link"), (0.0, 0.0, 0.0), 0.0, (1.0, 1.0, 1.0), "S", []),
                (placeholder("LinkEnd"), (0.0, -LINK_LENGTH, LINK_RISE), 0.0, (1.0, 1.0, 1.0), "S", [BEAM_END_TAG])]
    if name == "Screen":
        (x0, y0, z0), (x1, y1, z1) = SCREEN_PANEL
        parts = [(BEAM, (0.0, (y0 + y1) / 2.0, z0), 0.0, ((x1 - x0) / 100.0, (y1 - y0) / 100.0, (z1 - z0) / 100.0), None, []),
                 (SCREEN_FACE_MESH, (0.0, y1 + 0.5, (z0 + z1) / 2.0), 0.0, (1.0, 1.0, 1.0), None, [SCREEN_FACE_TAG])]
        return parts + [(SIGN_LEG_MESH, (x, 0.0, foot), 0.0, (1.0, 1.0, length / 200.0), kit, [])
                        for kit, (foot, length) in SCREEN_LEGS.items() for x in (-SCREEN_LEG_X, SCREEN_LEG_X)]
    if name == "Bridge":
        # The end railing's place is where the deck ends: AOSStationPiece::GetBridgeTip reads it.
        return ([(placeholder(f"Bridge_{kit}"), (0.0, 0.0, 0.0), 0.0, (1.0, 1.0, 1.0), kit, []) for kit in BRIDGE_KITS]
                + [(placeholder("BridgeEnd"), (0.0, -reach, deck_z), 0.0, (1.0, 1.0, 1.0), kit, [BEAM_END_TAG])
                   for kit, (_, reach, deck_z) in BRIDGE_KITS.items()])
    parts = [(placeholder(f"Walkway_{kit}"), (0.0, 0.0, 0.0), 0.0, (1.0, 1.0, 1.0), kit, []) for kit in WALKWAY_KITS]
    # The cargo catwalks' ladder from the ground up the base's back wall: the game's ladder segments, stacked.
    for kit, ladder_xs in BACK_LADDERS.items():
        parts += [(LADDER_MESH, (x, BACK_LADDER_MESH_Y, -KIT_SETS["C"][1] + LADDER_SEGMENT * index), 180.0,
                   (1.0, 1.0, 1.0), kit, []) for x in ladder_xs for index in range(BACK_LADDER_SEGMENTS)]
    return parts


# Walkways: a climbable ladder (the vanilla station's own ladder component class) on the catwalk's ladder, per kit set
# that has one; the cargo catwalks (C, K) have none (OSRuntimeSlice.cpp), only the one up the base's back wall, below.
# The vanilla station's -Y ladder box is at (410, -1215, 460), yaw -90, scale (1, 1.08, 11) of the class's 32 cm box
# (Z 108..812). In the walkway's frame (OSRuntimeSlice.cpp WalkwayRecipe: + (0, 1004, ShiftZ), then turned 180):
# (-410, 211, 460), yaw 90.
LADDER_CLASS = "/Game/FactoryGame/Buildable/-Shared/Ladder/BP_LadderComponent.BP_LadderComponent_C"
# F is the +Y catwalk, not turned: its ladder is at X +410, against that half's tower.
WALKWAY_LADDERS = {"S": (-410.0, 211.0, 460.0), "F": (410.0, 211.0, 460.0)}
LADDER_YAW = 90.0
LADDER_SCALE = (1.0, 1.0800781, 11.0)
# The cargo catwalks (C, K; floor top base Z 1400, back edge base Y 1315) are reached from the ground by a ladder up the
# base's back wall (its housing reaches base Y 1314 at most), at X -606: beside the side ports (X -177..-421), beside the
# station gantry's tower head, which leaves only 1.5 m over the catwalk (X -567..-8), and between two posts of the back
# railing (X -658 and -548). The narrow catwalk (K) is cut in two by the crane's tower: it has a second one at the other
# end. Walkway frame on cargo bases = base - (0, 723, 740). The game's own ladder: 2 m
# segments (SM_Ladder_2m_01, X +-39, Y -1..11), turned so their back faces the wall, 7 from the ground to the floor; its
# box (the class's 32 cm box scaled) 64 cm deep in front of them, 80 wide, base Z 0..1420 (20 above the floor, as
# vanilla's). The back railing has a gap over each (OSRuntimeSlice.cpp BackLadderX).
BACK_LADDERS = {"C": (-606.0,), "K": (-606.0, 606.0)}
LADDER_MESH = "/Game/FactoryGame/Buildable/Building/Ladder/Mesh/SM_Ladder_2m_01"
LADDER_SEGMENT = 200.0
BACK_LADDER_SEGMENTS = 7
BACK_LADDER_MESH_Y = 1327.0 - 723.0
BACK_LADDER_BOX = ((1354.0 - 723.0, 710.0 - 740.0), -90.0, (1.0, 1.25, 710.0 / 32.0))  # (Y, Z), yaw, scale


def ladders_for(name):
    """[(component name, location, yaw, scale, kit)] of a piece's ladders."""
    if name != "Walkway":
        return []
    out = [(f"KitLadder{kit}0", location, LADDER_YAW, LADDER_SCALE, kit) for kit, location in WALKWAY_LADDERS.items()]
    (y, z), yaw, scale = BACK_LADDER_BOX
    out += [(f"KitLadder{kit}{index + 1}", (x, y, z), yaw, scale, kit)
            for kit, ladder_xs in BACK_LADDERS.items() for index, x in enumerate(ladder_xs)]
    return out


# Ladder backstops: the game's ladder movement (PhysLadder, disassembled) keeps a climber on the ladder's line only
# sideways; along the wall direction it leaves them to whatever is behind the ladder (vanilla: its tower wall, right
# there). Ours have a gap or nothing (dev88 trace): on the walkway ladders the climber hung 61 cm behind the line, against
# the gantry, and hit the walkway floor beside its opening; up the cargo bases' back wall they slid off onto the outer
# wall's top (Z 857) on the way to the catwalk (1400). So each ladder gets an invisible wall that blocks players only,
# set in the ladder box's own frame (+X = the wall direction): (front face behind the line, from U, to U, half width),
# U from the box's centre.
LADDER_STOP_THICKNESS = 10.0
LADDER_STOPS = {"0": (45.0, -352.0, 250.0, 60.0),    # walkway ladders (S, F): box bottom to 30 cm under the floor (U +280)
                "1": (54.0, -700.0, 680.0, 50.0)}    # back ladder, 1.1 m off the outer wall (base Y 1300): from the ground
                                                     # (base Z 10) to under the catwalk floor (1390); box centre base Z 710


def ladder_stops_for(name):
    """[(component name, location, yaw, half extent, kit)] of a piece's ladder backstops (UBoxComponents)."""
    out = []
    for ladder_name, (x, y, z), yaw, _, kit in ladders_for(name):
        front, low, high, half_width = LADDER_STOPS["0" if ladder_name.endswith("0") else "1"]
        depth = front + LADDER_STOP_THICKNESS * 0.5
        turn = math.radians(yaw)
        location = (x + depth * math.cos(turn), y + depth * math.sin(turn), z + (low + high) * 0.5)
        out.append((ladder_name.replace("KitLadder", "KitLadderStop"), location, yaw,
                    (LADDER_STOP_THICKNESS * 0.5, half_width, (high - low) * 0.5), kit))
    return out


def kit_component_names(name):
    """Component name per kit part: Kit<set><index> (set letter only for tagged parts), counted per set."""
    counts = {}
    names = []
    for part in kit_for(name):
        key = part[4] or ""
        names.append(f"Kit{key}{counts.get(key, 0):02d}")
        counts[key] = counts.get(key, 0) + 1
    return names


# Station bases: the vanilla station building's leftovers (ladders, signs, indicator) are hidden with its mesh.
STATION_HIDE = ["BP_LadderComponent1", "BP_LadderComponent2", "Name", "Name_back", "BP_ProductionIndicatorInstanced"]


def fail(message):
    unreal.log_error(f"{LOG_TAG} {message}")
    raise RuntimeError(message)


def info(message):
    unreal.log(f"{LOG_TAG} {message}")


def must_load_class(path):
    cls = unreal.load_class(None, path)
    if cls is None:
        fail(f"Could not load class {path}")
    return cls


def generated_class_of(blueprint, asset_path, name):
    try:
        cls = unreal.BlueprintEditorLibrary.generated_class(blueprint)
        if cls is not None:
            return cls
    except Exception as error:  # library may be unavailable; fall back to loading by path
        unreal.log_warning(f"{LOG_TAG} BlueprintEditorLibrary.generated_class failed: {error}")
    return unreal.load_class(None, f"{asset_path}.{name}_C")


def get_or_create_blueprint(directory, name, parent_class):
    """Loads first: in the headless commandlet the asset registry has not scanned the plugin, so does_asset_exist()
    reports False for assets that exist and create_asset() would collide with them."""
    path = f"{directory}/{name}"
    blueprint = unreal.load_asset(path)
    if blueprint is None:
        factory = unreal.BlueprintFactory()
        factory.set_editor_property("parent_class", parent_class)
        blueprint = unreal.AssetToolsHelpers.get_asset_tools().create_asset(name, directory, unreal.Blueprint, factory)
        if blueprint is None:
            fail(f"create_asset returned None for {path}")
        info(f"Created {path}")
    cls = generated_class_of(blueprint, path, name)
    if cls is None:
        fail(f"No generated class for {path}")
    cdo = unreal.get_default_object(cls)
    cdo.modify()
    return blueprint, cls, cdo


def make_placeholder_mesh(name):
    """Builds /OpenStations/Meshes/SM_OS_<name>: a plain box of ours. OSRuntimeSlice.cpp replaces its mesh data at load."""
    lo, hi = PLACEHOLDER_MESHES[name]
    faces = []
    for axis in range(3):
        u, v = (axis + 1) % 3, (axis + 2) % 3
        for outward, bound in ((-1.0, lo), (1.0, hi)):
            corners = []
            for cu, cv in ((lo[u], lo[v]), (hi[u], lo[v]), (hi[u], hi[v]), (lo[u], hi[v])):
                point = [0.0, 0.0, 0.0]
                point[axis], point[u], point[v] = bound[axis], cu, cv
                corners.append((point, (point[u] / 400.0, point[v] / 400.0)))
            # The mesh build's face normal is (P2-P0)x(P1-P0): this corner order faces -axis, so flip it for the + side.
            if outward > 0:
                corners.reverse()
            faces.append(corners)
    make_own_mesh(name, faces)
    info(f"SM_OS_{name}: placeholder box {lo}..{hi}")


def make_screen_face():
    """The status screen's picture area: one flat face toward +Y, the picture upright for someone in front of it."""
    w, h = SCREEN_FACE[0] / 2.0, SCREEN_FACE[1] / 2.0
    make_own_mesh("ScreenFace", [[((-w, 0.0, -h), (0.0, 1.0)), ((w, 0.0, -h), (1.0, 1.0)), ((w, 0.0, h), (1.0, 0.0)), ((-w, 0.0, h), (0.0, 0.0))]])


def make_own_mesh(name, faces):
    """Builds /OpenStations/Meshes/SM_OS_<name> from four-cornered faces of ours: [[(point, uv)] * 4]."""
    asset_path = f"{MESH_DIR}/SM_OS_{name}"
    if unreal.EditorAssetLibrary.does_asset_exist(asset_path):
        unreal.EditorAssetLibrary.delete_asset(asset_path)
    mesh = unreal.EditorAssetLibrary.duplicate_asset(SEED_MESH, asset_path)
    if mesh is None:
        fail(f"could not create {asset_path}")
    material = unreal.load_asset(PLACEHOLDER_MATERIAL)
    if material is None:
        fail(f"{name}: material {PLACEHOLDER_MATERIAL} missing")
    slot = unreal.StaticMaterial(material_interface=material, material_slot_name="Placeholder")
    mesh.set_editor_property("static_materials", [slot])
    desc = unreal.StaticMesh.create_static_mesh_description(mesh)
    group = desc.create_polygon_group()
    desc.set_polygon_group_material_slot_name(group, slot.get_editor_property("material_slot_name"))
    for corners in faces:
        ids = []
        for point, uv in corners:
            vertex = desc.create_vertex()
            desc.set_vertex_position(vertex, unreal.Vector(*point))
            instance = desc.create_vertex_instance(vertex)
            desc.set_vertex_instance_uv(instance, unreal.Vector2D(*uv), 0)
            ids.append(instance)
        desc.create_triangle(group, [ids[0], ids[1], ids[2]])
        desc.create_triangle(group, [ids[0], ids[2], ids[3]])
    body_setup = mesh.get_editor_property("body_setup")
    if body_setup is None:
        fail(f"{asset_path}: the seed mesh has no body setup")
    body_setup.set_editor_property("collision_trace_flag", unreal.CollisionTraceFlag.CTF_USE_COMPLEX_AS_SIMPLE)
    mesh.build_from_static_mesh_descriptions([desc], False, False)  # full build: the cook needs the source model
    save(mesh, f"SM_OS_{name}")


def save(asset, label):
    if not unreal.EditorAssetLibrary.save_loaded_asset(asset, False):
        fail(f"Saving {label} failed")
    info(f"Saved {label}")


def item_amount(item_class, amount):
    value = unreal.ItemAmount()
    value.set_editor_property("item_class", item_class)
    value.set_editor_property("amount", amount)
    return value


def set_produced_in(recipe_cdo, path):
    """mProducedIn is TArray<TSoftClassPtr<UObject>>; accept whichever form this Python binding wants."""
    errors = []
    for candidate in (lambda: [must_load_class(path)], lambda: [unreal.SoftClassPath(path)]):
        try:
            recipe_cdo.set_editor_property("m_produced_in", candidate())
            return
        except Exception as error:
            errors.append(str(error))
    fail(f"Could not set m_produced_in: {errors}")


def inherited_component(blueprint, variable_name):
    """The child Blueprint's own editable template of an inherited component (created on first access)."""
    sds = unreal.get_engine_subsystem(unreal.SubobjectDataSubsystem)
    lib = unreal.SubobjectDataBlueprintFunctionLibrary
    for handle in sds.k2_gather_subobject_data_for_blueprint(blueprint):
        data = lib.get_data(handle)
        if str(lib.get_variable_name(data)) == variable_name:
            template = lib.get_object_for_blueprint(data, blueprint)
            if template is None:
                fail(f"No editable template for inherited component {variable_name}")
            return template
    names = [str(lib.get_variable_name(lib.get_data(h))) for h in sds.k2_gather_subobject_data_for_blueprint(blueprint)]
    fail(f"Component {variable_name} not found; components: {names}")


def legs_components(blueprint):
    """The Blueprint's editable templates of its (inherited) factory legs components."""
    sds = unreal.get_engine_subsystem(unreal.SubobjectDataSubsystem)
    lib = unreal.SubobjectDataBlueprintFunctionLibrary
    found = []
    for handle in sds.k2_gather_subobject_data_for_blueprint(blueprint):
        template = lib.get_object_for_blueprint(lib.get_data(handle), blueprint)
        if template is not None and template.get_class().get_name() == "FGFactoryLegsComponent":
            found.append(template)
    return found


def find_subobject(blueprint, name):
    sds = unreal.get_engine_subsystem(unreal.SubobjectDataSubsystem)
    lib = unreal.SubobjectDataBlueprintFunctionLibrary
    for handle in sds.k2_gather_subobject_data_for_blueprint(blueprint):
        data = lib.get_data(handle)
        if str(lib.get_variable_name(data)) == name:
            return handle, lib.get_object_for_blueprint(data, blueprint)
    return None, None


def add_component(blueprint, name, component_class):
    """Adds a new component to the Blueprint, attached to its root (or reuses the one with that name)."""
    handle, template = find_subobject(blueprint, name)
    if template is not None:
        return template
    sds = unreal.get_engine_subsystem(unreal.SubobjectDataSubsystem)
    root = sds.k2_gather_subobject_data_for_blueprint(blueprint)[0]  # the actor; attaches to its root
    params = unreal.AddNewSubobjectParams(parent_handle=root, new_class=component_class, blueprint_context=blueprint)
    handle, reason = sds.add_new_subobject(params)
    if not unreal.SubobjectDataBlueprintFunctionLibrary.is_handle_valid(handle):
        fail(f"Adding {name} failed: {reason}")
    sds.rename_subobject(handle, unreal.Text(name))
    template = unreal.SubobjectDataBlueprintFunctionLibrary.get_object(unreal.SubobjectDataBlueprintFunctionLibrary.get_data(handle))
    info(f"Added component {name} [{getattr(component_class, '__name__', None) or component_class.get_name()}]")
    return template


def frame_posts(piece):
    """(x, y, bottom, top) of each frame post. Over: corner posts up to the top rails. Under, with a pit: corner posts
    down the pit. Under, frame only (no pit): none, just the rails on the ground."""
    level = piece_level(piece)
    if level == "Under" and piece in VERTICAL_PLAIN:
        return []
    z0, z1 = VERTICAL_FRAME_Z[level]
    return [(x, y, z0, z1) for x in (-VERTICAL_POST_X, VERTICAL_POST_X) for y in (-VERTICAL_POST_Y, VERTICAL_POST_Y)]


def frame_rail_z(piece):
    """The pivot Z of the two rails along the track (the beam's centre line): under the posts' tops over the track, at
    the pit's rim under it, on the ground for frame-only under bases."""
    half = 50.0 * VERTICAL_BEAM_SCALE
    level = piece_level(piece)
    if level == "Over":
        return VERTICAL_FRAME_Z["Over"][1] - half
    return half if piece in VERTICAL_PLAIN else -half


def sign_layout(piece):
    """(sign Y, the floor its legs stand on, the legs' X) for a station: on the deck, or at the over/under frame's +Y
    edge."""
    if piece in VERTICAL_PLAIN:
        return VERTICAL_POST_Y, VERTICAL_SIGN_FLOOR[VERTICAL_PLAIN[piece]], VERTICAL_SIGN_LEGS_X
    return SIGN_Y, DECK_TOP, SIGN_LEGS_X


def add_station_sign(blueprint, side, piece):
    """The name sign and the power outlet on a station's deck (side: 1, or -1 for the deck on -Y) or frame."""
    sign_y, floor, legs_x = sign_layout(piece)
    lift = floor - DECK_TOP
    sign_x = sum(legs_x) / len(legs_x)
    outlet_x = legs_x[-1]
    parts = [("NameSign", f"{MESH_DIR}/SM_OS_NameSign", (sign_x, sign_y, SIGN_CENTRE_Z + lift), unreal.Rotator(roll=0.0, pitch=0.0, yaw=90.0),
              (SIGN_SCALE, SIGN_SCALE, SIGN_SCALE)),
             ("PowerOutlet", OUTLET_MESH, (outlet_x, sign_y, OUTLET_Z + lift), unreal.Rotator(roll=0.0, pitch=90.0, yaw=0.0), (1.0, 1.0, 1.0))]
    for index, x in enumerate(legs_x):
        parts.append((f"NameSignLeg{index}", SIGN_LEG_MESH, (x, sign_y, floor), unreal.Rotator(roll=0.0, pitch=0.0, yaw=0.0),
                      (1.0, 1.0, SIGN_LEG_HEIGHT / 200.0)))
    for name, mesh_path, (x, y, z), rotation, scale in parts:
        mesh = unreal.load_asset(mesh_path)
        if mesh is None:
            fail(f"{mesh_path} missing")
        part = add_component(blueprint, name, unreal.StaticMeshComponent)
        part.modify()
        part.set_editor_property("static_mesh", mesh)
        part.set_editor_property("relative_location", unreal.Vector(side * x, side * y, z))
        part.set_editor_property("relative_rotation", rotation)
        part.set_editor_property("relative_scale3d", unreal.Vector(*scale))
        part.set_collision_profile_name("BlockAll")
    power = inherited_component(blueprint, "PowerConnection")
    power.modify()
    power.set_editor_property("relative_location", unreal.Vector(side * outlet_x, side * sign_y, OUTLET_Z + lift + OUTLET_WIRE))
    power.set_editor_property("m_max_num_connection_links", OUTLET_LINKS)


def add_attachment_point(blueprint, name, type_name, location, yaw, kit=None):
    point = add_component(blueprint, name, unreal.FGAttachmentPointComponent)
    point.modify()
    point.set_editor_property("relative_location", unreal.Vector(*location))
    point.set_editor_property("relative_rotation", unreal.Rotator(roll=0.0, pitch=0.0, yaw=yaw))
    point.set_editor_property("m_type", must_load_class(ATTACH.format(type_name)))
    point.set_editor_property("component_tags", [unreal.Name(KIT_TAG[kit])] if kit else [])
    return point


def remove_stale_components(blueprint, keep, prefixes):
    """Deletes the Blueprint's own components whose names start with one of prefixes but aren't in keep (the content
    folder persists between builds, so parts and points from an older layout would otherwise stay)."""
    sds = unreal.get_engine_subsystem(unreal.SubobjectDataSubsystem)
    lib = unreal.SubobjectDataBlueprintFunctionLibrary
    handles = sds.k2_gather_subobject_data_for_blueprint(blueprint)
    root = handles[0]
    stale = []
    for handle in handles[1:]:
        name = str(lib.get_variable_name(lib.get_data(handle)))
        if name.startswith(prefixes) and name not in keep:
            stale.append((handle, name))
    for handle, name in stale:
        removed = sds.delete_subobject(root, handle, blueprint)
        if removed < 1:
            fail(f"could not remove the stale component {name}")
        info(f"Removed stale component {name}")


def import_ui_texture(source, asset_name):
    """A PNG under Tools/icons as a UI texture in ICON_DIR (as the menu icons)."""
    if not os.path.isfile(source):
        fail(f"no picture {source} (python Tools/make_build_icons.py)")
    task = unreal.AssetImportTask()
    task.set_editor_property("filename", source)
    task.set_editor_property("destination_path", ICON_DIR)
    task.set_editor_property("destination_name", asset_name)
    task.set_editor_property("replace_existing", True)
    task.set_editor_property("automated", True)
    task.set_editor_property("save", False)
    unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
    texture = unreal.load_asset(f"{ICON_DIR}/{asset_name}")
    if not isinstance(texture, unreal.Texture2D):
        fail(f"importing {source} made no texture")
    texture.set_editor_property("lod_group", unreal.TextureGroup.TEXTUREGROUP_UI)
    texture.set_editor_property("compression_settings", unreal.TextureCompressionSettings.TC_DEFAULT)
    texture.set_editor_property("srgb", True)
    texture.set_editor_property("never_stream", True)
    save(texture, asset_name)
    return texture


def make_menu():
    """The tab, its sections and the quick-switch groups: (tab class, {piece: section class}, {piece: group class})."""
    if unreal.EditorAssetLibrary.does_asset_exist(OLD_SUBCATEGORY):
        if not unreal.EditorAssetLibrary.delete_asset(OLD_SUBCATEGORY):
            fail(f"could not remove the old subcategory {OLD_SUBCATEGORY}")
        info(f"Removed the old subcategory {OLD_SUBCATEGORY}")
    vehicles = unreal.get_default_object(must_load_class(BC_VEHICLES))
    blueprint, tab, cdo = get_or_create_blueprint(MENU_DIR, MENU_TAB, unreal.FGBuildCategory)
    cdo.set_editor_property("m_display_name", "Open Stations")
    cdo.set_editor_property("m_menu_priority", vehicles.get_editor_property("m_menu_priority") + 0.5)
    brush = vehicles.get_editor_property("m_category_icon")   # the vanilla tab's size and tint, our picture
    brush.set_editor_property("resource_object", import_ui_texture(os.path.join(ICON_SOURCE, f"{MENU_TAB_ICON}.png"), f"T_OS_{MENU_TAB_ICON}"))
    cdo.set_editor_property("m_category_icon", brush)
    save(blueprint, MENU_TAB)
    info(f"{MENU_TAB}: priority {cdo.get_editor_property('m_menu_priority')} (Transport {vehicles.get_editor_property('m_menu_priority')})")
    sections = {}
    for index, (suffix, title, pieces) in enumerate(MENU_SECTIONS):
        blueprint, section, cdo = get_or_create_blueprint(MENU_DIR, f"SC_OS_{suffix}", must_load_class(SC_TRAINS))
        cdo.set_editor_property("m_display_name", title)
        cdo.set_editor_property("m_menu_priority", float(index))
        save(blueprint, f"SC_OS_{suffix}")
        sections.update({piece: section for piece in pieces})
    groups = {}
    for suffix, pieces in QUICK_SWITCH.items():
        blueprint, group, _ = get_or_create_blueprint(MENU_DIR, f"QSG_OS_{suffix}", unreal.FGQuickSwitchGroup)
        save(blueprint, f"QSG_OS_{suffix}")
        groups.update({piece: group for piece in pieces})
    return tab, sections, groups


def set_menu_place(cdo, piece, menu):
    tab, sections, groups = menu
    cdo.set_editor_property("m_category", tab)
    cdo.set_editor_property("m_sub_categories", [sections[piece]])
    cdo.set_editor_property("m_quick_switch_group", groups.get(piece))


def port_is_input(template, kind):
    if kind == "Freight":
        return template.get_editor_property("m_direction") == unreal.FactoryConnectionDirection.FCD_INPUT
    return template.get_editor_property("m_pipe_connection_type") == unreal.PipeConnectionType.PCT_CONSUMER


def set_port_is_input(template, kind, is_input):
    if kind == "Freight":
        template.set_editor_property("m_direction", unreal.FactoryConnectionDirection.FCD_INPUT if is_input
                                     else unreal.FactoryConnectionDirection.FCD_OUTPUT)
    else:
        template.set_editor_property("m_pipe_connection_type", unreal.PipeConnectionType.PCT_CONSUMER if is_input
                                     else unreal.PipeConnectionType.PCT_PRODUCER)


def configure_cargo_ports(blueprint, piece, cargo):
    """Moves and turns the four inherited ports for the port direction, and sets their directions for the I/O layout."""
    kind, layout, direction = cargo
    for index, name in enumerate(CARGO_PORTS[kind]):
        template = inherited_component(blueprint, name)
        template.modify()
        placement = port_placement(direction, index, kind)
        if placement:
            location, rotation = placement
            template.set_editor_property("relative_location", unreal.Vector(*location))
            if rotation:
                template.set_editor_property("relative_rotation", unreal.Rotator(**rotation))
        else:
            location = template.get_editor_property("relative_location")
            template.set_editor_property("relative_location", unreal.Vector(location.x, SIDE_PORT_Y, location.z))
        set_port_is_input(template, kind, CARGO_LAYOUTS[layout][index])
        if port_is_input(template, kind) != CARGO_LAYOUTS[layout][index]:
            fail(f"Build_OS_{piece}.{name}: its direction did not change")
    inputs = sum(CARGO_LAYOUTS[layout])
    info(f"Build_OS_{piece}: ports {direction or 'Side'}, {inputs} in, {4 - inputs} out")


# ---- Build menu icons -------------------------------------------------------------------------------------------
# Tools/icons/Icon_<menu entry>.png (256 x 256, transparent): renders of the real placed pieces from a dev test run with
# badges added by Tools/make_build_icons.py. A layout-only class uses its mixed-layout menu entry's icon.
ICON_DIR = f"{ROOT}/Icons"
ICON_SOURCE = os.path.join(os.path.dirname(os.path.abspath(__file__)), "icons")
_icons = {}


def icon_name(piece):
    """The menu entry whose picture a piece uses: its own, or, for a layout-only class, its mixed-layout entry's."""
    cargo = PIECES[piece][5] if piece in PIECES else None
    return f"{cargo[0]}{cargo[2]}" if cargo else piece


def icon_texture(piece):
    name = icon_name(piece)
    if name in _icons:
        return _icons[name]
    source = os.path.join(ICON_SOURCE, f"Icon_{name}.png")
    if not os.path.isfile(source):
        fail(f"no icon picture {source} (python Tools/make_build_icons.py)")
    task = unreal.AssetImportTask()
    task.set_editor_property("filename", source)
    task.set_editor_property("destination_path", ICON_DIR)
    task.set_editor_property("destination_name", f"T_OS_Icon_{name}")
    task.set_editor_property("replace_existing", True)
    task.set_editor_property("automated", True)
    task.set_editor_property("save", False)
    unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
    texture = unreal.load_asset(f"{ICON_DIR}/T_OS_Icon_{name}")
    if not isinstance(texture, unreal.Texture2D):
        fail(f"importing {source} made no texture")
    texture.set_editor_property("lod_group", unreal.TextureGroup.TEXTUREGROUP_UI)
    texture.set_editor_property("compression_settings", unreal.TextureCompressionSettings.TC_DEFAULT)
    texture.set_editor_property("srgb", True)
    texture.set_editor_property("never_stream", True)
    save(texture, f"T_OS_Icon_{name}")
    _icons[name] = texture
    return texture


def remove_stale_icons():
    """An icon texture no longer used would stay in Content and ship (the content folder persists between builds)."""
    for asset in unreal.EditorAssetLibrary.list_assets(ICON_DIR, recursive=False):
        package = asset.split(".")[0]
        short = package.rsplit("/", 1)[-1]
        if short.startswith("T_OS_Icon_") and short[len("T_OS_Icon_"):] not in _icons:
            if not unreal.EditorAssetLibrary.delete_asset(package):
                fail(f"could not remove the stale icon {package}")
            info(f"Removed stale icon {package}")
    unused = sorted(f for f in os.listdir(ICON_SOURCE) if f.startswith("Icon_") and f.endswith(".png") and f[5:-4] not in _icons)
    if unused:
        info(f"Icon pictures no menu entry uses (left out): {', '.join(unused)}")


def make_piece(piece, menu):
    vanilla_build, _, vanilla_recipe, display, description, cargo, order = PIECES[piece]
    directory = f"{ROOT}/Buildable/Base"

    blueprint, build_class, cdo = get_or_create_blueprint(directory, f"Build_OS_{piece}", must_load_class(vanilla(vanilla_build)))
    cdo.set_editor_property("m_display_name", display)
    cdo.set_editor_property("m_description", description)
    if cargo:
        configure_cargo_ports(blueprint, piece, cargo)
    side = DECK_SIDE.get(piece, 1.0)
    if piece in ONE_SIDED:
        # The vanilla mesh is a symmetric 34 m platform: hide it (kept: code may look it up) and show our deck.
        for hidden in (CARGO_HIDE if piece in CARGO else ["FGColoredInstanceMeshProxy"]):
            template = inherited_component(blueprint, hidden)
            template.modify()
            template.set_editor_property("hidden_in_game", True)
            template.set_editor_property("visible", False)
            if isinstance(template, unreal.PrimitiveComponent):
                template.set_collision_enabled(unreal.CollisionEnabled.NO_COLLISION)
        # The vanilla factory legs (feet under the 34 m building's sockets) render with the hidden instance proxy, so
        # nobody sees them, but the look-at outline still drew them: U shapes along the chain when looking at a base
        # (dev43: FactoryFoot_01/FactoryLeg outline proxies). No sockets, no legs.
        legs = legs_components(blueprint)
        for template in legs:
            template.modify()
            template.set_editor_property("m_leg_socket_names", [])
        info(f"Build_OS_{piece}: {len(legs)} factory legs component(s) emptied")
        if piece in CARGO:
            skeleton = inherited_component(blueprint, "MainMesh_skl")
            skeleton.modify()
            skeleton.set_editor_property("relative_location", unreal.Vector(0.0, CARGO_SKELETON_SHIFT_Y, 0.0))
            box = inherited_component(blueprint, CARGO_BOX[cargo[0]])
            box.modify()
            box.set_collision_profile_name("BlockAll")
            box.set_collision_enabled(unreal.CollisionEnabled.QUERY_AND_PHYSICS)
            info(f"Build_OS_{piece}: crane skeleton moved {CARGO_SKELETON_SHIFT_Y:+.0f} Y with the deck; container box blocks")
        deck_mesh = unreal.load_asset(f"{MESH_DIR}/SM_OS_{DECK_SLICE[piece]}")
        if deck_mesh is None:
            fail(f"SM_OS_{DECK_SLICE[piece]} missing (the decks are made before the bases)")
        deck = add_component(blueprint, "Deck", unreal.StaticMeshComponent)
        deck.modify()
        deck.set_editor_property("static_mesh", deck_mesh)
        deck.set_collision_profile_name("BlockAll")
        info(f"Build_OS_{piece}: deck SM_OS_{DECK_SLICE[piece]} on {'+' if side > 0 else '-'}Y")
    if piece in VERTICAL:
        level = piece_level(piece)
        # The vanilla platform mesh (and crane parts) hidden as on the one-sided bases; no deck: an 8 m frame instead.
        for hidden in (CARGO_HIDE if piece in CARGO else ["FGColoredInstanceMeshProxy"]):
            template = inherited_component(blueprint, hidden)
            template.modify()
            template.set_editor_property("hidden_in_game", True)
            template.set_editor_property("visible", False)
            if isinstance(template, unreal.PrimitiveComponent):
                template.set_collision_enabled(unreal.CollisionEnabled.NO_COLLISION)
        for template in legs_components(blueprint):
            template.modify()
            template.set_editor_property("m_leg_socket_names", [])
        if piece in CARGO:
            skeleton = inherited_component(blueprint, "MainMesh_skl")
            skeleton.modify()
            skeleton.set_editor_property("relative_location", unreal.Vector(*skeleton_location(piece)))
            box = inherited_component(blueprint, CARGO_BOX[cargo[0]])
            box.modify()
            box.set_collision_profile_name("BlockAll")
            box.set_collision_enabled(unreal.CollisionEnabled.QUERY_AND_PHYSICS)
        beam_mesh = unreal.load_asset(BEAM)
        if beam_mesh is None:
            fail(f"{BEAM} missing")
        half = 50.0 * VERTICAL_BEAM_SCALE
        posts = frame_posts(piece)
        for index, (x, y, z0, z1) in enumerate(posts):
            post = add_component(blueprint, f"FramePost{index}", unreal.StaticMeshComponent)
            post.modify()
            post.set_editor_property("static_mesh", beam_mesh)
            post.set_editor_property("relative_location", unreal.Vector(x, y, z0))
            post.set_editor_property("relative_scale3d", unreal.Vector(VERTICAL_BEAM_SCALE, VERTICAL_BEAM_SCALE, (z1 - z0) / 100.0))
            post.set_collision_profile_name("BlockAll")
        rail_z = frame_rail_z(piece)
        for side, y in enumerate((-VERTICAL_POST_Y, VERTICAL_POST_Y)):
            rail = add_component(blueprint, f"FrameRail{side}", unreal.StaticMeshComponent)
            rail.modify()
            rail.set_editor_property("static_mesh", beam_mesh)
            # Pitched down, the beam's length runs along +X from its pivot.
            rail.set_editor_property("relative_location", unreal.Vector(-VERTICAL_POST_X - half, y, rail_z))
            rail.set_editor_property("relative_rotation", unreal.Rotator(roll=0.0, pitch=-90.0, yaw=0.0))
            rail.set_editor_property("relative_scale3d", unreal.Vector(VERTICAL_BEAM_SCALE, VERTICAL_BEAM_SCALE, (2 * (VERTICAL_POST_X + half)) / 100.0))
            rail.set_collision_profile_name("BlockAll")
        what = f"box (skeleton at {skeleton_location(piece)})" if piece in CARGO else "frame only"
        info(f"Build_OS_{piece}: {level.lower()}-track {what}, 8 m frame, {len(posts)} posts")
    if cargo and cargo[2] == "Up":
        beam_mesh = unreal.load_asset(BEAM)
        if beam_mesh is None:
            fail(f"{BEAM} missing")
        height = UP_HOUSING_TOP - UP_HOUSING_BOTTOM
        for housing_name, x in UP_HOUSINGS:
            housing = add_component(blueprint, housing_name, unreal.StaticMeshComponent)
            housing.modify()
            housing.set_editor_property("static_mesh", beam_mesh)
            housing.set_editor_property("relative_location", unreal.Vector(x, UP_Y, UP_HOUSING_BOTTOM))
            housing.set_editor_property("relative_scale3d", unreal.Vector(2.24, 2.24, height / 100.0))
            housing.set_collision_profile_name("BlockAll")
        info(f"Build_OS_{piece}: housings under the outer up ports")
    if cargo and cargo[2] in VERTICAL_DIRECTIONS and vertical_level(cargo[2]) == "Under":
        # The pit floor's collision (dev99: a look straight up at the Under bases' ports hit nothing, so the build gun had
        # nothing to snap from; the floor is a runtime look only). Its slab, under the lift deck's lowest point.
        floor = add_component(blueprint, "PitFloor", unreal.BoxComponent)
        floor.modify()
        floor.set_editor_property("relative_location", unreal.Vector(0.0, 0.0, PIT_FLOOR_Z - PIT_FLOOR_THICK * 0.5))
        floor.set_editor_property("box_extent", unreal.Vector(800.0, 400.0, PIT_FLOOR_THICK * 0.5))
        floor.set_editor_property("hidden_in_game", True)
        floor.set_collision_profile_name("BlockAll")
    if cargo:
        # dev91's hole frames (PortHole*) and any housing a layout no longer has.
        frames = port_frames(*cargo)
        solids = port_solids(*cargo)
        remove_stale_components(blueprint, {f[0] for f in frames} | {s[0] for s in solids}, ("PortHole", "PortMouth", "PortBack", "PortSolid"))
        for solid_name, centre, extent in solids:
            solid = add_component(blueprint, solid_name, unreal.BoxComponent)
            solid.modify()
            solid.set_editor_property("relative_location", unreal.Vector(*centre))
            solid.set_editor_property("box_extent", unreal.Vector(*extent))
            solid.set_editor_property("hidden_in_game", True)
            solid.set_collision_profile_name("BlockAll")
        for frame_name, mesh_path, location, rotation, scale in frames:
            mesh = unreal.load_asset(mesh_path)
            if mesh is None:
                fail(f"{mesh_path} missing")
            frame = add_component(blueprint, frame_name, unreal.StaticMeshComponent)
            frame.modify()
            frame.set_editor_property("static_mesh", mesh)
            frame.set_editor_property("relative_location", unreal.Vector(*location))
            frame.set_editor_property("relative_rotation", unreal.Rotator(**rotation))
            frame.set_editor_property("relative_scale3d", unreal.Vector(*scale))
            frame.set_collision_profile_name("NoCollision")   # looks only: the belts and pipes go through it
        if frames:
            info(f"Build_OS_{piece}: {len(frames)} port housing part(s) ({cargo[2]})")
    if piece in CARGO:
        power = inherited_component(blueprint, "FGPowerConnection")
        power.modify()
        power.set_editor_property("relative_location", unreal.Vector(*(VERTICAL_POWER[piece_level(piece)] if piece in VERTICAL else POWER_ON_DECK)))
    if piece in ("Station", "StationRight", "StationOver", "StationUnder"):
        for sign in ("Name", "Name_back"):
            template = inherited_component(blueprint, sign)
            template.modify()
            template.set_editor_property("relative_scale3d", unreal.Vector(0.001, 0.001, 0.001))
        for hidden in STATION_HIDE:
            template = inherited_component(blueprint, hidden)
            template.modify()
            template.set_editor_property("hidden_in_game", True)
            template.set_editor_property("visible", False)
            if isinstance(template, unreal.PrimitiveComponent):
                template.set_collision_enabled(unreal.CollisionEnabled.NO_COLLISION)
        info(f"Build_OS_{piece}: station leftovers hidden")
        add_station_sign(blueprint, side, piece)
        info(f"Build_OS_{piece}: name sign and power outlet on the {'frame' if piece in VERTICAL else 'deck'}")
    # One gantry slot, on the deck side (Modular Stations never mounts on the track side: convert t5 offsets). None on bases
    # with ports above: their lifts and pipes would run into the gantry, and its crane would swing over them.
    if has_gantry_slot(piece):
        slot_y, slot_z = BASE_GANTRY_SLOT[piece]
        # The gantry faces like the base (mirrored base: turned around), as Modular Stations' gantries do; see SAME_WAY.
        add_attachment_point(blueprint, "OS_GantrySlot", "BaseGantrySlot", (0.0, side * slot_y, slot_z), SAME_WAY if side > 0 else OPPOSITE_WAY)
    if screen_slot(piece):
        add_attachment_point(blueprint, "OS_ScreenSlot", "BaseScreenSlot", *screen_slot(piece))
    unreal.BlueprintEditorLibrary.compile_blueprint(blueprint)
    save(blueprint, f"Build_OS_{piece}")

    blueprint, desc_class, cdo = get_or_create_blueprint(directory, f"Desc_OS_{piece}", unreal.FGBuildingDescriptor)
    cdo.set_editor_property("m_buildable_class", build_class)
    # A layout-only class has a descriptor (name and icon for anything that looks one up by class) but no menu place.
    if piece in LAYOUT_ONLY:
        cdo.set_editor_property("m_category", None)
        cdo.set_editor_property("m_sub_categories", [])
        cdo.set_editor_property("m_quick_switch_group", None)
    else:
        set_menu_place(cdo, piece, menu)
    cdo.set_editor_property("m_menu_priority", float(order))
    icon = icon_texture(piece)
    cdo.set_editor_property("m_small_icon", icon)
    cdo.set_editor_property("m_persistent_big_icon", icon)
    save(blueprint, f"Desc_OS_{piece}")

    if piece in LAYOUT_ONLY:
        # No recipe (dev27 made one; the content folder persists between builds, so remove it).
        stale = f"{directory}/Recipe_OS_{piece}"
        if unreal.EditorAssetLibrary.does_asset_exist(stale):
            unreal.EditorAssetLibrary.delete_asset(stale)
            info(f"{piece}: removed its old recipe")
        return None
    vanilla_recipe_cdo = unreal.get_default_object(must_load_class(vanilla(vanilla_recipe)))
    ingredients = list(vanilla_recipe_cdo.get_editor_property("m_ingredients"))
    if not ingredients:
        fail(f"{vanilla_recipe} has no ingredients (placeholder asset?); refusing to make a free recipe")
    blueprint, recipe_class, cdo = get_or_create_blueprint(directory, f"Recipe_OS_{piece}", unreal.FGRecipe)
    cdo.set_editor_property("m_display_name", display)
    cdo.set_editor_property("m_ingredients", [item_amount(i.get_editor_property("item_class"), i.get_editor_property("amount")) for i in ingredients])
    cdo.set_editor_property("m_product", [item_amount(desc_class, 1)])
    set_produced_in(cdo, BUILD_GUN)
    save(blueprint, f"Recipe_OS_{piece}")
    info(f"{piece}: cost copied from {vanilla_recipe} ({len(ingredients)} ingredients)")
    return recipe_class


def make_schematic(group, recipes, icon):
    display = SCHEMATICS[group][0] if group in SCHEMATICS else "Gantries and Add-ons"
    blueprint, cls, cdo = get_or_create_blueprint(f"{ROOT}/Schematics", f"Schematic_OS_{group}", unreal.FGSchematic)
    cdo.set_editor_property("m_type", unreal.SchematicType.EST_CUSTOM)
    cdo.set_editor_property("m_display_name", f"Open Stations: {display}")
    cdo.set_editor_property("m_description", "Unlocked together with the matching vanilla train piece.")
    cdo.set_editor_property("m_schematic_category", must_load_class(SCHEMATIC_CATEGORY))
    cdo.set_editor_property("m_tech_tier", 0)
    cdo.set_editor_property("m_cost", [])
    cdo.set_editor_property("m_time_to_complete", 0.0)

    unlock_class = must_load_class(UNLOCK_RECIPE)
    existing = list(cdo.get_editor_property("m_unlocks") or [])
    unlock = existing[0] if existing and existing[0].get_class() == unlock_class else unreal.new_object(unlock_class, outer=cdo, name=f"UnlockRecipe_OS_{group}")
    unlock.modify()
    unlock.set_editor_property("m_recipes", recipes)
    cdo.set_editor_property("m_unlocks", [unlock])

    brush = unreal.SlateBrush()
    brush.set_editor_property("resource_object", icon)
    cdo.set_editor_property("m_schematic_icon", brush)
    cdo.set_editor_property("m_small_schematic_icon", icon)
    save(blueprint, f"Schematic_OS_{group}")


def clearance_box(centre, size):
    """The placeholder body's box; AOSStationPiece copies mPieceClearanceBoxes into the game's clearance data."""
    half = unreal.Vector(size[0] / 2, size[1] / 2, size[2] / 2)
    c = unreal.Vector(*centre)
    return unreal.Box(c - half, c + half)


def clearances_of(name):
    """[(centre, size)] of a piece's clearance boxes."""
    clearance = STATION_PIECES[name][4]
    return clearance if isinstance(clearance, list) else [clearance]


def make_station_piece(name, menu, order):
    kind, display, description, cost, _, points = STATION_PIECES[name]
    directory = f"{ROOT}/Buildable/Pieces"
    blueprint, build_class, cdo = get_or_create_blueprint(directory, f"Build_OS_{name}", must_load_class(SCREEN_CLASS if name == "Screen" else PIECE_CLASS))
    cdo.set_editor_property("m_display_name", display)
    cdo.set_editor_property("m_description", description)
    cdo.set_editor_property("m_kind", getattr(unreal.OSPieceKind, kind))
    cdo.set_editor_property("m_carries_crane", name in CRANE_GANTRIES)
    # The C++ variant mesh stays empty; the visuals are kit components (whole vanilla meshes by reference).
    cdo.set_editor_property("m_default_mesh", None)
    for prop, paths in (("m_far_half_meshes", far_half_meshes(name)), ("m_open_meshes", open_meshes(name)), ("m_back_open_meshes", back_open_meshes(name))):
        swaps = {}
        for path, other_path in paths.items():
            mesh, other = unreal.load_asset(path), unreal.load_asset(other_path)
            if mesh is None or other is None:
                fail(f"{path} or {other_path} missing")
            swaps[mesh] = other
        cdo.set_editor_property(prop, swaps)
    visual = cdo.get_editor_property("m_visual_mesh")
    visual.modify()
    visual.set_editor_property("static_mesh", None)
    part_names = kit_component_names(name)
    light_names = light_component_names(name)
    keep = (set(part_names) | {p[0] for p in points} | {n for pair in light_names for n in pair} | {l[0] for l in ladders_for(name)}
            | {s[0] for s in ladder_stops_for(name)})
    remove_stale_components(blueprint, keep, ("Kit", "OS_", "Light"))
    for part_name, (mesh_path, location, yaw, scale, kit, extra_tags) in zip(part_names, kit_for(name)):
        part = add_component(blueprint, part_name, unreal.StaticMeshComponent)
        part.modify()
        mesh = unreal.load_asset(mesh_path)
        if mesh is None:
            fail(f"{mesh_path} missing")
        part.set_editor_property("static_mesh", mesh)
        part.set_editor_property("relative_location", unreal.Vector(*location))
        part.set_editor_property("relative_rotation", unreal.Rotator(roll=0.0, pitch=0.0, yaw=yaw))
        part.set_editor_property("relative_scale3d", unreal.Vector(*scale))
        # The ladder segments are looks only (their ladder box is the climbable part).
        part.set_collision_profile_name("NoCollision" if mesh_path in (LADDER_MESH, SCREEN_FACE_MESH) else "BlockAllExceptCamera")
        part.set_editor_property("component_tags", [unreal.Name(t) for t in ([KIT_TAG[kit]] if kit else []) + extra_tags])
        # A starting set (S, or W for the screen) shows until the piece knows its base (and in the build preview); the other sets
        # start hidden. AOSStationPiece::ApplyKitSet switches them at runtime.
        shown = kit in START_KITS
        part.set_editor_property("visible", shown)
        if not shown:
            part.set_collision_enabled(unreal.CollisionEnabled.NO_COLLISION)
    for ladder_name, location, yaw, scale, kit in ladders_for(name):
        ladder = add_component(blueprint, ladder_name, must_load_class(LADDER_CLASS))
        ladder.modify()
        ladder.set_editor_property("relative_location", unreal.Vector(*location))
        ladder.set_editor_property("relative_rotation", unreal.Rotator(roll=0.0, pitch=0.0, yaw=yaw))
        ladder.set_editor_property("relative_scale3d", unreal.Vector(*scale))
        ladder.set_editor_property("component_tags", [unreal.Name(KIT_TAG[kit])])
        # Same start as the kit parts: the station-base set's ladder works until the piece knows its base.
        ladder.set_editor_property("visible", kit == "S")
        if kit != "S":
            ladder.set_collision_enabled(unreal.CollisionEnabled.NO_COLLISION)
    for stop_name, location, yaw, extent, kit in ladder_stops_for(name):
        stop = add_component(blueprint, stop_name, unreal.BoxComponent)
        stop.modify()
        stop.set_editor_property("relative_location", unreal.Vector(*location))
        stop.set_editor_property("relative_rotation", unreal.Rotator(roll=0.0, pitch=0.0, yaw=yaw))
        stop.set_editor_property("box_extent", unreal.Vector(*extent))
        stop.set_editor_property("hidden_in_game", True)
        stop.set_editor_property("component_tags", [unreal.Name(KIT_TAG[kit])])
        # Players only: not the build gun's aim, clearance, vehicles or the camera.
        stop.set_collision_profile_name("Custom")
        stop.set_collision_object_type(unreal.CollisionChannel.ECC_WORLD_STATIC)
        stop.set_collision_response_to_all_channels(unreal.CollisionResponseType.ECR_IGNORE)
        stop.set_collision_response_to_channel(unreal.CollisionChannel.ECC_PAWN, unreal.CollisionResponseType.ECR_BLOCK)
        # Same start as its ladder; AOSStationPiece::ApplyKitSet switches it with the set (QueryAndPhysics when on).
        stop.set_collision_enabled(unreal.CollisionEnabled.QUERY_AND_PHYSICS if kit == "S" else unreal.CollisionEnabled.NO_COLLISION)
    fixture_mesh = unreal.load_asset(LIGHT_FIXTURE) if light_names else None
    if light_names and fixture_mesh is None:
        fail(f"{LIGHT_FIXTURE} missing")
    for (fixture_name, spot_name), (location, kit) in zip(light_names, light_anchors(name)):
        tags = [unreal.Name(t) for t in light_tags(kit)]
        fixture = add_component(blueprint, fixture_name, unreal.StaticMeshComponent)
        fixture.modify()
        fixture.set_editor_property("static_mesh", fixture_mesh)
        fixture.set_editor_property("relative_location", unreal.Vector(*location))
        fixture.set_editor_property("relative_scale3d", unreal.Vector(*LIGHT_FIXTURE_SCALE))
        fixture.set_collision_profile_name("NoCollision")
        fixture.set_editor_property("component_tags", tags)
        fixture.set_editor_property("visible", kit != "C")
        spot = add_component(blueprint, spot_name, unreal.SpotLightComponent)
        spot.modify()
        spot.set_editor_property("relative_location", unreal.Vector(location[0], location[1], location[2] - LIGHT_FIXTURE_DEPTH - 2.0))
        spot.set_editor_property("relative_rotation", unreal.Rotator(roll=0.0, pitch=-90.0, yaw=0.0))
        spot.set_editor_property("intensity_units", unreal.LightUnits.CANDELAS)
        for key, value in LIGHT_SETTINGS.items():
            spot.set_editor_property(key, value)
        spot.set_editor_property("light_color", unreal.Color(r=LIGHT_COLOR[0], g=LIGHT_COLOR[1], b=LIGHT_COLOR[2], a=255))
        spot.set_editor_property("cast_shadows", False)
        spot.set_editor_property("volumetric_scattering_intensity", 0.0)
        spot.set_editor_property("component_tags", tags)
        spot.set_editor_property("visible", False)  # off until the C++ turns it on
    cdo.set_editor_property("m_piece_clearance_boxes", [clearance_box(centre, size) for centre, size in clearances_of(name)])
    for component, type_name, location, yaw, kit in points:
        add_attachment_point(blueprint, component, type_name, location, yaw, kit)
    unreal.BlueprintEditorLibrary.compile_blueprint(blueprint)
    save(blueprint, f"Build_OS_{name}")

    blueprint, desc_class, dcdo = get_or_create_blueprint(directory, f"Desc_OS_{name}", unreal.FGBuildingDescriptor)
    dcdo.set_editor_property("m_buildable_class", build_class)
    set_menu_place(dcdo, name, menu)
    dcdo.set_editor_property("m_menu_priority", 10.0 + order)
    icon = icon_texture(name)
    dcdo.set_editor_property("m_small_icon", icon)
    dcdo.set_editor_property("m_persistent_big_icon", icon)
    save(blueprint, f"Desc_OS_{name}")

    blueprint, recipe_class, rcdo = get_or_create_blueprint(directory, f"Recipe_OS_{name}", unreal.FGRecipe)
    rcdo.set_editor_property("m_display_name", display)
    rcdo.set_editor_property("m_ingredients", [item_amount(must_load_class(path), amount) for path, amount in cost])
    rcdo.set_editor_property("m_product", [item_amount(desc_class, 1)])
    set_produced_in(rcdo, BUILD_GUN)
    save(blueprint, f"Recipe_OS_{name}")
    return recipe_class


def main():
    # Static meshes compile synchronously here, and their distance fields build inline (r.AOAsyncBuildQueue=0, set by
    # build.ps1 on the command line). An editor worker crashed in MeshUtilities while a mesh's distance field was still
    # building on it and the next build of that mesh cancelled the job. The console setting outranks the project setting.
    unreal.SystemLibrary.execute_console_command(None, "Editor.AsyncStaticMeshCompilation 0")
    unreal.SystemLibrary.execute_console_command(None, "Editor.AsyncStaticMeshCompilationFinishAll")
    async_meshes = unreal.SystemLibrary.get_console_variable_int_value("Editor.AsyncStaticMeshCompilation")
    if async_meshes != 0:
        fail(f"Editor.AsyncStaticMeshCompilation is still {async_meshes}")
    info("Static mesh compilation: synchronous")
    async_fields = unreal.SystemLibrary.get_console_variable_int_value("r.AOAsyncBuildQueue")
    if async_fields != 0:
        fail(f"r.AOAsyncBuildQueue is {async_fields}, not 0: run this through build.ps1")
    info("Distance fields: built inline")
    menu = make_menu()
    for mesh_name in sorted(PLACEHOLDER_MESHES):
        make_placeholder_mesh(mesh_name)
    make_screen_face()
    # A mesh no longer in PLACEHOLDER_MESHES would otherwise stay in Content and ship, unused (as SM_OS_Part once did).
    for asset in unreal.EditorAssetLibrary.list_assets(MESH_DIR, recursive=False):
        package = asset.split(".")[0]
        short = package.rsplit("/", 1)[-1]
        if short.startswith("SM_OS_") and short[len("SM_OS_"):] not in (*PLACEHOLDER_MESHES, "ScreenFace"):
            if not unreal.EditorAssetLibrary.delete_asset(package):
                fail(f"could not remove the stale mesh {package}")
            info(f"Removed stale mesh {package}")
    recipes = {}
    for piece in PIECES:
        recipes[piece] = make_piece(piece, menu)
    for group, (_, pieces) in SCHEMATICS.items():
        make_schematic(group, [recipes[p] for p in pieces], icon_texture(pieces[0]))
    piece_recipes = [make_station_piece(name, menu, index) for index, name in enumerate(STATION_PIECE_ORDER)]
    make_schematic(PIECES_SCHEMATIC, piece_recipes, icon_texture(STATION_PIECE_ORDER[0]))
    remove_stale_icons()
    info("CREATE ASSETS DONE")


# verify_assets.py imports this file for its tables only; it sets this flag first so nothing is created.
if not getattr(builtins, "OPENSTATIONS_IMPORT_ONLY", False):
    main()
