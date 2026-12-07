#include "AcNativeSessionWorker.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcNativeUiEvent.h"
#include "Misc/AutomationTest.h"
#include "SocketSubsystem.h"

using FAcNativeAllegianceHelpTestAccess = TAcNativeSessionWorkerTestAccess<struct FAcNativeAllegianceHelpTestAccessTag>;
template <>
struct TAcNativeSessionWorkerTestAccess<FAcNativeAllegianceHelpTestAccessTag>
{
	static TUniquePtr<FAcNativeSessionWorker> MakeWorker()
	{
		FString Password;
		TUniquePtr<FAcNativeSessionWorker> Worker = MakeUnique<FAcNativeSessionWorker>(
			*ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM), TEXT("127.0.0.1"), 9000,
			TEXT("fixture"), Password, FString());
		Worker->PlayerId = 0x50001001;
		Worker->Publish(EAcNativeSessionPhase::InWorld);
		return Worker;
	}

	/** The notices a chat line posts, read back as the UI reads them. */
	static TArray<FAcNativeGameplayText> Notices(FAcNativeSessionWorker& Worker, const TCHAR* Line,
		EAcNativeGameplayResult& OutResult)
	{
		uint32 LastSeq = Worker.UiEventSequence;
		OutResult = Worker.RequestChatCommand(Line);
		TArray<FAcNativeUiEvent> Events;
		uint32 Dropped = 0;
		Worker.ReadUiEvents(LastSeq, Events, Dropped);
		TArray<FAcNativeGameplayText> Out;
		for (const FAcNativeUiEvent& Event : Events)
		{
			if (const FAcNativeGameplayText* Text = std::get_if<FAcNativeGameplayText>(&Event.Payload))
			{
				Out.Add(*Text);
			}
		}
		return Out;
	}

	static void Close(FAcNativeSessionWorker& Worker)
	{
		Worker.Publish(EAcNativeSessionPhase::Closing);
	}
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeAllegianceHelpTest,
	"Mattekar.NativeCore.Gameplay.AllegianceHelp",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeAllegianceHelpTest::RunTest(const FString& Parameters)
{
	using Access = FAcNativeAllegianceHelpTestAccess;
	TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeWorker();
	const FString Help = TEXT("Please see @help Allegiance for more information on how to use this command.");
	for (const TCHAR* Line : {TEXT("/allegiance"), TEXT("@ALL frobnicate"), TEXT("/allegiance name frobnicate"),
		TEXT("/all house guest maybe")})
	{
		EAcNativeGameplayResult Result{};
		const TArray<FAcNativeGameplayText> Notices = Access::Notices(*Worker, Line, Result);
		TestTrue(Line, Result == EAcNativeGameplayResult::Queued && Notices.Num() == 1 &&
			Notices[0].Text == Help && Notices[0].bScreen && Notices[0].ChatType == 0x1Au);
	}
	EAcNativeGameplayResult Result{};
	TestTrue(TEXT("a recognised form shows no help line"),
		Access::Notices(*Worker, TEXT("/allegiance hometown"), Result).IsEmpty());
	TestTrue(TEXT("another verb keeps its own refusal"),
		Access::Notices(*Worker, TEXT("/alh unused"), Result).IsEmpty() && Result == EAcNativeGameplayResult::Unsupported);
	Access::Close(*Worker);
	return true;
}

#endif
