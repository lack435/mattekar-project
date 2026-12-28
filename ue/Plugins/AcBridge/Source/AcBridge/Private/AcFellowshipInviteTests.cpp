#include "AcSocialRequestWidget.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcNotificationsDomain.h"
#include "AcPlayerActions.h"
#include "AcSocialDomain.h"
#include "AcSocialModel.h"
#include "AcSocialWidget.h"
#include "AcUiPanelRegistry.h"
#include "AcUiWindowManager.h"
#include "Kit/AcUiButton.h"

#include "Blueprint/WidgetTree.h"
#include "Components/TextBlock.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

#include "AcHudLayoutTestViewport.h"
#include "AcUiModelTestAccess.h"

THIRD_PARTY_INCLUDES_START
#include "ac_bridge_protocol.h"
THIRD_PARTY_INCLUDES_END

// #2414: a fellowship invitation's lifecycle and its HUD prompt. The prompt closes when the invitation is
// answered, when the player is in a fellowship by any path, or when it expires (the bridge stops publishing
// it); a stale answer says why it went nowhere; and the HUD prompt shows only while the Social window is
// closed, answering through the same path as Social's plate. The domain runs without a bridge: requests go
// to a recorder, and the bridge's snapshots and results come through the test access.

namespace AcFellowshipInviteTests
{
	constexpr uint32 PlayerIid = 0x50000001u;
	constexpr uint32 LeaderIid = 0x50000013u;
	/** The context FAcUiModelTestAccess::SetSocialFellowship gives an invitation. */
	constexpr uint32 InviteContext = 0x51u;

	/** The Social domain, the requests it sent, the centre-screen lines, and the surfaces a test presents. */
	struct FInviteFixture
	{
		FHudLayoutTestViewport Viewport;
		UAcUiWindowManager* WindowManager = NewObject<UAcUiWindowManager>();
		UAcSocialDomain* Domain = FAcUiModelTestAccess::MakeSocialDomain();
		UAcNotificationsDomain* Notifications = NewObject<UAcNotificationsDomain>();
		UAcSocialRequestWidget* Prompt = nullptr;
		UAcSocialWidget* Social = nullptr;
		TArray<FAcSocialOperationRequest> Sent;

		/** Present the HUD prompt, and Social (closed) when bWithSocial. */
		explicit FInviteFixture(bool bWithSocial)
		{
			Prompt = CreateWidget<UAcSocialRequestWidget>(Viewport.World, UAcSocialRequestWidget::StaticClass());
			WindowManager->Present(Prompt);
			Prompt->SetSocialDomain(Domain);
			if (bWithSocial)
			{
				Social = CreateWidget<UAcSocialWidget>(Viewport.World, UAcSocialWidget::StaticClass());
				WindowManager->Present(Social);
				Social->SetSocialDomain(Domain);
				Social->SetSocialOpen(false);
			}
			FAcUiModelTestAccess::SetSocialSurfaces(*Domain, Social, Prompt, Notifications,
				[this](const FAcSocialOperationRequest& Request)
				{
					Sent.Add(Request);
					return true;
				});
		}

		~FInviteFixture()
		{
			if (Social)
			{
				Social->RemoveFromParent();
			}
			Prompt->RemoveFromParent();
		}

		UAcSocialModel& Model() const { return *Domain->GetModel(); }

		/** A snapshot: in Fellowship (empty: none), with an invitation from Inviter (empty: none). */
		void Snapshot(const FString& Fellowship, const FString& Inviter) const
		{
			TArray<FAcFellowshipMemberValue> Members;
			if (!Fellowship.IsEmpty())
			{
				FAcFellowshipMemberValue Leader;
				Leader.ObjectId = LeaderIid;
				Leader.Name = TEXT("+Retwo");
				Leader.bLeader = true;
				FAcFellowshipMemberValue Self;
				Self.ObjectId = PlayerIid;
				Self.Name = TEXT("+Rethree");
				Members = {Leader, Self};
			}
			FAcUiModelTestAccess::SetSocialFellowship(Model(), PlayerIid, Fellowship.IsEmpty() ? 0u : LeaderIid,
				Fellowship, MoveTemp(Members), Inviter);
			FAcUiModelTestAccess::RefreshSocialInvitePrompt(*Domain);
		}

		/** The bridge's answer to the request in flight. */
		void Finish(uint32 TerminalState, uint32 ErrorCode) const
		{
			const FAcSocialOperationRequest& Last = Sent.Last();
			FAcUiModelTestAccess::FinishSocialOperation(*Domain, Last.Operation, Last.Value, TerminalState, ErrorCode);
		}

		bool SocialPlateShows() const
		{
			const UWidget* Plate = Social ? Social->WidgetTree->FindWidget(TEXT("SocialFellowshipInvite")) : nullptr;
			return Plate && Plate->IsVisible();
		}

		FString NewestLine() const
		{
			const TArray<FAcNotificationLine>& Lines = Notifications->GetStack().GetLines();
			return Lines.IsEmpty() ? FString() : Lines[0].Text.ToString();
		}

		int32 LineCount() const { return Notifications->GetStack().GetLines().Num(); }
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcFellowshipInviteHudPromptTest,
	"Mattekar.UI.Social.Invite.HudPromptShowsAndAnswers",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcFellowshipInviteHudPromptTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcFellowshipInviteTests;
	FInviteFixture Fixture(false);
	UAcSocialRequestWidget& Prompt = *Fixture.Prompt;
	if (!TestTrue(TEXT("the prompt's controls are built"),
		Prompt.GetAcceptButton() && Prompt.GetDeclineButton() && Prompt.GetInviteText()))
	{
		return false;
	}
	const FAcUiPanelDescriptor* Descriptor = AcUiPanels::FindDescriptor(Prompt.GetHudPanelId());
	TestTrue(TEXT("it is a registered HUD surface above every window, never placed"), Descriptor &&
		Descriptor->Tier == EAcUiTier::Hud && Descriptor->DefaultZone == EAcUiZone::Notifications &&
		!Prompt.TakesHudLayout());
	TestEqual(TEXT("its name is a player's word"), AcUiPanels::GetDisplayName(Prompt.GetHudPanelId()).ToString(),
		FString(TEXT("Fellowship Invitation")));

	Fixture.Snapshot(FString(), FString());
	TestFalse(TEXT("no invitation, no prompt"), Prompt.IsShowingInvite() || Prompt.IsVisible());

	Fixture.Snapshot(FString(), TEXT("+Retwo"));
	TestTrue(TEXT("an invitation with Social closed shows on the HUD"), Prompt.IsShowingInvite() && Prompt.IsVisible());
	TestEqual(TEXT("in the game's terms, naming the inviter"), Prompt.GetInviteText()->GetText().ToString(),
		FString(TEXT("+Retwo has invited you to join their fellowship. Do you accept?")));
	TestTrue(TEXT("it takes no keyboard"), !Fixture.WindowManager->GetKeyboardClaimOwner());
	TestTrue(TEXT("its plate holds the pointer from the world (a click answers, never reaches the world)"),
		Prompt.IsPointerBlockerRegisteredForTesting());

	Prompt.GetAcceptButton()->OnClicked.Broadcast();
	if (!TestEqual(TEXT("Accept sent one answer"), Fixture.Sent.Num(), 1))
	{
		return false;
	}
	TestTrue(TEXT("it accepts the pending invitation, by its context"),
		Fixture.Sent[0].Operation == AC_SOCIAL_OPERATION_RESPOND_FELLOWSHIP_INVITE && Fixture.Sent[0].Value == 1u &&
		Fixture.Sent[0].InviteContext == InviteContext);
	// The bridge clears the invitation as it sends the answer; the server then adds the player.
	Fixture.Snapshot(FString(), FString());
	TestFalse(TEXT("answered: the prompt closes"), Prompt.IsShowingInvite() || Prompt.IsVisible());
	TestFalse(TEXT("and lets the pointer go"), Prompt.IsPointerBlockerRegisteredForTesting());
	Fixture.Finish(AC_SOCIAL_TERMINAL_SUCCEEDED, AC_SOCIAL_ERROR_NONE);
	Fixture.Snapshot(TEXT("Test"), FString());
	TestFalse(TEXT("joined: still closed"), Prompt.IsShowingInvite());
	TestEqual(TEXT("success says nothing centre-screen (the game says it)"), Fixture.LineCount(), 0);

	// Out of the fellowship, a second invitation, declined.
	Fixture.Snapshot(FString(), TEXT("+Retwo"));
	TestTrue(TEXT("a second invitation shows"), Prompt.IsShowingInvite());
	Prompt.GetDeclineButton()->OnClicked.Broadcast();
	TestTrue(TEXT("Decline sends the answer no"), Fixture.Sent.Num() == 2 && Fixture.Sent[1].Value == 0u &&
		Fixture.Sent[1].InviteContext == InviteContext);
	Fixture.Snapshot(FString(), FString());
	Fixture.Finish(AC_SOCIAL_TERMINAL_SUCCEEDED, AC_SOCIAL_ERROR_NONE);
	TestFalse(TEXT("declined: the prompt closes"), Prompt.IsShowingInvite());

	// Unanswered, the server expires it (ConfirmationDone) or the bridge's fallback does: the record goes.
	Fixture.Snapshot(FString(), TEXT("+Retwo"));
	TestTrue(TEXT("a third invitation shows"), Prompt.IsShowingInvite());
	Fixture.Snapshot(FString(), FString());
	TestFalse(TEXT("expired: the prompt closes"), Prompt.IsShowingInvite());
	TestEqual(TEXT("and nothing was sent for it"), Fixture.Sent.Num(), 2);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcFellowshipInviteJoinedElsewhereTest,
	"Mattekar.UI.Social.Invite.JoinedElsewhereClosesIt",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcFellowshipInviteJoinedElsewhereTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcFellowshipInviteTests;
	// Review 25's state: in the fellowship, with the bridge's record of the invitation still standing.
	FInviteFixture Fixture(true);
	Fixture.Snapshot(FString(), TEXT("+Retwo"));
	TestTrue(TEXT("an invitation is pending"), Fixture.Model().HasPendingFellowshipInvite() &&
		Fixture.Prompt->IsShowingInvite());
	Fixture.Snapshot(TEXT("Test"), TEXT("+Retwo"));
	TestFalse(TEXT("in a fellowship there is no invitation to answer"), Fixture.Model().HasPendingFellowshipInvite());
	TestFalse(TEXT("the HUD prompt closes"), Fixture.Prompt->IsShowingInvite());
	Fixture.Social->SetSocialOpen(true);
	TestFalse(TEXT("and Social shows no plate"), Fixture.SocialPlateShows());
	Fixture.Social->SetSocialOpen(false);

	// An answer from a surface that still showed it (a click in the same frame) says why it went nowhere.
	TestFalse(TEXT("nothing to answer"), Fixture.Domain->AnswerFellowshipInvite(true));
	TestEqual(TEXT("nothing sent"), Fixture.Sent.Num(), 0);
	TestEqual(TEXT("with Social closed, it says so centre-screen"), Fixture.NewestLine(),
		FString(TEXT("That invitation is no longer open.")));
	Fixture.Social->SetSocialOpen(true);
	const int32 Lines = Fixture.LineCount();
	TestFalse(TEXT("again, with Social open"), Fixture.Domain->AnswerFellowshipInvite(false));
	TestEqual(TEXT("on Social's status line"), Fixture.Model().GetStatusMessage(),
		FString(TEXT("That invitation is no longer open.")));
	TestEqual(TEXT("and not centre-screen too"), Fixture.LineCount(), Lines);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcFellowshipInviteStaleAnswerTest,
	"Mattekar.UI.Social.Invite.StaleAnswerSaysWhy",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcFellowshipInviteStaleAnswerTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcFellowshipInviteTests;
	FInviteFixture Fixture(true);
	Fixture.Snapshot(FString(), TEXT("+Retwo"));
	Fixture.Prompt->GetAcceptButton()->OnClicked.Broadcast();
	if (!TestEqual(TEXT("the answer went"), Fixture.Sent.Num(), 1))
	{
		return false;
	}
	// The bridge found no invitation to answer (expired or answered elsewhere first).
	Fixture.Finish(AC_SOCIAL_TERMINAL_REJECTED, AC_SOCIAL_ERROR_INELIGIBLE);
	TestEqual(TEXT("Social closed: why, centre-screen"), Fixture.NewestLine(),
		FString(TEXT("That invitation is no longer open.")));
	TestEqual(TEXT("and on the status line Social opens to"), Fixture.Model().GetStatusMessage(),
		FString(TEXT("That invitation is no longer open.")));

	// Accepted, but the fellowship never took the player in before the bridge gave up.
	Fixture.Snapshot(FString(), TEXT("+Retwo"));
	Fixture.Social->SetSocialOpen(true);
	FAcUiModelTestAccess::RefreshSocialInvitePrompt(*Fixture.Domain);
	TestTrue(TEXT("Social open: its plate shows the invitation"), Fixture.SocialPlateShows());
	TestFalse(TEXT("and the HUD prompt stands down"), Fixture.Prompt->IsShowingInvite());
	const int32 Lines = Fixture.LineCount();
	Fixture.Social->WidgetTree->FindWidget<UAcUiButton>(TEXT("SocialFellowshipAccept"))->OnClicked.Broadcast();
	TestTrue(TEXT("Social's Accept answers through the same path"), Fixture.Sent.Num() == 2 &&
		Fixture.Sent[1].Operation == AC_SOCIAL_OPERATION_RESPOND_FELLOWSHIP_INVITE && Fixture.Sent[1].Value == 1u);
	Fixture.Snapshot(FString(), FString());
	TestFalse(TEXT("answered: Social's plate closes"), Fixture.SocialPlateShows());
	Fixture.Finish(AC_SOCIAL_TERMINAL_INDETERMINATE, AC_SOCIAL_ERROR_TIMEOUT);
	TestEqual(TEXT("the status line says the player is not in"), Fixture.Model().GetStatusMessage(),
		FString(TEXT("You haven't joined the fellowship. The invitation may have expired.")));
	TestEqual(TEXT("Social open: nothing centre-screen"), Fixture.LineCount(), Lines);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcFellowshipInviteSyncTest,
	"Mattekar.UI.Social.Invite.SocialAndHudStayInSync",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcFellowshipInviteSyncTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcFellowshipInviteTests;
	FInviteFixture Fixture(true);
	Fixture.Snapshot(FString(), TEXT("+Retwo"));
	TestTrue(TEXT("Social closed: the HUD shows it"), Fixture.Prompt->IsShowingInvite());
	Fixture.Social->SetSocialOpen(true);
	FAcUiModelTestAccess::RefreshSocialInvitePrompt(*Fixture.Domain);
	TestTrue(TEXT("Social opened: Social shows it and the HUD does not (one surface at a time)"),
		Fixture.SocialPlateShows() && !Fixture.Prompt->IsShowingInvite());
	Fixture.Social->SetSocialOpen(false);
	FAcUiModelTestAccess::RefreshSocialInvitePrompt(*Fixture.Domain);
	TestTrue(TEXT("Social closed again: back on the HUD"), Fixture.Prompt->IsShowingInvite());

	// A second answer while the first is in flight is refused aloud, never dropped.
	Fixture.Prompt->GetDeclineButton()->OnClicked.Broadcast();
	TestEqual(TEXT("declined"), Fixture.Sent.Num(), 1);
	Fixture.Snapshot(FString(), TEXT("+Retwo"));
	Fixture.Prompt->GetAcceptButton()->OnClicked.Broadcast();
	TestEqual(TEXT("nothing more sent while the answer is in flight"), Fixture.Sent.Num(), 1);
	TestEqual(TEXT("and it says why"), Fixture.NewestLine(),
		FString(TEXT("Still waiting on your last request. Try again in a moment.")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcFellowshipRecruitRefusalTest,
	"Mattekar.UI.Social.Recruit.RefusalSaysWhy",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcFellowshipRecruitRefusalTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcFellowshipInviteTests;
	// #2455: the player leads a fellowship and recruits +Retwo, who ignores fellowship requests. The server's
	// WeenieError ends the bridge's operation at once (v130 SERVER_REFUSED with the code), and Social says why.
	FInviteFixture Fixture(true);
	FAcFellowshipMemberValue Self;
	Self.ObjectId = PlayerIid;
	Self.Name = TEXT("+Rethree");
	Self.bLeader = true;
	FAcUiModelTestAccess::SetSocialFellowship(Fixture.Model(), PlayerIid, PlayerIid, TEXT("Test"), {Self});
	Fixture.Social->SetSocialOpen(true);
	if (!TestTrue(TEXT("the leader can recruit"), Fixture.Model().CanRecruit()) ||
		!TestTrue(TEXT("Recruit sends the request"), Fixture.Model().RecruitFellow(LeaderIid)) ||
		!TestEqual(TEXT("one request"), Fixture.Sent.Num(), 1))
	{
		return false;
	}
	FAcUiModelTestAccess::SetSocialPendingTargetName(*Fixture.Domain, TEXT("+Retwo"));
	TestTrue(TEXT("it waits for the server, Recruit unavailable meanwhile"),
		Fixture.Model().GetOperationStatus() == EAcSocialOperationStatus::Pending && !Fixture.Model().CanRecruit());

	const FAcSocialOperationRequest& Last = Fixture.Sent.Last();
	FAcUiModelTestAccess::FinishSocialOperation(*Fixture.Domain, Last.Operation, Last.Value,
		AC_SOCIAL_TERMINAL_REJECTED, AC_SOCIAL_ERROR_SERVER_REFUSED, 0x0417u);
	TestTrue(TEXT("the refusal ends the wait at once"),
		Fixture.Model().GetOperationStatus() == EAcSocialOperationStatus::Rejected);
	TestEqual(TEXT("and says why on Social's status line, naming the target"), Fixture.Model().GetStatusMessage(),
		FString(TEXT("+Retwo is not accepting fellowship requests.")));
	TestTrue(TEXT("Recruit is available again"), Fixture.Model().CanRecruit());

	// A refusal whose target the selection did not name, and one with the fellowship's own reason.
	Fixture.Model().RecruitFellow(LeaderIid);
	FAcUiModelTestAccess::FinishSocialOperation(*Fixture.Domain, AC_SOCIAL_OPERATION_RECRUIT_FELLOW, 0u,
		AC_SOCIAL_TERMINAL_REJECTED, AC_SOCIAL_ERROR_SERVER_REFUSED, 0x0419u);
	TestEqual(TEXT("unnamed target"), Fixture.Model().GetStatusMessage(),
		FString(TEXT("That player is too far away to recruit.")));
	Fixture.Model().RecruitFellow(LeaderIid);
	FAcUiModelTestAccess::FinishSocialOperation(*Fixture.Domain, AC_SOCIAL_OPERATION_RECRUIT_FELLOW, 0u,
		AC_SOCIAL_TERMINAL_REJECTED, AC_SOCIAL_ERROR_SERVER_REFUSED, 0x041Eu);
	TestEqual(TEXT("the fellowship's own reason"), Fixture.Model().GetStatusMessage(),
		FString(TEXT("Your fellowship is full.")));

	// #3339: no immediate refusal, so the bridge ends it as sent (not reconciled): the other player's answer
	// never holds Social, and the next action is free at once.
	Fixture.Model().RecruitFellow(LeaderIid);
	TestTrue(TEXT("waiting again"), Fixture.Model().GetOperationStatus() == EAcSocialOperationStatus::Pending);
	Fixture.Finish(AC_SOCIAL_TERMINAL_SUCCEEDED, AC_SOCIAL_ERROR_NONE);
	TestTrue(TEXT("sent, in Social's words"), Fixture.Model().GetOperationStatus() ==
		EAcSocialOperationStatus::Succeeded && Fixture.Model().GetStatusMessage() == TEXT("Request sent."));
	TestTrue(TEXT("and Recruit is available while they decide"), Fixture.Model().CanRecruit());
	return true;
}

// #9647: the native session publishes its last status line with every social update, so the domain shows a line
// once and clears it, as it does for the bridge's results.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeSocialStatusExpiryTest, "Mattekar.UI.Social.NativeStatusExpires",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeSocialStatusExpiryTest::RunTest(const FString& Parameters)
{
	UAcSocialDomain* Domain = FAcUiModelTestAccess::MakeSocialDomain();
	const UAcSocialModel& Model = *Domain->GetModel();
	FAcNativeSocialSnapshot Snapshot;
	Snapshot.Status = TEXT("Request sent.");
	Snapshot.StatusGeneration = 1;
	const auto TickAt = [&](double Now) { FAcUiModelTestAccess::TickNativeSocialStatus(*Domain, Snapshot, Now); };
	const auto Shows = [&Model](EAcSocialOperationStatus Status, const TCHAR* Text)
	{
		return Model.GetOperationStatus() == Status && Model.GetStatusMessage() == Text;
	};
	TickAt(100.0);
	TestTrue(TEXT("the request's line shows"), Shows(EAcSocialOperationStatus::Succeeded, TEXT("Request sent.")));
	TickAt(103.0);
	TestTrue(TEXT("still, three seconds on"), Shows(EAcSocialOperationStatus::Succeeded, TEXT("Request sent.")));
	TickAt(104.5);
	TestTrue(TEXT("gone after four, whatever updates came meanwhile"), Shows(EAcSocialOperationStatus::Idle, TEXT("")));
	TickAt(200.0);
	TestTrue(TEXT("a later update does not bring it back"), Shows(EAcSocialOperationStatus::Idle, TEXT("")));

	++Snapshot.StatusGeneration;
	TickAt(300.0);
	TestTrue(TEXT("the same words show again for a new request"),
		Shows(EAcSocialOperationStatus::Succeeded, TEXT("Request sent.")));

	++Snapshot.StatusGeneration;
	Snapshot.bSquelchPending = true;
	Snapshot.Status = TEXT("Waiting for the squelch list.");
	TickAt(301.0);
	TickAt(305.5);
	TestTrue(TEXT("a wait lasts until the session ends it"),
		Shows(EAcSocialOperationStatus::Pending, TEXT("Waiting for the squelch list.")));
	++Snapshot.StatusGeneration;
	Snapshot.bSquelchPending = false;
	Snapshot.bRefused = true;
	Snapshot.Status = TEXT("The server did not confirm the squelch change.");
	TickAt(306.0);
	TestTrue(TEXT("a refusal shows"), Model.GetOperationStatus() == EAcSocialOperationStatus::Rejected);
	TickAt(310.5);
	TestTrue(TEXT("and clears too"), Shows(EAcSocialOperationStatus::Idle, TEXT("")));
	return true;
}

// #10119: who the gamepad's wheel over a player lets one recruit or swear to, and what it says otherwise.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcPlayerActionReasonTest,
	"Mattekar.UI.Social.PlayerActions.SayWhyNot",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcPlayerActionReasonTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	constexpr uint32 Me = 0x50000001;
	constexpr uint32 Fellow = 0x50000002;
	constexpr uint32 Stranger = 0x50000003;
	UAcSocialDomain* Domain = FAcUiModelTestAccess::MakeSocialDomain();
	UAcSocialModel& Model = *Domain->GetModel();
	const auto Set = [&Model](uint32 Leader, int32 Count, uint32 Flags)
	{
		TArray<FAcFellowshipMemberValue> Members;
		for (int32 Index = 0; Index < Count; ++Index)
		{
			// The stranger's own id is not used.
			Members.AddDefaulted_GetRef().ObjectId = Index == 0 ? Me : Index == 1 ? Fellow : Stranger + Index;
		}
		FAcUiModelTestAccess::SetSocialFellowship(Model, Me, Leader, Count ? TEXT("Test") : FString(), MoveTemp(Members),
			FString(), Flags);
	};
	const auto WhyNot = [&Model](uint32 Iid) { return AcPlayerActions::WhyNotRecruit(Model, Iid).ToString(); };
	Set(0u, 0, 0u);
	TestEqual(TEXT("in no fellowship"), WhyNot(Stranger), FString(TEXT("Not in a Fellowship")));
	Set(Me, 2, 0u);
	TestEqual(TEXT("the leader can"), WhyNot(Stranger), FString());
	TestEqual(TEXT("not a fellow"), WhyNot(Fellow), FString(TEXT("Already in Your Fellowship")));
	Set(Fellow, 2, 0u);
	TestEqual(TEXT("a member of a closed fellowship"), WhyNot(Stranger), FString(TEXT("Only the Leader Can")));
	Set(Fellow, 2, AC_FELLOWSHIP_OPEN);
	TestEqual(TEXT("of an open one can"), WhyNot(Stranger), FString());
	Set(Me, 2, AC_FELLOWSHIP_OPEN | AC_FELLOWSHIP_LOCKED);
	TestEqual(TEXT("a locked one takes nobody"), WhyNot(Stranger), FString(TEXT("Fellowship Is Locked")));
	Set(Me, 9, AC_FELLOWSHIP_OPEN);
	TestEqual(TEXT("a full one neither"), WhyNot(Stranger), FString(TEXT("Fellowship Is Full")));
	Set(Me, 8, AC_FELLOWSHIP_OPEN);
	TestEqual(TEXT("one place left"), WhyNot(Stranger), FString());
	TestFalse(TEXT("nothing heard of an allegiance: no swearing"), AcPlayerActions::WhyNotSwear(Model, Stranger).IsEmpty());
	return true;
}

#endif
