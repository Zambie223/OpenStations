"""Checks the assets made by create_assets.py, headlessly. Logs "[OpenStations] VERIFY PASS" or "VERIFY FAIL: ...".

Run like create_assets.py:
  UnrealEditor-Cmd.exe FactoryGame.uproject -run=pythonscript -script="<this file>" -unattended -nullrhi -nosplash
"""
import builtins
import os
import sys

import unreal

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
builtins.OPENSTATIONS_IMPORT_ONLY = True
import create_assets as spec  # noqa: E402  (the flag above stops it from building anything)

TAG = "[OpenStations]"
problems = []


def check(condition, message):
    if not condition:
        problems.append(message)
        unreal.log_error(f"{TAG} FAIL {message}")


def load_class(path):
    cls = unreal.load_class(None, path)
    check(cls is not None, f"missing class {path}")
    return cls


def near(a, b, tolerance=0.5):
    return abs(a - b) <= tolerance


def verify_piece(piece):
    vanilla_build, _, vanilla_recipe, display, _, cargo, _ = spec.PIECES[piece]
    base = f"{spec.ROOT}/Buildable/Base"
    build = load_class(f"{base}/Build_OS_{piece}.Build_OS_{piece}_C")
    desc = load_class(f"{base}/Desc_OS_{piece}.Desc_OS_{piece}_C")
    layout_only = piece in spec.LAYOUT_ONLY
    if layout_only:
        # Built through the build mode key only: no recipe, no menu place (a recipe would put it in the menu).
        check(not unreal.EditorAssetLibrary.does_asset_exist(f"{base}/Recipe_OS_{piece}"), f"Recipe_OS_{piece} should not exist")
        if desc:
            desc_cdo = unreal.get_default_object(desc)
            check(desc_cdo.get_editor_property("m_category") is None and not list(desc_cdo.get_editor_property("m_sub_categories")),
                  f"Desc_OS_{piece} has a menu category")
    recipe = None if layout_only else load_class(f"{base}/Recipe_OS_{piece}.Recipe_OS_{piece}_C")
    if not (build and desc and (recipe or layout_only)):
        return
    vanilla_class = load_class(spec.vanilla(vanilla_build))
    check(unreal.MathLibrary.class_is_child_of(build, vanilla_class), f"Build_OS_{piece} is not a child of {vanilla_build}")
    build_cdo = unreal.get_default_object(build)
    check(str(build_cdo.get_editor_property("m_display_name")) == display, f"Build_OS_{piece} display name")
    desc_cdo = unreal.get_default_object(desc)
    check(desc_cdo.get_editor_property("m_buildable_class") == build, f"Desc_OS_{piece} buildable class")
    check(desc_cdo.get_editor_property("m_small_icon") is not None, f"Desc_OS_{piece} has no icon")
    if cargo:
        blueprint = unreal.load_asset(f"{base}/Build_OS_{piece}")
        verify_cargo_ports(piece, cargo, blueprint)
        skeleton = spec.inherited_component(blueprint, "MainMesh_skl").get_editor_property("relative_location")
        want = spec.skeleton_location(piece)
        check(near(skeleton.x, want[0]) and near(skeleton.y, want[1]) and near(skeleton.z, want[2]),
              f"Build_OS_{piece}.MainMesh_skl at {skeleton}, expected {want}")
        box = spec.inherited_component(blueprint, spec.CARGO_BOX[cargo[0]])
        check(str(box.get_collision_profile_name()) == "BlockAll", f"Build_OS_{piece}.{spec.CARGO_BOX[cargo[0]]} has no collision")
    if layout_only:
        return
    recipe_cdo = unreal.get_default_object(recipe)
    ours = [(i.get_editor_property("item_class"), i.get_editor_property("amount")) for i in recipe_cdo.get_editor_property("m_ingredients")]
    theirs = [(i.get_editor_property("item_class"), i.get_editor_property("amount"))
              for i in unreal.get_default_object(load_class(spec.vanilla(vanilla_recipe))).get_editor_property("m_ingredients")]
    check(ours and ours == theirs, f"Recipe_OS_{piece} cost differs from {vanilla_recipe}: {ours} vs {theirs}")
    products = recipe_cdo.get_editor_property("m_product")
    check(len(products) == 1 and products[0].get_editor_property("item_class") == desc, f"Recipe_OS_{piece} product")


def verify_cargo_ports(piece, cargo, blueprint):
    """Each of the four ports: where it is, which way it faces, and whether it is an input (the I/O layout)."""
    kind, layout, direction = cargo
    for index, name in enumerate(spec.CARGO_PORTS[kind]):
        template = spec.inherited_component(blueprint, name)
        loc = template.get_editor_property("relative_location")
        rot = template.get_editor_property("relative_rotation")
        placement = spec.port_placement(direction, index, kind)
        if placement:
            (x, y, z), rotation = placement
            check(near(loc.x, x) and near(loc.y, y) and near(loc.z, z), f"Build_OS_{piece}.{name} location {loc}")
            # No rotation: the port keeps vanilla's sideways facing (over/under side ports).
            check(near(rot.pitch, rotation["pitch"] if rotation else 0.0), f"Build_OS_{piece}.{name} rotation {rot}")
        else:
            check(near(loc.y, spec.SIDE_PORT_Y) and near(rot.pitch, 0.0), f"Build_OS_{piece}.{name} side port at {loc} {rot}")
        # Exact values: the game ignores ports set to Any or Snap Only when it sorts them (see CARGO_LAYOUTS).
        want_input = spec.CARGO_LAYOUTS[layout][index]
        if kind == "Freight":
            got = template.get_editor_property("m_direction")
            want = unreal.FactoryConnectionDirection.FCD_INPUT if want_input else unreal.FactoryConnectionDirection.FCD_OUTPUT
        else:
            got = template.get_editor_property("m_pipe_connection_type")
            want = unreal.PipeConnectionType.PCT_CONSUMER if want_input else unreal.PipeConnectionType.PCT_PRODUCER
        check(got == want, f"Build_OS_{piece}.{name} is {got}, expected {want}")


def verify_schematics():
    groups = dict(spec.SCHEMATICS)
    groups[spec.PIECES_SCHEMATIC] = ("", spec.STATION_PIECE_ORDER)
    for group, (_, pieces) in groups.items():
        schematic = load_class(f"{spec.ROOT}/Schematics/Schematic_OS_{group}.Schematic_OS_{group}_C")
        if not schematic:
            continue
        cdo = unreal.get_default_object(schematic)
        check(cdo.get_editor_property("m_type") == unreal.SchematicType.EST_CUSTOM, f"Schematic_OS_{group} type")
        unlocks = list(cdo.get_editor_property("m_unlocks") or [])
        check(len(unlocks) == 1, f"Schematic_OS_{group} has {len(unlocks)} unlocks")
        if unlocks:
            got = sorted(r.get_name() for r in unlocks[0].get_editor_property("m_recipes"))
            want = sorted(f"Recipe_OS_{p}_C" for p in pieces)
            check(got == want, f"Schematic_OS_{group} unlocks {got}, expected {want}")


def verify_station_piece(name):
    kind, display, _, cost, _, points = spec.STATION_PIECES[name]
    directory = f"{spec.ROOT}/Buildable/Pieces"
    build = load_class(f"{directory}/Build_OS_{name}.Build_OS_{name}_C")
    recipe = load_class(f"{directory}/Recipe_OS_{name}.Recipe_OS_{name}_C")
    if not (build and recipe):
        return
    check(unreal.MathLibrary.class_is_child_of(build, load_class(spec.PIECE_CLASS)), f"Build_OS_{name} is not an OSStationPiece")
    cdo = unreal.get_default_object(build)
    check(cdo.get_editor_property("m_kind") == getattr(unreal.OSPieceKind, kind), f"Build_OS_{name} kind")
    check(cdo.get_editor_property("m_carries_crane") == (name in spec.CRANE_GANTRIES), f"Build_OS_{name} crane flag")
    blueprint = unreal.load_asset(f"{directory}/Build_OS_{name}")
    # Every kit part, with its set's tag; the cargo set (C) starts hidden.
    for part_name, (mesh_path, location, _, _, kit, extra_tags) in zip(spec.kit_component_names(name), spec.kit_for(name)):
        _, part = spec.find_subobject(blueprint, part_name)
        check(part is not None and part.get_editor_property("static_mesh") is not None, f"Build_OS_{name} lacks kit part {part_name}")
        if part is None:
            continue
        mesh = part.get_editor_property("static_mesh")
        check(mesh is not None and mesh.get_path_name().split(".")[0] == mesh_path, f"Build_OS_{name}.{part_name} mesh {mesh}, expected {mesh_path}")
        loc = part.get_editor_property("relative_location")
        check(near(loc.x, location[0]) and near(loc.y, location[1]) and near(loc.z, location[2]), f"Build_OS_{name}.{part_name} location {loc}")
        tags = [str(t) for t in part.get_editor_property("component_tags")]
        check(tags == ([spec.KIT_TAG[kit]] if kit else []) + extra_tags, f"Build_OS_{name}.{part_name} tags {tags}")
        check(part.get_editor_property("visible") == (kit not in ("C", "K")), f"Build_OS_{name}.{part_name} visibility")
    # Ladders (walkways): the vanilla ladder class, placed per set, tagged; only the station-base set's starts active.
    for ladder_name, location, yaw, _, kit in spec.ladders_for(name):
        _, ladder = spec.find_subobject(blueprint, ladder_name)
        check(ladder is not None and ladder.get_class().get_path_name() == spec.LADDER_CLASS, f"Build_OS_{name} lacks ladder {ladder_name}")
        if ladder is None:
            continue
        loc = ladder.get_editor_property("relative_location")
        check(near(loc.x, location[0]) and near(loc.y, location[1]) and near(loc.z, location[2]), f"Build_OS_{name}.{ladder_name} location {loc}")
        check(near(ladder.get_editor_property("relative_rotation").yaw, yaw), f"Build_OS_{name}.{ladder_name} yaw")
        check([str(t) for t in ladder.get_editor_property("component_tags")] == [spec.KIT_TAG[kit]], f"Build_OS_{name}.{ladder_name} tags")
        check((ladder.get_collision_enabled() != unreal.CollisionEnabled.NO_COLLISION) == (kit == "S"), f"Build_OS_{name}.{ladder_name} start collision")
    # Ladder backstops: invisible walls behind each ladder that block players only, switched with their set.
    for stop_name, location, yaw, extent, kit in spec.ladder_stops_for(name):
        _, stop = spec.find_subobject(blueprint, stop_name)
        check(stop is not None and isinstance(stop, unreal.BoxComponent), f"Build_OS_{name} lacks ladder backstop {stop_name}")
        if stop is None:
            continue
        loc = stop.get_editor_property("relative_location")
        check(near(loc.x, location[0]) and near(loc.y, location[1]) and near(loc.z, location[2]), f"Build_OS_{name}.{stop_name} location {loc}")
        box = stop.get_editor_property("box_extent")
        check(near(box.x, extent[0]) and near(box.y, extent[1]) and near(box.z, extent[2]), f"Build_OS_{name}.{stop_name} extent {box}")
        check([str(t) for t in stop.get_editor_property("component_tags")] == [spec.KIT_TAG[kit]], f"Build_OS_{name}.{stop_name} tags")
        check(stop.get_collision_response_to_channel(unreal.CollisionChannel.ECC_PAWN) == unreal.CollisionResponseType.ECR_BLOCK
              and stop.get_collision_response_to_channel(unreal.CollisionChannel.ECC_VISIBILITY) == unreal.CollisionResponseType.ECR_IGNORE,
              f"Build_OS_{name}.{stop_name} responses (want: block pawns only)")
        check((stop.get_collision_enabled() != unreal.CollisionEnabled.NO_COLLISION) == (kit == "S"), f"Build_OS_{name}.{stop_name} start collision")
    # Lights: a fixture and a spot light per anchor, tagged with their set and OSLight; spots start off, no shadows.
    light_names = spec.light_component_names(name)
    for (fixture_name, spot_name), (location, kit) in zip(light_names, spec.light_anchors(name)):
        want_tags = spec.light_tags(kit)
        _, fixture = spec.find_subobject(blueprint, fixture_name)
        check(fixture is not None and fixture.get_editor_property("static_mesh") is not None, f"Build_OS_{name} lacks fixture {fixture_name}")
        if fixture is not None:
            loc = fixture.get_editor_property("relative_location")
            check(near(loc.x, location[0]) and near(loc.y, location[1]) and near(loc.z, location[2]), f"Build_OS_{name}.{fixture_name} location {loc}")
            check([str(t) for t in fixture.get_editor_property("component_tags")] == want_tags, f"Build_OS_{name}.{fixture_name} tags")
            check(str(fixture.get_collision_profile_name()) == "NoCollision", f"Build_OS_{name}.{fixture_name} has collision")
        _, spot = spec.find_subobject(blueprint, spot_name)
        check(spot is not None, f"Build_OS_{name} lacks light {spot_name}")
        if spot is not None:
            check([str(t) for t in spot.get_editor_property("component_tags")] == want_tags, f"Build_OS_{name}.{spot_name} tags")
            check(not spot.get_editor_property("visible"), f"Build_OS_{name}.{spot_name} starts visible")
            check(not spot.get_editor_property("cast_shadows"), f"Build_OS_{name}.{spot_name} casts shadows")
            check(near(spot.get_editor_property("relative_rotation").pitch, -90.0), f"Build_OS_{name}.{spot_name} doesn't point down")
    check(len(light_names) == {"Gantry": 4, "Span": 2}.get(name.split("_")[0], 0), f"Build_OS_{name} has {len(light_names)} lights")
    boxes = cdo.get_editor_property("m_piece_clearance_boxes")
    check(len(boxes) == 1, f"Build_OS_{name} has no clearance box")
    for box in boxes:
        # Inside its base's 16 m, or a piece next to a neighbouring base can't be placed (dev38).
        lo, hi = box.get_editor_property("min"), box.get_editor_property("max")
        check(lo.x >= -800.0 and hi.x <= 800.0, f"Build_OS_{name} clearance X {lo.x:.0f}..{hi.x:.0f} reaches past +-800")
    for component, type_name, location, yaw, kit in points:
        _, template = spec.find_subobject(blueprint, component)
        check(template is not None, f"Build_OS_{name} lacks {component}")
        if template is not None:
            check(template.get_editor_property("m_type") == load_class(spec.ATTACH.format(type_name)), f"Build_OS_{name}.{component} type")
            loc = template.get_editor_property("relative_location")
            check(near(loc.x, location[0]) and near(loc.y, location[1]) and near(loc.z, location[2]), f"Build_OS_{name}.{component} location {loc}")
            got_yaw = template.get_editor_property("relative_rotation").yaw
            check(near((got_yaw - yaw + 540.0) % 360.0 - 180.0, 0.0), f"Build_OS_{name}.{component} yaw {got_yaw}, expected {yaw}")
            tags = [str(t) for t in template.get_editor_property("component_tags")]
            check(tags == ([spec.KIT_TAG[kit]] if kit else []), f"Build_OS_{name}.{component} tags {tags}")
    # No leftovers from an older layout (the content folder persists between builds).
    expected = (set(spec.kit_component_names(name)) | {p[0] for p in points} | {n for pair in light_names for n in pair}
                | {ladder[0] for ladder in spec.ladders_for(name)} | {stop[0] for stop in spec.ladder_stops_for(name)})
    sds = unreal.get_engine_subsystem(unreal.SubobjectDataSubsystem)
    lib = unreal.SubobjectDataBlueprintFunctionLibrary
    for handle in sds.k2_gather_subobject_data_for_blueprint(blueprint)[1:]:
        component_name = str(lib.get_variable_name(lib.get_data(handle)))
        check(not component_name.startswith(("Kit", "OS_", "Light")) or component_name in expected, f"Build_OS_{name} has a stale component {component_name}")
    rcdo = unreal.get_default_object(recipe)
    check(len(rcdo.get_editor_property("m_ingredients")) == len(cost), f"Recipe_OS_{name} ingredients")


def verify_base_slots():
    for piece in spec.PIECES:
        blueprint = unreal.load_asset(f"{spec.ROOT}/Buildable/Base/Build_OS_{piece}")
        for slot_name in ("OS_GantrySlot",):
            _, slot = spec.find_subobject(blueprint, slot_name) if blueprint else (None, None)
            if not spec.has_gantry_slot(piece):
                check(slot is None, f"Build_OS_{piece} has {slot_name} (ports above: no gantry)")
                continue
            check(slot is not None, f"Build_OS_{piece} lacks {slot_name}")
            if slot is not None:
                # Snapping turns the gantry against the slot, so a slot at SAME_WAY gives a gantry facing like the base.
                want = spec.SAME_WAY if spec.DECK_SIDE.get(piece, 1.0) > 0 else spec.OPPOSITE_WAY
                got_yaw = slot.get_editor_property("relative_rotation").yaw
                check(near((got_yaw - want + 540.0) % 360.0 - 180.0, 0.0), f"Build_OS_{piece}.{slot_name} yaw {got_yaw}, expected {want}")
        # No factory legs: hidden with the vanilla mesh, but the look-at outline drew them (dev43).
        for legs in (spec.legs_components(blueprint) if blueprint else []):
            sockets = list(legs.get_editor_property("m_leg_socket_names"))
            check(not sockets, f"Build_OS_{piece} still has factory leg sockets {sockets}")
        _, deck = spec.find_subobject(blueprint, "Deck") if blueprint else (None, None)
        mesh = deck.get_editor_property("static_mesh") if deck else None
        if piece in spec.VERTICAL:
            # Over/under: no deck, the 8 m frame instead (frame-only under bases: rails on the ground, no posts).
            check(deck is None, f"Build_OS_{piece} has a deck")
            posts = len(spec.frame_posts(piece))
            for name in [f"FramePost{i}" for i in range(posts)] + ["FrameRail0", "FrameRail1"]:
                _, part = spec.find_subobject(blueprint, name) if blueprint else (None, None)
                check(part is not None and part.get_editor_property("static_mesh") is not None, f"Build_OS_{piece} lacks {name}")
            for name in [f"FramePost{i}" for i in range(posts, 4)]:
                _, part = spec.find_subobject(blueprint, name) if blueprint else (None, None)
                check(part is None, f"Build_OS_{piece} has {name}, expected {posts} posts")
            _, rail = spec.find_subobject(blueprint, "FrameRail1") if blueprint else (None, None)
            if rail is not None:
                at = rail.get_editor_property("relative_location")
                check(near(at.z, spec.frame_rail_z(piece)) and near(rail.get_editor_property("relative_scale3d").x, spec.VERTICAL_BEAM_SCALE),
                      f"Build_OS_{piece}.FrameRail1 at {at}")
        else:
            check(mesh is not None and mesh.get_name() == f"SM_OS_{spec.DECK_SLICE[piece]}", f"Build_OS_{piece} deck mesh is {mesh}")
        # Stations: the name sign's parts and the wire point on its outlet (vanilla's is in mid-air over our deck).
        if blueprint and piece in ("Station", "StationRight", "StationOver", "StationUnder"):
            for name in ("NameSign", "NameSignLeg0", "NameSignLeg1", "PowerOutlet"):
                _, part = spec.find_subobject(blueprint, name)
                check(part is not None and part.get_editor_property("static_mesh") is not None, f"Build_OS_{piece} lacks {name}")
            side = spec.DECK_SIDE.get(piece, 1.0)
            power = spec.inherited_component(blueprint, "PowerConnection")
            at = power.get_editor_property("relative_location")
            sign_y, floor, legs_x = spec.sign_layout(piece)
            check(near(at.x, side * legs_x[-1]) and near(at.y, side * sign_y) and near(at.z, spec.OUTLET_Z + floor - spec.DECK_TOP + spec.OUTLET_WIRE),
                  f"Build_OS_{piece} power connection at {at}")
            links = power.get_editor_property("m_max_num_connection_links")
            check(links == spec.OUTLET_LINKS, f"Build_OS_{piece} takes {links} power lines, expected {spec.OUTLET_LINKS}")
        # Top-port bases: housings under the two outer ports (past the cargo block's ends).
        cargo = spec.PIECES[piece][5]
        for housing_name, x in spec.UP_HOUSINGS:
            _, housing = spec.find_subobject(blueprint, housing_name) if blueprint else (None, None)
            if cargo and cargo[2] == "Up":
                check(housing is not None and near(housing.get_editor_property("relative_location").x, x),
                      f"Build_OS_{piece} lacks {housing_name} at X {x}")
            else:
                check(housing is None, f"Build_OS_{piece} has {housing_name} but no top ports")
        # Under-track cargo bases: the pit floor's collision box.
        if cargo and cargo[2] in spec.VERTICAL_DIRECTIONS and blueprint:
            _, pit_floor = spec.find_subobject(blueprint, "PitFloor")
            if spec.vertical_level(cargo[2]) == "Under":
                check(pit_floor is not None and near(pit_floor.get_editor_property("relative_location").z, spec.PIT_FLOOR_Z - spec.PIT_FLOOR_THICK * 0.5),
                      f"Build_OS_{piece} lacks the pit floor's collision")
            else:
                check(pit_floor is None, f"Build_OS_{piece} has a pit floor but no pit")
        # Port housings (vanilla factory port meshes by reference, no collision): every port of the vertical bases, the
        # Below bases' and the Up bases' middle two; none on the others, and no hole frames left from dev91.
        holes = spec.port_frames(*cargo) if cargo else []
        for hole_name, mesh_path, location, rotation in holes:
            _, hole = spec.find_subobject(blueprint, hole_name) if blueprint else (None, None)
            check(hole is not None, f"Build_OS_{piece} lacks {hole_name}")
            if hole is None:
                continue
            mesh = hole.get_editor_property("static_mesh")
            check(mesh is not None and mesh.get_path_name().split(".")[0] == mesh_path, f"Build_OS_{piece}.{hole_name} mesh {mesh}")
            loc = hole.get_editor_property("relative_location")
            rot = hole.get_editor_property("relative_rotation")
            check(near(loc.x, location[0]) and near(loc.y, location[1]) and near(loc.z, location[2]), f"Build_OS_{piece}.{hole_name} location {loc}")
            check(all(near((getattr(rot, a) - rotation[a] + 540.0) % 360.0 - 180.0, 0.0) for a in ("roll", "pitch", "yaw")), f"Build_OS_{piece}.{hole_name} rotation {rot}")
            check(hole.get_collision_enabled() == unreal.CollisionEnabled.NO_COLLISION, f"Build_OS_{piece}.{hole_name} collides")
        if blueprint:
            names = {h[0] for h in holes}
            for stray_name in [f"PortHole{i}" for i in range(4)] + [f"PortMouth{i}" for i in range(4) if f"PortMouth{i}" not in names]:
                _, stray = spec.find_subobject(blueprint, stray_name)
                check(stray is None, f"Build_OS_{piece} has a stale {stray_name}")


def verify_placeholder_meshes():
    """Every shipped piece mesh is our plain box, 12 triangles. Anything more could be game geometry, which must never
    ship (release gate); the cuts happen at load, in OSRuntimeSlice.cpp."""
    for name, (lo, hi) in spec.PLACEHOLDER_MESHES.items():
        mesh = unreal.load_asset(f"{spec.MESH_DIR}/SM_OS_{name}")
        check(mesh is not None, f"SM_OS_{name} missing")
        if mesh is None:
            continue
        check(mesh.get_num_lods() == 1 and mesh.get_num_triangles(0) == 12,
              f"{mesh.get_name()} is not the 12-triangle box ({mesh.get_num_lods()} LODs, {mesh.get_num_triangles(0)} triangles)")
        slots = mesh.get_editor_property("static_materials")
        check(len(slots) > 0 and all(s.get_editor_property("material_interface") and
                                     s.get_editor_property("material_interface").get_path_name().startswith("/Game/")
                                     for s in slots), f"{mesh.get_name()} materials are not the game's")
        body_setup = mesh.get_editor_property("body_setup")
        check(body_setup is not None and body_setup.get_editor_property("collision_trace_flag") ==
              unreal.CollisionTraceFlag.CTF_USE_COMPLEX_AS_SIMPLE, f"{mesh.get_name()} collision is not per-polygon")


for piece_name in spec.PIECES:
    verify_piece(piece_name)
for station_piece in spec.STATION_PIECE_ORDER:
    verify_station_piece(station_piece)
verify_base_slots()
verify_placeholder_meshes()
verify_schematics()
if problems:
    unreal.log_error(f"{TAG} VERIFY FAIL: {len(problems)} problem(s)")
else:
    unreal.log(f"{TAG} VERIFY PASS")
