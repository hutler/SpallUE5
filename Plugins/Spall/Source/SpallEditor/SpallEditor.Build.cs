using UnrealBuildTool;

// Editor module: details customisations, the component visualizer, the material details with the cutter
// preview, map check hooks and the editor-side automation tests. Everything that needs UnrealEd lives here.
public class SpallEditor : ModuleRules
{
	public SpallEditor(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(new string[] { "Core", "CoreUObject", "Engine" });

		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"Spall",
			"UnrealEd", "Slate", "SlateCore", "InputCore", "PropertyEditor", "ComponentVisualizers",
			"EditorFramework", "ToolMenus", "Projects", "AssetRegistry",
			"AssetDefinition", "AssetTools", "ContentBrowser",  // B1: the Spall category, the factories, Duplicate as new
			"Niagara",                                           // B8: Spall.Debris.AddArrayParameters, BindChunkMeshes
			"MeshDescription", "StaticMeshDescription",          // B8: Spall.Debris.MakeChunkMeshes
			"UMG", "RenderCore"                                  // B12: the manual's screenshots (FWidgetRenderer)
		});
	}
}
