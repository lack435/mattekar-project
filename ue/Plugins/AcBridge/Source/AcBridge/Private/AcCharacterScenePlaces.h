#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Internationalization/Text.h"

struct FAcCharacterSceneSpot;

/**
 * The places of the character scene that are up at once (#9476): the one shown, and the ones made ready ahead because
 * the screen said it wants them (Want). Only one is ever building besides the one shown.
 */
class FAcCharacterScenePlaces final
{
public:
	/** Starts again with Spot alone; what is wanted stays. */
	void Show(const FAcCharacterSceneSpot* Spot);
	const FAcCharacterSceneSpot* GetShown() const { return Shown; }
	/** What the screen may show, in the order to make it ready, the first AheadCount of it before it is asked for. A
	 *  place kept for another list goes; one of this list that was shown stays, however far down it is. */
	void Want(TConstArrayView<const FAcCharacterSceneSpot*> Spots, int32 AheadCount = MAX_int32);

	/** Spot stands, out of sight: going to it needs no build. */
	bool IsStanding(const FAcCharacterSceneSpot* Spot) const { return Kept.Contains(Spot); }
	/** Spot is shown at once, whether it stands or is still to be built. The place left is kept while it is wanted, if
	 *  bLeftStands; else its build is given up. */
	void GoTo(const FAcCharacterSceneSpot* Spot, bool bLeftStands);

	/** Begins the first wanted place that does not stand; false when there is none, or something is building. */
	bool StartAhead();
	bool IsBuildingAhead() const { return Ahead != nullptr; }
	/** Spot is what is being built out of sight; one begun for later gives way to it. */
	void BuildNext(const FAcCharacterSceneSpot* Spot) { Ahead = Spot; }
	bool IsBuilding(const FAcCharacterSceneSpot* Spot) const { return Ahead == Spot; }
	/** The player's pointer or focus is on the choice of Spot, or on none (null). */
	void PointAt(const FAcCharacterSceneSpot* Spot, double Now);
	const FAcCharacterSceneSpot* GetPointed() const { return Pointed; }
	/** The place pointed at, once it has been for a moment, which goes before anything else made ready; null when there is
	 *  nothing to build for it. */
	const FAcCharacterSceneSpot* FindPointedToBuild(double Now) const;
	void FinishAhead();
	void DropAhead() { Ahead = nullptr; }
	/** Lets go of the kept place wanted least; false when none is kept. */
	bool DropLast();

	/** Asked is not shown and does not stand, so the place shown goes dark for it. Once Veil has begun to cover that place
	 *  it stays covered until the change: a place left does not come back for the moments before the new one shows. */
	bool GoesDarkFor(const FAcCharacterSceneSpot* Asked, double Veil) const
	{
		return Asked && Shown && Asked != Shown && (!IsStanding(Asked) || Veil > 0.0);
	}
	/** Veil (1 hides the place, 0 none of it) after Seconds more of the place shown going dark, or coming up. */
	static double AdvanceVeil(double Veil, bool bGoesDark, double Seconds);
	/** One asked for close after another, a moment ago: a third may follow, so neither its figure nor its place comes yet. */
	static bool MayBeInPassing(double BeforeSeconds, double AskedSeconds, double Now);
	/** What a player calls Spot's place, as in "Loading Shoushi"; empty for a place with no name here. */
	static FText FindName(const FAcCharacterSceneSpot& Spot);

	/** What Want asked for, first to last. */
	TConstArrayView<const FAcCharacterSceneSpot*> GetWanted() const { return Wanted; }
	/** Every place to stream, the one shown first. */
	TArray<const FAcCharacterSceneSpot*, TInlineAllocator<6>> GetAll() const;

private:
	const FAcCharacterSceneSpot* Shown = nullptr;
	const FAcCharacterSceneSpot* Ahead = nullptr;
	const FAcCharacterSceneSpot* Pointed = nullptr;
	double PointedSeconds = 0.0;
	/** Whole, and not Shown. */
	TArray<const FAcCharacterSceneSpot*> Kept;
	TArray<const FAcCharacterSceneSpot*> Wanted;
	int32 WantedAhead = 0;
};
