using UnrealBuildTool;

// Editor module: the DAB Builder mode (palette, tools, panel, gizmo), icons, details customisations, bake
// (M5), and the automation tests. Everything that needs UnrealEd lives here.
public class DABToolBreachEditor : ModuleRules
{
	public DABToolBreachEditor(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(new string[] { "Core", "CoreUObject", "Engine" });

		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"DABToolBreach", "Spall",
			"GeometryCore", "GeometryFramework", "GeometryScriptingCore", "ModelingComponentsEditorOnly",
			"UnrealEd", "Settings", "PropertyEditor", "Slate", "SlateCore", "InputCore",
			"EditorFramework", "LevelEditor", "ToolMenus", "Projects",
			"InteractiveToolsFramework", "EditorInteractiveToolsFramework", "AssetRegistry",
			"UMG", "RenderCore",
			"ToolsetRegistry"   // UDABBreachToolset: the fork's calls for an LLM over MCP (Spall B6)
		});
	}
}
