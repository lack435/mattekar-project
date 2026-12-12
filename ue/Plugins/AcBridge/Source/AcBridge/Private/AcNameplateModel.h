#pragma once

#include "AcNameplateRoster.h"
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "HAL/Platform.h"
#include "Math/NumericLimits.h"

enum class EAcNameplateVisibility : uint8;

/**
 * #2340: floating nameplates as pure rules with no viewport, so they test without one. The health
 * cache keeps what is known of each creature's health (live for the selection and fellows, then
 * stale for a while); the policy says whose plate is wanted and when it shows; the sight state
 * smooths the line-of-sight traces; the layout picks the nearest plates and fades them out near
 * the distance limit. UAcNameplateDomain feeds them, traces and paints.
 */
namespace AcNameplates
{
	/** Which of the player's three toggles a plate answers to (the user's 3). */
	enum class EGroup : uint8
	{
		/** No toggle: the relation was not read. Only the selection shows such a plate. */
		None,
		Hostile,
		Player,
		Npc,
	};

	/** The player's three toggles. */
	struct FToggles
	{
		bool bHostiles = true;
		bool bPlayers = false;
		bool bNpcs = false;

		/** Plates are on while any toggle is; with all three off nothing shows, the selection included. */
		bool AnyOn() const { return bHostiles || bPlayers || bNpcs; }
	};

	/**
	 * The toggle a creature answers to. A fellow counts as a Player whatever the client's relation says
	 * (a fellow is never someone you mean to attack); otherwise the roster's relation.
	 */
	EGroup ClassifyGroup(EAcNameplateRelation Relation, bool bFellow);

	/** Whether a creature's plate is wanted at all: the selection always is while plates are on (the user's 8). */
	bool IsWanted(EGroup Group, const FToggles& Toggles, bool bSelected);

	/** Known health under full: what "When Hurt" asks for. */
	bool IsHurt(float HealthFraction);

	/**
	 * Whether a wanted, in-range plate shows under Mode. The selection ignores it (it always has a plate);
	 * Hurt needs known health (live or stale) under full.
	 */
	bool PassesVisibility(EAcNameplateVisibility Mode, bool bInSight, bool bHealthKnown, float HealthFraction);

	/** Whether Mode needs a sight line at all (so the domain traces only then). */
	bool NeedsSight(EAcNameplateVisibility Mode);

	/** What the plate knows of one creature's health. */
	struct FHealth
	{
		float Fraction = 0.0f;
		/** True while the bridge or the fellowship reports it now; false once it is only remembered. */
		bool bLive = false;
		/** Seconds (the cache's clock) when it was last live. */
		double LastLiveSeconds = 0.0;
	};

	/**
	 * Last-known health (the user's 5: "lets try the dimmed"). The selection's health and every fellow's
	 * are live; once a creature is no longer the selection its last value is stale (drawn dimmed) until
	 * StaleSeconds pass or it leaves the roster. Nothing is polled (the user's 7).
	 */
	class FHealthCache
	{
	public:
		static constexpr double StaleSeconds = 30.0;

		/** One live reading (the selection, a fellow) at Now. */
		void ReportLive(int64 Iid, float Fraction, double Now);
		/**
		 * End one frame's readings: everything not reported live since the last EndFrame turns stale,
		 * and stale entries past StaleSeconds go. With a valid roster (bRosterValid) a stale entry absent
		 * from Present goes too; without one (a gap in the roster) absence proves nothing, so only the
		 * age counts.
		 */
		void EndFrame(double Now, const TSet<int64>& Present, bool bRosterValid = true);
		const FHealth* Find(int64 Iid) const { return Entries.Find(Iid); }
		void Clear();
		int32 Num() const { return Entries.Num(); }

	private:
		TMap<int64, FHealth> Entries;
		TSet<int64> LiveThisFrame;
	};

	/**
	 * One creature's line-of-sight state, smoothed: a first trace decides at once; after that the
	 * opposite answer must come FlipAfter times in a row to change it, so a plate at a wall's edge or
	 * behind a passing post does not flicker.
	 */
	struct FSight
	{
		static constexpr int32 FlipAfter = 2;

		bool bKnown = false;
		bool bInSight = false;
		int32 Opposed = 0;
		/** The domain's frame counter at the last trace (0: never), for the round-robin. */
		uint64 LastTraceFrame = 0;

		void Observe(bool bClear);
	};

	/**
	 * The budgeted round-robin: of Count candidates (their last trace frames in LastTraceFrames), the
	 * indices of up to Budget to trace this frame, least recently traced first (never traced before all),
	 * ties nearest first (the lower index).
	 */
	TArray<int32> PickTraces(const TArray<uint64>& LastTraceFrames, int32 Budget);

	/** One creature the layout considers, nearest first, already filtered by whose and when. */
	struct FCandidate
	{
		int64 Iid = 0;
		float DistanceMeters = 0.0f;
		bool bSelected = false;
	};

	/** One plate the layout keeps, with its distance fade. */
	struct FPlacedPlate
	{
		int32 CandidateIndex = INDEX_NONE;
		float Opacity = 1.0f;
	};

	/** How far before the limit plates start fading: a quarter of it, never over 10 m. */
	float FadeBandMeters(float MaxDistanceMeters);

	/** A plate's opacity at Distance: 1 up to the fade band, 0 at the limit and beyond. */
	float DistanceOpacity(float DistanceMeters, float MaxDistanceMeters);

	/**
	 * The plates to draw from Candidates (nearest first): within MaxDistanceMeters and, of those, the
	 * nearest MaxPlates; the selection always, at full opacity, and not counted against MaxPlates.
	 */
	TArray<FPlacedPlate> Layout(const TArray<FCandidate>& Candidates, float MaxDistanceMeters, int32 MaxPlates);

	/** One plate on screen at its true place (over its head), in the overlay's layout units, y down. */
	struct FPlateBox
	{
		int64 Iid = 0;
		float Left = 0.0f;
		float Top = 0.0f;
		float Width = 0.0f;
		float Height = 0.0f;
		bool bSelected = false;
	};

	/** Where the declutter put one plate: lifted Step plate heights (plus the gap) above its true place, or dropped. */
	struct FDeclutterSlot
	{
		int32 Step = 0;
		bool bDropped = false;
	};

	/**
	 * #2394: screen-space declutter for plates in a crowd. The selection is placed first at its true
	 * place and always shows; the others go nearest first, each at its true place or, when that would
	 * touch a plate already placed, lifted by its own height plus Gap, up to MaxSteps times; a plate
	 * that still collides is dropped (not drawn), so the nearer plate wins. Two plates "touch" when
	 * they come within Gap of each other on both axes.
	 *
	 * Stable frame to frame (a creature's small move never reshuffles the slots): a plate first keeps
	 * the step it had last frame while that step is still free, then a second pass lowers a lifted
	 * plate only once a lower step is clear by Hysteresis more than the gap, and a dropped plate comes
	 * back only once a step is clear by that much. The lift is a whole number of plate heights, so it
	 * never drifts. Cost: O(n^2 x MaxSteps) for n plates (the nearest 20 plus the selection).
	 */
	class FDeclutter
	{
	public:
		static constexpr int32 MaxSteps = 3;
		static constexpr float Gap = 2.0f;
		static constexpr float Hysteresis = 4.0f;

		/**
		 * The slot for each of Boxes (same order; nearest first), remembering them for the next frame. A plate
		 * is never lifted past ScreenTop (the viewport's top edge): a step that would put any of it above is
		 * not taken, so a plate near the top drops rather than lifting off screen and holding a slot there.
		 */
		TArray<FDeclutterSlot> Place(const TArray<FPlateBox>& Boxes, float ScreenTop = TNumericLimits<float>::Lowest());

		/** How far up a plate of Height moves at Step. */
		static float LiftFor(float Height, int32 Step) { return static_cast<float>(Step) * (Height + Gap); }

		/** Forget the remembered slots (bridge loss, out of world, switched off). */
		void Clear() { Remembered.Reset(); }

	private:
		/** Last frame's step per creature; DroppedStep for a plate that was dropped. */
		TMap<int64, int32> Remembered;
	};

	/** A rectangle in layout units from a plate's top-left. */
	struct FPlateRect
	{
		float Left = 0.0f;
		float Top = 0.0f;
		float Width = 0.0f;
		float Height = 0.0f;
	};

	/**
	 * Where one plate's parts go (#2411, review 25: "lets try without the brown background"). By default
	 * there is no plate: the name (drawn outlined, so it reads over bright and dark ground) over a thin
	 * health bar in a dark keyline, and the box is the visible content alone, so the declutter separates
	 * what shows. With bBackground (the diagnostic ac.NameplateBackground 1) it is #2340's dark plate, its
	 * padding and bar exactly as before, for a side-by-side comparison.
	 */
	struct FPlateShape
	{
		/** The whole plate: what the declutter separates and what lifts a step. */
		float Width = 0.0f;
		float Height = 0.0f;
		/** The dark plate behind it all (only with bBackground). */
		bool bBackground = false;
		FPlateRect Text;
		/** With known health: the bar's track (the fill grows over it from the left) and its keyline. */
		bool bBar = false;
		FPlateRect Bar;
		/** The dark ring one unit outside the track; zero-sized on the background plate, which has none. */
		FPlateRect Keyline;
		/** #2345: the estimated effects' icons in a row under the bar (AddIconRow), and the "+N" after them. */
		TArray<FPlateRect> Icons;
		bool bMore = false;
		FPlateRect More;
	};

	/**
	 * #2345: one estimated-effect icon on a plate, in layout units (at 100%), and the room around the row. 24 since the
	 * remastered spell art (#7821): at 14 its emblems and a harmful spell's red rim did not read. The gap leaves room
	 * for that rim, which draws a little past its icon.
	 */
	inline constexpr float IconSize = 24.0f;
	inline constexpr float IconGap = 2.0f;
	inline constexpr float IconRowGap = 2.0f;
	inline constexpr float IconMoreGap = 2.0f;

	/**
	 * #2345: add a row of IconCount Size-unit icons under Shape's name and bar, with a "+N" of MoreWidth x MoreHeight after them
	 * (MoreWidth 0: none). The row is centred; a row wider than the plate widens it, the name and the bar staying
	 * centred over it. The plate's height grows by the row, so the declutter separates the whole plate. No icons: no
	 * change.
	 */
	void AddIconRow(FPlateShape& Shape, int32 IconCount, float MoreWidth = 0.0f, float MoreHeight = 0.0f,
		float Size = IconSize);

	/**
	 * #7818: the icon size, in whole layout units, for the player's Effect Icon Size in percent (clamped to the
	 * setting's range; not finite: 100%).
	 */
	float EffectIconSize(float Percent);

	/**
	 * The plate's parts for a name measuring TextWidth x TextHeight (Slate's measure, without the outline). With no
	 * plate the name draws a TextOutline-unit outline outside that extent, and the box covers it; Text is where the
	 * name itself is drawn.
	 */
	FPlateShape ShapePlate(float TextWidth, float TextHeight, bool bHealthKnown, bool bBackground, float TextOutline = 0.0f);

	/**
	 * How far, in layout units, a font outline of OutlineSize draws past the measured text at LayoutScale (layout
	 * units to pixels): Slate snaps the outline to whole pixels, so at 0.625 a 1-unit outline covers 1.6 units.
	 */
	float OutlineExtent(int32 OutlineSize, float LayoutScale);
}
