#include "AcNativeCombat.h"

#include "AcCore/AcInboundMessages.h"
#include "AcCore/AcMagicCombatEvents.h"
#include "AcNativeUiEvent.h"
#include "Containers/StringConv.h"
#include "Math/UnrealMathUtility.h"
#include "combat_text_wire.h"
#include "magic_combat_text.h"

FString AcDecodeNativeCombatNarrowText(std::string_view Text)
{
	FString Result;
	Result.Reserve(static_cast<int32>(Text.size()));
	for (const char Byte : Text)
	{
		if (!Byte)
		{
			break;
		}
		Result.AppendChar(static_cast<TCHAR>(AcCombatTextWire::Cp1252CodePoint(static_cast<uint8>(Byte))));
	}
	Result.TrimEndInline();
	return Result;
}

namespace
{
	struct FWeaponVerb
	{
		const TCHAR* Outgoing = nullptr;
		const TCHAR* Incoming = nullptr;
	};

	struct FWeaponDamageWords
	{
		uint32 Mask = 0;
		const TCHAR* Label = nullptr;
		FWeaponVerb Verbs[4]{};
	};
}

// re/wire/weapon-hit-text.md. The order also controls the display of mixed damage masks.
static constexpr FWeaponDamageWords WeaponDamageWords[] = {
	{0x001, TEXT("slashing"), {
		{TEXT("scratch"), TEXT("scratches")}, {TEXT("cut"), TEXT("cuts")},
		{TEXT("slash"), TEXT("slashes")}, {TEXT("mangle"), TEXT("mangles")}}},
	{0x002, TEXT("piercing"), {
		{TEXT("nick"), TEXT("nicks")}, {TEXT("stab"), TEXT("stabs")},
		{TEXT("impale"), TEXT("impales")}, {TEXT("gore"), TEXT("gores")}}},
	{0x004, TEXT("bludgeoning"), {
		{TEXT("graze"), TEXT("grazes")}, {TEXT("bash"), TEXT("bashes")},
		{TEXT("smash"), TEXT("smashes")}, {TEXT("crush"), TEXT("crushes")}}},
	{0x008, TEXT("cold"), {
		{TEXT("numb"), TEXT("numbs")}, {TEXT("chill"), TEXT("chills")},
		{TEXT("frost"), TEXT("frosts")}, {TEXT("freeze"), TEXT("freezes")}}},
	{0x010, TEXT("fire"), {
		{TEXT("singe"), TEXT("singes")}, {TEXT("scorch"), TEXT("scorches")},
		{TEXT("burn"), TEXT("burns")}, {TEXT("incinerate"), TEXT("incinerates")}}},
	{0x020, TEXT("acid"), {
		{TEXT("blister"), TEXT("blisters")}, {TEXT("sear"), TEXT("sears")},
		{TEXT("corrode"), TEXT("corrodes")}, {TEXT("dissolve"), TEXT("dissolves")}}},
	{0x040, TEXT("electrical"), {
		{TEXT("spark"), TEXT("sparks")}, {TEXT("shock"), TEXT("shocks")},
		{TEXT("jolt"), TEXT("jolts")}, {TEXT("blast"), TEXT("blasts")}}},
	{0x080, nullptr, {
		{TEXT("drain"), TEXT("drains")}, {TEXT("exhaust"), TEXT("exhausts")},
		{TEXT("siphon"), TEXT("siphons")}, {TEXT("deplete"), TEXT("depletes")}}},
	{0x400, TEXT("nether"), {
		{TEXT("scar"), TEXT("scars")}, {TEXT("twist"), TEXT("twists")},
		{TEXT("wither"), TEXT("withers")}, {TEXT("eradicate"), TEXT("eradicates")}}},
	{0x10000000, TEXT("prismatic"), {}},
};

static int32 GetWeaponHitSeverity(double Fraction)
{
	if (Fraction <= 0.10)
	{
		return 0;
	}
	if (Fraction <= 0.25)
	{
		return 1;
	}
	return Fraction <= 0.50 ? 2 : 3;
}

static const TCHAR* GetWeaponHitBodyPart(int32 BodyPart)
{
	// The first entry is the wire value -1.
	static constexpr const TCHAR* Names[] = {
		TEXT("undefined"), TEXT("head"), TEXT("chest"), TEXT("abdomen"),
		TEXT("upper arm"), TEXT("lower arm"), TEXT("hand"), TEXT("upper leg"),
		TEXT("lower leg"), TEXT("foot"), TEXT("horn"), TEXT("front leg"),
		TEXT("unknown"), TEXT("front foot"), TEXT("rear leg"), TEXT("unknown"),
		TEXT("rear foot"), TEXT("torso"), TEXT("tail"), TEXT("arm"), TEXT("leg"),
		TEXT("claw"), TEXT("wings"), TEXT("breath"), TEXT("tentacle"),
		TEXT("upper tentacle"), TEXT("lower tentacle"), TEXT("cloak"), TEXT("num"),
	};
	constexpr int32 LastBodyPart = static_cast<int32>(UE_ARRAY_COUNT(Names)) - 2;
	if (BodyPart < -1 || BodyPart > LastBodyPart)
	{
		return TEXT("unknown");
	}
	return Names[BodyPart + 1];
}

static FString FormatWeaponHit(const AcCore::FCombatHit& Hit, const FString& Name, bool bOutgoing)
{
	if (!FMath::IsFinite(Hit.HealthFraction) || Hit.HealthFraction < 0.0)
	{
		return {};
	}

	const int32 Severity = GetWeaponHitSeverity(Hit.HealthFraction);
	const TCHAR* Verb = bOutgoing ? TEXT("hit") : TEXT("hits");
	FString DamageLabel;
	for (const FWeaponDamageWords& Words : WeaponDamageWords)
	{
		if (Words.Mask == Hit.DamageType && Words.Verbs[Severity].Outgoing)
		{
			Verb = bOutgoing ? Words.Verbs[Severity].Outgoing : Words.Verbs[Severity].Incoming;
		}
		if (Words.Label && (Words.Mask & Hit.DamageType) != 0)
		{
			if (!DamageLabel.IsEmpty())
			{
				DamageLabel += TEXT("/");
			}
			DamageLabel += Words.Label;
		}
	}
	constexpr int32 DamageLabelCapacity = 64;
	if (DamageLabel.Len() >= DamageLabelCapacity)
	{
		DamageLabel.Reset();
	}
	if (!DamageLabel.IsEmpty())
	{
		DamageLabel += TEXT(" ");
	}

	const FString Other = Name.IsEmpty() ? FString(TEXT("Unknown")) : Name;
	const FString Subject = bOutgoing ? FString(TEXT("You")) : Other;
	FString Target = bOutgoing ? Other : FString(TEXT("you"));
	if (!bOutgoing && Hit.HitPart)
	{
		Target = FString::Printf(TEXT("your %s"), GetWeaponHitBodyPart(*Hit.HitPart));
	}
	const TCHAR* Points = Hit.DamageAmount == 1 ? TEXT("point") : TEXT("points");
	return FString::Printf(TEXT("%s %s %s for %d %s of %sdamage!"),
		*Subject, Verb, *Target, Hit.DamageAmount, Points, *DamageLabel);
}

bool AcProjectNativeCombatFeedback(const AcCore::FInboundMessage& Message, uint32 PlayerId,
	FAcNativeCombatFeedback& Out)
{
	const AcCore::FMagicCombatEvent* Event = std::get_if<AcCore::FMagicCombatEvent>(&Message.Payload);
	if (!Event || !PlayerId || (Event->Envelope && Event->Envelope->ObjectId != PlayerId))
	{
		return false;
	}
	using Type = AcCore::EMagicCombatEventType;
	Out = {};
	if (const AcCore::FCombatHit* Hit = std::get_if<AcCore::FCombatHit>(&Event->Payload))
	{
		const bool bOutgoing = Event->Type == Type::AttackerNotification;
		Out.Flags = (bOutgoing ? AC_UI_COMBAT_OUTGOING : 0u) |
			(Hit->WireCritical ? AC_UI_COMBAT_CRITICAL : 0u);
		Out.Name = AcDecodeNativeCombatNarrowText(Hit->OtherName);
		Out.Amount = Hit->DamageAmount;
		Out.DamageType = Hit->DamageType;
		Out.HealthFraction = FMath::IsFinite(Hit->HealthFraction)
			? static_cast<float>(FMath::Clamp(Hit->HealthFraction, 0.0, 1.0)) : 0.0f;
		Out.HitPart = Hit->HitPart.value_or(-1);
		Out.AttackConditions = Hit->WireAttackConditions & AC_UI_COMBAT_CONDITION_MASK;
		Out.Text = FormatWeaponHit(*Hit, Out.Name, bOutgoing);
		return true;
	}
	const std::string* Line = std::get_if<std::string>(&Event->Payload);
	if (!Line)
	{
		return false;
	}
	switch (Event->Type)
	{
	case Type::EvasionAttackerNotification:
	case Type::EvasionDefenderNotification:
		Out.Flags = AC_UI_COMBAT_EVASION |
			(Event->Type == Type::EvasionAttackerNotification ? AC_UI_COMBAT_OUTGOING : 0u);
		Out.Name = AcDecodeNativeCombatNarrowText(*Line);
		return true;
	case Type::VictimNotification:
	case Type::KillerNotification:
		Out.Flags = AC_UI_COMBAT_TEXT |
			(Event->Type == Type::KillerNotification ? AC_UI_COMBAT_OUTGOING : 0u);
		Out.Text = AcDecodeNativeCombatNarrowText(*Line);
		return !Out.Text.IsEmpty();
	default:
		return false;
	}
}

bool AcParseNativeMagicCombatFeedback(const FAcNativeGameplayText& Text, FAcNativeCombatFeedback& Out)
{
	if (Text.bSpeech || Text.ChatType != AcNativeMagicChatType)
	{
		return false;
	}
	const FTCHARToUTF8 Utf8(*Text.Text);
	AcMagicCombatText Parsed{};
	if (!AcMagicCombatTextParse::Parse(Utf8.Get(), &Parsed))
	{
		return false;
	}
	Out = {};
	if (Parsed.evasion)
	{
		Out.Flags = AC_UI_COMBAT_EVASION | AC_UI_COMBAT_TEXT;
		Out.Text = Text.Text;
	}
	else
	{
		Out.Flags = (Parsed.outgoing ? AC_UI_COMBAT_OUTGOING : 0u) |
			(Parsed.critical ? AC_UI_COMBAT_CRITICAL : 0u);
		Out.Name = UTF8_TO_TCHAR(Parsed.name);
		Out.Amount = Parsed.amount;
		Out.DamageType = Parsed.damage_type;
		Out.AttackConditions = Parsed.conditions;
		Out.Vital = Parsed.vital;
	}
	return true;
}
