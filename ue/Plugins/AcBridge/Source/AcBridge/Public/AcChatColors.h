#pragma once

#include "AcChatTabs.h"
#include "Math/Color.h"
#include "Misc/Optional.h"
#include "UObject/NameTypes.h"

class FConfigFile;

/**
 * ADR 0046 P3-27c: the colour each chat line is drawn in, as a theme token of the `chat` group
 * (schema version 6). Retail colours by chat type (ChatInterface_BuildChatColorLookupTable); a kind
 * has one token, except the game's own system lines, which keep retail's sub-colours by chat type.
 */
namespace AcChatColors
{
	/** The `chat.*` token a line of Kind with retail's ChatType (-1: none) is drawn in. */
	FName TokenFor(EAcChatKind Kind, int32 ChatType);

	/** "#rrggbb" (lower case) for an opaque sRGB colour. */
	FString ToHex(const FColor& Color);
	/** "#rrggbb" or "rrggbb", any case, surrounding spaces ignored; false (OutColor untouched) otherwise. */
	bool ParseHex(const FString& Text, FColor& OutColor);
}

/**
 * ADR 0046 P3-27c (Chat Settings): the player's own colour for a kind of chat line, which wins over
 * the theme in both contrasts. Saved with the player's other UI settings: MattekarUser.ini,
 * [Mattekar.ChatColors], `Version=1` and one key per overridden kind, its filter key
 * (`chat.tell=#ffff3f`). A kind with no key is drawn in its theme colour. The System messages colour
 * covers every system sub-colour (advancement, system event, refusal). A legacy `chat.spellcasting` key
 * (#2676) loads as both spell-word kinds' colour and is replaced by their own keys on the next save.
 */
class FAcChatColorOverrides
{
public:
	static constexpr const TCHAR* ConfigSection = TEXT("Mattekar.ChatColors");
	static constexpr int32 Version = 1;

	/**
	 * Replace the overrides with File's section. A key this build does not know, or a value that is not
	 * "#rrggbb", is ignored, with a warning in OutWarnings.
	 */
	void Load(const FConfigFile& File, TArray<FString>& OutWarnings);
	/** Write the overrides into File's section: Version, each override's key, no key for any other kind. */
	void Save(FConfigFile& File) const;

	/** The player's colour for Kind, or null (its theme colour). */
	const FColor* Find(EAcChatKind Kind) const;
	/** False when Kind already had that colour. The colour is opaque whatever Color's alpha. */
	bool Set(EAcChatKind Kind, const FColor& Color);
	/** Back to the theme colour; false when it already was. */
	bool Reset(EAcChatKind Kind);
	/** Every kind back to its theme colour; false when none had its own. */
	bool ResetAll();
	bool IsEmpty() const;

private:
	TOptional<FColor> Colors[AcChatTabs::KindCount];
};
