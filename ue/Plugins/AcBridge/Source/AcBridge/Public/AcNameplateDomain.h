#pragma once

#include "AcDomain.h"
#include "Containers/Set.h"
#include "Fonts/SlateFontInfo.h"
#include "Internationalization/Text.h"
#include "Math/Color.h"
#include "Math/Vector.h"
#include "Math/Vector2D.h"
#include "Templates/SharedPointer.h"
#include "AcNameplateDomain.generated.h"

class FSlateWindowElementList;
class SWidget;
class UAcBridgeSubsystem;
class UAcLegacyViewDomain;
class UAcObjectMirror;
class UAcSocialDomain;
class UAcTeleportGate;
class UAcUiModel;
class UGameViewportClient;
struct FGeometry;

struct FAcNameplateMemory;
struct FAcUiSystemMessage;
class UAcActionBarDomain;

/** #2345: one estimated effect's icon on a plate (the player's own cast, its DAT duration counting down). */
struct FAcNameplateEstimateIcon
{
	uint32 SpellId = 0;
	uint32 IconId = 0;
	/** The icon's Reversed fill (a Reversed spell, as the spellbook draws it). */
	bool bReversed = false;
	/** Time left over the spell's duration: the spent share greys from the top, as an effect pin drains. */
	float Fill = 0.0f;
	/** #2345 S2: a guess from a spell effect seen on the creature (All Observed), drawn dimmed. */
	bool bObserved = false;
};

/** One plate as the tick decided it, drawn at paint time (where its actor's head projects then). */
struct FAcNameplateDraw
{
	uint32 Iid = 0;
	FText Name;
	/** The radar pip's accent (the last seen while it was on the radar), else horn gold. */
	FLinearColor Accent = FLinearColor::White;
	FVector HeadOffset = FVector::ZeroVector;
	float Opacity = 1.0f;
	/** The selection's plate: it keeps its true place when plates are decluttered (#2394). */
	bool bSelected = false;
	/** No known health: the name alone, no bar (the user's 4). */
	bool bHealthKnown = false;
	/** Remembered rather than reported now: the bar is dimmed (the user's 5). */
	bool bHealthStale = false;
	float HealthFraction = 0.0f;
	/** #2345: the estimated effects shown under the bar (harmful first, at most 4) and how many more ("+N"). */
	TArray<FAcNameplateEstimateIcon> EstimateIcons;
	int32 MoreEstimates = 0;
};

/**
 * #2340: floating nameplates over creatures -- the name in the radar's accent and, when health is
 * known, a thin health bar (the user's 10). Since #2411 (review 25) there is no plate behind them: the
 * name is outlined and the bar keylined in dark so both read over bright and dark ground
 * (ac.NameplateBackground 1 brings #2340's dark plate back for a comparison). Whose plates show is the
 * player's three toggles (Hostiles on, Players and NPCs off; a fellow counts as a Player) and when is
 * the visibility mode (Line of Sight and Hurt by default; also Line of Sight, When Hurt, Always);
 * the selected creature always has one while plates are on (the user's 8). Health is live for the
 * selection and fellows and remembered, dimmed, for 30 s after a creature stops being the selection;
 * nothing is polled (the user's 7). Plates fade out near the distance setting (10-100 m, 40 m by
 * default) and at most the nearest MaxPlates show. In a crowd the plates are decluttered at paint time
 * (#2394, AcNameplates::FDeclutter): one overlapping a nearer plate lifts a step or two, or drops out;
 * the selection's never moves.
 *
 * The roster is the v128 nameplate channel (UAcUiModel::GetNameplates); line of sight is a budgeted
 * ECC_Camera trace per frame, round-robin, smoothed (the pick occlusion's semantics). Drawn on a
 * hit-test-invisible raw Slate overlay in the Nameplates band, under the selection markers, projected
 * at paint time. Hidden out of world, on bridge loss, in Original View and while the portal holds the
 * screen; a NODRAW or hidden actor has none.
 *
 * #2345 (Settings > Interface > Experimental, Off by default): estimated effects. With My Casts, the player's own
 * Magic lines ("You cast X on Y", refreshing / surpassing / surpassed by, resists, fizzles, dispels) feed
 * AcEffectEstimates, bound to the creature the cast was on (the selection then, name-checked; else the one roster
 * creature of that name; else dropped), timed by the DAT duration from spell_effects.json (the player's Local set;
 * missing, nothing shows). A plate shows them as a row of small icons under its bar, harmful first, at most 4 and
 * "+N", each draining as an effect pin does; the world tooltip lists them when the pointer is over the row or the
 * creature. Estimates go when their time is up, when the creature leaves the roster, and on bridge loss.
 *
 * #2345 S2: an own cast binds to the object its target script played on (the v134 play-script-type ring), so of two
 * same-named creatures only the one hit shows it; S1's binding is the fallback. With All Observed, a spell effect seen
 * on a plated creature with no own line behind it becomes an observed estimate (AcEffectEstimates::ResolveObserved:
 * the family from the effect, the level from its speed, the shortest candidate when ambiguous), drawn dimmed; on a
 * player only harmful spells count. A dispel effect seen clears that school's estimates.
 *
 * #2345 S3: own casts last as long as the player's augmentations make them (the factor read off the player's own
 * self-cast effects, per session); a dispel seen clears estimates in My Casts too; with My Casts, a stronger cast of
 * the same family seen from another caster, or a "surpassed by" line naming one, drops the player's weaker estimate;
 * a target's estimates go when its health reads 0 (death), and all go through a portal or teleport.
 *
 * Registered after the selection indicator and the Social domain (fellows' health), and so after the
 * object mirror and the UI model it reads.
 */
UCLASS()
class ACBRIDGE_API UAcNameplateDomain final : public UAcDomain
{
	GENERATED_BODY()

public:
	/** The nearest plates drawn at once (the selection's is extra). */
	static constexpr int32 MaxPlates = 20;
	/** Sight-line traces per frame, shared round-robin across the wanted creatures. */
	static constexpr int32 TraceBudget = 8;

	UAcNameplateDomain();
	~UAcNameplateDomain();

	//~ UAcDomain
	virtual void Initialize(UAcBridgeSubsystem& Owner) override;
	virtual void Deinitialize() override;
	virtual void TickDomain(const FAcFrameContextV2& Ctx, float Dt) override;
	virtual void OnBridgeLost() override;

	/** Paint the plates into the overlay's geometry (the overlay calls it at paint time). */
	int32 PaintPlates(const FGeometry& Geometry, FSlateWindowElementList& OutDrawElements, int32 LayerId,
		float InheritedOpacity) const;

	/**
	 * The name's font: the identity face at the plate's size, with a dark outline at Opacity when
	 * bOutlined (no plate behind it, #2411).
	 */
	static FSlateFontInfo NameFont(bool bOutlined, float Opacity);

	/** Harness/editor introspection: whether the overlay is in the viewport. */
	bool IsOverlayPresent() const { return Overlay.IsValid(); }
	/** Harness/editor introspection: the plates decided this frame, nearest first. */
	const TArray<FAcNameplateDraw>& GetPlates() const { return Plates; }

	/** #2345: the creature whose estimated-effects row was under ScreenPosition (Slate's absolute) at the last paint, or 0. */
	uint32 FindEstimateRowAt(const FVector2D& ScreenPosition) const;
	/** #2345: Iid's estimated effects as the tooltip words them, harmful first (empty: none, or the feature is off). */
	TArray<FString> DescribeEstimates(uint32 Iid) const;
	/** #2345: whether Settings asks for estimated effects (My Casts or All Observed). */
	static bool AreEstimatesWanted();
	/** #2345 S2: whether Settings asks for what others cast too (All Observed). */
	static bool AreObservedWanted();

private:
	void UpdateHealth(const FAcFrameContextV2& Ctx, float Dt, const TSet<int64>& FellowIids);
	void BuildPlates(const FAcFrameContextV2& Ctx, const TSet<int64>& FellowIids);
	/** Forget everything shown and remembered (bridge loss, out of world, switched off). */
	void ResetAll();
	void EnsureOverlay();
	void TeardownOverlay();
	bool IsPresentationSuppressed() const;
	/** #2345: one of the game's lines; the player's own Magic lines feed the estimates. */
	UFUNCTION()
	void HandleSystemMessage(const FAcUiSystemMessage& Message);
	/** #2345: the spell table from the Local set, read once on first need; false while it is missing. */
	bool EnsureSpellTable();
	/** #2345: the selection history (for binding), expiry and the roster's leavers, once a tick. */
	void UpdateEstimates(const FAcFrameContextV2& Ctx);
	/**
	 * #2345 S2: read the play-script-type ring, pair own lines with their scripts (the exact object), and with All
	 * Observed turn the scripts no line claimed into observed estimates.
	 */
	void PairScripts(const FAcFrameContextV2& Ctx, double Now);
	/** #2345 S3: the own-cast duration factor from the player's own timed effects, on each new Magic snapshot. */
	void CalibrateOwnDurations(const FAcFrameContextV2& Ctx);

	UPROPERTY(Transient)
	TObjectPtr<UAcBridgeSubsystem> Subsystem = nullptr;

	UPROPERTY(Transient)
	TObjectPtr<UAcObjectMirror> Mirror = nullptr;

	UPROPERTY(Transient)
	TObjectPtr<UAcUiModel> UiModel = nullptr;

	UPROPERTY(Transient)
	TObjectPtr<UAcSocialDomain> Social = nullptr;

	UPROPERTY(Transient)
	TObjectPtr<UAcLegacyViewDomain> LegacyView = nullptr;

	UPROPERTY(Transient)
	TObjectPtr<UAcTeleportGate> TeleportGate = nullptr;

	UPROPERTY(Transient)
	/** Resolves the estimate icons' spell art at the player's rendition. */
	TObjectPtr<UAcActionBarDomain> ActionBar = nullptr;

	TWeakObjectPtr<UGameViewportClient> OverlayViewport;
	TSharedPtr<SWidget> Overlay;

	/** The health cache, sight states and remembered accents (shared only so this header need not see them). */
	TSharedPtr<FAcNameplateMemory> Memory;
	TArray<FAcNameplateDraw> Plates;
	double ClockSeconds = 0.0;
	uint64 FrameCounter = 0;
};
