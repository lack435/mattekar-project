#if WITH_DEV_AUTOMATION_TESTS

#include "AcLobbyLink.h"
#include "AcNativeLauncherLogin.h"
#include "Misc/AutomationTest.h"
#include "ac_lobby_link.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeLauncherLoginTest, "AcBridge.NativeLauncherLogin.DecodeAndCharacter",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeLauncherLoginTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	uint8 Frame[AC_LOBBY_MAX_BODY + 4]{};
	AcLobbyWriter Writer{};
	AcLobby_Begin(&Writer, Frame, sizeof(Frame), AC_LOBBY_LAUNCHER_LOGIN);
	AcLobby_AddText(&Writer, AC_LOBBY_FIELD_VERSION, "1");
	AcLobby_AddText(&Writer, AC_LOBBY_FIELD_HOST, "host.example.org");
	AcLobby_AddText(&Writer, AC_LOBBY_FIELD_PORT, "9000");
	AcLobby_AddText(&Writer, AC_LOBBY_FIELD_EMULATOR, "ACE");
	AcLobby_AddText(&Writer, AC_LOBBY_FIELD_ACCOUNT, "synthetic");
	AcLobby_AddText(&Writer, AC_LOBBY_FIELD_PASSWORD, "synthetic-test-value");
	AcLobby_AddText(&Writer, AC_LOBBY_FIELD_CHARACTER, "Hero");
	const uint32 Size = AcLobby_Finish(&Writer);
	FAcLobbyLoginRequest Request;
	TestTrue(TEXT("Decode the host's one-shot record"), AcLobbyLinkCodec::DecodeLauncherLogin(
		TConstArrayView<uint8>(Frame + 4, Size - 4), Request));
	TestEqual(TEXT("Password survives the private handoff"), Request.Password, FString(TEXT("synthetic-test-value")));
	TestEqual(TEXT("Requested character"), Request.Character, FString(TEXT("Hero")));
	TestEqual(TEXT("Server port"), Request.Port, 9000);
	Frame[4] = AC_LOBBY_LOGIN;
	TestFalse(TEXT("Wrong direction is refused"), AcLobbyLinkCodec::DecodeLauncherLogin(
		TConstArrayView<uint8>(Frame + 4, Size - 4), Request));
	TestTrue(TEXT("Refusal scrubs the previous credential"), Request.Password.IsEmpty());
	FMemory::Memzero(Frame, sizeof(Frame));
	const TArray<FAcNativeCharacter> Characters{{1, TEXT("Other"), 0, false}, {2, TEXT("Hero"), 0, false},
		{3, TEXT("Deleted"), 0, true}, {4, TEXT("Waiting"), 30, false}};
	TestEqual(TEXT("Case-insensitive exact name"), AcFindLauncherCharacter(Characters, TEXT("hErO")), 2u);
	TestEqual(TEXT("Missing name never substitutes another"), AcFindLauncherCharacter(Characters, TEXT("Absent")), 0u);
	TestEqual(TEXT("No requested name leaves roster"), AcFindLauncherCharacter(Characters, TEXT("")), 0u);
	TestEqual(TEXT("Deleted character is unavailable"), AcFindLauncherCharacter(Characters, TEXT("Deleted")), 0u);
	TestEqual(TEXT("Greyed character is unavailable"), AcFindLauncherCharacter(Characters, TEXT("Waiting")), 0u);
	// #6550: an admin account's roster names carry the server's '+'; the launcher's name does not.
	const TArray<FAcNativeCharacter> Admin{{5, TEXT("+Vafomono"), 0, false}, {6, TEXT("+Twin"), 0, false},
		{7, TEXT("Twin"), 0, false}, {8, TEXT("+Gone"), 0, true}};
	TestEqual(TEXT("A plain name enters its admin character"), AcFindLauncherCharacter(Admin, TEXT("vafomono")), 5u);
	TestEqual(TEXT("The marked name still matches itself"), AcFindLauncherCharacter(Admin, TEXT("+Vafomono")), 5u);
	TestEqual(TEXT("An exact name wins over the marked one"), AcFindLauncherCharacter(Admin, TEXT("Twin")), 7u);
	TestEqual(TEXT("A marked request never drops its mark"), AcFindLauncherCharacter(Characters, TEXT("+Hero")), 0u);
	TestEqual(TEXT("A deleted admin character is unavailable"), AcFindLauncherCharacter(Admin, TEXT("Gone")), 0u);
	const TArray<FAcNativeCharacter> Shadowed{{9, TEXT("+Twin"), 0, false}, {10, TEXT("Twin"), 30, false},
		{11, TEXT("+Pair"), 0, false}, {12, TEXT("Pair"), 0, true}};
	TestEqual(TEXT("A greyed exact name never falls back to the marked one"),
		AcFindLauncherCharacter(Shadowed, TEXT("Twin")), 0u);
	TestEqual(TEXT("A deleted exact name never falls back to the marked one"),
		AcFindLauncherCharacter(Shadowed, TEXT("Pair")), 0u);
	const TArray<FAcNativeCharacter> Reused{{13, TEXT("Hero"), 0, true}, {14, TEXT("+Hero"), 0, false},
		{15, TEXT("Hero"), 0, false}};
	TestEqual(TEXT("An available exact name still wins past a deleted one"),
		AcFindLauncherCharacter(Reused, TEXT("Hero")), 15u);
	return true;
}

#endif
