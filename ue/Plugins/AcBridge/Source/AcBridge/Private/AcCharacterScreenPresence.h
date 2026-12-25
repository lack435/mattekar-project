#pragma once

class UWidget;

/**
 * How one of the character screens (#9476) comes and goes over the scene. Going to the other screen over the same scene,
 * its interface leaves first (SetLeaving), and the darkening at the edges then changes over with no gap, so the picture
 * never brightens between the two. It comes once the figure of the screen before has left, for a moment at most.
 */
class FAcCharacterScreenPresence final
{
public:
	/** bPassing: the other character screen, over the same scene, goes or comes in this one's place. */
	void Show(bool bShow, bool bPassing);
	bool IsShown() const { return bShown; }
	/** Shown, its interface goes out of sight, or comes back when that is taken back. */
	void SetLeaving(bool bLeave) { bLeaving = bLeave; }
	bool HasLeft() const { return Left >= 1.0f; }
	/** Shown, it stays out of sight while the figure of the screen before leaves. */
	void SetHeld(bool bHold) { bHeld = bHold; }
	/** Shown, but still out of sight for that figure: nothing in it may be used yet. */
	bool IsWaiting() const;
	void Tick(float DeltaSeconds);
	/** How much of the interface shows, and of the darkening at the edges, 0 to 1. */
	float GetInterfaceShare() const;
	float GetShadeShare() const;
	/** Puts both on their widgets; neither shows more than MostShown. */
	void Apply(UWidget& Interface, UWidget& Shade, float MostShown = 1.0f) const;

private:
	bool bShown = false;
	bool bHeld = false;
	bool bLeaving = false;
	/** The last change was to or from the other screen, over the same scene. */
	bool bPasses = false;
	float HeldSeconds = 0.0f;
	/** 0 to 1 as the interface comes, and as it leaves. */
	float Arrival = 1.0f;
	float Left = 0.0f;
	/** 0 to 1 since the darkening began to come or go. */
	float ShadeTime = 1.0f;
};
