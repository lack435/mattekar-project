#pragma once

#include "AcNativeSessionTypes.h"
#include "Containers/Map.h"
#include "Math/Vector.h"
#include "Templates/Function.h"

/**
 * #10023: what the player is shown that a gamepad's use button uses. The session picks it (FAcNativeSession::AskUseHint)
 * with the rules the press itself has, a few times a second; this keeps it calm on screen, and the press takes what it
 * shows.
 */
class ACBRIDGE_API FAcGamepadUseHint final
{
public:
	/** A frame. bWanted: the button would go to the world now. Whether to ask the session again. */
	bool Tick(bool bWanted, float DeltaSeconds);
	/** The session's answer. */
	void Answer(const FAcNativeUseHint& Answer);
	/** The button went down: what it uses next may be another thing at once. */
	void NotePressed() { AskAfter = 0.0f; }
	void Reset() { *this = {}; }

	/** What is shown, fading ones too; ObjectId 0 for nothing. */
	const FAcNativeUseHint& GetShown() const { return Shown; }
	/** 0 to 1: the marker's fades in anew on each thing, the line's only with the first. */
	float GetMarkOpacity() const { return MarkOpacity; }
	float GetLineOpacity() const { return LineOpacity; }

	/** Those of Corpses a wall hides, for the next question. Each is looked at again only once the player has moved or a while
	 *  has passed, and only a few at a time; one not looked at yet counts as hidden. */
	TArray<uint32> FindBehindWalls(TConstArrayView<uint32> Corpses, const FVector& PlayerAt, double Now,
		TFunctionRef<bool(uint32)> IsBehindWall);

private:
	struct FLook
	{
		bool bHidden = true;
		FVector PlayerAt{FVector::ZeroVector};
		double At = 0.0;
	};

	FAcNativeUseHint Shown;
	/** The last answer was nothing. */
	bool bGone = true;
	float GoneSeconds = 0.0f;
	float AskAfter = 0.0f;
	float MarkOpacity = 0.0f;
	float LineOpacity = 0.0f;
	TMap<uint32, FLook> Looks;
};
