#include "AcLastPlayedLook.h"

#include "AcCharacterLooks.h"
#include "AcLobbyStore.h"
#include "AcLocalSettingsScope.h"
#include "AcNativeCharacterLook.h"

static TOptional<FAcLastPlayedLook> FindLastPlayedLook(const FString& Scope, const FString& DatDirectory)
{
	const TMap<uint32, FAcCharacterLook> Looks = AcCharacterLooks::LoadAll(AcCharacterLooks::Directory(Scope));
	const FAcCharacterLook* Last = AcCharacterLooks::FindLastPlayed(Looks);
	FAcNativeCharacterAppearance Appearance;
	if (!Last || !AcComposeCharacterLook(Last->Look, DatDirectory, Appearance))
	{
		return {};
	}
	FAcLastPlayedLook Found;
	Found.AccountScope = Scope;
	Found.CharacterId = Last->Look.CharacterId;
	Found.Heritage = static_cast<uint32>(FMath::Max(Last->Look.Heritage, 0));
	Found.Look = *Last;
	Found.Composed = FAcComposedLook::Make(MoveTemp(Appearance));
	return Found;
}

void FAcLastPlayedLookFinder::Follow(const FAcLobbyState& State, TFunctionRef<FString()> FindDatDirectory, double NowSeconds)
{
	const FAcLobbyServer* Server = State.FindServer(State.LastServerId);
	const FAcLobbyAccount* Account = State.FindAccount(State.LastAccountId);
	const FString Scope = Server && Account ? AcLocalSettingsScope::DeriveAccountScope(
		Server->Host, static_cast<uint16>(Server->Port), Account->UserName) : FString();
	const FString Key = Scope.IsEmpty() ? FString(TEXT("-")) : Scope + TEXT("|") + Server->DatFolderId;
	if (Key != Chosen)
	{
		Chosen = Key;
		ChosenSeconds = NowSeconds;
	}
	if (Key == Wanted && bNoDats && NowSeconds - LookedSeconds >= NoDatsRetrySeconds)
	{
		Wanted.Reset();
	}
	if (Key == Wanted || (!Wanted.IsEmpty() && NowSeconds - ChosenSeconds < SettleSeconds))
	{
		return;
	}
	Wanted = Key;
	Task = {};
	LookedSeconds = NowSeconds;
	const FString DatDirectory = Scope.IsEmpty() ? FString() : FindDatDirectory();
	const bool bStillNoDats = bNoDats && DatDirectory.IsEmpty() && !Scope.IsEmpty();
	bNoDats = !Scope.IsEmpty() && DatDirectory.IsEmpty();
	if (DatDirectory.IsEmpty())
	{
		if (!bStillNoDats || !bAnswered)
		{
			Found.Reset();
			bAnswered = true;
			++Revision;
		}
		return;
	}
	Task = UE::Tasks::Launch(UE_SOURCE_LOCATION,
		[Scope, DatDirectory]() { return FindLastPlayedLook(Scope, DatDirectory); }, UE::Tasks::ETaskPriority::BackgroundNormal);
}

uint32 FAcLastPlayedLookFinder::GetRevision()
{
	if (Task.IsValid() && Task.IsCompleted())
	{
		Found = MoveTemp(Task.GetResult());
		Task = {};
		bAnswered = true;
		++Revision;
	}
	return Revision;
}

void FAcLastPlayedLookFinder::Reset()
{
	Chosen.Reset();
	Wanted.Reset();
	bAnswered = false;
	bNoDats = false;
	Task = {};
	Found.Reset();
}
