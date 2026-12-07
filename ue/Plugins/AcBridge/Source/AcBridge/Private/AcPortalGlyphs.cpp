#include "AcPortalGlyphs.h"

#include "AcBridgeLog.h"
#include "Engine/Texture2D.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/StrongObjectPtr.h"

#define LOCTEXT_NAMESPACE "MattekarWorldTooltip"

/** Where the glyphs are imported from ue/SourceArt/Mattekar/UI/PortalGlyphs (its README). */
static const TCHAR* const GAcPortalGlyphRoot = TEXT("/Game/Mattekar/UI/PortalGlyphs");

/** T_PortalGlyph_<Name>, loaded once and held for the session (a tooltip's brush does not keep it alive). */
static UTexture2D* AcPortalGlyph(const FString& Name)
{
	static TMap<FString, TStrongObjectPtr<UTexture2D>> Loaded;
	if (const TStrongObjectPtr<UTexture2D>* Held = Loaded.Find(Name))
	{
		return Held->Get();
	}
	const FString Asset = TEXT("T_PortalGlyph_") + Name;
	UTexture2D* Texture = Cast<UTexture2D>(FSoftObjectPath(FString::Printf(TEXT("%s/%s.%s"), GAcPortalGlyphRoot, *Asset, *Asset)).TryLoad());
	if (!Texture)
	{
		UE_LOG(LogAcUi, Warning, TEXT("WorldTooltip: the portal glyph %s did not load; the tooltip words it instead"), *Asset);
	}
	// A miss is remembered too (null), so it is reported and tried once.
	Loaded.Add(Name, TStrongObjectPtr<UTexture2D>(Texture));
	return Texture;
}

/**
 * Glyph's three layers (its portal in portal violet, its motif in the text colour, the strike across the portal in
 * the negative colour) as one badge; false when any layer did not load.
 */
static bool AcPortalBadge(const TCHAR* Glyph, const FText& Label, FAcUiRichTooltipBadge& OutBadge)
{
	static const TPair<const TCHAR*, FName> Layers[] = {
		{TEXT("Portal"), FName(TEXT("color.portal"))},
		{TEXT("Motif"), FName(TEXT("color.text"))},
		{TEXT("Strike"), FName(TEXT("color.negative"))},
	};
	FAcUiRichTooltipBadge Badge;
	for (const TPair<const TCHAR*, FName>& Layer : Layers)
	{
		UTexture2D* Texture = AcPortalGlyph(FString(Glyph) + Layer.Key);
		if (!Texture)
		{
			return false;
		}
		Badge.Layers.Add({Texture, Layer.Value});
	}
	Badge.Label = Label;
	OutBadge = MoveTemp(Badge);
	return true;
}

bool AcPortalGlyphs::NoSummon(FAcUiRichTooltipBadge& OutBadge)
{
	return AcPortalBadge(TEXT("NoSummon"), LOCTEXT("BadgeNoSummon", "Can't be summoned"), OutBadge);
}

bool AcPortalGlyphs::NoRecall(FAcUiRichTooltipBadge& OutBadge)
{
	return AcPortalBadge(TEXT("NoRecall"), LOCTEXT("BadgeNoRecall", "Can't be recalled or linked to"), OutBadge);
}

#undef LOCTEXT_NAMESPACE
