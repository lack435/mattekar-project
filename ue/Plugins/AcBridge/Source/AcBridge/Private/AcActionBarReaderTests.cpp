#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcBridgeReader.h"
#include "AcBridgeReaderTestAccess.h"
#include "Misc/ScopeExit.h"

#include "ac_bridge_protocol.h"

namespace AcActionBarReaderTests
{
	/** A melee bar as the bridge publishes it: a medium attack at half power. */
	static void PublishMelee(AcActionBar& Bar, uint32 Seq, uint32 Flags)
	{
		FMemory::Memzero(&Bar, sizeof(AcActionBar));
		Bar.flags = Flags;
		Bar.combat_mode = 2u;
		Bar.presentation = AC_ACTION_BAR_PRESENTATION_MELEE;
		if ((Flags & AC_ACTION_BAR_COMBAT_VALID) != 0u)
		{
			Bar.combat.attack_height = AC_ATK_HEIGHT_MEDIUM;
			Bar.combat.power_bar_mode = AC_POWER_BAR_COMBAT;
			Bar.combat.desired_power = 0.5f;
		}
		if ((Flags & AC_ACTION_BAR_SPELLS_VALID) != 0u)
		{
			Bar.tab_count = AC_ACTION_BAR_TAB_COUNT; // eight empty favorite tabs
		}
		Bar.seq = Seq;
	}
}

// #3990: the combat bar does not depend on the spell bar reading, nor the reverse; a part that did not read is zeros.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcActionBarReaderPartsTest,
	"Mattekar.UI.ActionBar.ReaderParts",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcActionBarReaderPartsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcActionBarReaderTests;
	AcBridgeShared* Shared = static_cast<AcBridgeShared*>(FMemory::Malloc(sizeof(AcBridgeShared)));
	FMemory::Memzero(Shared, sizeof(AcBridgeShared));
	ON_SCOPE_EXIT { FMemory::Free(Shared); };
	Shared->control.magic = AC_BRIDGE_MAGIC;
	Shared->control.version = AC_BRIDGE_PROTOCOL_VERSION;
	AcActionBar& Bar = Shared->action_bar;

	FAcBridgeReader Reader;
	FAcBridgeReaderTestAccess::Attach(Reader, Shared);
	ON_SCOPE_EXIT { FAcBridgeReaderTestAccess::Detach(Reader); };
	uint32 LastSeq = 0u;
	FAcActionBarState Read;

	PublishMelee(Bar, 2u, AC_ACTION_BAR_VALID | AC_ACTION_BAR_COMBAT_VALID | AC_ACTION_BAR_SPELLS_VALID);
	TestTrue(TEXT("a whole melee bar reads"), Reader.ReadActionBar(LastSeq, Read) && Read.bValid &&
		Read.bCombatValid && Read.bSpellsValid && Read.Tabs.Num() == AC_ACTION_BAR_TAB_COUNT);

	PublishMelee(Bar, 4u, AC_ACTION_BAR_VALID | AC_ACTION_BAR_COMBAT_VALID);
	TestTrue(TEXT("a melee bar whose spells did not read keeps its combat bar"),
		Reader.ReadActionBar(LastSeq, Read) && Read.bValid && Read.bCombatValid && !Read.bSpellsValid &&
		Read.Tabs.Num() == 0 && Read.Combat.PowerBarMode == static_cast<uint32>(AC_POWER_BAR_COMBAT) && Read.Combat.DesiredPower == 0.5f);

	PublishMelee(Bar, 6u, AC_ACTION_BAR_VALID | AC_ACTION_BAR_SPELLS_VALID);
	TestTrue(TEXT("a melee bar whose power meter did not read keeps its spells"),
		Reader.ReadActionBar(LastSeq, Read) && Read.bValid && !Read.bCombatValid && Read.bSpellsValid &&
		Read.Tabs.Num() == AC_ACTION_BAR_TAB_COUNT);

	PublishMelee(Bar, 8u, AC_ACTION_BAR_VALID | AC_ACTION_BAR_COMBAT_VALID);
	Bar.tab_count = AC_ACTION_BAR_TAB_COUNT;
	TestTrue(TEXT("spell fields without SPELLS_VALID fail closed"), Reader.ReadActionBar(LastSeq, Read) && !Read.bValid);

	PublishMelee(Bar, 10u, AC_ACTION_BAR_VALID | AC_ACTION_BAR_COMBAT_VALID);
	Bar.tabs[3].selected_spell_id = 0x51u;
	TestTrue(TEXT("a spell tab without SPELLS_VALID fails closed"), Reader.ReadActionBar(LastSeq, Read) && !Read.bValid);

	PublishMelee(Bar, 12u, AC_ACTION_BAR_VALID | AC_ACTION_BAR_COMBAT_VALID);
	Bar.spells[AC_ACTION_BAR_MAX_SPELLS - 1].cooldown_remaining = 1.0f;
	TestTrue(TEXT("a spell entry without SPELLS_VALID fails closed"), Reader.ReadActionBar(LastSeq, Read) && !Read.bValid);

	PublishMelee(Bar, 14u, AC_ACTION_BAR_VALID | AC_ACTION_BAR_COMBAT_VALID | AC_ACTION_BAR_TRUNCATED);
	TestTrue(TEXT("TRUNCATED without SPELLS_VALID fails closed"), Reader.ReadActionBar(LastSeq, Read) && !Read.bValid);

	PublishMelee(Bar, 16u, AC_ACTION_BAR_VALID | AC_ACTION_BAR_COMBAT_VALID);
	Bar.combat_mode = 1u;
	Bar.presentation = AC_ACTION_BAR_PRESENTATION_NONE;
	TestTrue(TEXT("a combat bar in peace without a jump fails closed"), Reader.ReadActionBar(LastSeq, Read) && !Read.bValid);

	PublishMelee(Bar, 18u, AC_ACTION_BAR_VALID);
	Bar.combat_mode = 1u;
	Bar.presentation = AC_ACTION_BAR_PRESENTATION_NONE;
	TestTrue(TEXT("a peace bar with neither part still names the mode"), Reader.ReadActionBar(LastSeq, Read) &&
		Read.bValid && !Read.bCombatValid && !Read.bSpellsValid && Read.CombatMode == 1u);
	return true;
}

#endif
