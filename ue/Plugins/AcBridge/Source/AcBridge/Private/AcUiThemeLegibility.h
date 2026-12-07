#pragma once

#include "CoreMinimal.h"

struct FAcUiResolvedTheme;

/**
 * The shipped theme's legibility rules at runtime (ADR 0046 P3): text at 4.5:1, indicators at 3:1,
 * measured as Mattekar.UI.Theme.Legibility measures them (the translucent panel over white, the
 * worst case). Overlays are checked against them; a shortfall is a warning, never a rejection.
 */
namespace AcUiThemeLegibility
{
	/** One pair below its rule. */
	struct FShortfall
	{
		/** The colour drawn on top (text or an edge). */
		FName Foreground;
		/** The colour it is drawn on. */
		FName Ground;
		/** What that ground itself sits on (color.panel), or none for an opaque ground. */
		FName Base;
		bool bHighContrast = false;
		double Ratio = 0.0;
		double Needed = 0.0;
	};

	/** Every pair in Theme below its rule, in both variants. */
	TArray<FShortfall> Find(const FAcUiResolvedTheme& Theme);

	/** "<foreground> (<variant>) on <ground> is <ratio>:1 (needs <n>)". */
	FString Describe(const FShortfall& Shortfall);

	/** The contrast body text needs on its ground. */
	inline constexpr double TextRatio = 4.5;
	/** The alpha the chat log's ground (color.panelInset) is drawn at (AcChatLayout.cpp). */
	inline constexpr float ChatGroundAlpha = 0.92f;
	/**
	 * The contrast of Foreground on Theme's GroundToken drawn at no more than GroundAlphaCap, over white
	 * (the worst case the pairs are measured in), in one variant; 0 when the theme has no such token.
	 */
	double ContrastOn(const FLinearColor& Foreground, FName GroundToken, float GroundAlphaCap,
		const FAcUiResolvedTheme& Theme, bool bHighContrast);
}
