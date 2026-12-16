// The runner's own checks: a failing test must fail the run, and the host must not override Spall's shipped settings.

#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallRunnerFailureIsReported, "Spall.Runner.FailureIsReported",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSpallRunnerFailureIsReported::RunTest(const FString& Parameters)
{
	// Tools\test.ps1 -VerifyRunner passes -SpallExpectFail and expects exactly this test to fail and the run to exit 1.
	if (FParse::Param(FCommandLine::Get(), TEXT("SpallExpectFail")))
	{
		AddError(TEXT("Deliberate failure: the runner must report this and exit 1."));
		return false;
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallToolsShippedDefaultsAreUntouched, "Spall.Tools.ShippedDefaultsAreUntouched",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSpallToolsShippedDefaultsAreUntouched::RunTest(const FString& Parameters)
{
	// Tests read Spall's shipped defaults through the host's DefaultGame.ini; a saved settings page would hide them.
	const FString Path = FPaths::Combine(FPaths::ProjectConfigDir(), TEXT("DefaultGame.ini"));
	FString Text;
	TestTrue(TEXT("DefaultGame.ini is readable"), FFileHelper::LoadFileToString(Text, *Path));
	// A section header line, not the same text inside a comment (the host's ini explains this rule in one).
	TArray<FString> Lines;
	Text.ParseIntoArrayLines(Lines);
	int32 Sections = 0;
	for (const FString& Line : Lines) { Sections += Line.TrimStart().StartsWith(TEXT("[/Script/Spall.")) ? 1 : 0; }
	TestEqual(TEXT("DefaultGame.ini has no [/Script/Spall.* section"), Sections, 0);
	return true;
}

#endif
