using UnrealBuildTool;

// The host only hosts: the plugins under Plugins/ are the product. This module is the project's primary game module
// and carries the showcase pawn, its HUD and game mode (tasks/poc.md P12), and the end-to-end play test.
public class SpallHost : ModuleRules
{
	public SpallHost(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PublicDependencyModuleNames.AddRange(new string[] { "Core", "CoreUObject", "Engine", "InputCore", "Spall", "GeometryFramework", "GeometryCore" });

		// Session support for the demo host.
		PublicDependencyModuleNames.AddRange(new string[]
		{
			"OnlineBase", "CoreOnline", "OnlineSubsystem", "OnlineSubsystemUtils", "AdvancedSessions",
			"UMG", "Slate", "SlateCore", "EngineSettings"
		});

		// Steam's relay status for the lobby (USpallSessionSubsystem::GetRelayStatus): a straight Steamworks call, steam_api64.dll is delay-loaded and called only while the Steam subsystem runs.
		bool bSteamworks = Target.Platform == UnrealTargetPlatform.Win64;
		PrivateDefinitions.Add("SPALL_WITH_STEAMWORKS=" + (bSteamworks ? "1" : "0"));
		if (bSteamworks)
		{
			AddEngineThirdPartyPrivateStaticDependencies(Target, "Steamworks");
		}

		if (Target.bBuildEditor)
		{
			// The play test drives play-in-editor (FStartPIECommand); a game build never compiles it.
			PrivateDependencyModuleNames.AddRange(new string[] { "UnrealEd", "DABToolBreach", "RenderCore", "RHI", "Niagara", "NavigationSystem" });
		}
	}
}
