#include "AcSettingsWidget.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcBridgeInputWriter.h"
#include "AcBridgeReader.h"
#include "AcPlayerOptionCatalog.h"
#include "AcSettingsModel.h"
#include "Kit/AcUiCheckBox.h"
#include "MattekarSettingsSubsystem.h"

#include "Blueprint/WidgetTree.h"
#include "Engine/GameInstance.h"
#include "HAL/UnrealMemory.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

#include "AcBridgeInputWriterTestAccess.h"
#include "AcBridgeReaderTestAccess.h"
#include "AcHudLayoutTestViewport.h"
#include "AcSettingsWidgetTestAccess.h"

// #2398: retail's Vivid Targeting Indicator (player option 14) on the Settings Gameplay page, read from and
// written to the client's option through the same snapshot and mailbox as every other player option.

namespace AcSettingsVividTargetingTests
{
	static const FName OptionId(TEXT("gameplay.vivid_targeting_indicator"));
	constexpr uint32 BridgeEpoch = 7u;
	constexpr uint32 PlayerEpoch = 3u;
	constexpr uint32 PlayerIid = 0x50000016u;
	constexpr uint64 Generation = 11u;

	static uint64 SupportedBits()
	{
		return (static_cast<uint64>(AC_PLAYER_OPTION_SUPPORTED_HI) << 32) | AC_PLAYER_OPTION_SUPPORTED_LO;
	}

	static uint64 OptionBit()
	{
		return uint64{1} << AC_PLAYER_OPTION_VIVID_TARGETING_INDICATOR;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSettingsVividTargetingRowTest,
	"Mattekar.UI.Settings.Gameplay.VividTargetingIndicatorRow",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

/**
 * The Gameplay page has the row under retail's name, checked as the client's option is (On is retail's default),
 * following a new snapshot, and a click makes it a pending change for Apply.
 */
bool FAcSettingsVividTargetingRowTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcSettingsVividTargetingTests;
	const FAcPlayerOptionDefinition* Definition = AcPlayerOptionCatalog::Find(OptionId);
	if (!TestNotNull(TEXT("the catalog has the option"), Definition))
	{
		return false;
	}
	TestEqual(TEXT("it is option 14"), Definition->NativeOptionId,
		static_cast<uint32>(AC_PLAYER_OPTION_VIVID_TARGETING_INDICATOR));
	TestEqual(TEXT("under retail's name"), Definition->DisplayName.ToString(),
		FString(TEXT("Vivid Targeting Indicator")));
	TestFalse(TEXT("on is on: no inverted polarity"), Definition->bInvertNativeValue);

	FHudLayoutTestViewport Viewport;
	UAcSettingsWidget* Widget = CreateWidget<UAcSettingsWidget>(Viewport.World, UAcSettingsWidget::StaticClass());
	if (!TestNotNull(TEXT("the Settings shell is built"), Widget))
	{
		return false;
	}
	FAcSettingsWidgetTestAccess::Initialize(*Widget);
	UGameInstance* GameInstance = NewObject<UGameInstance>();
	UMattekarSettingsSubsystem* Settings = NewObject<UMattekarSettingsSubsystem>(GameInstance);
	UAcSettingsModel* Model = NewObject<UAcSettingsModel>(Settings);
	Model->SetCommitted(FMattekarLocalSettingsValues{});
	FAcSettingsWidgetTestAccess::SetSubsystemModel(*Settings, Model);
	Widget->SetSettingsSubsystem(Settings);
	ON_SCOPE_EXIT
	{
		FAcSettingsWidgetTestAccess::SetSubsystemModel(*Settings, nullptr);
		Widget->SetSettingsSubsystem(nullptr);
	};

	// The client reports the option on (its default).
	Model->SetGameplaySnapshot(BridgeEpoch, PlayerEpoch, PlayerIid, Generation, SupportedBits(), OptionBit(),
		OptionBit());
	Widget->ShowSettings(false, TEXT("Gameplay"));
	UAcUiCheckBox* Check = Cast<UAcUiCheckBox>(
		Widget->WidgetTree->FindWidget(TEXT("gameplay_vivid_targeting_indicatorCheck")));
	if (!TestNotNull(TEXT("the Gameplay page has the row's check box"), Check))
	{
		return false;
	}
	TestTrue(TEXT("checked while the client's option is on"), Check->IsChecked());

	// The option read off by the client (a relog, another session): the row follows.
	Model->SetGameplaySnapshot(BridgeEpoch, PlayerEpoch, PlayerIid, Generation + 1u, SupportedBits(), 0u,
		OptionBit());
	TestFalse(TEXT("cleared once the client's option reads off"), Check->IsChecked());

	// A click turns it on as a draft: changed, waiting for Apply.
	Check->SetIsChecked(true);
	Check->OnCheckStateChanged.Broadcast(true);
	bool bDraft = false;
	TestTrue(TEXT("the click sets the draft"), Model->GetGameplayDraftValue(OptionId, bDraft) && bDraft);
	TestTrue(TEXT("and Apply has it to send"), Model->GetChangedGameplayOptions().Contains(OptionId));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSettingsVividTargetingBridgeTest,
	"Mattekar.Bridge.PlayerOptions.VividTargetingIndicatorReadAndWrite",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

/**
 * The bridge path: a snapshot publishing the allowlist with option 14 reads back with its value, and a request to
 * change option 14 is published into the mailbox as the Settings domain submits it.
 */
bool FAcSettingsVividTargetingBridgeTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcSettingsVividTargetingTests;
#if PLATFORM_WINDOWS
	AcBridgeShared* Shared = static_cast<AcBridgeShared*>(FMemory::Malloc(sizeof(AcBridgeShared)));
	FMemory::Memzero(Shared, sizeof(AcBridgeShared));
	ON_SCOPE_EXIT { FMemory::Free(Shared); };
	Shared->control.magic = AC_BRIDGE_MAGIC;
	Shared->control.version = AC_BRIDGE_PROTOCOL_VERSION;
	AcPlayerOptionSnapshot& Snapshot = Shared->player_option_extension.snapshot;
	Snapshot.schema = AC_PLAYER_OPTION_SCHEMA;
	Snapshot.byte_size = sizeof(AcPlayerOptionSnapshot);
	Snapshot.flags = AC_PLAYER_OPTION_SNAPSHOT_VALID | AC_PLAYER_OPTION_SNAPSHOT_COMPLETE;
	Snapshot.bridge_epoch = BridgeEpoch;
	Snapshot.player_epoch = PlayerEpoch;
	Snapshot.player_iid = PlayerIid;
	Snapshot.generation_lo = static_cast<uint32>(Generation);
	Snapshot.supported_lo = AC_PLAYER_OPTION_SUPPORTED_LO;
	Snapshot.supported_hi = AC_PLAYER_OPTION_SUPPORTED_HI;
	Snapshot.values_lo = static_cast<uint32>(OptionBit());
	Snapshot.defaults_lo = static_cast<uint32>(OptionBit());
	Snapshot.seq = 2u;

	FAcBridgeReader Reader;
	FAcBridgeReaderTestAccess::Attach(Reader, Shared);
	ON_SCOPE_EXIT { FAcBridgeReaderTestAccess::Detach(Reader); };
	uint32 LastSeq = 0u;
	FAcPlayerOptionState State;
	bool bRejected = false;
	TestTrue(TEXT("the snapshot reads"), Reader.ReadPlayerOptions(LastSeq, State, &bRejected));
	TestFalse(TEXT("and is not rejected"), bRejected);
	TestTrue(TEXT("option 14 is writable"), (State.SupportedBits & OptionBit()) != 0u);
	TestTrue(TEXT("and reads on"), (State.ValueBits & OptionBit()) != 0u);

	FAcBridgeInputWriter Writer;
	if (!TestTrue(TEXT("the writer is attached"), FAcBridgeInputWriterTestAccess::Attach(Writer, Shared)))
	{
		FAcBridgeInputWriterTestAccess::Detach(Writer);
		return false;
	}
	ON_SCOPE_EXIT { FAcBridgeInputWriterTestAccess::Detach(Writer); };
	const FAcPlayerOptionDefinition* Definition = AcPlayerOptionCatalog::Find(OptionId);
	if (!TestNotNull(TEXT("the catalog has the option"), Definition))
	{
		return false;
	}
	FAcPlayerOptionRequest Request;
	Request.RequestId = 0x1234u;
	Request.BridgeEpoch = State.BridgeEpoch;
	Request.PlayerEpoch = State.PlayerEpoch;
	Request.PlayerIid = State.PlayerIid;
	Request.ExpectedGeneration = State.Generation;
	Request.OptionId = Definition->NativeOptionId;
	Request.bDesiredValue = AcPlayerOptionCatalog::ToNativeValue(*Definition, false);
	// An option off the allowlist still is not, against the same snapshot.
	FAcPlayerOptionRequest Unlisted = Request;
	Unlisted.OptionId = 49u;
	uint32 UnlistedSeq = 0u;
	TestFalse(TEXT("an option off the allowlist is refused"), Writer.SubmitPlayerOption(Unlisted, UnlistedSeq));
	TestEqual(TEXT("and publishes nothing"), Shared->player_option_extension.mailbox.publish_seq, 0u);

	uint32 RequestSeq = 0u;
	TestTrue(TEXT("turning it off is submitted"), Writer.SubmitPlayerOption(Request, RequestSeq));
	const AcPlayerOptionMailbox& Mailbox = Shared->player_option_extension.mailbox;
	TestEqual(TEXT("the mailbox names option 14"), Mailbox.option_id,
		static_cast<uint32>(AC_PLAYER_OPTION_VIVID_TARGETING_INDICATOR));
	TestEqual(TEXT("asking for off"), Mailbox.desired_value, 0u);
	TestTrue(TEXT("published under a new sequence"), RequestSeq != 0u && Mailbox.publish_seq == RequestSeq);
	TestEqual(TEXT("against the snapshot it read"), Mailbox.expected_generation_lo, static_cast<uint32>(Generation));
#else
	AddWarning(TEXT("The bridge is Windows-only"));
#endif
	return true;
}

#endif
