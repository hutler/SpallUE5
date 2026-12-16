using UnrealBuildTool;

// Spall's toolset and agent skill for the editor's MCP server (tasks/optimization_plan.md B6). Its own plugin, so Spall
// never depends on the experimental Toolset Registry (and through it Python and the file sandbox).
public class SpallMCP : ModuleRules
{
	public SpallMCP(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(new string[] { "Core", "CoreUObject", "Engine", "ToolsetRegistry" });

		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"Spall", "SpallEditor",
			"UnrealEd", "AssetRegistry", "Projects", "DeveloperSettings"
		});
	}
}
