#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "HAL/Platform.h"
#include "Math/Color.h"
#include "Math/UnrealMathUtility.h"

struct FAcDungeonMapView;

/** When a cell joined the player's exploration this session: the dungeon map service's reveal count then. */
struct FAcDungeonReveal
{
	uint64 Order = 0;
	/** It was glimpsed before it was visited: its dashed walls give way to the visited ink as it fades in. */
	bool bWasGlimpsed = false;
};

/** How far a cell's reveal has faded in (Alpha 1: it is not fading). */
struct FAcDungeonRevealAlpha
{
	float Alpha = 1.0f;
	bool bWasGlimpsed = false;
};

/**
 * ADR 0058 section 6: explored cells fade in rather than pop. Each view (the Map's dungeon page, the radar) keeps one.
 * Every Update starts one fade for all the view revealed since the last, so a page shown again after a while fades in
 * everything it missed in one animation (the Map, from where its last page left off: Start). Nothing fades under Reveal
 * Whole Dungeon Maps or a preview.
 */
class ACBRIDGE_API FAcDungeonRevealFade
{
public:
	/** A reveal while the view is shown. */
	static constexpr double LiveSeconds = 0.6;
	/** What a page shown again had missed: longer, so the player sees what they explored. */
	static constexpr double CatchUpSeconds = 1.2;

	/** Begin after the reveals already shown (the Map's last page): the first Update fades the rest in together. */
	void Start(uint64 ShownThrough);
	/** Once a paint: starts a fade for what the view revealed since the last. A fade never started fades nothing at first. */
	void Update(const FAcDungeonMapView& View, double NowSeconds);
	/** A cell's fade now (as of the last Update, whose view's reveals it reads: valid until the service's next Observe). */
	FAcDungeonRevealAlpha GetAlpha(uint16 Cell) const;
	/** The reveal count shown through: everything up to it has started fading in, or has. */
	uint64 GetShownThrough() const { return ShownThrough; }
	bool IsFading() const { return !Fades.IsEmpty(); }
	/** Color with its alpha scaled by Alpha (a fading cell's ink). */
	static FColor FadeColor(FColor Color, float Alpha)
	{
		Color.A = static_cast<uint8>(FMath::RoundToInt(static_cast<float>(Color.A) * FMath::Clamp(Alpha, 0.0f, 1.0f)));
		return Color;
	}

private:
	struct FFade
	{
		uint64 After = 0;
		uint64 Through = 0;
		double StartSeconds = 0.0;
		double Seconds = 0.0;
	};
	TArray<FFade> Fades;
	const TMap<uint16, FAcDungeonReveal>* Reveals = nullptr;
	double Now = 0.0;
	uint64 ShownThrough = 0;
	bool bStarted = false;
	bool bCatchingUp = false;
};
