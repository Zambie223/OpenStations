using UnrealBuildTool;

public class OpenStations : ModuleRules
{
	public OpenStations(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		CppStandard = CppStandardVersion.Cpp20;

		// Development-only console commands and test flags (OpenStations.Dev.*, -OpenStationsDev*).
		// Must be false for release builds; Tools/package_release.ps1 refuses to package otherwise.
		const bool bDevCommands = false;
		PrivateDefinitions.Add("OPENSTATIONS_DEV_COMMANDS=" + (bDevCommands ? "1" : "0"));

		// FactoryGame's transitive dependencies (trimmed to what this module uses or is likely to).
		PublicDependencyModuleNames.AddRange(new string[] {
			"Core", "CoreUObject",
			"Engine",
			"DeveloperSettings",
			"PhysicsCore",
			"InputCore",
			"GeometryCollectionEngine",
			"AnimGraphRuntime",
			"AssetRegistry",
			"NavigationSystem",
			"AIModule",
			"GameplayTasks",
			"SlateCore", "Slate", "UMG",
			"RenderCore",
			"CinematicCamera",
			"Foliage",
			"NetCore",
			"GameplayTags",
			"Json", "JsonUtilities"
		});

		// Header stubs
		PublicDependencyModuleNames.Add("DummyHeaders");

		if (Target.Type == TargetRules.TargetType.Editor)
		{
			PublicDependencyModuleNames.Add("AnimGraph");
		}
		PublicDependencyModuleNames.AddRange(new string[] { "FactoryGame", "SML" });
		// IPluginManager: the Modular Stations save conversion only registers when that plugin isn't enabled.
		PrivateDependencyModuleNames.Add("Projects");
		// Runtime slicing (OSRuntimeSlice): mesh descriptions for UStaticMesh::BuildFromMeshDescriptions. Both modules
		// ship with the game and both dedicated servers (Win64 and Linux).
		PrivateDependencyModuleNames.AddRange(new string[] { "MeshDescription", "StaticMeshDescription" });
		// The under-track lift moves the base's own track down with it: its lightweight instances (FInstanceOwnershipHandle,
		// exported by the game's AbstractInstance module on Windows and Linux).
		PrivateDependencyModuleNames.Add("AbstractInstance");
		// Dev commands only (the loader film's JPG frames): interfaces, called through the loaded module.
		PrivateDependencyModuleNames.AddRange(new string[] { "ImageCore", "ImageWrapper" });
	}
}
