#include "AcSocialRequestWidget.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcGamepadWindow.h"
#include "AcNotificationsDomain.h"
#include "AcSocialDomain.h"
#include "AcSocialModel.h"
#include "AcSocialWidget.h"
#include "AcUiPanelRegistry.h"
#include "AcUiWindowManager.h"
#include "Kit/AcUiButton.h"

#include "Blueprint/WidgetTree.h"
#include "Components/TextBlock.h"
#include "Misc/AutomationTest.h"

#include "AcHudLayoutTestViewport.h"
#include "AcUiModelTestAccess.h"

THIRD_PARTY_INCLUDES_START
#include "ac_bridge_protocol.h"
THIRD_PARTY_INCLUDES_END

// #3336: another player's request to swear allegiance to you, on the HUD while the Social window is closed, as
// the fellowship invitation's prompt does (#2414). It answers through the Social domain, as Social's own plate
// now does; it shows only while Social is closed; it waits while a fellowship invitation is on the HUD; and it
// closes when answered or when the request lapses. The domain runs without a bridge.

namespace AcAllegianceRequestTests
{
	constexpr uint32 PlayerIid = 0x50000001u;
	/** The context FAcUiModelTestAccess::SetSocialAllegiance gives a swear request. */
	constexpr uint32 RequestContext = 0x51u;

	struct FRequestFixture
	{
		FHudLayoutTestViewport Viewport;
		UAcUiWindowManager* WindowManager = NewObject<UAcUiWindowManager>();
		UAcSocialDomain* Domain = FAcUiModelTestAccess::MakeSocialDomain();
		UAcNotificationsDomain* Notifications = NewObject<UAcNotificationsDomain>();
		UAcSocialRequestWidget* FellowshipPrompt = nullptr;
		UAcSocialRequestWidget* Prompt = nullptr;
		UAcSocialWidget* Social = nullptr;
		TArray<FAcSocialOperationRequest> Sent;

		FRequestFixture()
		{
			FellowshipPrompt = CreateWidget<UAcSocialRequestWidget>(Viewport.World, UAcSocialRequestWidget::StaticClass());
			Prompt = CreateWidget<UAcSocialRequestWidget>(Viewport.World, UAcSocialRequestWidget::StaticClass());
			Prompt->SetKind(EAcSocialRequestKind::Allegiance);
			Social = CreateWidget<UAcSocialWidget>(Viewport.World, UAcSocialWidget::StaticClass());
			WindowManager->Present(FellowshipPrompt);
			WindowManager->Present(Prompt);
			WindowManager->Present(Social);
			FellowshipPrompt->SetSocialDomain(Domain);
			Prompt->SetSocialDomain(Domain);
			Social->SetSocialDomain(Domain);
			Social->SetSocialOpen(false);
			FAcUiModelTestAccess::SetSocialSurfaces(*Domain, Social, FellowshipPrompt, Notifications,
				[this](const FAcSocialOperationRequest& Request)
				{
					Sent.Add(Request);
					return true;
				}, Prompt);
		}

		~FRequestFixture()
		{
			Social->RemoveFromParent();
			Prompt->RemoveFromParent();
			FellowshipPrompt->RemoveFromParent();
		}

		UAcSocialModel& Model() const { return *Domain->GetModel(); }

		/** No allegiance, with a swear request from Swearer (empty: none); then the domain's in-world tick. */
		void Allegiance(const FString& Swearer) const
		{
			FAcUiModelTestAccess::SetSocialAllegiance(Model(), PlayerIid, FString(), FAcAllegianceMemberValue(),
				FAcAllegianceMemberValue(), {}, Swearer);
			FAcUiModelTestAccess::RefreshSocialInvitePrompt(*Domain);
		}

		/** No fellowship, with an invitation from Inviter (empty: none). */
		void Fellowship(const FString& Inviter) const
		{
			FAcUiModelTestAccess::SetSocialFellowship(Model(), PlayerIid, 0u, FString(), {}, Inviter);
			FAcUiModelTestAccess::RefreshSocialInvitePrompt(*Domain);
		}

		FString NewestLine() const
		{
			const TArray<FAcNotificationLine>& Lines = Notifications->GetStack().GetLines();
			return Lines.IsEmpty() ? FString() : Lines[0].Text.ToString();
		}
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSocialIncomingRequestTextTest,
	"Mattekar.UI.Social.IncomingRequestText",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSocialIncomingRequestTextTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	TestEqual(TEXT("a bare oath requester gets the complete retail question"),
		AcFormatSocialInviteText(EAcSocialRequestKind::Allegiance, TEXT("+Futigofe"), true).ToString(),
		FString(TEXT("+Futigofe would like to swear allegiance to you. Do you accept?")));
	TestEqual(TEXT("a bare fellowship inviter gets the complete retail question"),
		AcFormatSocialInviteText(EAcSocialRequestKind::Fellowship, TEXT("Lia O'Rourke"), true).ToString(),
		FString(TEXT("Lia O'Rourke has invited you to join their fellowship. Do you accept?")));
	const FString ServerQuestion = TEXT("Join Futigofe's fellowship?");
	TestEqual(TEXT("a complete server question stays intact"),
		AcFormatSocialInviteText(EAcSocialRequestKind::Fellowship, ServerQuestion, true).ToString(),
		ServerQuestion);
	const FString OathQuestion = TEXT("+Futigofe would like to swear allegiance to you. Do you accept?");
	TestEqual(TEXT("an already complete oath question is not formatted twice"),
		AcFormatSocialInviteText(EAcSocialRequestKind::Allegiance, OathQuestion, true).ToString(),
		OathQuestion);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcAllegianceRequestHudPromptTest,
	"Mattekar.UI.Social.AllegianceRequest.HudPromptShowsAndAnswers",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcAllegianceRequestHudPromptTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcAllegianceRequestTests;
	FRequestFixture Fixture;
	UAcSocialRequestWidget& Prompt = *Fixture.Prompt;
	TestEqual(TEXT("its own panel id"), Prompt.GetHudPanelId(), FName(TEXT("AllegianceRequest")));
	const FAcUiPanelDescriptor* Descriptor = AcUiPanels::FindDescriptor(Prompt.GetHudPanelId());
	TestTrue(TEXT("a registered HUD surface above every window, never placed"), Descriptor &&
		Descriptor->Tier == EAcUiTier::Hud && Descriptor->DefaultZone == EAcUiZone::Notifications &&
		!Prompt.TakesHudLayout());
	TestEqual(TEXT("its name is a player's word"), AcUiPanels::GetDisplayName(Prompt.GetHudPanelId()).ToString(),
		FString(TEXT("Allegiance Request")));
	TestTrue(TEXT("its controls are named for it"), Prompt.GetAcceptButton() &&
		Prompt.GetAcceptButton()->GetFName() == FName(TEXT("AllegianceRequestAccept")) && Prompt.GetDeclineButton() &&
		Prompt.GetDeclineButton()->GetFName() == FName(TEXT("AllegianceRequestDecline")));

	Fixture.Allegiance(FString());
	TestFalse(TEXT("no request, no prompt"), Prompt.IsShowingInvite());
	Fixture.Allegiance(TEXT("+Retwo"));
	TestTrue(TEXT("a request with Social closed shows on the HUD"), Prompt.IsShowingInvite() && Prompt.IsVisible());
	TestEqual(TEXT("in the Social window's words"), Prompt.GetInviteText()->GetText().ToString(),
		FString(TEXT("+Retwo would like to swear allegiance to you. Do you accept?")));
	TestTrue(TEXT("its plate holds the pointer from the world"), Prompt.IsPointerBlockerRegisteredForTesting());

	Prompt.GetAcceptButton()->OnClicked.Broadcast();
	if (!TestEqual(TEXT("Accept sent one answer"), Fixture.Sent.Num(), 1))
	{
		return false;
	}
	TestTrue(TEXT("it accepts the pending request, by its context and the swearer's name"),
		Fixture.Sent[0].Operation == AC_SOCIAL_OPERATION_RESPOND_ALLEGIANCE_INVITE && Fixture.Sent[0].Value == 1u &&
		Fixture.Sent[0].InviteContext == RequestContext);
	Fixture.Allegiance(FString());
	TestFalse(TEXT("answered: the prompt closes"), Prompt.IsShowingInvite() || Prompt.IsPointerBlockerRegisteredForTesting());

	// Unanswered, the server lets it lapse (ConfirmationDone): the record goes, and so does the prompt.
	Fixture.Allegiance(TEXT("+Retwo"));
	TestTrue(TEXT("a second request shows"), Prompt.IsShowingInvite());
	FAcGamepadQuestion Question;
	TestTrue(TEXT("a gamepad is told of it, and starts on Decline"), Prompt.DescribeGamepadQuestion(Question) &&
		Question.Safe.IsValid() && Question.Safe == Prompt.GetDeclineButton()->GetCachedWidget());
	TestFalse(TEXT("it is a question, and Cancel alone does not answer it"), Question.bNotice || Question.bCancelDeclines);
	Fixture.Allegiance(FString());
	TestFalse(TEXT("lapsed: the prompt closes"), Prompt.IsShowingInvite());
	TestFalse(TEXT("and a gamepad has nothing to answer"), Prompt.DescribeGamepadQuestion(Question));
	TestEqual(TEXT("and nothing was sent for it"), Fixture.Sent.Num(), 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcAllegianceRequestSurfacesTest,
	"Mattekar.UI.Social.AllegianceRequest.OneSurfaceAtATime",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcAllegianceRequestSurfacesTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcAllegianceRequestTests;
	FRequestFixture Fixture;
	Fixture.Allegiance(TEXT("+Retwo"));
	Fixture.Social->SetSocialOpen(true);
	FAcUiModelTestAccess::RefreshSocialInvitePrompt(*Fixture.Domain);
	TestFalse(TEXT("Social open: Social asks it, the HUD does not"), Fixture.Prompt->IsShowingInvite());
	Fixture.Social->SetSocialOpen(false);
	FAcUiModelTestAccess::RefreshSocialInvitePrompt(*Fixture.Domain);
	TestTrue(TEXT("Social closed: back on the HUD"), Fixture.Prompt->IsShowingInvite());

	// A fellowship invitation arriving too takes the HUD first; the swear request waits behind it.
	Fixture.Fellowship(TEXT("+Refour"));
	TestTrue(TEXT("the invitation shows, the request waits"),
		Fixture.FellowshipPrompt->IsShowingInvite() && !Fixture.Prompt->IsShowingInvite());
	Fixture.Fellowship(FString());
	TestTrue(TEXT("the invitation gone, the request comes back"),
		!Fixture.FellowshipPrompt->IsShowingInvite() && Fixture.Prompt->IsShowingInvite());

	// Social's own plate answers through the same path: a second answer while one is in flight is refused aloud.
	Fixture.Prompt->GetDeclineButton()->OnClicked.Broadcast();
	TestTrue(TEXT("declined, by its context"), Fixture.Sent.Num() == 1 && Fixture.Sent[0].Value == 0u &&
		Fixture.Sent[0].InviteContext == RequestContext);
	Fixture.Allegiance(TEXT("+Retwo"));
	Fixture.Prompt->GetAcceptButton()->OnClicked.Broadcast();
	TestEqual(TEXT("nothing more sent while the answer is in flight"), Fixture.Sent.Num(), 1);
	TestEqual(TEXT("and it says why"), Fixture.NewestLine(),
		FString(TEXT("Still waiting on your last request. Try again in a moment.")));

	// The bridge finds the request already gone (answered or lapsed): Social is closed, so the HUD says so.
	FAcUiModelTestAccess::FinishSocialOperation(*Fixture.Domain, AC_SOCIAL_OPERATION_RESPOND_ALLEGIANCE_INVITE, 0u,
		AC_SOCIAL_TERMINAL_REJECTED, AC_SOCIAL_ERROR_INELIGIBLE);
	TestEqual(TEXT("a refused answer is not silent with Social closed"), Fixture.NewestLine(),
		FString(TEXT("That request is no longer open.")));
	return true;
}

#endif
