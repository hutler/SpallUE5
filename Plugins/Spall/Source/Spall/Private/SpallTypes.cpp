#include "SpallTypes.h"

#include "Serialization/Archive.h"
#include "SpallStimuli.h"

bool FSpallEvent::NetSerialize(FArchive& Ar, UPackageMap* Map, bool& bOutSuccess)
{
	// PanelId 32, Type 2, Stimulus 3, Flags 1, Pos 2 x 16, Size 8, Dir 8 = 86 bits; Radial adds the 16-bit member mask.
	// The stimulus's 3 bits name Low ... ExplosionLarge; the value 7 says 6 more follow, carrying the index - 7, so
	// HardBreach and the project's stimuli (8 and up, SpallStimuli) cost 6 bits more (tasks/optimization_plan.md B2).
	// Flags carries one bit (the back face): USpallSubsystem::SubmitEvent masks the rest off before an event is applied
	// or sent, so the server applies exactly what its clients receive.
	uint32 Id = uint32(PanelId);
	Ar.SerializeInt(Id, MAX_uint32);  // full 32 bits
	if (Ar.IsLoading()) { PanelId = int32(Id); }

	uint32 TypeBits = uint32(Type);
	Ar.SerializeBits(&TypeBits, 2);
	uint32 StimulusIndex = uint32(Stimulus);
	const bool bEncodable = Ar.IsLoading() || StimulusIndex <= SpallStimuli::EscapeValue + uint32(SpallStimuli::MaxProject);
	uint32 Head = FMath::Min(StimulusIndex, SpallStimuli::EscapeValue);
	Ar.SerializeBits(&Head, 3);
	// Zero before a read: SerializeBits fills only the bytes it reads into.
	uint32 Extra = Ar.IsSaving() && Head == SpallStimuli::EscapeValue ? StimulusIndex - SpallStimuli::EscapeValue : 0;
	if (Head == SpallStimuli::EscapeValue) { Ar.SerializeBits(&Extra, SpallStimuli::EscapeBits); }
	if (Ar.IsLoading()) { StimulusIndex = Head == SpallStimuli::EscapeValue ? SpallStimuli::EscapeValue + Extra : Head; }
	uint8 BackFace = Flags & 1;
	Ar.SerializeBits(&BackFace, 1);
	if (Ar.IsLoading()) { Flags = BackFace & 1; }
	int16 X = int16(Pos.X), Y = int16(Pos.Y);
	Ar.SerializeBits(&X, 16);
	Ar.SerializeBits(&Y, 16);
	Ar.SerializeBits(&Size, 8);
	Ar.SerializeBits(&Dir, 8);
	if (Ar.IsLoading())
	{
		Type = ESpallEventType(TypeBits);
		Stimulus = ESpallStimulus(StimulusIndex);
		Pos = FIntPoint(X, Y);
	}
	if (Type == ESpallEventType::Radial)
	{
		uint16 Mask = uint16(SupportBreakMask);
		Ar.SerializeBits(&Mask, 16);
		if (Ar.IsLoading()) { SupportBreakMask = Mask; }
	}
	else if (Ar.IsLoading())
	{
		SupportBreakMask = 0;
	}
	// A stimulus beyond this machine's list (or beyond what the layout can name) fails, as an unknown value always has.
	bOutSuccess = !Ar.IsError() && bEncodable && StimulusIndex < uint32(SpallStimuli::Num()) && TypeBits <= uint32(ESpallEventType::Snapshot);
	return true;
}

uint32 FSpallEvent::Seed() const
{
	return HashCombine(HashCombine(uint32(PanelId), GetTypeHash(Pos)), uint32(Stimulus));
}
