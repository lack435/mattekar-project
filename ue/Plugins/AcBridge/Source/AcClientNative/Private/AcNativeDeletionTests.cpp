#include "AcNativeSessionWorker.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcCore/AcLoginMessages.h"
#include "Misc/AutomationTest.h"

using FAcNativeDeletionTestAccess = TAcNativeSessionWorkerTestAccess<struct FAcNativeDeletionTestAccessTag>;
template <>
struct TAcNativeSessionWorkerTestAccess<FAcNativeDeletionTestAccessTag>
{
	static TUniquePtr<FAcNativeSessionWorker> MakeWorker()
	{
		FString Password;
		TUniquePtr<FAcNativeSessionWorker> Worker = MakeUnique<FAcNativeSessionWorker>(
			*ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM), TEXT("127.0.0.1"), 9000,
			TEXT("fixture"), Password, FString());
		Worker->AccountBytes = "fixture";
		Worker->Phase = EAcNativeSessionPhase::CharacterList;
		Worker->Update.Phase = Worker->Phase;
		Worker->Update.AllowedCharacters = 20;
		Worker->Update.Revision = 7;
		Worker->Update.Characters = {{1, TEXT("Deleted"), 0, true}, {2, TEXT("Al"), 0, false},
			{3, TEXT("Grey"), 600, false}, {4, TEXT("Bea"), 0, false}};
		return Worker;
	}
	static FAcNativeSessionUpdate Read(const FAcNativeSessionWorker& Worker) { return Worker.Update; }
	static std::vector<uint8_t> Take(FAcNativeSessionWorker& Worker) { return Worker.TakeCharacterDeletionRequest(); }
	static void ChangeRoster(FAcNativeSessionWorker& Worker) { ++Worker.Update.Revision; }
	static void ReceiveWorldInfo(FAcNativeSessionWorker& Worker)
	{
		// WorldInfo with a one-character packed world name: X.
		const uint32 Words[] = {AcCore::WorldInfoMessageType, 1, 0, 0x00580001};
		Worker.HandleMessage(reinterpret_cast<const uint8*>(Words), sizeof(Words), 0, 1.0);
	}
	static bool Pump(FAcNativeSessionWorker& Worker, double Now) { return Worker.PumpCharacterDeletion(Now); }
	static void ApplyClassicGdl(FAcNativeSessionWorker& Worker) { Worker.ApplyClassicGdlRules(); }
	static bool IsUnlistedCreated(const FAcNativeSessionWorker& Worker, uint32 Id)
	{
		return Worker.UnlistedCreatedCharacters.Contains(Id);
	}
	static void MarkSent(FAcNativeSessionWorker& Worker)
	{
		Worker.QueuedCharacterDeletionRevision.Reset();
		Worker.bCharacterDeletionSent = true;
		Worker.CharacterDeletionDeadline = 100.0;
	}
	static void Accept(FAcNativeSessionWorker& Worker)
	{
		const uint32 Words[] = {0xF655};
		Worker.ObserveCharacterDeletion(reinterpret_cast<const uint8*>(Words), sizeof(Words));
	}
	static void CreateCharacter(FAcNativeSessionWorker& Worker, uint32 Id, const char* Name)
	{
		AcCore::FCharacterCreation Choice;
		uint32 Request = 0;
		Worker.RequestCreateCharacter(Choice, Request);
		Worker.QueuedCharacterCreation.reset();
		Worker.CharacterCreationDeadline = 100.0;
		std::vector<uint8> Bytes;
		const auto PushU32 = [&Bytes](uint32 Value)
		{
			for (uint32 Shift = 0; Shift < 32; Shift += 8)
			{
				Bytes.push_back(static_cast<uint8>(Value >> Shift));
			}
		};
		PushU32(AcCore::CharacterCreateResponseMessageType);
		PushU32(1u);
		PushU32(Id);
		const size_t NameLen = FCStringAnsi::Strlen(Name);
		Bytes.push_back(static_cast<uint8>(NameLen & 0xFF));
		Bytes.push_back(static_cast<uint8>((NameLen >> 8) & 0xFF));
		Bytes.insert(Bytes.end(), Name, Name + NameLen);
		Bytes.resize((Bytes.size() + 3) & ~size_t{3});
		PushU32(0u);
		Worker.HandleMessage(Bytes.data(), Bytes.size(), 0, 1.0);
	}
	static void ReceiveRoster(FAcNativeSessionWorker& Worker,
		std::initializer_list<FAcNativeCharacter> Active,
		std::initializer_list<FAcNativeCharacter> Deleted = {})
	{
		std::vector<uint8> Bytes;
		const auto PushU32 = [&Bytes](uint32 Value)
		{
			for (uint32 Shift = 0; Shift < 32; Shift += 8)
			{
				Bytes.push_back(static_cast<uint8>(Value >> Shift));
			}
		};
		const auto PushPacked = [&Bytes](const std::string& Text)
		{
			Bytes.push_back(static_cast<uint8>(Text.size() & 0xFF));
			Bytes.push_back(static_cast<uint8>((Text.size() >> 8) & 0xFF));
			Bytes.insert(Bytes.end(), Text.begin(), Text.end());
			Bytes.resize((Bytes.size() + 3) & ~size_t{3});
		};
		const auto PushEntries = [&](std::initializer_list<FAcNativeCharacter> Entries)
		{
			PushU32(static_cast<uint32>(Entries.size()));
			for (const FAcNativeCharacter& Entry : Entries)
			{
				PushU32(Entry.Id);
				const FTCHARToUTF8 NameUtf8(*Entry.Name);
				PushPacked(std::string(NameUtf8.Get(), NameUtf8.Length()));
				PushU32(Entry.GreyedSeconds);
			}
		};
		PushU32(AcCore::CharacterListMessageType);
		PushU32(0u);
		PushEntries(Active);
		PushEntries(Deleted);
		PushU32(20u);
		PushPacked(Worker.AccountBytes);
		PushU32(1u);
		PushU32(1u);
		Worker.bSentDatEnd = true;
		Worker.HandleMessage(Bytes.data(), Bytes.size(), 0, 1.0);
	}
	static void MarkRestoreSent(FAcNativeSessionWorker& Worker)
	{
		Worker.QueuedCharacterRestoreRevision.Reset();
		Worker.bCharacterRestoreSent = true;
		Worker.CharacterRestoreDeadline = 100.0;
	}
	static void ReplyRestore(FAcNativeSessionWorker& Worker, uint32 Id, uint32 GreyedSeconds = 0)
	{
		const uint32 Words[] = {0xF643, 1, Id, 0x72470004, 0x00007965, GreyedSeconds};
		Worker.ObserveCharacterCreation(reinterpret_cast<const uint8*>(Words), sizeof(Words));
	}
	static void PumpRestore(FAcNativeSessionWorker& Worker, double Now) { Worker.PumpCharacterRestore(Now); }
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeCharacterDeletionLifecycleTest,
	"Mattekar.NativeCore.Session.CharacterDeletion",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeCharacterDeletionLifecycleTest::RunTest(const FString& Parameters)
{
	using Access = FAcNativeDeletionTestAccess;
	using EState = FAcNativeSessionUpdate::FCharacterMutationResult::EState;
	TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeWorker();
	uint32 Request = 0;
	Access::Accept(*Worker);
	TestEqual(TEXT("unsolicited acknowledgment cannot change the roster"), Access::Read(*Worker).Characters.Num(), 4);
	TestFalse(TEXT("wrong name refuses"), Worker->RequestDeleteCharacter(4, TEXT("bea"), 7, Request));
	TestFalse(TEXT("stale roster refuses"), Worker->RequestDeleteCharacter(4, TEXT("Bea"), 6, Request));
	TestFalse(TEXT("greyed row refuses"), Worker->RequestDeleteCharacter(3, TEXT("Grey"), 7, Request));
	TestFalse(TEXT("deleted row refuses"), Worker->RequestDeleteCharacter(1, TEXT("Deleted"), 7, Request));
	TestTrue(TEXT("eligible exact row admits"), Worker->RequestDeleteCharacter(4, TEXT("Bea"), 7, Request));
	const uint32 FirstRequest = Request;
	TestFalse(TEXT("entry cannot race deletion"), Worker->RequestEnter(2));
	AcCore::FCharacterCreation Choice;
	TestFalse(TEXT("creation cannot race deletion"), Worker->RequestCreateCharacter(Choice, Request));
	TestFalse(TEXT("deletion is single flight"), Worker->RequestDeleteCharacter(2, TEXT("Al"), 8, Request));
	Access::ChangeRoster(*Worker);
	Access::Pump(*Worker, 1.0);
	TestTrue(TEXT("changed roster before send rejects"), Access::Read(*Worker).Deletion.State == EState::Rejected);
	TestEqual(TEXT("pre-send rejection preserves every row"), Access::Read(*Worker).Characters.Num(), 4);
	TestTrue(TEXT("fresh confirmation can retry"), Worker->RequestDeleteCharacter(4, TEXT("Bea"),
		Access::Read(*Worker).Revision, Request));
	TestTrue(TEXT("retry has a fresh request identity"), Request != FirstRequest);
	FAcNativeSessionUpdate BeforeWorldInfo;
	TestTrue(TEXT("the queued deletion is published"), Worker->Poll(BeforeWorldInfo));
	const uint64 DeletionRevision = BeforeWorldInfo.Revision;
	Access::ReceiveWorldInfo(*Worker);
	TestTrue(TEXT("late WorldInfo publishes a new world name"), Worker->Poll(BeforeWorldInfo));
	TestEqual(TEXT("the published label comes from WorldInfo"), BeforeWorldInfo.WorldName, FString(TEXT("X")));
	TestEqual(TEXT("WorldInfo preserves the queued deletion revision"), BeforeWorldInfo.Revision, DeletionRevision);
	TestTrue(TEXT("wire slot counts grey active rows and skips deleted rows"),
		Access::Take(*Worker) == AcCore::EncodeCharacterDelete("fixture", 2));
	Access::MarkSent(*Worker);
	TestEqual(TEXT("sending does not delete optimistically"), Access::Read(*Worker).Characters.Num(), 4);
	Access::Accept(*Worker);
	FAcNativeSessionUpdate Update = Access::Read(*Worker);
	TestTrue(TEXT("acknowledgment completes the saved request"), Update.Deletion.State == EState::Succeeded);
	TestFalse(TEXT("only the saved identity is removed"), Update.Characters.ContainsByPredicate(
		[](const FAcNativeCharacter& Entry) { return Entry.Id == 4; }));
	TestEqual(TEXT("other identities are preserved"), Update.Characters.Num(), 3);
	Access::Accept(*Worker);
	TestEqual(TEXT("repeated acknowledgment is harmless"), Access::Read(*Worker).Characters.Num(), 3);
	TestTrue(TEXT("next deletion admits after success"), Worker->RequestDeleteCharacter(2, TEXT("Al"), Update.Revision, Request));
	TestFalse(TEXT("request exists"), Access::Take(*Worker).empty());
	Access::MarkSent(*Worker);
	Access::Pump(*Worker, 101.0);
	TestTrue(TEXT("timeout is indeterminate"), Access::Read(*Worker).Deletion.State == EState::Indeterminate);
	TestFalse(TEXT("unknown outcome blocks entry"), Worker->RequestEnter(2));
	TestFalse(TEXT("unknown outcome blocks creation"), Worker->RequestCreateCharacter(Choice, Request));
	TestFalse(TEXT("unknown outcome blocks resubmission"), Worker->RequestDeleteCharacter(2, TEXT("Al"),
		Access::Read(*Worker).Revision, Request));
	Access::Accept(*Worker);
	TestTrue(TEXT("late acknowledgment settles unknown outcome"), Access::Read(*Worker).Deletion.State == EState::Succeeded);
	Worker = Access::MakeWorker();
	TestTrue(TEXT("entry admits on an idle roster"), Worker->RequestEnter(2));
	TestFalse(TEXT("queued entry blocks deletion"), Worker->RequestDeleteCharacter(4, TEXT("Bea"), 7, Request));
	TestFalse(TEXT("queued entry blocks creation"), Worker->RequestCreateCharacter(Choice, Request));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeCharacterRestoreLifecycleTest,
	"Mattekar.NativeCore.Session.CharacterRestore",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeCharacterRestoreLifecycleTest::RunTest(const FString& Parameters)
{
	using Access = FAcNativeDeletionTestAccess;
	using EState = FAcNativeSessionUpdate::FCharacterMutationResult::EState;
	TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeWorker();
	uint32 Request = 0;
	const std::vector<uint8> Expected = {0xD9, 0xF7, 0, 0, 3, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
	TestTrue(TEXT("restore sends the IID and two empty packed names"), AcCore::EncodeCharacterRestore(3) == Expected);
	TestFalse(TEXT("stale roster refuses"), Worker->RequestRestoreCharacter(3, 6, Request));
	TestFalse(TEXT("active row refuses"), Worker->RequestRestoreCharacter(4, 7, Request));
	TestFalse(TEXT("deleted-set row refuses"), Worker->RequestRestoreCharacter(1, 7, Request));
	TestTrue(TEXT("greyed active row admits restore"), Worker->RequestRestoreCharacter(3, 7, Request));
	Access::ReplyRestore(*Worker, 3);
	TestTrue(TEXT("reply before send cannot restore"), Access::Read(*Worker).Restoration.State == EState::Pending);
	TestFalse(TEXT("entry is excluded while restoring"), Worker->RequestEnter(4));
	TestFalse(TEXT("delete is excluded while restoring"), Worker->RequestDeleteCharacter(4, TEXT("Bea"),
		Access::Read(*Worker).Revision, Request));
	Access::ChangeRoster(*Worker);
	Access::PumpRestore(*Worker, 1.0);
	TestTrue(TEXT("roster revision change prevents dispatch"), Access::Read(*Worker).Restoration.State == EState::Rejected);
	TestTrue(TEXT("fresh request after rejection"), Worker->RequestRestoreCharacter(3, Access::Read(*Worker).Revision, Request));
	Access::MarkRestoreSent(*Worker);
	Access::ReplyRestore(*Worker, 4);
	TestTrue(TEXT("wrong IID cannot settle restore"), Access::Read(*Worker).Restoration.State == EState::Pending);
	Access::PumpRestore(*Worker, 101.0);
	TestTrue(TEXT("timeout leaves outcome indeterminate"), Access::Read(*Worker).Restoration.State == EState::Indeterminate);
	TestFalse(TEXT("no retry with unknown outcome"), Worker->RequestRestoreCharacter(3, Access::Read(*Worker).Revision, Request));
	Access::ReplyRestore(*Worker, 3);
	const FAcNativeSessionUpdate Update = Access::Read(*Worker);
	TestTrue(TEXT("matching late response settles restore"), Update.Restoration.State == EState::Succeeded);
	TestEqual(TEXT("restored row is ungreyed"), Update.Characters[2].GreyedSeconds, 0u);
	TestEqual(TEXT("other rows are preserved"), Update.Characters.Num(), 4);
	TestTrue(TEXT("same character can enter"), Worker->RequestEnter(3));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeCharacterDeletionClassicGdlTest,
	"Mattekar.NativeCore.Session.CharacterDeletionClassicGdl",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeCharacterDeletionClassicGdlTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using Access = FAcNativeDeletionTestAccess;
	using EState = FAcNativeSessionUpdate::FCharacterMutationResult::EState;
	const FString SameSessionMessage(
		TEXT("This server can't delete a character you just made. Log in again, then delete it."));

	// 1. Classic GDL: character list arrives and settles when the character is gone, greyed, or deleted.
	{
		TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeWorker();
		Access::ApplyClassicGdl(*Worker);
		uint32 Request = 0;

		// Pre-send roster arrival still rejects rather than settling as success.
		TestTrue(TEXT("classic GDL admits delete for a character present at login"),
			Worker->RequestDeleteCharacter(4, TEXT("Bea"), 7, Request));
		Access::ReceiveRoster(*Worker, {{2, TEXT("Al"), 0, false}, {3, TEXT("Grey"), 600, false}},
			{{1, TEXT("Deleted"), 0, true}});
		Access::Pump(*Worker, 1.0);
		TestTrue(TEXT("list before send rejects rather than succeeding"),
			Access::Read(*Worker).Deletion.State == EState::Rejected);

		// Character removed from F658 settles pending deletion.
		Access::ReceiveRoster(*Worker, {{2, TEXT("Al"), 0, false}, {3, TEXT("Grey"), 600, false},
			{4, TEXT("Bea"), 0, false}}, {{1, TEXT("Deleted"), 0, true}});
		TestTrue(TEXT("classic GDL admits delete after roster"),
			Worker->RequestDeleteCharacter(4, TEXT("Bea"), Access::Read(*Worker).Revision, Request));
		TestTrue(TEXT("wire slot still skips deleted rows"),
			Access::Take(*Worker) == AcCore::EncodeCharacterDelete("fixture", 2));
		Access::MarkSent(*Worker);
		Access::ReceiveRoster(*Worker, {{2, TEXT("Al"), 0, false}, {3, TEXT("Grey"), 600, false}},
			{{1, TEXT("Deleted"), 0, true}});
		FAcNativeSessionUpdate Update = Access::Read(*Worker);
		TestTrue(TEXT("list without deleted character settles deletion"), Update.Deletion.State == EState::Succeeded);
		TestEqual(TEXT("settled deletion sets success text"), Update.Deletion.Message, FString(TEXT("Character deleted.")));
		TestFalse(TEXT("deleted character is absent from roster"), Update.Characters.ContainsByPredicate(
			[](const FAcNativeCharacter& Entry) { return Entry.Id == 4; }));
		TestFalse(TEXT("no deletion stays pending after list settles"), Access::Pump(*Worker, 200.0));

		// Character marked greyed in F658 settles pending deletion.
		TestTrue(TEXT("next deletion admits after list settlement"),
			Worker->RequestDeleteCharacter(2, TEXT("Al"), Update.Revision, Request));
		TestFalse(TEXT("next deletion encodes request"), Access::Take(*Worker).empty());
		Access::MarkSent(*Worker);
		Access::ReceiveRoster(*Worker, {{2, TEXT("Al"), 3600, false}, {3, TEXT("Grey"), 600, false}},
			{{1, TEXT("Deleted"), 0, true}});
		Update = Access::Read(*Worker);
		TestTrue(TEXT("list with greyed character settles deletion"), Update.Deletion.State == EState::Succeeded);
		TestEqual(TEXT("greyed settlement sets success text"), Update.Deletion.Message, FString(TEXT("Character deleted.")));

		// Character moved to deleted set in F658 settles pending deletion.
		Access::ReceiveRoster(*Worker, {{2, TEXT("Al"), 0, false}}, {});
		TestTrue(TEXT("deletion admits for active row"),
			Worker->RequestDeleteCharacter(2, TEXT("Al"), Access::Read(*Worker).Revision, Request));
		TestFalse(TEXT("encodes request"), Access::Take(*Worker).empty());
		Access::MarkSent(*Worker);
		Access::ReceiveRoster(*Worker, {}, {{2, TEXT("Al"), 0, true}});
		Update = Access::Read(*Worker);
		TestTrue(TEXT("list with character in deleted set settles deletion"), Update.Deletion.State == EState::Succeeded);
		TestEqual(TEXT("deleted-set settlement sets success text"), Update.Deletion.Message,
			FString(TEXT("Character deleted.")));
	}

	// 2. Classic GDL: list arrives with the character still active; late list settles Indeterminate.
	{
		TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeWorker();
		Access::ApplyClassicGdl(*Worker);
		uint32 Request = 0;
		TestTrue(TEXT("admits delete"), Worker->RequestDeleteCharacter(4, TEXT("Bea"), 7, Request));
		TestFalse(TEXT("encodes delete"), Access::Take(*Worker).empty());
		Access::MarkSent(*Worker);
		Access::ReceiveRoster(*Worker, {{2, TEXT("Al"), 0, false}, {3, TEXT("Grey"), 600, false},
			{4, TEXT("Bea"), 0, false}}, {{1, TEXT("Deleted"), 0, true}});
		FAcNativeSessionUpdate Update = Access::Read(*Worker);
		TestTrue(TEXT("list with character still active keeps deletion pending"),
			Update.Deletion.State == EState::Pending);
		TestFalse(TEXT("entry stays blocked while still pending"), Worker->RequestEnter(2));
		AcCore::FCharacterCreation Choice;
		uint32 CreateRequest = 0;
		TestFalse(TEXT("creation stays blocked while still pending"), Worker->RequestCreateCharacter(Choice, CreateRequest));

		// Timeout turns it Indeterminate; a list still containing the character keeps it Indeterminate.
		Access::Pump(*Worker, 101.0);
		Update = Access::Read(*Worker);
		TestTrue(TEXT("timeout still marks indeterminate"), Update.Deletion.State == EState::Indeterminate);
		TestTrue(TEXT("indeterminate carries unconfirmed message"),
			Update.Deletion.Message.Contains(TEXT("Deletion was not confirmed")));
		Access::ReceiveRoster(*Worker, {{2, TEXT("Al"), 0, false}, {3, TEXT("Grey"), 600, false},
			{4, TEXT("Bea"), 0, false}}, {{1, TEXT("Deleted"), 0, true}});
		Update = Access::Read(*Worker);
		TestTrue(TEXT("list with character still active leaves indeterminate unsettled"),
			Update.Deletion.State == EState::Indeterminate);
		TestTrue(TEXT("unconfirmed message stays while unsettled"),
			Update.Deletion.Message.Contains(TEXT("Deletion was not confirmed")));

		// Later list without the character settles Indeterminate and updates both state and player text.
		const uint64 RevisionBeforeSettle = Update.Revision;
		Access::ReceiveRoster(*Worker, {{2, TEXT("Al"), 0, false}, {3, TEXT("Grey"), 600, false}},
			{{1, TEXT("Deleted"), 0, true}});
		Update = Access::Read(*Worker);
		TestTrue(TEXT("later list without character settles indeterminate"), Update.Deletion.State == EState::Succeeded);
		TestEqual(TEXT("later list replaces unconfirmed message with success text"),
			Update.Deletion.Message, FString(TEXT("Character deleted.")));
		TestTrue(TEXT("later list advances revision"), Update.Revision > RevisionBeforeSettle);
		TestTrue(TEXT("entry unblocks after late list settlement"), Worker->RequestEnter(2));
	}

	// 3. Classic GDL: character made in the same session is rejected at once with no pending request.
	{
		TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeWorker();
		Access::ApplyClassicGdl(*Worker);
		Access::CreateCharacter(*Worker, 5, "Newbie");
		FAcNativeSessionUpdate Update = Access::Read(*Worker);
		TestTrue(TEXT("created character is on roster"), Update.Characters.ContainsByPredicate(
			[](const FAcNativeCharacter& Entry) { return Entry.Id == 5 && Entry.Name == TEXT("Newbie"); }));
		uint32 Request = 0;
		TestFalse(TEXT("wrong name still refuses before classic GDL check"),
			Worker->RequestDeleteCharacter(5, TEXT("newbie"), Update.Revision, Request));
		TestFalse(TEXT("stale revision still refuses before classic GDL check"),
			Worker->RequestDeleteCharacter(5, TEXT("Newbie"), Update.Revision - 1, Request));

		const uint64 RevisionBefore = Update.Revision;
		TestTrue(TEXT("exact name admits and settles locally for same-session character"),
			Worker->RequestDeleteCharacter(5, TEXT("Newbie"), Update.Revision, Request));
		TestTrue(TEXT("rejection gets a nonzero request id"), Request != 0);
		Update = Access::Read(*Worker);
		TestEqual(TEXT("rejection matches returned request id"), Update.Deletion.RequestId, Request);
		TestTrue(TEXT("same-session delete rejects immediately"), Update.Deletion.State == EState::Rejected);
		TestEqual(TEXT("same-session delete tells player to log in again"), Update.Deletion.Message, SameSessionMessage);
		TestTrue(TEXT("same-session rejection advances revision"), Update.Revision > RevisionBefore);
		TestTrue(TEXT("nothing is queued to send on the wire"), Access::Take(*Worker).empty());
		TestFalse(TEXT("nothing stays pending in the deletion pump"), Access::Pump(*Worker, 10.0));
		TestTrue(TEXT("same-session character remains on the roster"), Update.Characters.ContainsByPredicate(
			[](const FAcNativeCharacter& Entry) { return Entry.Id == 5; }));

		// Subsequent actions are not blocked, and a character already present at login can still be deleted.
		uint32 OtherRequest = 0;
		TestTrue(TEXT("deleting a pre-existing character still admits after same-session rejection"),
			Worker->RequestDeleteCharacter(4, TEXT("Bea"), Update.Revision, OtherRequest));
		TestTrue(TEXT("pre-existing character still encodes its original slot"),
			Access::Take(*Worker) == AcCore::EncodeCharacterDelete("fixture", 2));
		Access::MarkSent(*Worker);
		// An F658 that omits Newbie settles Bea but keeps Newbie guarded until a server list actually includes it.
		Access::ReceiveRoster(*Worker, {{2, TEXT("Al"), 0, false}, {3, TEXT("Grey"), 600, false}},
			{{1, TEXT("Deleted"), 0, true}});
		Update = Access::Read(*Worker);
		TestTrue(TEXT("pre-existing deletion settles on F658"), Update.Deletion.State == EState::Succeeded);
		TestTrue(TEXT("omitted F658 keeps created character guarded"), Access::IsUnlistedCreated(*Worker, 5));
		TestFalse(TEXT("omitted character cannot be deleted"),
			Worker->RequestDeleteCharacter(5, TEXT("Newbie"), Update.Revision, OtherRequest));
		TestTrue(TEXT("omitted delete attempt queues nothing"), Access::Take(*Worker).empty());

		// A later F658 that lists Newbie clears its guard and lets deletion proceed on the wire.
		Access::ReceiveRoster(*Worker, {{2, TEXT("Al"), 0, false}, {3, TEXT("Grey"), 600, false},
			{5, TEXT("Newbie"), 0, false}}, {{1, TEXT("Deleted"), 0, true}});
		Update = Access::Read(*Worker);
		TestFalse(TEXT("F658 containing created character clears its guard"), Access::IsUnlistedCreated(*Worker, 5));
		TestTrue(TEXT("character now in a server F658 can be deleted"),
			Worker->RequestDeleteCharacter(5, TEXT("Newbie"), Update.Revision, OtherRequest));
		TestTrue(TEXT("now-listed character is pending on wire"),
			Access::Read(*Worker).Deletion.State == EState::Pending);
		TestTrue(TEXT("now-listed character encodes its active slot"),
			Access::Take(*Worker) == AcCore::EncodeCharacterDelete("fixture", 2));
		Access::MarkSent(*Worker);
		Access::ReceiveRoster(*Worker, {{2, TEXT("Al"), 0, false}, {3, TEXT("Grey"), 600, false}},
			{{1, TEXT("Deleted"), 0, true}, {5, TEXT("Newbie"), 0, true}});
		TestTrue(TEXT("now-listed deletion settles on deleted-set F658"),
			Access::Read(*Worker).Deletion.State == EState::Succeeded);

		// A created character that appears in F658's deleted set also has its guard cleared.
		Access::CreateCharacter(*Worker, 6, "Second");
		TestTrue(TEXT("second created character is guarded"), Access::IsUnlistedCreated(*Worker, 6));
		Access::ReceiveRoster(*Worker, {{2, TEXT("Al"), 0, false}}, {{6, TEXT("Second"), 0, true}});
		TestFalse(TEXT("deleted-set entry in F658 clears guard"), Access::IsUnlistedCreated(*Worker, 6));
	}

	// 4. ACE and GDLE (non-classic rules) remain unchanged.
	{
		TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeWorker();
		Access::CreateCharacter(*Worker, 5, "Newbie");
		uint32 Request = 0;
		TestTrue(TEXT("non-classic server admits same-session deletion normally"),
			Worker->RequestDeleteCharacter(5, TEXT("Newbie"), Access::Read(*Worker).Revision, Request));
		TestTrue(TEXT("non-classic same-session deletion stays pending"),
			Access::Read(*Worker).Deletion.State == EState::Pending);
		TestTrue(TEXT("non-classic same-session deletion encodes its slot"),
			Access::Take(*Worker) == AcCore::EncodeCharacterDelete("fixture", 3));
		Access::MarkSent(*Worker);

		// F658 without the character does NOT settle deletion on ACE/GDLE.
		Access::ReceiveRoster(*Worker, {{2, TEXT("Al"), 0, false}, {3, TEXT("Grey"), 600, false},
			{4, TEXT("Bea"), 0, false}}, {{1, TEXT("Deleted"), 0, true}});
		TestTrue(TEXT("ACE/GDLE deletion is not settled by F658 while pending"),
			Access::Read(*Worker).Deletion.State == EState::Pending);

		// Nor after timeout (Indeterminate); only F655 settles it.
		Access::Pump(*Worker, 101.0);
		TestTrue(TEXT("ACE/GDLE timeout marks indeterminate"),
			Access::Read(*Worker).Deletion.State == EState::Indeterminate);
		Access::ReceiveRoster(*Worker, {{2, TEXT("Al"), 0, false}, {3, TEXT("Grey"), 600, false},
			{4, TEXT("Bea"), 0, false}}, {{1, TEXT("Deleted"), 0, true}});
		TestTrue(TEXT("ACE/GDLE indeterminate deletion is not settled by F658"),
			Access::Read(*Worker).Deletion.State == EState::Indeterminate);
		Access::Accept(*Worker);
		TestTrue(TEXT("ACE/GDLE deletion still settles on F655"),
			Access::Read(*Worker).Deletion.State == EState::Succeeded);
	}
	return true;
}

#endif
