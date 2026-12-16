using UnrealBuildTool;

// Runtime module: the integer geometry core, materials, panels, the replicated event log, gameplay resolution
// and debris. A game must build with it, so nothing editor-only is linked here; editor-only calls sit behind
// WITH_EDITOR and the editor UI lives in SpallEditor. Tools\build.ps1 -Target SpallHost proves it.
public class Spall : ModuleRules
{
	public Spall(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(new string[]
		{
			"Core", "CoreUObject", "Engine",
			"NetCore",                  // FFastArraySerializer
			"GeometryCore",             // TGeneralPolygon2, FDelaunay2
			"GeometryAlgorithms",       // PolygonsDifference / PolygonsOffsets (Epic's Clipper2 wrapper)
			"GeometryFramework",        // UDynamicMeshComponent, the tile meshes (O3)
			"Niagara",
			"NavigationSystem",
			"PhysicsCore",              // UPhysicalMaterial, the base of USpallMaterial
			"DeveloperSettings"
		});
		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"MeshDescription", "StaticMeshDescription"   // the run-time tile box (SpallTileBox.h)
		});
	}
}
