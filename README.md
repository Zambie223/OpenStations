# Open Stations

Modular, compact train stations for Satisfactory. Build one-sided station, freight, fluid and empty platform bases that sit back to back on tracks 8 m apart, then add gantries (halves of the game's own station, freight and fluid gantries), walkways, footbridges, stairs, middle spans and freight status screens on top. Open source (GPL-3.0), so anyone can fix it or build on it.

**Status: pre-release (0.1.5).** Built for game version 1.2.5.1 (build 520140) with SML 3.12.1. Tested in automated runs: single player, a listen server with a second player (every loader and the crane moving cargo), and Windows and Linux dedicated servers with a player joined (building, loading a save, lights, every loader and the crane moving cargo), plus trains docking at loading-only and unloading-only freight and fluid bases, a self-driving one included. So far tested in single player only: conveyor lifts on ports facing up or down and the closed join between back-to-back Station Gantries. Not yet played by hand in a long-running save: **back up your save before trying it**, and see [Known issues](#known-issues). As with any mod, removing it later removes everything built with it, stations included.

## Pieces

All pieces are in their own **Open Stations** tab in the build menu, right after Transport. With a piece in the build gun, the game's quick switch key changes to the related pieces. Each base unlocks as soon as you have the matching vanilla building's recipe (Monorail Train Technology in the vanilla game), however you got it (the add-on pieces come with the station), so mods that move those unlocks (such as Satisfactory Plus) should carry ours along. Not tested with Satisfactory Plus yet: its current version doesn't run on game version 1.2.5.1.

**Bases** (these are the working train buildings and cost the same as their vanilla versions):

| Base | Notes |
|---|---|
| Station Base, Station Base (Mirrored) | The train station. The mirrored one has its deck on the other side, for back-to-back pairs. |
| Freight Base, (Ports Below), (Ports Above) | Freight platform. Conveyor ports on the deck's outer edge, under the deck, or on top. |
| Fluid Base, (Ports Below), (Ports Above) | Fluid platform, with the same three port directions for pipes. |
| Empty Base | Empty platform. |
| Freight Base and Fluid Base (Over Track), (Under Track), (Over, Side), (Under, Side) | One foundation (8 m) wide: the box stands over the track on a frame, or the car is lowered into a pit under it. Ports on top (over), underneath (under) or on one side at the base's edge. See [Over-track and under-track bases](#over-track-and-under-track-bases). |
| Station Base and Empty Base (Over Track), (Under Track) | A frame only, one foundation wide, to line up with the over-track and under-track bases. The station keeps its name sign and power outlet. |

Every freight and fluid port has a port housing like the game's own buildings: orange for inputs, blue for outputs. Belt ports facing up or down sit in a small floor hole, like the game's conveyor lift floor hole: aim a conveyor lift at the hole and it connects to the port.

Freight and fluid bases start with the vanilla layout of 2 inputs and 2 outputs. While placing one, press the **build mode key (R by default)** to switch to:
- **Loading Only (4 Inputs):** always loads; it has no outputs.
- **Unloading Only (4 Outputs):** always unloads; it has no inputs.

Picking a base from the menu always starts with 2 inputs and 2 outputs. Sampling a placed base (middle click) picks its layout too.

**Add-on pieces** snap onto a base or a gantry:

| Piece | Snaps onto | Cost |
|---|---|---|
| Station Gantry, Freight Gantry, Fluid Gantry | a base | 6 Steel Beam, 6 Steel Pipe |
| Gantry Walkway | a gantry (the catwalk on its tower; a narrower one beside the crane on crane gantries; on freight and fluid bases a ladder runs up the back of the base to it, on crane gantries one at each end) | 4 Iron Plate, 4 Iron Rod |
| Footbridge | the front of a gantry walkway (not the narrow one beside a crane) | 2 Steel Beam, 6 Iron Plate, 4 Iron Rod |
| Walkway Stairs | the back of the gantry walkway of a station or empty base | 2 Steel Beam, 8 Iron Plate, 4 Iron Rod |
| Connecting Stairs | the floor of the gantry walkway of a station or empty base, toward either end | 2 Steel Beam, 6 Iron Plate, 4 Iron Rod |
| Ground Stairs | the back of the wide gantry walkway of a freight or fluid base with its ports below | 6 Steel Beam, 16 Iron Plate, 8 Iron Rod |
| Middle Span (one per style) | a gantry's tip, over the next track | 4 Steel Beam, 4 Steel Pipe |
| Freight Status Screen | a freight or fluid base, above its outer wall (over-track: on the frame; under-track: beside the track) | 4 Iron Plate, 2 Cable |

The three gantry styles are the gantries of the game's Train Station, Freight Platform and Fluid Freight Platform, each cut in half: one tower on the base's deck and the beam reaching over the track to the middle between two tracks. A gantry closes its beam end by itself wherever nothing continues it.

- **Back-to-back pairs.** Aim a station at the track side of any base (not its ends) and it snaps 8 m behind that base's track, facing the other way; the mirrored station snaps behind a station the same way. Platforms then chain onto each station as usual.
- **Gantries come in pairs.** Build a gantry on a base that has a base back to back with it, and the matching gantry is built on that base too; the same happens when you build a base behind one that already has a gantry. The matching gantry is free, since the two halves make one gantry over both tracks; dismantling it refunds nothing.
- **Footbridges cross the tracks.** Build one on each walkway of a back-to-back pair and the two meet in the middle. On station and empty bases it climbs over the train, on freight and fluid bases it runs level from the higher walkway. The walkway's railing opens for it, and its end gets a railing while nothing meets it.
- **Stairs to the walkways.** On station and empty bases, Walkway Stairs lead from the deck up to the walkway, behind the gantry and over the name sign. Connecting Stairs lead from there up to the higher walkway of a freight or fluid base next to it, if that has a Station Gantry (the narrow walkways beside the cranes are out of reach); without one, a railing closes their top. Behind a freight or fluid base with its ports below, Ground Stairs lead from that higher walkway down to the ground (on the other bases, belts and pipes leave there).
- **Status screens show what is in a platform.** A Freight Status Screen says whether its base loads or unloads trains, how full it is, the three items it holds most of (or its fluid), and how much its belts or pipes bring in and take out per minute. Belt numbers are the average over the last minute; what trains load or unload isn't counted in them.
- **Using a piece opens its base.** Aim at a gantry or walkway and use it to open the station or platform below; you don't have to aim at the base.
- **Pieces follow their base.** Dismantling a base also dismantles its gantries and the pieces on them.
- **Cargo moves in from the side, or by crane.** While a freight car loads or unloads, a shutter in the platform's container box opens, and two arms reach out, grip the container (or a fluid car's tank) and pull it in or set it on the car. Build a Freight Gantry or Fluid Gantry on a freight or fluid base and the game's own crane does it instead, over the top along that gantry's beam; the Station gantry keeps the side loader. It's only what you see: transfer times and amounts are the game's own.
- **Power:** pieces pass power through hidden connections, so one power line can feed a whole row of platforms.
- **Station sign and outlet.** A station base has a small name sign on its deck with a power outlet on top that takes up to 4 power lines, so a station needs no gantry for its name or its power.

## Over-track and under-track bases

These bases are one foundation (8 m) wide and take no gantry (a Freight Status Screen fits), so they can stand side by side at the 8 m track pitch. Over-track and under-track bases can stand next to each other too.

- **Over track:** the box stands on a frame over the track. When a freight car docks, a hatch under the box drops open, a spreader comes down on cables, lifts the container up into the box (or sets it down on the car), and the hatch closes again. Fluid cars work the same way with their tank.
- **Under track:** the car is lowered into a concrete pit. A small mast comes up beside each coupling and pulls its lock pin, the coupler opens and folds down as a lift takes the car and its stretch of track into the pit, and covers roll shut while the container is taken off (or put on). Then the car comes back up and couples again.
- **Side ports:** the (Over, Side) and (Under, Side) versions have their ports on one side at the base's edge instead of on top or underneath, so they are only usable at the end of a row or next to a gap.

As with the side loader and the crane, it's only what you see: transfer times and amounts are the game's own.

## Lights

Gantries and middle spans have lights under their beams. They turn on at night while their station has power, and draw no power of their own. Gantries on empty platforms follow the station of their platform chain. You can turn them off in **Mod Options → Open Stations → Station lights**. That setting only affects your own game.

## Modular Stations

Open Stations is a separate mod. It uses none of Modular Stations' code or files, and it matches that mod's layout (positions, track spacing, gantry heights).

- **Both mods installed:** both work side by side. Open Stations never touches Modular Stations pieces.
- **Moving a save over:** turn on **Mod Options → Open Stations → Convert Modular Stations saves** (off by default), remove Modular Stations, and load the save. Its bases, gantries, walkways and middle pieces are turned into Open Stations pieces (its gantry caps are dropped: Open Stations gantries close their own beam ends), and a copy of the save from before the conversion is kept in your save folder. The conversion never runs while Modular Stations is installed.
- **With Modular Stations removed and the option off,** its pieces are dropped when the save loads, as with any removed mod, and are gone once you save.

## How the decks are made

The decks and the gantries come from the game's own station meshes, cut when the game starts. The cut is made from the meshes in your own installation; the mod itself contains no Coffee Stain Studios geometry. All other visuals are the game's own meshes, used by reference.

## Installation

Open Stations isn't on the Satisfactory Mod Repository yet, so the Satisfactory Mod Manager can't install it. Install it by hand from the [GitHub releases](https://github.com/Zambie223/OpenStations/releases): extract the zip for your platform into `FactoryGame/Mods/OpenStations/` (the folder must hold `OpenStations.uplugin` directly). It needs SML 3.12.1 or newer, installed the usual way.

- **Game client:** the `Windows` zip.
- **Dedicated server:** the `WindowsServer` or `LinuxServer` zip on the server, and the `Windows` zip on every player's game.

## Known limits

- Platforms are 16 m long, like vanilla platforms; the game's docking assumes it.
- Freight and fluid bases with ports above take no gantry, so conveyor lifts and pipes on their ports have open room above them.

## Known issues

- The loaders use the game's truck station sounds. The side loader on fluid bases and the under-track loader have changed since their sounds were last checked by ear, so their timing may be a little off.
- With a Station Gantry on a freight or fluid base, the gantry's tower head hangs about 1.5 m over part of the walkway. Walk around it on the track side.

## Building from source

The mod is built with the Satisfactory modding toolkit (SML's starter project and its Unreal Engine build). `Tools/build.ps1` runs the editor step (`Tools/create_assets.py` makes the Blueprints and assets headlessly, `Tools/verify_assets.py` checks them) and packages the mod. `Tools/OSAssetTool` is a small reader for the game's own files, used for measuring vanilla assets; nothing it reads is committed.

## License

GPL-3.0; see [LICENSE](LICENSE). This covers the mod's own code and assets. Satisfactory and its assets belong to Coffee Stain Studios.

## Responsible AI use disclosure

Most of the code, tooling and documentation in this mod were written by an AI coding assistant (Claude, made by Anthropic, used through Claude Code), working under the maintainer's direction. The maintainer set the requirements and design decisions. Not every line has been reviewed by a person. AI-written code can contain mistakes: review it before relying on it, and back up your saves.
