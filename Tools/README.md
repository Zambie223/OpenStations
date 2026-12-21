# Open Stations tools

## OSAssetTool

Reads Satisfactory's game files **from your own install** to inspect vanilla assets and their meshes.
Nothing it extracts belongs in this repository; `.gitignore` blocks the usual mesh formats.

Build (needs the .NET 10 SDK):

    dotnet build -c Release Tools/OSAssetTool

Run, where `<game>` is the Satisfactory install folder (the one that contains `FactoryGame` and `CommunityResources`):

    OSAssetTool <game> find <text>...                list package paths containing every <text>
    OSAssetTool <game> dump <outDir> <package>...    write each package's exports as JSON
    OSAssetTool <game> mesh <outDir> <object>...     export a static mesh's LOD0 as OBJ (raw Unreal units: cm, Z-up)

Notes:
- The game's `FactoryGame.usmap` stores optional properties in a form CUE4Parse does not read. The tool writes a
  corrected copy next to its own build output and never changes the game's file.
- The tool does not download Oodle. Satisfactory's containers don't need it. If a future game version does, put a
  copy you trust somewhere and set `OS_OODLE_DLL` to its path.

## Build menu icons

`Tools/icons/Icon_<menu entry>.png` are the build menu icons that `create_assets.py` imports. They are renders of the real
placed pieces from a dev test run (`-OpenStationsDevIcons`, `Tools/tests/icons_test.ps1`), kept in `Tools/icons/renders`,
with badges added by `make_build_icons.py` (needs Pillow):

    python Tools/make_build_icons.py --from <the run's Icons picture folder>   take new renders, then make the icons
    python Tools/make_build_icons.py                                           make the icons from the kept renders

Badges: bottom right, a droplet (fluid) or a crate (freight); bottom left, an arrow for the placement (down = Under/Below,
up = Over/Up, side = the Side versions). Under bases get their darks lifted so the pit's shape reads. Re-render when a
piece's look changes.

The mod icon, `Resources/Icon128.png`, is an over-track and an under-track base side by side, rendered in the same run
(`Mod_Pair`, plus `Mod_PairUnder` as the mask that brightens the under-track base; kept in `Tools/icons/mod`), on a dark
rounded tile: `python Tools/make_icons.py [--from <Icons folder>] [--view y35p25]`.
