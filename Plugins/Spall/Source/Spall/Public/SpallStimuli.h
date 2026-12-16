#pragma once

// The stimulus list (tasks/optimization_plan.md B2): the eight built-ins, then the project's own from
// USpallSettings::ProjectStimuli, each an ESpallStimulus value (8 + its place in the list). On the wire a stimulus takes 3
// bits; the value 7 says 6 more follow, so HardBreach and project stimuli cost 9 bits and the other built-ins none extra
// (FSpallEvent::NetSerialize). Reads the settings: game thread only (a panel resolves its tables when it builds).

#include "CoreMinimal.h"
#include "SpallTypes.h"

namespace SpallStimuli
{
	constexpr int32 NumBuiltIn = int32(ESpallStimulus::Count);
	constexpr int32 MaxProject = 63;                    // what the escape's 6 bits can name after HardBreach
	constexpr uint32 EscapeValue = 7;                   // a 3-bit value of 7: 6 more bits follow (index - 7)
	constexpr int32 EscapeBits = 6;

	/** Built-ins + the project's list (at most MaxProject of it). */
	SPALL_API int32 Num();

	SPALL_API bool IsKnown(ESpallStimulus Stimulus);
	inline bool IsProject(ESpallStimulus Stimulus) { return int32(Stimulus) >= NumBuiltIn; }

	/** The project stimulus's definition; null for a built-in or a value beyond the list. */
	SPALL_API const FSpallStimulusDef* Project(ESpallStimulus Stimulus);

	/** A built-in itself; a project stimulus's LikeBuiltIn (what a material without its row answers); Medium if unknown. */
	SPALL_API ESpallStimulus BuiltInFor(ESpallStimulus Stimulus);

	/** Only the server makes it: melee, explosions, HardBreach, and project stimuli without bClientMayReport. */
	SPALL_API bool IsServerOnly(ESpallStimulus Stimulus);

	/** "Medium", or the project stimulus's name; NAME_None beyond the list. */
	SPALL_API FName Name(ESpallStimulus Stimulus);

	/** A built-in or project stimulus by name. */
	SPALL_API bool Find(FName Name, ESpallStimulus& Out);

	/** What server and clients must agree on: each project stimulus's name, LikeBuiltIn and bClientMayReport, in order
	 *  (not the editor colour). Never 0, so 0 can mean "not received yet". */
	SPALL_API uint32 ListHash();

	/** The list's mistakes: empty or repeated names, a built-in's name, a LikeBuiltIn that is not a built-in, too many. */
	SPALL_API TArray<FText> Problems();
}
