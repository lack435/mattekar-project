#pragma once

#include "InputCoreTypes.h"
#include "Math/Vector2D.h"

/** When a held direction steps again: after a pause, then faster the longer it is held (#9506). */
class FAcGamepadRepeat final
{
public:
	void Start();
	/** Whether a step is due. However long it is held, they are at least ShortestSeconds apart. */
	bool Advance(float DeltaSeconds, float ShortestSeconds = 0.05f);
	/** The steps it has made by itself. */
	int32 GetCount() const { return Count; }

private:
	float UntilNext = 0.0f;
	int32 Count = 0;
};

/** The left stick as a D-pad: one way at a time, repeating while it is held. */
class FAcStickDirection final
{
public:
	/** The D-pad key pressed this frame, if any. */
	FKey Update(const FVector2D& Stick, float DeltaSeconds, bool& bOutRepeat);
	void Reset() { *this = FAcStickDirection(); }
	int32 GetRepeats() const { return Repeat.GetCount(); }

private:
	FKey Held;
	FAcGamepadRepeat Repeat;
};

/** A stick whose two ways do different things, so only one counts at a time (#10636). */
class FAcStickAxis final
{
public:
	/**
	 * Stick, past its dead zone, with only the way pushed left in it. The first clear way holds until the stick is back
	 * in the middle or well past the diagonal; a push between the two is neither until it leans.
	 */
	FVector2D Update(const FVector2D& Stick);

private:
	enum class EHeld : uint8 { None, Across, Upright };
	EHeld Held = EHeld::None;
};
