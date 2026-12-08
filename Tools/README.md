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
