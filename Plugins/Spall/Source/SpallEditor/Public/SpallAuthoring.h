#pragma once

// Making new Spall content from the shipped library (tasks/optimization_plan.md B1). The Content Browser's factories and
// its "Duplicate as new" action call these, and so does the MCP toolset (B6, the SpallMCP plugin). Editor only.

#include "CoreMinimal.h"

class USpallCutter;
class USpallMaterial;
class USpallPanelPreset;

namespace SpallAuthoring
{
	/** The plugin's own Spall materials and panel presets (every asset of the class under /Spall), sorted by name. */
	SPALLEDITOR_API TArray<USpallMaterial*> MaterialTemplates();
	SPALLEDITOR_API TArray<USpallPanelPreset*> PresetTemplates();
	/** B10: the built-in hole shapes as cutters to copy (Ellipse, Rect, Splinter; a blast stays radial). */
	SPALLEDITOR_API TArray<USpallCutter*> CutterTemplates();

	/** A new material in Outer: a copy of Template (rows, looks, sounds, edge pieces), or the class defaults when null. */
	SPALLEDITOR_API USpallMaterial* NewMaterial(UObject* Outer, FName Name, EObjectFlags Flags, const USpallMaterial* Template);

	/** A new preset in Outer: a copy of Template's layer stack, or an empty stack when null. */
	SPALLEDITOR_API USpallPanelPreset* NewPreset(UObject* Outer, FName Name, EObjectFlags Flags, const USpallPanelPreset* Template);

	/** A new cutter in Outer: a copy of Template's outline, or the square (the built-in Rect) when null. */
	SPALLEDITOR_API USpallCutter* NewCutter(UObject* Outer, FName Name, EObjectFlags Flags, const USpallCutter* Template);

	/** A Spall material's, preset's or cutter's Description; empty for anything else. */
	SPALLEDITOR_API FText DescriptionOf(const UObject* Asset);

	/** The plugin's own content (/Spall/...): the starter library, replaced by a plugin update. B10 keeps it read-only by
	 *  convention: copies go to /Game, and saving a library asset in an interactive editor warns (not in commandlets,
	 *  where make_content.py writes the library). */
	SPALLEDITOR_API bool IsLibraryPackage(const FString& PackageName);
	SPALLEDITOR_API FText LibrarySaveWarning(const FString& PackageName);

	/** The starter library's page, Markdown made from the shipped assets (every template, its description and what it
	 *  holds), and where it lives: Plugins/Spall/Docs/StarterLibrary.md. Spall.Library.WriteDoc writes it. */
	SPALLEDITOR_API FString StarterLibraryMarkdown();
	SPALLEDITOR_API FString StarterLibraryPath();
	SPALLEDITOR_API bool WriteStarterLibrary();

	/** Where "Duplicate as new" puts a copy: /Game/Spall/Materials or /Game/Spall/Presets. */
	SPALLEDITOR_API FString DefaultFolderFor(const UObject* Asset);

	/** A standalone copy of Source as a new asset in Folder, named Source's name + "_Copy" (made unique). Refuses a folder
	 *  in the plugin's own content (/Spall). Returns the new asset, or null when refused; Source is left as it was. */
	SPALLEDITOR_API UObject* DuplicateAsNew(UObject* Source, const FString& Folder);
}
