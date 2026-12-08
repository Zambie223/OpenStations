# Open Stations

Modular, compact train stations for Satisfactory. Build one-sided station, freight, fluid and empty platform bases that sit back to back on tracks 8 m apart, then add gantries (halves of the game's own station, freight and fluid gantries), walkways and middle spans on top. Open source (GPL-3.0), so anyone can fix it or build on it.

**Status: pre-release (0.1.0).** Built for game version 1.2.5.1 (build 520140) with SML 3.12.1. Tested in automated runs: single player, a listen server with a second player, and Windows and Linux dedicated servers with a player joined (building, loading a save, lights), plus a train docking at loading-only and unloading-only freight and fluid bases and moving cargo in and out. Not yet played by hand in a long-running save: **back up your save before trying it**, and see [Known issues](#known-issues). As with any mod, removing it later removes everything built with it, stations included.

## Pieces

All pieces are in the build menu under **Vehicles → Open Stations**. Each base unlocks as soon as you have the matching vanilla building's recipe (Monorail Train Technology in the vanilla game), however you got it (the add-on pieces come with the station), so mods that move those unlocks (such as Satisfactory Plus) should carry ours along. Not tested with Satisfactory Plus yet: its current version doesn't run on game version 1.2.5.1.

**Bases** (these are the working train buildings and cost the same as their vanilla versions):

| Base | Notes |
|---|---|
| Station Base, Station Base (Mirrored) | The train station. The mirrored one has its deck on the other side, for back-to-back pairs. |
| Freight Base, (Ports Below), (Ports Above) | Freight platform. Conveyor ports on the deck's outer edge, under the deck, or on top. |
| Fluid Freight Base, (Ports Below), (Ports Above) | Fluid platform, with the same three port directions for pipes. |
| Empty Platform Base | Empty platform. |

Freight and fluid bases start with the vanilla layout of 2 inputs and 2 outputs. While placing one, press the **build mode key (R by default)** to switch to:
- **Loading Only (4 Inputs):** always loads; it has no outputs.
- **Unloading Only (4 Outputs):** always unloads; it has no inputs.

Picking a base from the menu always starts with 2 inputs and 2 outputs. Sampling a placed base (middle click) picks its layout too.

**Add-on pieces** snap onto a base or a gantry:

| Piece | Snaps onto | Cost |
|---|---|---|
| Gantry (Station, Freight Platform or Fluid Platform style) | a base | 6 Steel Beam, 6 Steel Pipe |
| Gantry Walkway | a gantry (the catwalk on its tower; a narrower one beside the crane on crane gantries; on freight and fluid bases a ladder runs up the back of the base to it) | 4 Iron Plate, 4 Iron Rod |
| Middle Span (one per style) | a gantry's tip, over the next track | 4 Steel Beam, 4 Steel Pipe |

The three gantry styles are the gantries of the game's Train Station, Freight Platform and Fluid Freight Platform, each cut in half: one tower on the base's deck and the beam reaching over the track to the middle between two tracks. A gantry closes its beam end by itself wherever nothing continues it.

- **Back-to-back pairs.** Aim a station at the track side of any base (not its ends) and it snaps 8 m behind that base's track, facing the other way; the mirrored station snaps behind a station the same way. Platforms then chain onto each station as usual.
- **Gantries come in pairs.** Build a gantry on a base that has a base back to back with it, and the matching gantry is built on that base too; the same happens when you build a base behind one that already has a gantry. The matching gantry is free, since the two halves make one gantry over both tracks; dismantling it refunds nothing.
- **Using a piece opens its base.** Aim at a gantry or walkway and use it to open the station or platform below; you don't have to aim at the base.
- **Pieces follow their base.** Dismantling a base also dismantles its gantries and the pieces on them.
- **Cargo moves in from the side, or by crane.** While a freight car loads or unloads, a shutter in the platform's container box opens, and two arms reach out, grip the container (or a fluid car's tank) and pull it in or set it on the car. Build a Freight Platform or Fluid Platform gantry on a freight or fluid base and the game's own crane does it instead, over the top along that gantry's beam; the Station gantry keeps the side loader. It's only what you see: transfer times and amounts are the game's own.
- **Power:** pieces pass power through hidden connections, so one power line can feed a whole row of platforms.
- **Station sign and outlet.** A station base has a small name sign on its deck with a power outlet on top that takes up to 4 power lines, so a station needs no gantry for its name or its power.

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

- Most build menu entries show a placeholder icon (the game's station icon).
- Two Station-style gantries meeting back to back show a small step where their beams join, and the Station-style gantry's tower has rough edges where its catwalk was cut off.
- A small step where a station's deck meets a freight or fluid platform's deck.
- The build mode key (R) changes a freight or fluid base's ports, but the placement preview doesn't show the change, and bases with ports below or above look like the side-port ones while placing.
- The side loader has no sounds yet.
- When a train arrives to unload, the car's container disappears for a moment before the loader reaches it.
- The wide catwalk on freight and fluid bases still has its short ladder down to the container box's roof, which leads nowhere; use the ladder up the back of the base.
- The cargo animations (side loader and crane) haven't been checked from a second player's view yet.
- The walkway ladders and the ladder up the back of freight and fluid bases are new: tests show they take hold of the player, but a climb all the way up hasn't been tested yet.

## Building from source

The mod is built with the Satisfactory modding toolkit (SML's starter project and its Unreal Engine build). `Tools/build.ps1` runs the editor step (`Tools/create_assets.py` makes the Blueprints and assets headlessly, `Tools/verify_assets.py` checks them) and packages the mod. `Tools/OSAssetTool` is a small reader for the game's own files, used for measuring vanilla assets; nothing it reads is committed.

## License

GPL-3.0; see [LICENSE](LICENSE). This covers the mod's own code and assets. Satisfactory and its assets belong to Coffee Stain Studios.

## Responsible AI use disclosure

Most of the code, tooling and documentation in this mod were written by an AI coding assistant (Claude, made by Anthropic, used through Claude Code), working under the maintainer's direction. The maintainer set the requirements and design decisions. Not every line has been reviewed by a person. AI-written code can contain mistakes: review it before relying on it, and back up your saves.
