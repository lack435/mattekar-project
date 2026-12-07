#if WITH_DEV_AUTOMATION_TESTS

#include "AcBridgeReaderTestAccess.h"
#include "AcMessageShadowDomain.h"
#include "HAL/IConsoleManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Templates/UniquePtr.h"

#include <initializer_list>

THIRD_PARTY_INCLUDES_START
#include "ac_message_ring.h"
THIRD_PARTY_INCLUDES_END

struct FAcCoreMagicTestAccess
{
	static void Attach(UAcMessageShadowDomain& Domain, const uint8* Section)
	{
		Domain.Payload.SetNumUninitialized(AC_MESSAGE_RING_MAX_PAYLOAD);
		Domain.Section = Section;
	}

	static void Detach(UAcMessageShadowDomain& Domain) { Domain.Section = nullptr; }
	static void Drain(UAcMessageShadowDomain& Domain) { Domain.Drain(); }
	static const AcCore::FShadowState& State(const UAcMessageShadowDomain& Domain) { return Domain.Shadow; }
	static const AcCore::FPlayerStateActions* SpellBarState(const UAcMessageShadowDomain& Domain)
	{
		return Domain.SpellBarPlayerState.GetPtrOrNull();
	}
	static TOptional<uint32>& PendingMagicUpdate(UAcMessageShadowDomain& Domain) { return Domain.PendingMagicUpdateMs; }
};

static void WriteMagicFixtureMessage(TArray<uint8>& Section, uint8 Direction, std::initializer_list<uint32> Words,
	double ReceivedAt = 1.0)
{
	AcMessageRingHeader* Header = reinterpret_cast<AcMessageRingHeader*>(Section.GetData());
	AcMessageRing_Write(Header, Section.GetData() + sizeof(AcMessageRingHeader), Direction, 4u, ReceivedAt,
		Words.begin(), static_cast<uint32>(Words.size() * sizeof(uint32)));
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCoreMagicSourceReplayTest,
	"Mattekar.NativeCore.Gameplay.Magic.SourceReplay",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCoreMagicSourceReplayTest::RunTest(const FString& Parameters)
{
	IConsoleVariable* MagicSource = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.DomainSource.Magic"));
	IConsoleVariable* BarSource = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.DomainSource.SpellBars"));
	if (!TestNotNull(TEXT("Magic source selector"), MagicSource) ||
		!TestNotNull(TEXT("Spell bar source selector"), BarSource))
	{
		return false;
	}
	const FString PreviousMagic = MagicSource->GetString();
	const FString PreviousBar = BarSource->GetString();
	const bool bMagicOverride = (MagicSource->GetFlags() & ECVF_SetByMask) == ECVF_SetByConsole;
	const bool bBarOverride = (BarSource->GetFlags() & ECVF_SetByMask) == ECVF_SetByConsole;
	if ((MagicSource->GetFlags() & ECVF_SetByMask) == ECVF_SetByConstructor)
	{
		TestEqual(TEXT("Retail Magic defaults to core"), PreviousMagic, FString(TEXT("core")));
	}
	if ((BarSource->GetFlags() & ECVF_SetByMask) == ECVF_SetByConstructor)
	{
		TestEqual(TEXT("Retail spell bars default to core"), PreviousBar, FString(TEXT("core")));
	}
	ON_SCOPE_EXIT
	{
		if (bMagicOverride)
		{
			MagicSource->Set(*PreviousMagic, ECVF_SetByConsole);
		}
		else
		{
			MagicSource->Unset(ECVF_SetByConsole);
		}
		if (bBarOverride)
		{
			BarSource->Set(*PreviousBar, ECVF_SetByConsole);
		}
		else
		{
			BarSource->Unset(ECVF_SetByConsole);
		}
	};
	MagicSource->Set(TEXT("core"), ECVF_SetByConsole);
	BarSource->Set(TEXT("core"), ECVF_SetByConsole);

	constexpr uint32 Player = 0x50001234u;
	constexpr uint32 First = 7u;
	constexpr uint32 Second = 42u;
	TArray<uint8> Section;
	Section.SetNumZeroed(AC_MESSAGE_RING_SECTION_BYTES);
	AcMessageRing_WriterInit(reinterpret_cast<AcMessageRingHeader*>(Section.GetData()), 1u, 11u);
	UAcMessageShadowDomain* Domain = NewObject<UAcMessageShadowDomain>();
	FAcCoreMagicTestAccess::Attach(*Domain, Section.GetData());
	ON_SCOPE_EXIT { FAcCoreMagicTestAccess::Detach(*Domain); };
	WriteMagicFixtureMessage(Section, AC_MESSAGE_DIR_INBOUND, {0xF7B0, Player, 1, 0x13, 0, 1, 0, Player, 0, 0, 0, 0, 0});
	WriteMagicFixtureMessage(Section, AC_MESSAGE_DIR_INBOUND, {0xF7B0, Player, 2, 0x2C1, First});
	// Version-0 30-second enchantment with a +2 modifier, no spell set.
	WriteMagicFixtureMessage(Section, AC_MESSAGE_DIR_INBOUND, {0xF7B0, Player, 3, 0x2C2,
		Second, 3, 1, 0, 0, 0, 0x403E0000, Player, 0, 0, 0, 0, 0x4000, 9, 0x40000000});
	WriteMagicFixtureMessage(Section, AC_MESSAGE_DIR_OUTBOUND, {0xF7B1, 1, 0x01E3, First, 0, 0});
	WriteMagicFixtureMessage(Section, AC_MESSAGE_DIR_OUTBOUND, {0xF7B1, 2, 0x01E3, Second, 0, 0});
	FAcCoreMagicTestAccess::Drain(*Domain);
	const AcCore::FPlayerStateActions* Actions = FAcCoreMagicTestAccess::SpellBarState(*Domain);
	if (!TestNotNull(TEXT("PlayerDescription initialized the favorite state"), Actions))
	{
		return false;
	}

	const TUniquePtr<AcBridgeShared> Shared = MakeUnique<AcBridgeShared>();
	Shared->control.magic = AC_BRIDGE_MAGIC;
	Shared->control.version = AC_BRIDGE_PROTOCOL_VERSION;
	AcMagicSnapshot& Magic = Shared->magic_extension.snapshot;
	Magic.seq = 2;
	Magic.schema = AC_MAGIC_SCHEMA;
	Magic.byte_size = sizeof(Magic);
	Magic.player_iid = Player;
	Magic.flags = AC_MAGIC_VALID | AC_MAGIC_COMPLETE | AC_MAGIC_OBSERVED_TIME_VALID;
	Magic.generation_lo = 1;
	Magic.observed_client_ms = 1001;
	Magic.source_spell_count = 1;
	Magic.spell_count = 2;
	Magic.spells[0].spell_id = First;
	Magic.spells[0].flags = AC_MAGIC_SPELL_METADATA_VALID | AC_MAGIC_SPELL_LEARNED;
	Magic.spells[1].spell_id = Second;
	Magic.spells[1].flags = AC_MAGIC_SPELL_METADATA_VALID;
	Magic.effect_count = Magic.source_effect_count = Magic.helpful_count = 1;
	AcMagicEffect& Effect = Magic.effects[0];
	Effect.raw_enchantment_id = Effect.spell_id = Second;
	Effect.spell_set_id = 17u;
	Effect.flags = AC_MAGIC_EFFECT_HELPFUL | AC_MAGIC_EFFECT_TIMING_VALID;
	Effect.duration_seconds = 30.0f;
	Effect.remaining_seconds = 23.0f;
	Effect.stat_value = 1.0f;

	AcActionBar& Bar = Shared->action_bar;
	Bar.seq = 2;
	Bar.flags = AC_ACTION_BAR_VALID | AC_ACTION_BAR_SPELLS_VALID;
	Bar.combat_mode = 8u;
	Bar.presentation = AC_ACTION_BAR_PRESENTATION_SPELL;
	Bar.tab_count = AC_ACTION_BAR_TAB_COUNT;
	Bar.source_spell_count = Bar.spell_count = 2;
	Bar.tabs[0].source_count = Bar.tabs[0].copied_count = 2;
	Bar.tabs[0].selected_spell_id = Second;
	for (int32 Tab = 1; Tab < AC_ACTION_BAR_TAB_COUNT; ++Tab)
	{
		Bar.tabs[Tab].first_spell = 2;
	}
	Bar.spells[0].spell_id = Second;
	Bar.spells[1].spell_id = First;

	FAcBridgeReader Reader;
	FAcBridgeReaderTestAccess::Attach(Reader, Shared.Get());
	ON_SCOPE_EXIT { FAcBridgeReaderTestAccess::Detach(Reader); };
	const auto Project = [&]
	{
		FAcBridgeReaderTestAccess::ProjectMagic(Reader, 1, FAcCoreMagicTestAccess::State(*Domain), *Actions,
			FAcCoreMagicTestAccess::PendingMagicUpdate(*Domain));
	};
	Project();
	FAcMagicSnapshotState MagicView;
	FAcActionBarState BarView;
	uint32 MagicCursor = 0;
	uint32 BarCursor = 0;
	if (!TestTrue(TEXT("Wire enchantment and retail timing pair"),
			Reader.HasCoreMagic() && Reader.ReadMagic(MagicCursor, MagicView) && MagicView.Effects.Num() == 1) ||
		!TestTrue(TEXT("Outbound edits reproduce the ordered retail favorites"),
			Reader.HasCoreSpellBars() && Reader.ReadActionBar(BarCursor, BarView) &&
				BarView.Tabs.Num() == AC_ACTION_BAR_TAB_COUNT))
	{
		return false;
	}
	TestEqual(TEXT("The core supplies the modifier"), MagicView.Effects[0].StatValue, 2.0f);
	TestEqual(TEXT("The retail clock supplies remaining seconds"), MagicView.Effects[0].RemainingSeconds, 23.0f);
	TestEqual(TEXT("Version 0 preserves the retail spell set"), MagicView.Effects[0].SpellSetId, 17u);
	TestEqual(TEXT("Local selection survives the wire projection"), BarView.Tabs[0].SelectedSpellId, Second);

	// The refresh arrives after the sampled countdown but in the same retail clock tick.
	WriteMagicFixtureMessage(Section, AC_MESSAGE_DIR_INBOUND, {0xF7B0, Player, 4, 0x2C2,
		Second, 3, 1, 0, 0, 0, 0x40440000, Player, 0, 0, 0, 0, 0x4000, 9, 0x40800000}, 2.0);
	FAcCoreMagicTestAccess::Drain(*Domain);
	Magic.seq = 4;
	Magic.generation_lo = 2;
	Magic.observed_client_ms = 2000;
	Project();
	TestFalse(TEXT("The core defers refresh until the retail countdown catches up"), Reader.HasCoreMagic());
	Magic.seq = 6;
	Magic.generation_lo = 3;
	Magic.observed_client_ms = 2001;
	Effect.duration_seconds = 40.0f;
	Effect.remaining_seconds = 39.0f;
	Project();
	if (!TestTrue(TEXT("A later complete timing sample joins the updated effect"),
		Reader.HasCoreMagic() && Reader.ReadMagic(MagicCursor, MagicView) && MagicView.Effects.Num() == 1))
	{
		return false;
	}
	TestEqual(TEXT("The refreshed wire modifier is projected"), MagicView.Effects[0].StatValue, 4.0f);
	TestEqual(TEXT("The refreshed countdown joins the wire update"), MagicView.Effects[0].RemainingSeconds, 39.0f);

	WriteMagicFixtureMessage(Section, AC_MESSAGE_DIR_OUTBOUND, {0xF7B1, 3, 0x01E4, Second, 0});
	FAcCoreMagicTestAccess::Drain(*Domain);
	Bar.seq = 3;
	TestFalse(TEXT("An in-progress favorite snapshot preserves the view"), Reader.ReadActionBar(BarCursor, BarView));
	Bar.seq = 4;
	Bar.tabs[0].selected_spell_id = First;
	Bar.tabs[0].source_count = Bar.tabs[0].copied_count = Bar.spell_count = Bar.source_spell_count = 1;
	Bar.spells[0].spell_id = First;
	for (int32 Tab = 1; Tab < AC_ACTION_BAR_TAB_COUNT; ++Tab)
	{
		Bar.tabs[Tab].first_spell = 1;
	}
	Project();
	TestTrue(TEXT("Matched removal stays on the core"),
		Reader.HasCoreSpellBars() && Reader.ReadActionBar(BarCursor, BarView) && BarView.Tabs[0].Spells.Num() == 1);

	WriteMagicFixtureMessage(Section, AC_MESSAGE_DIR_INBOUND, {0xF7B0, Player, 5, 0x01A8, First}, 3.0);
	WriteMagicFixtureMessage(Section, AC_MESSAGE_DIR_INBOUND, {0xF7B0, Player, 6, 0x02C3, Second}, 3.0);
	FAcCoreMagicTestAccess::Drain(*Domain);
	Magic.seq = 8;
	Magic.generation_lo = 4;
	Magic.observed_client_ms = 3001;
	Magic.source_spell_count = Magic.spell_count = 0;
	Magic.effect_count = Magic.source_effect_count = Magic.helpful_count = 0;
	Bar.seq = 6;
	Bar.spell_count = Bar.source_spell_count = 0;
	for (AcActionBarTab& Tab : Bar.tabs)
	{
		Tab = {};
	}
	Project();
	TestTrue(TEXT("Inbound removal clears the spellbook and enchantment"),
		Reader.HasCoreMagic() && Reader.ReadMagic(MagicCursor, MagicView) &&
			MagicView.Spells.IsEmpty() && MagicView.Effects.IsEmpty());
	TestTrue(TEXT("Inbound removal also clears the spell's favorite"),
		Reader.HasCoreSpellBars() && Reader.ReadActionBar(BarCursor, BarView) && BarView.Tabs[0].Spells.IsEmpty());
	return true;
}

#endif
