#include "AcChatCombatOptions.h"

#include "AcUiModel.h"

#include "Misc/ConfigCacheIni.h"

void FAcChatCombatOptions::Load(const FConfigFile& File)
{
	bHideZeroDamageHitsOnYou = false;
	bHideEvadesOnYou = false;
	File.GetBool(ConfigSection, HideZeroDamageKey, bHideZeroDamageHitsOnYou);
	File.GetBool(ConfigSection, HideEvadesKey, bHideEvadesOnYou);
}

void FAcChatCombatOptions::Save(FConfigFile& File) const
{
	File.SetString(ConfigSection, TEXT("Version"), *FString::FromInt(Version));
	// As the colours: an option at its default has no key.
	const auto Write = [&File](const TCHAR* Key, bool bOn)
	{
		if (bOn)
		{
			File.SetString(ConfigSection, Key, TEXT("True"));
		}
		else
		{
			File.RemoveKeyFromSection(ConfigSection, Key);
		}
	};
	Write(HideZeroDamageKey, bHideZeroDamageHitsOnYou);
	Write(HideEvadesKey, bHideEvadesOnYou);
}

bool FAcChatCombatOptions::Hides(const FAcUiCombatHit& Hit) const
{
	if (Hit.bOutgoing)
	{
		return false;
	}
	// An evasion on you, a resisted spell's retail line too.
	if (Hit.bEvasion)
	{
		return bHideEvadesOnYou;
	}
	if (Hit.bText)
	{
		return false;
	}
	return bHideZeroDamageHitsOnYou && Hit.Amount == 0;
}
