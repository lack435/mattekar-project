#pragma once

#include "AcLobbyStatus.h"
#include "AcServerDataFetch.h"
#include "AcServerDataList.h"
#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Templates/SharedPointer.h"

class IConsoleVariable;
class IHttpRequest;

/**
 * #10013: the signed list of servers that publish the DAT records they changed. The copy a player has is used at once;
 * a newer one from our release host replaces it. Without a good list no server is listed, and logins are as ever.
 */
class FAcLobbyServerDataSource final : public TSharedFromThis<FAcLobbyServerDataSource>
{
public:
	~FAcLobbyServerDataSource();

	/** Reads the player's copy and asks for the newest. Does nothing unless ac.ServerData is on. */
	void Open(const FString& StoreDirectory);
	/** No copy is here yet and the first is on its way: a login waits these few seconds, as the server may be listed. */
	bool IsFirstListComing() const { return List.Number == 0 && Request.IsValid(); }
	const FAcServerDataEntry* Find(const FString& Host, int32 Port) const { return List.Find(Host, Port); }
	/** Take the list these bytes hold; false for a bad or an older one, and the present one stays. */
	bool Accept(TConstArrayView<uint8> Bytes);

private:
	friend class FAcLobbyFolderWaitTest;
	friend class FAcLobbyServerDataLoginTest;
	friend class FAcLobbyServerDataSourceTest;

	FAcServerDataList List;
	FString PublicKey;
	bool bAllowPlainHttp = false;
	FString CopyPath;
	TSharedPtr<IHttpRequest, ESPMode::ThreadSafe> Request;
};

namespace AcLobbyServerData
{
	/** On for the test channel only, and never over what the player set. */
	bool ApplyChannelDefault(IConsoleVariable& Variable, const FString& Channel);
	/** ac.ServerData is on for the test channel. */
	void ApplyStartupDefault();

	FAcLobbyStatusMessage DescribeProgress(const FAcServerDataProgress& Progress);
	/** Why the login stopped; bCanRetry when the server is saved here, so the status can offer to try again. */
	FAcLobbyStatusMessage DescribeFailure(EAcServerDataOutcome Outcome, bool bCanRetry);
	/** What the player is told when the login goes on with an earlier set; empty otherwise. */
	FText DescribeEarlierSet(const FAcServerDataResult& Result);
}
