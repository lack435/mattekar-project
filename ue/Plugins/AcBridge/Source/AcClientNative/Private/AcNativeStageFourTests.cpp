#include "AcNativeSessionWorker.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcNativeStageFourTestAccess.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeCraftChanceTest,
	"Mattekar.NativeCore.Gameplay.CraftChance", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeCraftChanceTest::RunTest(const FString& Parameters)
{
	TUniquePtr<FAcNativeSessionWorker> Worker = FAcNativeRouteTestAccess::MakeWorker();
	FAcNativeRouteTestAccess::SetTargetedUse(*Worker);
	FAcNativeRouteTestAccess::FinishUse(*Worker);
	FAcNativeInventoryResult Use;
	TestTrue(TEXT("UseDone released the use lifecycle"), Worker->TakeInventoryResult(Use));

	constexpr uint32 Player = FAcNativeRouteTestAccess::Player;
	// A two-byte length and the two text bytes '5' and '%'.
	FAcNativeRouteTestAccess::Confirmation(*Worker, {0xF7B0, Player, 1, 0x0274, 5, 40, 0x25350002});
	FAcNativeCraftingPrompt Prompt;
	uint32 Revision = 0;
	TestTrue(TEXT("a chance prompt arriving after UseDone is published"), Worker->CopyCraftingPrompt(Revision, Prompt));
	TestTrue(TEXT("the server prompt has its own identity"), Prompt.bActive && Prompt.ServerContext == 40 && !Prompt.RequestId);
	TestEqual(TEXT("the server chance is kept verbatim with the retail suffix"), Prompt.Text, FString(TEXT("5% Continue?")));
	FAcNativeRouteTestAccess::Confirmation(*Worker, {0xF7B0, Player, 2, 0x0276, 5, 41});
	TestFalse(TEXT("a different context cannot dismiss the prompt"), Worker->CopyCraftingPrompt(Revision, Prompt));
	FAcNativeRouteTestAccess::Confirmation(*Worker, {0xF7B0, Player, 3, 0x0274, 5, 41, 0x25390002});
	FAcNativeRouteTestAccess::Confirmation(*Worker, {0xF7B0, Player, 4, 0x0276, 5, 40});
	TestTrue(TEXT("only the matching prompt is dismissed"), Worker->CopyCraftingPrompt(Revision, Prompt) &&
		Prompt.bActive && Prompt.ServerContext == 41);
	FAcNativeRouteTestAccess::Confirmation(*Worker, {0xF7B0, Player, 5, 0x0276, 5, 41});
	TestTrue(TEXT("the last matching done clears the prompt"), Worker->CopyCraftingPrompt(Revision, Prompt) && !Prompt.bActive);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeDecalPromptTest,
	"Mattekar.NativeCore.Gameplay.DecalPrompt", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeDecalPromptTest::RunTest(const FString& Parameters)
{
	using AcDecal::EResult;
	using Access = FAcNativeRouteTestAccess;
	TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeWorker();
	Access::EnableDecal(*Worker);
	FAcNativeSocialSnapshot Social;
	uint32 Revision = 0;
	constexpr uint32 Player = Access::Player;
	constexpr uint32 Text = 0x3F410002; // "A?"

	Access::Confirmation(*Worker, {0xF7B0, Player, 1, 0x0274, 4, 40, Text}, 10);
	TestTrue(TEXT("The Decal question starts hidden"), Worker->CopySocial(Revision, Social) && !Social.FellowshipInvite.bPending);
	TestEqual(TEXT("A stale token cannot show a prompt"), Access::PresentDecalConfirmation(*Worker, 40, 9), EResult::StaleConfirmation);
	TestFalse(TEXT("A stale token produces no UI update"), Worker->CopySocial(Revision, Social));
	TestEqual(TEXT("The matching fallback releases the prompt"), Access::PresentDecalConfirmation(*Worker, 40, 10), EResult::Succeeded);
	TestTrue(TEXT("The native window receives the pending question"), Worker->CopySocial(Revision, Social) &&
		Social.FellowshipInvite.bPending && Social.FellowshipInvite.Context == 40 && Social.FellowshipInvite.Text == TEXT("A?"));

	Access::Confirmation(*Worker, {0xF7B0, Player, 2, 0x0274, 4, 41, Text}, 11);
	TestTrue(TEXT("The replacement starts hidden"), Worker->CopySocial(Revision, Social) && !Social.FellowshipInvite.bPending);
	Access::Confirmation(*Worker, {0xF7B0, Player, 3, 0x0276, 4, 41}, 12);
	TestEqual(TEXT("A canceled prompt cannot be shown"), Access::PresentDecalConfirmation(*Worker, 41, 11), EResult::StaleConfirmation);
	TestTrue(TEXT("Cancellation leaves the native window clear"), Worker->CopySocial(Revision, Social) && !Social.FellowshipInvite.bPending);

	Access::Confirmation(*Worker, {0xF7B0, Player, 4, 0x0274, 4, 42, Text}, 13);
	TestTrue(TEXT("The replacement begins with a grace period"), Worker->CopySocial(Revision, Social) && !Social.FellowshipInvite.bPending);
	Access::TickDecal(*Worker, 6.0);
	TestTrue(TEXT("A silent sidecar releases the prompt before the server deadline"), Worker->CopySocial(Revision, Social) &&
		Social.FellowshipInvite.bPending && Social.FellowshipInvite.Context == 42);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeServerDialogTest,
	"Mattekar.NativeCore.Gameplay.ServerDialogs", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeServerDialogTest::RunTest(const FString& Parameters)
{
	using Access = FAcNativeRouteTestAccess;
	TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeWorker();
	uint32 Revision = 0;
	FAcNativeServerDialogSnapshot Snapshot;
	constexpr uint32 Player = Access::Player;
	constexpr uint32 Text = 0x3F410002; // "A?"

	Access::SetPhase(*Worker, EAcNativeSessionPhase::Entering);
	Access::IdentifyPlayer(*Worker);
	Access::Popup(*Worker, Player);
	Access::Inbound(*Worker, {0xF7B0, Player, 2, 0x0274, 1, 20, Text});
	Access::Inbound(*Worker, {0xF7B0, Player, 3, 0x0274, 4, 21, Text});
	Access::Inbound(*Worker, {0xF7B0, Player, 4, 0x0274, 5, 22, 0x25350002});
	TestFalse(TEXT("a welcome is retained during entry"), Worker->CopyServerDialogs(Revision, Snapshot));
	Access::SetPhase(*Worker, EAcNativeSessionPhase::InWorld);
	Access::NoHouseReply(*Worker);
	uint32 SocialRevision = 0;
	FAcNativeSocialSnapshot Social;
	TestTrue(TEXT("social invitations received during entry are available in world"),
		Worker->CopySocial(SocialRevision, Social) && Social.AllegianceInvite.bPending &&
		Social.AllegianceInvite.Context == 20 && Social.FellowshipInvite.bPending && Social.FellowshipInvite.Context == 21);
	uint32 CraftingRevision = 0;
	FAcNativeCraftingPrompt Crafting;
	TestTrue(TEXT("a craft chance received during entry is available in world"),
		Worker->CopyCraftingPrompt(CraftingRevision, Crafting) && Crafting.bActive && Crafting.ServerContext == 22);
	TestTrue(TEXT("the welcome publishes in world"), Worker->CopyServerDialogs(Revision, Snapshot));
	TestEqual(TEXT("the popup text survives the inbound decoder"), FString(UTF8_TO_TCHAR(Snapshot.entries[0].text)), TEXT("Hi"));
	Access::Popup(*Worker, Player + 1);
	TestFalse(TEXT("an event addressed to another character is ignored"), Worker->CopyServerDialogs(Revision, Snapshot));

	for (uint32 Type : {2u, 3u, 6u, 7u})
	{
		Access::Confirmation(*Worker, {0xF7B0, Player, Type, 0x0274, Type, 40, Text});
	}
	TestTrue(TEXT("/die is a local command"), Worker->RequestChatCommand(TEXT("/die")) == EAcNativeGameplayResult::Queued);
	Access::PumpGameplay(*Worker);
	for (int32 Index = 0; Index < 8; ++Index)
	{
		Access::Popup(*Worker, Player);
	}
	TestTrue(TEXT("questions and the latest popup publish together"), Worker->CopyServerDialogs(Revision, Snapshot));
	for (uint32 Serial = 2; Serial <= 5; ++Serial)
	{
		const AcServerDialogEntry* Entry = AcServerDialog_FindOpen(Snapshot, Serial);
		if (TestNotNull(TEXT("popups preserve each open server type"), Entry))
		{
			TestEqual(TEXT("retail suffix is specific to the reset and augmentation types"),
				FString(UTF8_TO_TCHAR(Entry->text)), Serial == 5 ? TEXT("A?") : TEXT("A? Continue?"));
		}
	}
	if (const AcServerDialogEntry* Entry = AcServerDialog_FindOpen(Snapshot, 6))
	{
		TestTrue(TEXT("the client question can be declined"), Worker->AnswerServerDialog(Entry->serial, false));
		Access::PumpGameplay(*Worker);
		TestEqual(TEXT("declining /die did not send a GameAction"), Access::LastActionSequence(*Worker), 0u);
	}
	else
	{
		AddError(TEXT("the local question did not survive newer popups"));
	}
	TestTrue(TEXT("declining publishes a close"), Worker->CopyServerDialogs(Revision, Snapshot));
	TestFalse(TEXT("a closed local question rejects another answer"), Worker->AnswerServerDialog(6, true));

	Access::EnableDecal(*Worker);
	Access::Confirmation(*Worker, {0xF7B0, Player, 8, 0x0274, 7, 41, Text}, 100);
	TestTrue(TEXT("a deferred replacement closes the previous context"), Worker->CopyServerDialogs(Revision, Snapshot) &&
		!AcServerDialog_FindOpen(Snapshot, 5));
	const uint32 BeforeReveal = Snapshot.latest_serial;
	Access::Confirmation(*Worker, {0xF7B0, Player, 9, 0x0276, 7, 40});
	TestFalse(TEXT("an older withdrawal leaves the newer context alone"), Worker->CopyServerDialogs(Revision, Snapshot));
	Access::TickDecal(*Worker, 6.0);
	TestTrue(TEXT("an expired Decal grace shows the replacement"), Worker->CopyServerDialogs(Revision, Snapshot) &&
		Snapshot.latest_serial == BeforeReveal + 1);
	const uint32 Replacement = Snapshot.latest_serial;
	TestTrue(TEXT("a valid answer can be queued"), Worker->AnswerServerDialog(Replacement, false));
	Access::Confirmation(*Worker, {0xF7B0, Player, 10, 0x0276, 7, 41});
	Access::PumpGameplay(*Worker);
	TestEqual(TEXT("Done before dispatch invalidates the queued answer"), Access::LastActionSequence(*Worker), 0u);
	TestTrue(TEXT("Done publishes the close"), Worker->CopyServerDialogs(Revision, Snapshot) &&
		!AcServerDialog_FindOpen(Snapshot, Replacement));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeNoticeDeliveryTest,
	"Mattekar.NativeCore.Gameplay.NoticeDelivery", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeNoticeDeliveryTest::RunTest(const FString& Parameters)
{
	using Access = FAcNativeRouteTestAccess;
	TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeWorker();
	Access::SetPhase(*Worker, EAcNativeSessionPhase::InWorld);
	uint32 Revision = 0;
	FAcNativeServerDialogSnapshot Snapshot;
	Access::Inbound(*Worker, {0x0318, 0x69480002});
	TestTrue(TEXT("unwrapped popup alias publishes a notice"), Worker->CopyServerDialogs(Revision, Snapshot));
	TestEqual(TEXT("the alias preserves popup text"), FString(UTF8_TO_TCHAR(Snapshot.entries[0].text)), TEXT("Hi"));
	Access::Inbound(*Worker, {0xF7B0, Access::Player, 1, 0x0318, 0x69480002});
	TestTrue(TEXT("wrapped popup alias publishes a notice"), Worker->CopyServerDialogs(Revision, Snapshot));
	Access::Inbound(*Worker, {0xF7B0, Access::Player + 1, 2, 0x0318, 0x69480002});
	TestFalse(TEXT("another character's popup alias is ignored"), Worker->CopyServerDialogs(Revision, Snapshot));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeLateHouseDialogTest,
	"Mattekar.NativeCore.Gameplay.LateHouseDialog", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeLateHouseDialogTest::RunTest(const FString& Parameters)
{
	using Access = FAcNativeRouteTestAccess;
	TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeWorker();
	Access::SetPhase(*Worker, EAcNativeSessionPhase::InWorld);
	Access::IdentifyPlayer(*Worker);
	uint32 Revision = 0;
	FAcNativeServerDialogSnapshot Snapshot;

	Access::AwaitAbandonHouseReply(*Worker);
	Access::OwnedHouseReply(*Worker);
	TestTrue(TEXT("a current house reply opens its first question"), Worker->CopyServerDialogs(Revision, Snapshot));
	const AcServerDialogEntry* HouseQuestion = AcServerDialog_FindOpen(Snapshot, Snapshot.latest_serial);
	TestTrue(TEXT("the first question refers to the owned house"),
		HouseQuestion && FString(UTF8_TO_TCHAR(HouseQuestion->text)) ==
			TEXT("Do you really want to abandon your house? Any items in the house (on hooks or in storage) will stay with the house, and you will lose access to them."));
	TestTrue(TEXT("the fixture completes the owned property's initial access read"), Access::FinishStartupHouseAccess(*Worker));
	if (HouseQuestion)
	{
		const uint32 BeforeAnswer = Access::LastActionSequence(*Worker);
		TestTrue(TEXT("accepting the first question queues the second"), Worker->AnswerServerDialog(HouseQuestion->serial, true));
		Access::PumpGameplay(*Worker);
		TestTrue(TEXT("the second question publishes"), Worker->CopyServerDialogs(Revision, Snapshot));
		const AcServerDialogEntry* FinalQuestion = AcServerDialog_FindOpen(Snapshot, Snapshot.latest_serial);
		TestTrue(TEXT("the final question uses the stock warning"), FinalQuestion &&
			FString(UTF8_TO_TCHAR(FinalQuestion->text)) ==
				TEXT("Are you absolutely certain you wish to abandon your house? Click yes only if you are sure!"));
		TestTrue(TEXT("the final question can be cancelled"), Worker->AnswerServerDialog(Snapshot.latest_serial, false));
		Access::PumpGameplay(*Worker);
		TestEqual(TEXT("neither first acceptance nor final cancellation abandons the house"),
			Access::LastActionSequence(*Worker), BeforeAnswer);
	}
	Access::AwaitAbandonHouseReply(*Worker);
	TestTrue(TEXT("/die queues a newer local question"), Worker->RequestChatCommand(TEXT("/die")) == EAcNativeGameplayResult::Queued);
	Access::PumpGameplay(*Worker);
	TestTrue(TEXT("the newer question publishes"), Worker->CopyServerDialogs(Revision, Snapshot));
	const uint32 NewerSerial = Snapshot.latest_serial;
	TestTrue(TEXT("the newer question supersedes the first house prompt"), !Worker->AnswerServerDialog(1, false));

	Access::OwnedHouseReply(*Worker);
	TestFalse(TEXT("the late house reply leaves the newer question unchanged"), Worker->CopyServerDialogs(Revision, Snapshot));
	TestTrue(TEXT("the newer question can still be declined"), Worker->AnswerServerDialog(NewerSerial, false));
	Access::PumpGameplay(*Worker);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeLocalCraftDeferredTest,
	"Mattekar.NativeCore.Gameplay.LocalCraftDeferred", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeLocalCraftDeferredTest::RunTest(const FString& Parameters)
{
	TUniquePtr<FAcNativeSessionWorker> Worker = FAcNativeRouteTestAccess::MakeWorker();
	FAcNativeRouteTestAccess::SetLocalCraftWarning(*Worker);
	constexpr uint32 Player = FAcNativeRouteTestAccess::Player;
	FAcNativeRouteTestAccess::Confirmation(*Worker, {0xF7B0, Player, 1, 0x0274, 5, 40, 0x25350002});
	FAcNativeRouteTestAccess::AnswerLocalCraftWarning(*Worker);
	FAcNativeInventoryResult Result;
	TestFalse(TEXT("accepting the local warning waits behind the server chance"), Worker->TakeInventoryResult(Result));
	FAcNativeRouteTestAccess::Confirmation(*Worker, {0xF7B0, Player, 2, 0x0276, 5, 40});
	FAcNativeRouteTestAccess::ResumeCraftUse(*Worker);
	TestTrue(TEXT("the use revalidates its items when the server chance clears"), Worker->TakeInventoryResult(Result));
	TestEqual(TEXT("unavailable items are rejected"), Result.State, static_cast<uint32>(AC_INVENTORY_OPERATION_FAILED));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeSalvageTimeoutTest,
	"Mattekar.NativeCore.Gameplay.LateSalvage", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeSalvageTimeoutTest::RunTest(const FString& Parameters)
{
	TUniquePtr<FAcNativeSessionWorker> Worker = FAcNativeRouteTestAccess::MakeWorker();
	FAcNativeRouteTestAccess::SetSalvageTimeout(*Worker);
	AcCraftingOperationResult Result{};
	TestTrue(TEXT("the UI can show the timeout"), Worker->TakeSalvageResult(Result));
	TestEqual(TEXT("the timeout waits for an uncorrelated late result"), Result.error_code,
		static_cast<uint32>(AC_CRAFTING_ERROR_TIMEOUT));
	const FAcNativeSalvageCommand Retry{8, Worker->CopySalvagePanel().Generation};
	TestTrue(TEXT("a retry cannot take the result slot"), Worker->RequestSalvage(Retry) == EAcNativeGameplayResult::Busy);
	FAcNativeRouteTestAccess::FinishSalvage(*Worker);
	TestTrue(TEXT("the server result settles the original request"), Worker->TakeSalvageResult(Result));
	TestEqual(TEXT("the late response belongs to the original request"), Result.request_id_lo, 7u);
	TestEqual(TEXT("the result does not stamp a wire revision as an inventory generation"),
		Result.observed_inventory_generation_lo, 0u);
	TestTrue(TEXT("a new request can take the slot after settlement"),
		Worker->RequestSalvage(Retry) == EAcNativeGameplayResult::Queued);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeMagicEffectsTest,
	"Mattekar.NativeCore.Gameplay.MagicEffects", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeMagicEffectsTest::RunTest(const FString& Parameters)
{
	using Access = FAcNativeRouteTestAccess;
	TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeWorker();
	Access::SetPhase(*Worker, EAcNativeSessionPhase::InWorld);
	Access::SeedMagicSnapshot(*Worker);
	uint32 Revision = 0;
	FAcNativeSpellbook Snapshot;
	if (!TestTrue(TEXT("the first read publishes the Magic snapshot"), Worker->CopySpellbook(Revision, Snapshot)) ||
		!TestEqual(TEXT("one effect wins the category"), Snapshot.Effects.Num(), 1) ||
		!TestEqual(TEXT("the learned spell and visible effect have definitions"), Snapshot.Spells.Num(), 2))
	{
		return false;
	}
	TestTrue(TEXT("only the learned spell is marked learned"), Snapshot.Spells[0].bLearned && !Snapshot.Spells[1].bLearned);
	const AcMagicEffect& Sustained = Snapshot.Effects[0];
	TestEqual(TEXT("the higher-power sustained record wins"), Sustained.raw_enchantment_id, 0x00020026u);
	TestEqual(TEXT("sustained effect can be harmful"), Sustained.flags,
		static_cast<uint32>(AC_MAGIC_EFFECT_HARMFUL | AC_MAGIC_EFFECT_SOURCE_SUSTAINED));
	TestTrue(TEXT("sustained rows carry no countdown"), Sustained.duration_seconds == 0.0f && Sustained.remaining_seconds == 0.0f);
	TestFalse(TEXT("the same revision does not republish"), Worker->CopySpellbook(Revision, Snapshot));

	Access::Inbound(*Worker, {0xF7B0, Access::Player, 1, 0x02C3, 0x00020026u});
	if (!TestTrue(TEXT("server removal republishes"), Worker->CopySpellbook(Revision, Snapshot)) ||
		!TestEqual(TEXT("the timed row takes over when the winner is removed"), Snapshot.Effects.Num(), 1))
	{
		return false;
	}
	TestEqual(TEXT("an unlearned effect's metadata is dropped with its last row"), Snapshot.Spells.Num(), 1);
	const AcMagicEffect& Timed = Snapshot.Effects[0];
	TestTrue(TEXT("the timed row retains raw ID, source, spell, category and set"), Timed.raw_enchantment_id == 0x00010025u &&
		Timed.source_iid == Access::Player && Timed.spell_id == 37u && Timed.category == 77u && Timed.spell_set_id == 19u);
	TestEqual(TEXT("timed row is helpful"), Timed.flags,
		static_cast<uint32>(AC_MAGIC_EFFECT_HELPFUL | AC_MAGIC_EFFECT_TIMING_VALID));
	TestTrue(TEXT("the login wire offset ages the countdown"), Timed.duration_seconds == 60.0f &&
		Timed.remaining_seconds > 48.0f && Timed.remaining_seconds <= 50.0f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeSocialConfirmationTest,
	"Mattekar.NativeCore.Gameplay.SocialConfirmation", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeSocialConfirmationTest::RunTest(const FString& Parameters)
{
	TUniquePtr<FAcNativeSessionWorker> Worker = FAcNativeRouteTestAccess::MakeWorker();
	constexpr uint32 Player = FAcNativeRouteTestAccess::Player;
	FAcNativeRouteTestAccess::Confirmation(*Worker, {0xF7B0, Player, 1, 0x0274, 1, 19, 0x41410002});
	FAcNativeRouteTestAccess::Confirmation(*Worker, {0xF7B0, Player, 2, 0x0274, 4, 19, 0x42420002});
	FAcNativeSocialSnapshot Snapshot;
	uint32 Revision = 0;
	TestTrue(TEXT("both types can be pending independently"), Worker->CopySocial(Revision, Snapshot) &&
		Snapshot.AllegianceInvite.bPending && Snapshot.FellowshipInvite.bPending);
	FAcNativeRouteTestAccess::Confirmation(*Worker, {0xF7B0, Player, 3, 0x0276, 1, 19});
	TestTrue(TEXT("done requires both type and context"), Worker->CopySocial(Revision, Snapshot) &&
		!Snapshot.AllegianceInvite.bPending && Snapshot.FellowshipInvite.bPending);

	FAcNativeSocialCommand Command;
	TestTrue(TEXT("native chat parses the friend-clear action"), AcParseNativeSocialCommand(TEXT("/friends remove -all"), Command) &&
		Command.Action.Type == AcCore::ESocialActionType::ClearFriends);
	TestTrue(TEXT("a directly typed at command retains the social route"),
		AcParseNativeSocialCommand(TEXT("@friends remove -all"), Command) &&
		Command.Action.Type == AcCore::ESocialActionType::ClearFriends);
	TestFalse(TEXT("an explicit say does not reparse its text as a social command"),
		AcParseNativeSocialCommand(TEXT("/say @friends remove -all"), Command));
	TestTrue(TEXT("the authorization request comes from the normal command path"),
		AcParseNativeSocialCommand(TEXT("/allegiance name set \"Fellowship of Dawn\""), Command) &&
		Command.Action.Type == AcCore::ESocialActionType::SetAllegianceName && Command.Action.Text == "Fellowship of Dawn");
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeDecalChatOfferTest,
	"Mattekar.NativeCore.Gameplay.DecalChatOffer", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeDecalChatOfferTest::RunTest(const FString& Parameters)
{
	using Access = FAcNativeRouteTestAccess;
	TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeWorker();
	Access::OpenGameplay(*Worker);

	// Without a sidecar endpoint the line goes straight to the session.
	TestTrue(TEXT("direct speech is queued"), Worker->RequestChatCommand(TEXT("/say Good day")) == EAcNativeGameplayResult::Queued);
	TestEqual(TEXT("direct speech reaches the session"), Access::GameplayCommandCount(*Worker), 1);

	Access::AttachDecalEndpoint(*Worker);
	TestTrue(TEXT("an offered line counts as accepted"),
		Worker->RequestChatCommand(TEXT("/vt start")) == EAcNativeGameplayResult::Queued);
	TestEqual(TEXT("the line waits for the plugins"), Access::QueuedOffers(*Worker), 1);
	Access::PumpOffers(*Worker, 1.0);
	TestEqual(TEXT("the offer is open"), Access::PendingOffers(*Worker), 1);
	Access::AnswerOffer(*Worker, 1, true, 1.1);
	TestEqual(TEXT("an eaten line is closed"), Access::PendingOffers(*Worker), 0);
	TestEqual(TEXT("an eaten line never reaches the session"), Access::GameplayCommandCount(*Worker), 1);

	Worker->RequestChatCommand(TEXT("@create 7"));
	Access::PumpOffers(*Worker, 2.0);
	TestEqual(TEXT("the server command also waits for its plugin offer"), Access::GameplayCommandCount(*Worker), 1);
	Access::AnswerOffer(*Worker, 2, false, 2.1);
	TestEqual(TEXT("an uneaten server command reaches the session"), Access::GameplayCommandCount(*Worker), 2);

	Worker->RequestChatCommand(TEXT("/say Anyone there"));
	Access::PumpOffers(*Worker, 3.0);
	Access::PumpOffers(*Worker, 3.1);
	TestEqual(TEXT("an offer waits for its answer"), Access::GameplayCommandCount(*Worker), 2);
	Access::PumpOffers(*Worker, 3.5);
	TestEqual(TEXT("an unanswered offer falls back to the session"), Access::GameplayCommandCount(*Worker), 3);
	Access::AnswerOffer(*Worker, 3, true, 3.6);
	TestEqual(TEXT("a late answer changes nothing"), Access::GameplayCommandCount(*Worker), 3);

	// Typed order holds: a later line answered first waits for the earlier one.
	TestEqual(TEXT("ordinary speech precedes the server command"), Access::NextSpeech(*Worker), FString(TEXT("Good day")));
	TestEqual(TEXT("the server command reaches Talk without prefixing it with say"),
		Access::NextSpeech(*Worker), FString(TEXT("@create 7")));
	TestEqual(TEXT("the timed-out offer is speech"), Access::NextSpeech(*Worker), FString(TEXT("Anyone there")));
	Worker->RequestChatCommand(TEXT("/say First"));
	Worker->RequestChatCommand(TEXT("/say Second"));
	Worker->RequestChatCommand(TEXT("/say Third"));
	Access::PumpOffers(*Worker, 4.0);
	Access::AnswerOffer(*Worker, 5, false, 4.1);
	TestEqual(TEXT("an answered line waits behind an open one"), Access::GameplayCommandCount(*Worker), 0);
	Access::PumpOffers(*Worker, 4.4);
	TestEqual(TEXT("lines expiring together keep their order"), Access::NextSpeech(*Worker), FString(TEXT("First")));
	TestEqual(TEXT("second line"), Access::NextSpeech(*Worker), FString(TEXT("Second")));
	TestEqual(TEXT("third line"), Access::NextSpeech(*Worker), FString(TEXT("Third")));

	// #5647: a plugin acting on the line (a VTank mexec cast) answers after the pickup window. The
	// sidecar's acknowledgment holds the line until the answer, so an eaten line never leaks.
	Worker->RequestChatCommand(TEXT("/vt mexec cast"));
	Access::PumpOffers(*Worker, 5.0);
	TestTrue(TEXT("the sidecar acknowledges its open offer"), Access::AcknowledgeOffer(*Worker, 7, 5.1));
	Access::PumpOffers(*Worker, 7.0);
	TestEqual(TEXT("an acknowledged offer outlasts the pickup window"), Access::PendingOffers(*Worker), 1);
	Access::AnswerOffer(*Worker, 7, true, 7.5);
	TestEqual(TEXT("a slow eaten line never reaches the session"), Access::GameplayCommandCount(*Worker), 0);
	TestFalse(TEXT("a closed offer cannot be acknowledged"), Access::AcknowledgeOffer(*Worker, 7, 7.6));
	Worker->RequestChatCommand(TEXT("/say Hung"));
	Access::PumpOffers(*Worker, 8.0);
	Access::AcknowledgeOffer(*Worker, 8, 8.1);
	Access::PumpOffers(*Worker, 8.1 + Access::ChatAnswerSeconds() + 0.1);
	TestEqual(TEXT("a plugin that never answers still releases the line"), Access::NextSpeech(*Worker),
		FString(TEXT("Hung")));

	// A line typed behind one the plugins are still running on is not late: the sidecar takes lines
	// one at a time, so it gets its pickup window once the held line closes.
	Worker->RequestChatCommand(TEXT("/vt mexec slow"));
	Worker->RequestChatCommand(TEXT("/vt stop"));
	Access::PumpOffers(*Worker, 30.0);
	Access::AcknowledgeOffer(*Worker, 9, 30.1);
	Access::PumpOffers(*Worker, 32.0);
	TestEqual(TEXT("a line behind a held one waits"), Access::PendingOffers(*Worker), 2);
	Access::AnswerOffer(*Worker, 9, true, 32.5);
	TestEqual(TEXT("it outlives the held line's answer"), Access::PendingOffers(*Worker), 1);
	TestTrue(TEXT("and the sidecar can still take it"), Access::AcknowledgeOffer(*Worker, 10, 32.6));
	Access::AnswerOffer(*Worker, 10, true, 32.7);
	TestEqual(TEXT("neither eaten line reaches the session"), Access::GameplayCommandCount(*Worker), 0);
	Worker->RequestChatCommand(TEXT("/say Busy"));
	Worker->RequestChatCommand(TEXT("/say Behind"));
	Access::PumpOffers(*Worker, 40.0);
	Access::AcknowledgeOffer(*Worker, 11, 40.1);
	Access::PumpOffers(*Worker, 41.0);
	Access::AnswerOffer(*Worker, 11, false, 41.0);
	Access::PumpOffers(*Worker, 41.2);
	TestEqual(TEXT("a line behind gets a fresh pickup window"), Access::GameplayCommandCount(*Worker), 1);
	Access::PumpOffers(*Worker, 41.5);
	TestEqual(TEXT("and releases once it passes unanswered"), Access::GameplayCommandCount(*Worker), 2);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeTellHistoryTest,
	"Mattekar.NativeCore.Gameplay.TellHistory", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeTellHistoryTest::RunTest(const FString& Parameters)
{
	using Access = FAcNativeRouteTestAccess;
	constexpr uint32 Teller = 0x50001001u;
	constexpr uint32 Other = 0x50001002u;
	TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeWorker();
	Access::EnterChatWorld(*Worker);

	TestTrue(TEXT("empty-history shortcuts are consumed locally"),
		Worker->RequestChatCommand(TEXT("/reply hello")) == EAcNativeGameplayResult::Queued &&
		Worker->RequestChatCommand(TEXT("/retell hello")) == EAcNativeGameplayResult::Queued);
	Worker->RequestChatCommand(TEXT("/reply"));
	Worker->RequestChatCommand(TEXT("/rt"));
	const TArray<FAcNativeGameplayText> Notices = Access::GameplayText(*Worker);
	TestTrue(TEXT("retail feedback distinguishes missing text, teller and named recipient; empty retell is silent"),
		Notices.Num() == 3 && Notices[0].ChatType == 0x1A && Notices[0].bScreen &&
		Notices[0].Text == TEXT("Someone must @tell you first!") &&
		Notices[1].Text == TEXT("You must first provide a name using @tell") &&
		Notices[2].Text == TEXT("You must specify the text you wish to say!"));
	TestEqual(TEXT("nothing is sent for a textless or unresolved shortcut"), Access::GameplayCommandCount(*Worker), 0);

	Worker->RequestChatCommand(TEXT("/tell Other Player, first"));
	TestTrue(TEXT("the ordinary explicit tell is sent by name"),
		Access::NextChatAction(*Worker) == AcCore::EncodeTalkDirectByName(9, "first", "Other Player"));
	Access::ReceiveChat(*Worker, Teller, Access::Player, true);
	Access::ReceiveChat(*Worker, Other, 0, false);
	Access::ReceiveChat(*Worker, Other, Teller, true);
	Access::ReceiveChat(*Worker, Access::Player, Access::Player, true);
	Access::ReceiveChat(*Worker, Other, Access::Player, true, true);
	Worker->RequestChatCommand(TEXT("@RP  answer "));
	Access::ReceiveChat(*Worker, Other, Access::Player, true);
	TestTrue(TEXT("reply uses the previous eligible incoming IID at submit"),
		Access::NextChatAction(*Worker) == AcCore::EncodeTalkDirect(9, "answer", Teller));
	Worker->RequestChatCommand(TEXT("/rt again"));
	TestTrue(TEXT("retell still uses the explicit outgoing name"),
		Access::NextChatAction(*Worker) == AcCore::EncodeTalkDirectByName(9, "again", "Other Player"));

	Access::LeaveChatWorld(*Worker);
	Access::EnterChatWorld(*Worker);
	Worker->RequestChatCommand(TEXT("/r hello"));
	Worker->RequestChatCommand(TEXT("@retell hello"));
	TestEqual(TEXT("recipient history cannot send across sessions"), Access::GameplayCommandCount(*Worker), 0);
	TestEqual(TEXT("both missing-history notices are emitted in the next session"),
		Access::GameplayText(*Worker).Num(), 2);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeGroupChatTest,
	"Mattekar.NativeCore.Gameplay.GroupChat", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeGroupChatTest::RunTest(const FString& Parameters)
{
	using Access = FAcNativeRouteTestAccess;
	TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeWorker();
	Access::EnterChatWorld(*Worker);
	struct FGroupCase
	{
		const TCHAR* Command;
		uint32 Channel;
	};
	const FGroupCase Groups[] = {
		{TEXT("/f hello"), 0x800u}, {TEXT("/p hello"), 0x2000u}, {TEXT("@MONARCH hello"), 0x4000u},
		{TEXT("/c hello"), 0x1000000u}, {TEXT("/vassal hello"), 0x1000u},
	};
	for (const FGroupCase& Group : Groups)
	{
		TestTrue(Group.Command, Worker->RequestChatCommand(Group.Command) == EAcNativeGameplayResult::Queued &&
			Access::NextChatAction(*Worker) == AcCore::EncodeChannelBroadcast(9, Group.Channel, "hello"));
	}
	TestTrue(TEXT("textless group chat is consumed without sending"),
		Worker->RequestChatCommand(TEXT("/fellowship")) == EAcNativeGameplayResult::Queued &&
		Access::GameplayCommandCount(*Worker) == 0);
	Access::ReceiveChatError(*Worker, 0x50Fu);
	Access::ReceiveChatError(*Worker, 0x414u);
	Access::ReceiveChatError(*Worker, 0x423u);
	Access::ReceiveGroupChat(*Worker, 0x800u, true);
	Access::ReceiveGroupChat(*Worker, 0x2000u, false);
	Access::ReceiveGroupChat(*Worker, 0x2000000u, false);
	Access::ReceiveGroupChat(*Worker, 0x2000000u, true);
	Access::ReceiveGroupChat(*Worker, 0x4000000u, false);
	const TArray<FAcNativeGameplayText> Lines = Access::GameplayText(*Worker);
	if (!TestEqual(TEXT("UI lines come from local prompts and server events"), Lines.Num(), 9))
	{
		return false;
	}
	TestTrue(TEXT("a channel without its own presentation reaches the chat (#5915)"),
		Lines[8].Text == TEXT("B says on the FellowBroadcast channel, \"A\"") && Lines[8].ChatType == 0x08);
	TestTrue(TEXT("empty and server refusals use transient notice presentation"),
		Lines[0].Text == TEXT("You must specify the text you wish to broadcast!") &&
		Lines[1].Text == TEXT("You do not belong to a Fellowship.") &&
		Lines[2].Text == TEXT("You are not in an allegiance!") &&
		Lines[3].Text == TEXT("You can't use that channel.") && Lines[3].ChatType == 0x1A && Lines[3].bScreen);
	TestTrue(TEXT("fellowship reflects an empty-name server echo"),
		Lines[4].Text == TEXT("[Fellowship] You say, \"A\"") && Lines[4].ChatType == 0x13 &&
		Lines[4].SpeakerStart == INDEX_NONE);
	TestTrue(TEXT("patron receives the vassal as a name-only speaker"),
		Lines[5].Text == TEXT("Your vassal B says to you, \"A\"") && Lines[5].ChatType == 0x0A &&
		Lines[5].SpeakerStart == 12 && Lines[5].SpeakerName == TEXT("B") && Lines[5].SpeakerId == 0);
	TestTrue(TEXT("legacy allegiance receipt links the name and uses the Social category"),
		Lines[6].Text == TEXT("[Allegiance Broadcast] B says, \"A\"") && Lines[6].ChatType == 0x0A &&
		Lines[6].SpeakerStart == 23 && Lines[6].SpeakerName == TEXT("B") && Lines[6].SpeakerId == 0 &&
		Lines[6].bChannelBroadcast && !Lines[6].bSpeech);
	TestTrue(TEXT("legacy allegiance echo displays as a single Social line without a link"),
		Lines[7].Text == TEXT("[Allegiance Broadcast] You say, \"A\"") && Lines[7].ChatType == 0x0A &&
		Lines[7].SpeakerStart == INDEX_NONE && Lines[7].bChannelBroadcast && !Lines[7].bSpeech);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeDecalChatTextTest,
	"Mattekar.NativeCore.Gameplay.DecalChatText", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeDecalChatTextTest::RunTest(const FString& Parameters)
{
	using Access = FAcNativeRouteTestAccess;
	using AcDecal::EResult;
	TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeWorker();
	Access::OpenGameplay(*Worker);

	// A plugin's batch: each LF-separated line is one local system line in the plugin's color.
	TestTrue(TEXT("plugin text is shown"),
		Access::ShowDecalText(*Worker, 0x05, 0, TEXT("[VTank] Help:\n  /vt start\r\n\n  /vt stop")) == EResult::Succeeded);
	const TArray<FAcNativeGameplayText> Text = Access::GameplayText(*Worker);
	if (TestEqual(TEXT("blank lines are dropped"), Text.Num(), 3))
	{
		TestEqual(TEXT("first line"), Text[0].Text, FString(TEXT("[VTank] Help:")));
		TestEqual(TEXT("indentation is kept and the CR is trimmed"), Text[1].Text, FString(TEXT("  /vt start")));
		TestEqual(TEXT("the plugin's color is the chat type"), Text[2].ChatType, 0x05u);
		TestFalse(TEXT("plugin text is not speech"), Text[2].bSpeech);
		TestFalse(TEXT("chat text is not a screen notice"), Text[2].bScreen);
	}
	TestEqual(TEXT("plugin text never reaches the server"), Access::GameplayCommandCount(*Worker), 0);

	TestTrue(TEXT("status text is shown"),
		Access::ShowDecalText(*Worker, 0, AcDecal::ChatTextStatus, TEXT("Looting")) == EResult::Succeeded);
	const TArray<FAcNativeGameplayText> WithStatus = Access::GameplayText(*Worker);
	TestTrue(TEXT("status text is a transient screen notice"),
		WithStatus.Num() == 4 && WithStatus[3].ChatType == 0x1Au && WithStatus[3].bScreen);
	TestTrue(TEXT("empty text is refused"), Access::ShowDecalText(*Worker, 0, 0, TEXT("")) == EResult::InvalidArgument);
	TestTrue(TEXT("unknown flags are refused"), Access::ShowDecalText(*Worker, 0, 2, TEXT("x")) == EResult::InvalidArgument);

	// A chat link's click (#5489) goes to the sidecar only with one attached, written by the transport thread.
	TestFalse(TEXT("no sidecar, no link click"), Worker->RequestChatLinkClick(7, TEXT("vt3:setalinco")));
#if PLATFORM_WINDOWS
	if (TestTrue(TEXT("a sidecar channel opens"), Access::OpenDecal(*Worker)))
	{
		const uint32 Before = Access::ProbeRing(*Worker);
		TestTrue(TEXT("with one, the click is queued"), Worker->RequestChatLinkClick(7, TEXT("vt3:setalinco")));
		TestFalse(TEXT("an empty link text is refused"), Worker->RequestChatLinkClick(7, FString()));
		Access::SendChatLinkClicks(*Worker);
		TestEqual(TEXT("and written to the ring once"), Access::ProbeRing(*Worker), Before + 2u);
		Access::SendChatLinkClicks(*Worker);
		TestEqual(TEXT("never twice"), Access::ProbeRing(*Worker), Before + 3u);

		// A plugin's command line no plugin ate (InvokeChatParser): handled as typed, not offered to the plugins again.
		const int32 Commands = Access::GameplayCommandCount(*Worker);
		TestTrue(TEXT("a plugin's command line is handled"),
			Access::RunDecalCommand(*Worker, TEXT(" /myquests ")) == EResult::Succeeded);
		TestEqual(TEXT("as a typed line"), Access::GameplayCommandCount(*Worker), Commands + 1);
		TestEqual(TEXT("never offered to the plugins again"), Access::QueuedOffers(*Worker), 0);
	}
#endif

#if PLATFORM_WINDOWS
	// The channel carries the line after the request header in the same pipe message.
	FAcNativeDecalChannel Channel;
	if (!TestTrue(TEXT("the channel opens"), Channel.Open()))
	{
		return false;
	}
	const FString PipeName = FString(AcDecal::ActionsPrefix) + Channel.GetEndpoint();
	const auto SendMessage = [&PipeName](AcDecal::EAction Action, const TCHAR* Line, int32 ExtraBytes)
	{
		HANDLE Client = CreateFileW(*PipeName, GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
		if (Client == INVALID_HANDLE_VALUE)
		{
			return static_cast<HANDLE>(nullptr);
		}
		AcDecal::FRequest Request{AcDecal::ActionVersion, 7, Access::Player, Action, 0x05};
		Request.DeadlineMilliseconds = GetTickCount64() + 1000;
		TArray<uint8> Message;
		Message.Append(reinterpret_cast<const uint8*>(&Request), sizeof(Request));
		Message.Append(reinterpret_cast<const uint8*>(Line), FCString::Strlen(Line) * 2 + ExtraBytes);
		DWORD Written = 0;
		WriteFile(Client, Message.GetData(), Message.Num(), &Written, nullptr);
		return Client;
	};
	AcDecal::FRequest Received{};
	uint64 Ticket = 0;
	HANDLE Client = SendMessage(AcDecal::EAction::ChatText, TEXT("Hello from a plugin"), 0);
	TestTrue(TEXT("a ChatText message is received"), Client && Channel.Receive(Received, Ticket));
	TestTrue(TEXT("its request is intact"), Received.Action == AcDecal::EAction::ChatText && Received.First == 0x05u);
	TestEqual(TEXT("its line follows the request"), Channel.GetRequestText(), FString(TEXT("Hello from a plugin")));
	Channel.Reply(Ticket, EResult::Succeeded);
	if (Client)
	{
		CloseHandle(Client);
	}
	Channel.Receive(Received, Ticket); // Notices the closed client and drops the connection.
	Channel.Receive(Received, Ticket); // Listens for the next client.
	Client = SendMessage(AcDecal::EAction::SelectItem, TEXT("x"), 0);
	TestTrue(TEXT("a second client connects"), Client != nullptr);
	TestFalse(TEXT("text after any other request is refused"), Channel.Receive(Received, Ticket));
	if (Client)
	{
		CloseHandle(Client);
	}
	Channel.Close();
#endif
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeBurdenRefreshTest,
	"Mattekar.NativeCore.Gameplay.Inventory.BurdenRefresh",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeBurdenRefreshTest::RunTest(const FString& Parameters)
{
	// #5707: a Strength change alone moves the carrying capacity, so the inventory republishes without an
	// inventory change.
	using Access = FAcNativeRouteTestAccess;
	constexpr uint32 Player = Access::Player;
	TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeWorker();
	Access::IdentifyPlayer(*Worker);
	Access::SetPhase(*Worker, EAcNativeSessionPhase::InWorld);
	// A PlayerDescription with int 5 (the load, 2000) and Strength alone: initial level 100, no ranks.
	Access::Inbound(*Worker, {0xF7B0, Player, 1, 0x13, 0x01, 1, 1u | (8u << 16), 5, 2000, 0x001, Player, 0x01,
		0, 100, 0, 0, 0, 0, 0, 0});
	TUniquePtr<AcInventorySnapshot> Snapshot = MakeUnique<AcInventorySnapshot>();
	uint32 Revision = 0;
	if (!TestTrue(TEXT("the inventory publishes"), Worker->CopyInventory(Revision, *Snapshot)))
	{
		return false;
	}
	TestEqual(TEXT("the capacity is Strength x 150"), Snapshot->header.maximum_burden, 15000u);
	TestFalse(TEXT("nothing new to publish"), Worker->CopyInventory(Revision, *Snapshot));

	// A private Strength update (0x02E3): timestamp, attribute 1, then ranks, initial level and experience.
	TArray<uint8> Update;
	const auto Put = [&Update](uint32 Word) { Update.Append(reinterpret_cast<const uint8*>(&Word), sizeof(Word)); };
	Put(0x02E3);
	Update.Add(2);
	Put(1);
	Put(0);
	Put(120);
	Put(0);
	Access::InboundBytes(*Worker, Update);
	TestTrue(TEXT("a Strength change republishes"), Worker->CopyInventory(Revision, *Snapshot));
	TestEqual(TEXT("with the new capacity"), Snapshot->header.maximum_burden, 18000u);
	TestEqual(TEXT("and the same load"), Snapshot->header.current_burden, 2000u);

	Access::InboundBytes(*Worker, Update);
	TestFalse(TEXT("the same Strength again publishes nothing"), Worker->CopyInventory(Revision, *Snapshot));
	return true;
}

#endif
