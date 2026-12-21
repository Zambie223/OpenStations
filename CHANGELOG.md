# Changelog

Changes since the first public release are listed here, newest first.

## 0.1.2 (pre-release)

- New: every build menu entry has its own icon, a picture of the piece itself (they were placeholders, mostly the game's
  station icon). A small badge tells the freight (crate) and fluid (droplet) versions apart, and an arrow shows where
  the base sits or its ports face: down for under-track bases and ports below, up for over-track bases and ports above,
  sideways for the side-port versions.
- New: Open Stations has its own tab in the build menu, after Transport, with sections for station, freight, fluid and
  empty bases and for gantries and their pieces.
- New: the game's quick switch key changes between related pieces: the bases of one kind, the gantries, or the middle
  spans.
- Changed: shorter piece names, so they fit in the build menu (for example "Fluid Base (Ports Below)" and "Freight
  Gantry").
- Changed: the mod's own icon is now a picture of an over-track and an under-track base side by side.
- Fixed: the beams of two Station Gantries built back to back now meet without a step. On existing pairs, one of the two
  towers moves along the deck.
- Fixed: while a fluid base unloaded a car, a second tank appeared inside the base partway through, while the loader
  was still carrying the car's tank across.

## 0.1.1 (pre-release)

- New: conveyor lifts connect to belt ports facing up or down (freight bases with ports above or below, and the
  over-track and under-track freight bases). Each of those ports sits in a small floor hole; aim a lift at the hole.
  Bases built before this update get their holes when the save loads.
- Fixed: while placing a freight or fluid base, the port markers now follow the build mode key: all inputs for
  Loading Only, all outputs for Unloading Only (they always showed 2 inputs and 2 outputs).
- New: over-track and under-track bases, one foundation (8 m) wide, with separate build menu entries. Freight and fluid
  bases have their box over the track on a frame or under it in a pit, with ports on top/underneath or on one side;
  station and empty bases are a frame only. They can be built side by side at the 8 m track pitch.
- New: over-track freight and fluid bases lift the container straight up into their box: a folding hatch drops open, a
  spreader comes down through it on cables, and the hatch closes again underneath.
- New: under-track freight and fluid bases lower the car into a concrete pit under the track: its couplers unlatch, a
  lift takes the car and its stretch of track down, covers roll shut over the pit while the container is taken off (or
  put on), and the car comes back up and couples again.
- Fixed: the pieces cut from vanilla meshes (decks, gantries, spans, beam ends, walkways, name signs) switched to their
  lower-detail versions too close, about 2 to 6 times nearer than the vanilla meshes they come from. They now switch at
  the same distance as the vanilla mesh.
