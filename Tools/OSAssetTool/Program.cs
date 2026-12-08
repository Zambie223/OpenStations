// OSAssetTool: reads Satisfactory's own game files (from the user's install) to inspect
// vanilla assets and export meshes for remixing. Nothing it extracts is committed to the repo.
//
// Usage:
//   OSAssetTool <gameDir> find <substring>...           list package paths containing all substrings
//   OSAssetTool <gameDir> dump <outDir> <package>...     write every export of each package as JSON
//   OSAssetTool <gameDir> mesh <outDir> <objectPath>...  export static meshes (LOD0) as OBJ, raw UE coords (cm, Z-up)
//
// <gameDir> is the Satisfactory install root (the folder containing FactoryGame and CommunityResources).
using CUE4Parse.Compression;
using CUE4Parse.Encryption.Aes;
using CUE4Parse.FileProvider;
using CUE4Parse.MappingsProvider.Usmap;
using CUE4Parse.UE4.Assets.Exports;
using CUE4Parse.UE4.Objects.Core.Misc;
using CUE4Parse.UE4.Versions;
using CUE4Parse.UE4.Assets.Exports.StaticMesh;
using Newtonsoft.Json;

if (args.Length < 2)
{
    Console.Error.WriteLine("usage: OSAssetTool <gameDir> find|dump|mesh ...");
    return 2;
}

var gameDir = args[0];
var paks = Path.Combine(gameDir, "FactoryGame", "Content", "Paks");
var usmap = Path.Combine(gameDir, "CommunityResources", "FactoryGame.usmap");
if (!Directory.Exists(paks) || !File.Exists(usmap))
{
    Console.Error.WriteLine($"Not a Satisfactory install (need {paks} and {usmap})");
    return 2;
}

// Oodle: never let CUE4Parse auto-download a native DLL. If the containers need it, the caller supplies a
// verified copy via OS_OODLE_DLL (see Tools/README).
var oodle = Environment.GetEnvironmentVariable("OS_OODLE_DLL");
if (!string.IsNullOrEmpty(oodle))
    OodleHelper.Initialize(new OodleDotNet.Oodle(oodle));

// OS_EXTRA_PAKS: extra folders of paks to mount alongside the game's (';'-separated), e.g. a mod's Content\Paks\Windows
// for interoperability work such as listing another mod's class names.
var extra = (Environment.GetEnvironmentVariable("OS_EXTRA_PAKS") ?? "")
    .Split(';', StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries)
    .Select(d => new DirectoryInfo(d)).ToArray();
var provider = new DefaultFileProvider(new DirectoryInfo(paks), extra, SearchOption.TopDirectoryOnly, new VersionContainer(EGame.GAME_UE5_6), StringComparer.OrdinalIgnoreCase);
provider.MappingsContainer = new FileUsmapTypeMappingsProvider(UsmapFixer.EnsureFixedCopy(usmap, Path.Combine(AppContext.BaseDirectory, "cache")));
provider.Initialize();
provider.SubmitKey(new FGuid(), new FAesKey(new byte[32])); // containers are unencrypted
provider.PostMount();

var cmd = args[1];
switch (cmd)
{
    case "find":
        foreach (var f in provider.Files.Keys.Where(k => args.Skip(2).All(s => k.Contains(s, StringComparison.OrdinalIgnoreCase))).Order())
            Console.WriteLine(f);
        return 0;

    case "dump":
    {
        var outDir = Directory.CreateDirectory(args[2]).FullName;
        foreach (var pkg in args.Skip(3))
        {
            var exports = provider.LoadPackage(pkg).GetExports().ToList();
            var file = Path.Combine(outDir, Path.GetFileNameWithoutExtension(pkg) + ".json");
            File.WriteAllText(file, JsonConvert.SerializeObject(exports, Formatting.Indented));
            Console.WriteLine($"{pkg}: {exports.Count} exports -> {file}");
        }
        return 0;
    }

    case "parents":
    {
        // Prints each Blueprint class's chain of parent class names (names only; no properties, meshes or graphs).
        foreach (var path in args.Skip(2))
        {
            var name = Path.GetFileNameWithoutExtension(path);
            var objectPath = Path.ChangeExtension(path, null) + "." + name + "_C";
            var chain = new List<string>();
            try
            {
                var cls = provider.LoadPackageObject<CUE4Parse.UE4.Objects.UObject.UStruct>(objectPath);
                for (var super = cls.SuperStruct; super != null && chain.Count < 12; )
                {
                    chain.Add(super.Name);
                    if (!super.TryLoad<CUE4Parse.UE4.Objects.UObject.UStruct>(out var next) || next == null) break;
                    super = next.SuperStruct;
                }
            }
            catch (Exception e) { chain.Add($"ERROR {e.GetType().Name}: {e.Message}"); }
            Console.WriteLine($"{name}_C <- {string.Join(" <- ", chain)}");
        }
        return 0;
    }

    case "mesh":
    {
        var outDir = Directory.CreateDirectory(args[2]).FullName;
        foreach (var objPath in args.Skip(3))
        {
            var mesh = provider.LoadPackageObject<UStaticMesh>(objPath);
            var file = Path.Combine(outDir, mesh.Name + ".obj");
            Console.WriteLine($"{objPath}: {ObjWriter.Write(mesh, file)} -> {file}");
        }
        return 0;
    }

    default:
        Console.Error.WriteLine($"unknown command {cmd}");
        return 2;
}
