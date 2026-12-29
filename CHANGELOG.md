# Changelog

Changes since the first public release are listed here, newest first.

## 0.1.5 (pre-release)

- New: the Freight Status Screen, a small screen that snaps onto any freight or fluid base. It shows whether the base loads or
  unloads trains, how full it is, the three items it holds most of (or its fluid), and how much its belts or pipes bring in
  and take out per minute.
- Changed: the build menu section "Gantries and Gantry Pieces" is now called "Gantries and Add-ons".

## 0.1.4 (pre-release)

- New: the Footbridge. It snaps onto the front of a gantry walkway and crosses over the track; built from both sides of a
  back-to-back pair, the two halves meet in the middle. The walkway's railing opens where it starts, and an end that
  meets nothing gets a railing.
- New: Walkway Stairs. They snap onto the back of a station or empty base's gantry walkway and lead down to the deck.
- New: Connecting Stairs. They lead from a station or empty base's walkway up to the higher one of a freight or fluid base
  next to it.
- New: Ground Stairs, from the walkway of a freight or fluid base with its ports below down to the ground behind it.
- Changed: the build menu icons of the under-track and side-port bases show how they look now.
- Fixed: the wide walkway on freight and fluid bases had two holes in its floor, either side of the tower, where you stood
  on nothing visible.
- Fixed: behind a station or empty base's walkway, an invisible floor went on 1.4 m past its back edge.

## 0.1.3 (pre-release)

- New: the loaders have sounds. The side, over-track and under-track loaders play the game's truck station arm sounds as
  they grip, lift, slide and set down a container or tank.
- New: under-track bases uncouple the car properly. A small mast rises beside each coupling and pulls its lock pin, the
  coupler opens and folds down out of the way, and it all runs backwards when the car comes up again. The masts sink out
  of the train's way when they aren't working.
- New: the narrow walkway beside a crane has a ladder at each end, because the crane's tower divides it in two.
- Changed: on fluid bases, the side loader's claws hook under the lugs on the tank's straps instead of holding its smooth
  sides.
- Changed: a gantry on a station base no longer keeps the bottom of the walkway's ladder when it has no walkway.
- Changed: the wide walkway on freight and fluid bases no longer has a hatch and short ladder that only led to the
  container box's roof.
- Fixed: an invisible wall stood about a metre in front of the outer wall of freight and fluid bases. You can now walk
  right up to the wall.
- Fixed: gantries, middle spans and walkways were solid in the wrong places. You stood up to 1.5 m above a Station
  Gantry's roof, couldn't walk through the opening in a gantry's foot, and could walk through walkway railings. They are
  now solid where the game's own station is.
- Fixed: freight and fluid bases with ports above or below still showed the game's side ports on their outer wall, where
  nothing connects. The wall is plain there now.
- Fixed: the ladder up the back of a freight or fluid base's walkway stood in front of two side ports, so their belts or
  pipes ran through it. It now stands beside the ports, clear of the gantry's tower above.
- Fixed: a Gantry Walkway drew part of a second tower leg beside the gantry's own.
- Fixed: a freight car's couplers jumped a few centimetres when a side or under-track loader started and finished.
- Fixed: the Station Gantry's tower had torn edges where its catwalk was cut off.
- Fixed: a small step where a station's deck met a freight or fluid base's deck.
- Fixed: a thin gap beside the side loader's rolling door let you see inside.
- Fixed: on under-track freight bases with side ports, the belt ports showed bare concrete inside, and on over-track fluid
  bases the pipe ports showed the roof inside. Both now have the usual dark opening.
- Fixed: on under-track freight bases with side ports, the belt ports were sunk into the wall almost up to their front
  edge. They now stand out from it. The connections haven't moved, so belts you've built stay connected.
- Fixed: on over-track freight bases with side ports, you could see the container box's wall inside the belt ports, and belts
  stopped short of them. The ports now have the usual dark opening and stand out to where the belts end.
- Fixed: on fluid bases with ports above, the two outer pipe ports had no port ring, only a bare post.
- Fixed: a new freight or fluid base showed its finished loader while its build animation was still running.
- Fixed: in multiplayer, players other than the host could see an over-track or under-track loader start a second,
  short transfer right after the real one ended.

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
