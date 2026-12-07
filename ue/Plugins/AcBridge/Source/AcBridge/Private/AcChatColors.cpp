#include "AcChatColors.h"

#include "Misc/ConfigCacheIni.h"

// Retail's chat types that pick a system line's sub-colour (re/offsets/chat.md "Colours").
static constexpr int32 GAcChatTypeSystemEvent = 0x05;
static constexpr int32 GAcChatTypeAdvancement = 0x0D;
static constexpr int32 GAcChatTypeRefusal = 0x1A;

FName AcChatColors::TokenFor(EAcChatKind Kind, int32 ChatType)
{
	switch (Kind)
	{
	case EAcChatKind::Speech: return TEXT("chat.speech");
	case EAcChatKind::Tell: return TEXT("chat.tell");
	case EAcChatKind::System:
		switch (ChatType)
		{
		case GAcChatTypeSystemEvent: return TEXT("chat.systemEvent");
		case GAcChatTypeAdvancement: return TEXT("chat.advancement");
		case GAcChatTypeRefusal: return TEXT("chat.refusal");
		default: return TEXT("chat.system");
		}
	case EAcChatKind::Magic: return TEXT("chat.magic");
	case EAcChatKind::CombatOutgoing: return TEXT("chat.combatOutgoing");
	case EAcChatKind::CombatIncoming: return TEXT("chat.combatIncoming");
	case EAcChatKind::Emote: return TEXT("chat.emote");
	// #2676: both kinds of spell words keep retail's one spell-words colour (each its own override slot).
	case EAcChatKind::SpellcastingOthers:
	case EAcChatKind::SpellcastingMine: return TEXT("chat.spellcasting");
	case EAcChatKind::Fellowship: return TEXT("chat.fellowship");
	case EAcChatKind::Allegiance: return TEXT("chat.allegiance");
	case EAcChatKind::General: return TEXT("chat.general");
	case EAcChatKind::Trade: return TEXT("chat.trade");
	case EAcChatKind::Lfg: return TEXT("chat.lfg");
	case EAcChatKind::Roleplay: return TEXT("chat.roleplay");
	case EAcChatKind::Society: return TEXT("chat.society");
	case EAcChatKind::Channel: return TEXT("chat.channel");
	case EAcChatKind::Appraisal: return TEXT("chat.appraisal");
	case EAcChatKind::Help: return TEXT("chat.help");
	// Retail draws its centre-screen type (0x1A) in the refusal colour; Mattekar's own lines match it.
	case EAcChatKind::Screen: return TEXT("chat.refusal");
	// #2410: a cast line moved to the combat group keeps the magic lines' colour (its own override slot).
	case EAcChatKind::CombatSpells: return TEXT("chat.magic");
	}
	return TEXT("chat.system");
}

FString AcChatColors::ToHex(const FColor& Color)
{
	return FString::Printf(TEXT("#%02x%02x%02x"), Color.R, Color.G, Color.B);
}

bool AcChatColors::ParseHex(const FString& Text, FColor& OutColor)
{
	FString Digits = Text.TrimStartAndEnd();
	Digits.RemoveFromStart(TEXT("#"));
	if (Digits.Len() != 6)
	{
		return false;
	}
	for (const TCHAR Digit : Digits)
	{
		if (!FChar::IsHexDigit(Digit))
		{
			return false;
		}
	}
	const uint32 Value = FParse::HexNumber(*Digits);
	OutColor = FColor((Value >> 16) & 0xFF, (Value >> 8) & 0xFF, Value & 0xFF, 255);
	return true;
}

//~ FAcChatColorOverrides

void FAcChatColorOverrides::Load(const FConfigFile& File, TArray<FString>& OutWarnings)
{
	for (TOptional<FColor>& Color : Colors)
	{
		Color.Reset();
	}
	const FConfigSection* Section = File.FindSection(ConfigSection);
	if (Section == nullptr)
	{
		return;
	}
	TOptional<FColor> LegacySpellWords;
	for (const TPair<FName, FConfigValue>& Pair : *Section)
	{
		const FString Key = Pair.Key.ToString();
		if (Key.Equals(TEXT("Version"), ESearchCase::IgnoreCase))
		{
			continue;
		}
		FColor Color;
		if (Key.Equals(AcChatTabs::LegacySpellcastingKey, ESearchCase::IgnoreCase))
		{
			// #2676: a colour saved for spell words before they split is both kinds' (a kind's own key wins).
			if (AcChatColors::ParseHex(Pair.Value.GetValue(), Color))
			{
				LegacySpellWords = Color;
			}
			else
			{
				OutWarnings.Add(FString::Printf(TEXT("[%s] %s=%s: not a #rrggbb colour; its theme colour is used"),
					ConfigSection, *Key, *Pair.Value.GetValue()));
			}
			continue;
		}
		const EAcChatKind* Kind = AcChatTabs::AllKinds().FindByPredicate([&Key](EAcChatKind Candidate)
		{
			return Key.Equals(AcChatTabs::KeyFor(Candidate), ESearchCase::IgnoreCase);
		});
		if (Kind == nullptr)
		{
			OutWarnings.Add(FString::Printf(TEXT("[%s] %s: not a kind of chat line; ignored"), ConfigSection, *Key));
		}
		else if (!AcChatColors::ParseHex(Pair.Value.GetValue(), Color))
		{
			OutWarnings.Add(FString::Printf(TEXT("[%s] %s=%s: not a #rrggbb colour; its theme colour is used"),
				ConfigSection, *Key, *Pair.Value.GetValue()));
		}
		else
		{
			Colors[static_cast<int32>(*Kind)] = Color;
		}
	}
	if (LegacySpellWords.IsSet())
	{
		for (const EAcChatKind Kind : {EAcChatKind::SpellcastingMine, EAcChatKind::SpellcastingOthers})
		{
			if (!Colors[static_cast<int32>(Kind)].IsSet())
			{
				Colors[static_cast<int32>(Kind)] = LegacySpellWords;
			}
		}
	}
}

void FAcChatColorOverrides::Save(FConfigFile& File) const
{
	File.SetString(ConfigSection, TEXT("Version"), *FString::FromInt(Version));
	// #2676: the split kinds' own keys replace the legacy one, which Load folded into them.
	File.RemoveKeyFromSection(ConfigSection, AcChatTabs::LegacySpellcastingKey);
	for (const EAcChatKind Kind : AcChatTabs::AllKinds())
	{
		if (const FColor* Color = Find(Kind))
		{
			File.SetString(ConfigSection, AcChatTabs::KeyFor(Kind), *AcChatColors::ToHex(*Color));
		}
		else
		{
			File.RemoveKeyFromSection(ConfigSection, AcChatTabs::KeyFor(Kind));
		}
	}
}

const FColor* FAcChatColorOverrides::Find(EAcChatKind Kind) const
{
	const TOptional<FColor>& Color = Colors[static_cast<int32>(Kind)];
	return Color.IsSet() ? &Color.GetValue() : nullptr;
}

bool FAcChatColorOverrides::Set(EAcChatKind Kind, const FColor& Color)
{
	const FColor Opaque(Color.R, Color.G, Color.B, 255);
	TOptional<FColor>& Slot = Colors[static_cast<int32>(Kind)];
	if (Slot.IsSet() && Slot.GetValue() == Opaque)
	{
		return false;
	}
	Slot = Opaque;
	return true;
}

bool FAcChatColorOverrides::Reset(EAcChatKind Kind)
{
	TOptional<FColor>& Slot = Colors[static_cast<int32>(Kind)];
	if (!Slot.IsSet())
	{
		return false;
	}
	Slot.Reset();
	return true;
}

bool FAcChatColorOverrides::ResetAll()
{
	bool bChanged = false;
	for (TOptional<FColor>& Color : Colors)
	{
		bChanged |= Color.IsSet();
		Color.Reset();
	}
	return bChanged;
}

bool FAcChatColorOverrides::IsEmpty() const
{
	for (const TOptional<FColor>& Color : Colors)
	{
		if (Color.IsSet())
		{
			return false;
		}
	}
	return true;
}
