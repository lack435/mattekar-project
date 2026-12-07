#include "AcNativeCombat.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcCore/AcShadowState.h"
#include "AcNativeUiEvent.h"
#include "Misc/AutomationTest.h"
#include "Templates/UniquePtr.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeCombatFeedbackWireTest,
	"Mattekar.NativeCore.Gameplay.CombatFeedback.Wire",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeCombatFeedbackWireTest::RunTest(const FString&)
{
	constexpr uint32 PlayerId = 0x50000001;
	constexpr uint32 OtherPlayerId = 0x50000002;
	FAcNativeCombatFeedback Feedback;
	const TUniquePtr<AcCore::FShadowState> World = MakeUnique<AcCore::FShadowState>();
	const auto Project = [this, &Feedback, &World](const auto& Words, uint32 Recipient)
	{
		AcCore::FInboundMessage Decoded;
		return TestTrue(TEXT("Game event decodes"),
			World->Consume(reinterpret_cast<const uint8*>(Words), sizeof(Words), Decoded)
				== AcCore::EInboundDecode::Decoded)
			&& AcProjectNativeCombatFeedback(Decoded, Recipient, Feedback);
	};

	const uint32 Attacker[] = {0xF7B0, PlayerId, 1, 0x01B1, 0x00E90001, 4, 0, 0x3FE00000, 42, 1, 0x18};
	TestTrue(TEXT("Outgoing hit is published"), Project(Attacker, PlayerId));
	TestEqual(TEXT("Name uses the combat packet code page"), Feedback.Name, FString::Chr(0xE9));
	TestEqual(TEXT("Outgoing critical flags"), Feedback.Flags, uint32(AC_UI_COMBAT_OUTGOING | AC_UI_COMBAT_CRITICAL));
	TestEqual(TEXT("Wire damage amount"), Feedback.Amount, 42);
	TestEqual(TEXT("Wire damage type"), Feedback.DamageType, 4u);
	TestEqual(TEXT("Wire health fraction"), Feedback.HealthFraction, 0.5f);
	TestEqual(TEXT("Unknown condition bits masked"), Feedback.AttackConditions, 8u);
	TestEqual(TEXT("Outgoing hit has no body part"), Feedback.HitPart, -1);
	TestEqual(TEXT("Outgoing hit keeps the decoded name in the sentence"), Feedback.Text,
		FString::Printf(TEXT("You smash %s for 42 points of bludgeoning damage!"), *Feedback.Name));
	TestFalse(TEXT("Another player's envelope is ignored"), Project(Attacker, OtherPlayerId));

	const uint32 Defender[] = {0xF7B0, PlayerId, 2, 0x01B2, 0x00420001, 1, 0, 0x3FD00000, 10, 3, 0, 0};
	TestTrue(TEXT("Incoming hit is published"), Project(Defender, PlayerId));
	TestEqual(TEXT("Incoming normal hit flags"), Feedback.Flags, 0u);
	TestEqual(TEXT("Defender body part retained"), Feedback.HitPart, 3);
	TestEqual(TEXT("Incoming hit has structured text"), Feedback.Text,
		FString(TEXT("B cuts your upper arm for 10 points of slashing damage!")));

	const uint32 Evasion[] = {0xF7B0, PlayerId, 3, 0x01B3, 0x00420001};
	TestTrue(TEXT("Evaded attack is published"), Project(Evasion, PlayerId));
	TestEqual(TEXT("Evaded attack flags"), Feedback.Flags, uint32(AC_UI_COMBAT_OUTGOING | AC_UI_COMBAT_EVASION));
	TestEqual(TEXT("Evasion carries no damage"), Feedback.Amount, 0);

	const uint32 Refusal[] = {0xF7B0, PlayerId, 4, 0x01A7, 1};
	TestFalse(TEXT("Attack status does not generate a hit"), Project(Refusal, PlayerId));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeWeaponHitTextTest,
	"Mattekar.NativeCore.Gameplay.CombatFeedback.WeaponText",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeWeaponHitTextTest::RunTest(const FString&)
{
	struct FDamageCase
	{
		uint32 Type = 0;
		const TCHAR* Label = nullptr;
		const TCHAR* Outgoing[4]{};
		const TCHAR* Incoming[4]{};
	};
	const FDamageCase DamageCases[] = {
		{1, TEXT("slashing "), {TEXT("scratch"), TEXT("cut"), TEXT("slash"), TEXT("mangle")},
			{TEXT("scratches"), TEXT("cuts"), TEXT("slashes"), TEXT("mangles")}},
		{2, TEXT("piercing "), {TEXT("nick"), TEXT("stab"), TEXT("impale"), TEXT("gore")},
			{TEXT("nicks"), TEXT("stabs"), TEXT("impales"), TEXT("gores")}},
		{4, TEXT("bludgeoning "), {TEXT("graze"), TEXT("bash"), TEXT("smash"), TEXT("crush")},
			{TEXT("grazes"), TEXT("bashes"), TEXT("smashes"), TEXT("crushes")}},
		{8, TEXT("cold "), {TEXT("numb"), TEXT("chill"), TEXT("frost"), TEXT("freeze")},
			{TEXT("numbs"), TEXT("chills"), TEXT("frosts"), TEXT("freezes")}},
		{16, TEXT("fire "), {TEXT("singe"), TEXT("scorch"), TEXT("burn"), TEXT("incinerate")},
			{TEXT("singes"), TEXT("scorches"), TEXT("burns"), TEXT("incinerates")}},
		{32, TEXT("acid "), {TEXT("blister"), TEXT("sear"), TEXT("corrode"), TEXT("dissolve")},
			{TEXT("blisters"), TEXT("sears"), TEXT("corrodes"), TEXT("dissolves")}},
		{64, TEXT("electrical "), {TEXT("spark"), TEXT("shock"), TEXT("jolt"), TEXT("blast")},
			{TEXT("sparks"), TEXT("shocks"), TEXT("jolts"), TEXT("blasts")}},
		{128, TEXT(""), {TEXT("drain"), TEXT("exhaust"), TEXT("siphon"), TEXT("deplete")},
			{TEXT("drains"), TEXT("exhausts"), TEXT("siphons"), TEXT("depletes")}},
		{0x400, TEXT("nether "), {TEXT("scar"), TEXT("twist"), TEXT("wither"), TEXT("eradicate")},
			{TEXT("scars"), TEXT("twists"), TEXT("withers"), TEXT("eradicates")}},
	};
	const double Fractions[] = {0.0, 0.10, 0.10000000000000002, 0.25,
		0.25000000000000006, 0.50, 0.5000000000000001};
	const int32 ExpectedBands[] = {0, 0, 1, 1, 2, 2, 3};
	const auto Project = [this](uint32 Damage, double Fraction, const std::optional<int32>& Part,
		bool bOutgoing, int32 Amount, bool bCritical)
	{
		using Type = AcCore::EMagicCombatEventType;
		AcCore::FCombatHit Hit{};
		Hit.OtherName = "Mote";
		Hit.DamageType = Damage;
		Hit.HealthFraction = Fraction;
		Hit.DamageAmount = Amount;
		Hit.HitPart = Part;
		Hit.WireCritical = bCritical ? 1 : 0;
		AcCore::FMagicCombatEvent Event{};
		Event.Type = bOutgoing ? Type::AttackerNotification : Type::DefenderNotification;
		Event.Payload = MoveTemp(Hit);
		AcCore::FInboundMessage Message{};
		Message.Payload = MoveTemp(Event);
		FAcNativeCombatFeedback Feedback;
		if (TestTrue(TEXT("Structured weapon hit projects"), AcProjectNativeCombatFeedback(Message, 1, Feedback)))
		{
			TestFalse(TEXT("A formatted hit stays structured"), (Feedback.Flags & AC_UI_COMBAT_TEXT) != 0);
		}
		return Feedback.Text;
	};
	for (const FDamageCase& Row : DamageCases)
	{
		for (int32 Index = 0; Index < UE_ARRAY_COUNT(Fractions); ++Index)
		{
			const int32 Band = ExpectedBands[Index];
			const double Fraction = Fractions[Index];
			TestEqual(FString::Printf(TEXT("Outgoing %x at %.17g"), Row.Type, Fraction),
				Project(Row.Type, Fraction, {}, true, 1, true),
				FString::Printf(TEXT("You %s Mote for 1 point of %sdamage!"), Row.Outgoing[Band], Row.Label));
			TestEqual(FString::Printf(TEXT("Incoming %x at %.17g"), Row.Type, Fraction),
				Project(Row.Type, Fraction, 3, false, 2, false),
				FString::Printf(TEXT("Mote %s your upper arm for 2 points of %sdamage!"), Row.Incoming[Band], Row.Label));
		}
	}

	const TCHAR* BodyLabels[] = {
		TEXT("undefined"), TEXT("head"), TEXT("chest"), TEXT("abdomen"), TEXT("upper arm"), TEXT("lower arm"),
		TEXT("hand"), TEXT("upper leg"), TEXT("lower leg"), TEXT("foot"), TEXT("horn"), TEXT("front leg"),
		TEXT("unknown"), TEXT("front foot"), TEXT("rear leg"), TEXT("unknown"), TEXT("rear foot"),
		TEXT("torso"), TEXT("tail"), TEXT("arm"), TEXT("leg"), TEXT("claw"), TEXT("wings"), TEXT("breath"),
		TEXT("tentacle"), TEXT("upper tentacle"), TEXT("lower tentacle"), TEXT("cloak"), TEXT("num"), TEXT("unknown"),
	};
	for (int32 Index = 0; Index < UE_ARRAY_COUNT(BodyLabels); ++Index)
	{
		TestEqual(FString::Printf(TEXT("Defender location %d"), Index - 1),
			Project(4, 0.0, Index - 1, false, 0, false),
			FString::Printf(TEXT("Mote grazes your %s for 0 points of bludgeoning damage!"), BodyLabels[Index]));
	}
	TestEqual(TEXT("Absent body location"), Project(4, 0.2, {}, false, 2, false),
		FString(TEXT("Mote bashes you for 2 points of bludgeoning damage!")));
	TestEqual(TEXT("Mixed masks use hit with ordered damage names"), Project(3, 0.3, {}, true, 4, false),
		FString(TEXT("You hit Mote for 4 points of slashing/piercing damage!")));
	TestEqual(TEXT("Unsupported type carries neither specific verb nor label"), Project(0x200, 0.2, 0, false, 1, false),
		FString(TEXT("Mote hits your head for 1 point of damage!")));
	TestEqual(TEXT("Prismatic is a name only"), Project(0x10000000, 0.2, {}, true, 1, false),
		FString(TEXT("You hit Mote for 1 point of prismatic damage!")));
	TestEqual(TEXT("Overlong mask label is omitted"), Project(0x1000047F, 0.2, {}, true, 1, false),
		FString(TEXT("You hit Mote for 1 point of damage!")));
	TestTrue(TEXT("Invalid fraction falls back"), Project(1, -1.0, {}, true, 1, false).IsEmpty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeCombatFeedbackMagicTest,
	"Mattekar.NativeCore.Gameplay.CombatFeedback.Magic",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeCombatFeedbackMagicTest::RunTest(const FString&)
{
	FAcNativeGameplayText Source;
	Source.ChatType = AcNativeMagicChatType;
	FAcNativeCombatFeedback Feedback;
	Source.Text = TEXT("You sear Drudge for 23 points with Acid Streak I.");
	TestTrue(TEXT("Magic damage is recognized"), AcParseNativeMagicCombatFeedback(Source, Feedback));
	TestEqual(TEXT("Spell target"), Feedback.Name, FString(TEXT("Drudge")));
	TestEqual(TEXT("Spell amount"), Feedback.Amount, 23);
	TestEqual(TEXT("Spell is outgoing"), Feedback.Flags, uint32(AC_UI_COMBAT_OUTGOING));

	Source.Text = TEXT("Drudge casts Mana Drain I and drains 12 points of your mana.");
	TestTrue(TEXT("Magic drain is recognized"), AcParseNativeMagicCombatFeedback(Source, Feedback));
	TestEqual(TEXT("Drain vital"), Feedback.Vital, uint32(AC_UI_VITAL_MANA));
	TestEqual(TEXT("Drain is incoming"), Feedback.Flags, 0u);

	Source.Text = TEXT("You resist the spell cast by Drudge.");
	TestTrue(TEXT("Spell resistance is recognized"), AcParseNativeMagicCombatFeedback(Source, Feedback));
	TestEqual(TEXT("Resistance retains its rendered prose"), Feedback.Text, Source.Text);
	TestEqual(TEXT("Resistance flags"), Feedback.Flags, uint32(AC_UI_COMBAT_EVASION | AC_UI_COMBAT_TEXT));
	Source.bSpeech = true;
	TestFalse(TEXT("Player speech preserves its original channel"), AcParseNativeMagicCombatFeedback(Source, Feedback));
	Source.bSpeech = false;
	Source.Text = TEXT("You cast Armor Self I.");
	TestFalse(TEXT("Other Magic text preserves its original channel"), AcParseNativeMagicCombatFeedback(Source, Feedback));
	return true;
}

#endif
