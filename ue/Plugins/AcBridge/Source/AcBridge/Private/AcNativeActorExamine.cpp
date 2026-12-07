#include "AcNativeActorExamine.h"

#include "AcBookCodePage.h"
#include "AcBridgeReaderUiEvents.h"
#include "AcCharacterTitleCatalog.h"
#include "AcNativeUiEvent.h"
#include "AcOriginalViewUiAppearance.h"
#include "Math/UnrealMathUtility.h"

static int32 NativeActorQuality(const AcCore::FAppraisalProfile& Profile, uint32 Key)
{
	const auto Entry = Profile.Integers.Entries.find(Key);
	return Entry == Profile.Integers.Entries.end() ? 0 : Entry->second;
}

static FString NativeActorText(const AcCore::FAppraisalProfile& Profile, uint32 Key)
{
	const auto Entry = Profile.Strings.Entries.find(Key);
	if (Entry == Profile.Strings.Entries.end())
	{
		return {};
	}
	const std::string& Text = Entry->second.Text;
	return AcBookCodePage::Decode(Text.data(), static_cast<int32>(Text.size()));
}

static void AddNativeActorHeadline(FAcUiAppraisalEvent& Out, AcUiExamineEntryKind Kind, FString Value)
{
	if (!Value.IsEmpty())
	{
		Out.Examine.Add({static_cast<uint8>(Kind), 0, {}, MoveTemp(Value)});
	}
}

static void AddNativeActorLine(FAcUiAppraisalEvent& Out, const TCHAR* Label = TEXT(""), FString Value = {})
{
	Out.Examine.Add({AC_UI_EXAMINE_LINE, 0, Label, MoveTemp(Value)});
}

static void AppendNativeCharacterHeadlines(const FAcNativeAppraisal& Source, FAcUiAppraisalEvent& Out)
{
	const AcCore::FAppraisalProfile& Profile = Source.Profile;
	constexpr uint32 RankProperty = 30;
	constexpr uint32 GenderProperty = 113;
	constexpr uint32 HeritageProperty = 188;
	constexpr uint32 TitleProperty = 261;
	constexpr uint32 ProfessionText = 5;
	constexpr uint32 AllegianceNameText = 47;
	const int32 Gender = NativeActorQuality(Profile, GenderProperty);
	const int32 Heritage = NativeActorQuality(Profile, HeritageProperty);
	const int32 Profession = NativeActorQuality(Profile, TitleProperty);
	if (!Source.AllegianceRankTitle.IsEmpty() && !Source.Name.IsEmpty())
	{
		AddNativeActorHeadline(Out, AC_UI_EXAMINE_TITLE, Source.AllegianceRankTitle + TEXT(" ") + Source.Name);
	}
	if (Heritage > 0)
	{
		AddNativeActorHeadline(Out, AC_UI_EXAMINE_HERITAGE,
			IAcOriginalViewUiAppearance::GetRetail()->FindRetailHeritageAndGender(Heritage, FMath::Max(Gender, 0)));
	}
	FString ProfessionName = Profession > 0 ? AcFindCharacterTitleName(static_cast<uint32>(Profession)) : FString();
	if (ProfessionName.IsEmpty())
	{
		ProfessionName = NativeActorText(Profile, ProfessionText);
	}
	AddNativeActorHeadline(Out, AC_UI_EXAMINE_PROFESSION, MoveTemp(ProfessionName));
	if (Source.ItemType.IsSet())
	{
		constexpr uint32 PlayerKillerFlag = 0x20u;
		constexpr uint32 PlayerKillerLiteFlag = 0x2000000u;
		const TCHAR* Status = (Source.DescriptionFlags & PlayerKillerFlag) ? TEXT("Player Killer")
			: (Source.DescriptionFlags & PlayerKillerLiteFlag) ? TEXT("Player Killer Lite") : TEXT("Non-Player Killer");
		AddNativeActorHeadline(Out, AC_UI_EXAMINE_PK_STATUS, Status);
	}
	if (NativeActorQuality(Profile, RankProperty) >= 1)
	{
		AddNativeActorHeadline(Out, AC_UI_EXAMINE_ALLEGIANCE, NativeActorText(Profile, AllegianceNameText));
	}
}

static bool AppendNativeActorRatings(const AcCore::FAppraisalProfile& Profile, bool bAfterArmor, FAcUiAppraisalEvent& Out)
{
	constexpr uint32 DamageRatingProperty = 307;
	constexpr uint32 CriticalDamageRatingProperty = 314;
	constexpr uint32 DamageResistanceProperty = 308;
	constexpr uint32 CriticalDamageResistanceProperty = 316;
	const int32 Damage = NativeActorQuality(Profile, DamageRatingProperty);
	const int32 CriticalDamage = NativeActorQuality(Profile, CriticalDamageRatingProperty);
	const int32 Resistance = NativeActorQuality(Profile, DamageResistanceProperty);
	const int32 CriticalResistance = NativeActorQuality(Profile, CriticalDamageResistanceProperty);
	const bool bHasDamage = Damage != 0 || CriticalDamage != 0;
	const bool bHasResistance = Resistance != 0 || CriticalResistance != 0;
	if (bAfterArmor && (bHasDamage || bHasResistance))
	{
		AddNativeActorLine(Out);
	}
	if (bHasDamage)
	{
		AddNativeActorLine(Out, TEXT("Dmg/CritDmg"), FString::Printf(TEXT("Rating: %d/%d"), Damage, CriticalDamage));
	}
	if (bHasResistance)
	{
		AddNativeActorLine(Out, TEXT("Dmg/CritDmg"), FString::Printf(TEXT("Resist: %d/%d"), Resistance, CriticalResistance));
	}
	return bHasDamage || bHasResistance;
}

static void AppendNativeActorMisc(const AcCore::FAppraisalProfile& Profile, bool bCharacter, FAcUiAppraisalEvent& Out)
{
	constexpr uint32 BaseArmorMask = 0x4000u;
	if (bCharacter)
	{
		constexpr uint32 FollowersProperty = 35;
		constexpr uint32 MonarchNameText = 21;
		constexpr uint32 PatronNameText = 35;
		const FString Monarch = NativeActorText(Profile, MonarchNameText);
		const FString Patron = NativeActorText(Profile, PatronNameText);
		if (!Monarch.IsEmpty() && Monarch == Patron)
		{
			AddNativeActorLine(Out, TEXT("Monarch/Patron:"), Monarch);
		}
		else
		{
			if (!Monarch.IsEmpty())
			{
				AddNativeActorLine(Out, TEXT("Monarch:"), Monarch);
			}
			if (!Patron.IsEmpty())
			{
				AddNativeActorLine(Out, TEXT("Patron:"), Patron);
			}
		}
		const int32 Followers = NativeActorQuality(Profile, FollowersProperty);
		if (Followers > 0 && Monarch.IsEmpty() && Patron.IsEmpty())
		{
			AddNativeActorLine(Out, TEXT("Alleg. Monarch:"), Followers == 1
				? FString::Printf(TEXT("%d Follower"), Followers)
				: FString::Printf(TEXT("%d Followers"), Followers));
		}
	}
	const bool bHasArmor = bCharacter && (Profile.WireMask & BaseArmorMask);
	if (bHasArmor)
	{
		static const TCHAR* const Labels[] = {
			TEXT("Head/Chest/Groin"), TEXT("Bicep/Wrist/Hand"), TEXT("Thigh/Shin/Foot"),
		};
		AddNativeActorLine(Out);
		for (int32 Row = 0; Row < UE_ARRAY_COUNT(Labels); ++Row)
		{
			const int32 Index = Row * 3;
			AddNativeActorLine(Out, Labels[Row], FString::Printf(TEXT("AL: %d/%d/%d"),
				Profile.BaseArmor[Index], Profile.BaseArmor[Index + 1], Profile.BaseArmor[Index + 2]));
		}
	}
	const bool bHasRatings = AppendNativeActorRatings(Profile, bHasArmor, Out);
	if (bHasArmor)
	{
		if (bHasRatings)
		{
			AddNativeActorLine(Out);
		}
		AddNativeActorLine(Out, TEXT("* = Unenchantable"));
	}
}

void AcProjectNativeActorExamine(const FAcNativeAppraisal& Source, FAcUiAppraisalEvent& Out)
{
	const AcCore::FAppraisalProfile& Profile = Source.Profile;
	if (!Profile.Creature)
	{
		return;
	}
	constexpr uint32 ProfessionText = 5;
	constexpr uint32 TitleProperty = 261;
	Out.bCharacterTitle = Profile.Strings.Entries.contains(ProfessionText) || Profile.Integers.Entries.contains(TitleProperty);
	if (!Out.bCharacterTitle)
	{
		constexpr uint32 CreatureTypeProperty = 2;
		constexpr int32 GolemCreatureType = 13;
		if (NativeActorQuality(Profile, CreatureTypeProperty) == GolemCreatureType)
		{
			AddNativeActorHeadline(Out, AC_UI_EXAMINE_SPECIES, TEXT("Golem"));
		}
	}
	if (Profile.WireSuccess)
	{
		if (Out.bCharacterTitle)
		{
			AppendNativeCharacterHeadlines(Source, Out);
		}
		AppendNativeActorMisc(Profile, Out.bCharacterTitle, Out);
	}
	if (!Out.Examine.IsEmpty())
	{
		Out.Flags |= AC_APPRAISAL_HAS_EXAMINE_TEXT;
	}
}
