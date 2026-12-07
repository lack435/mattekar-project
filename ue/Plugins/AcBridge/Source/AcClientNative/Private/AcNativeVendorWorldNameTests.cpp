#include "AcNativeSessionWorker.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"
#include "SocketSubsystem.h"

using FAcNativeVendorWorldNameTestAccess = TAcNativeSessionWorkerTestAccess<struct FAcNativeVendorWorldNameTestAccessTag>;
template <>
struct TAcNativeSessionWorkerTestAccess<FAcNativeVendorWorldNameTestAccessTag>
{
	static constexpr uint32 Arrow = 0x80005678;
	static TUniquePtr<FAcNativeSessionWorker> MakeWorker()
	{
		FString Password;
		TUniquePtr<FAcNativeSessionWorker> Worker = MakeUnique<FAcNativeSessionWorker>(
			*ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM), TEXT("127.0.0.1"), 9000,
			TEXT("fixture"), Password, FString());
		Worker->Publish(EAcNativeSessionPhase::InWorld);
		return Worker;
	}
	static bool VendorStock(FAcNativeSessionWorker& Worker, uint32 AmountAndTag, uint32 StackSizes, bool bHasPlural = true)
	{
		// A synthetic VendorInfo with one modern Arrow description: raw count 1, maximum 1000,
		// and its singular/plural names. The profile's signed amount controls the display supply.
		std::vector<uint32> Words = {0xF7B0, 0x50000001, 1, 0x0062,
			0x70000001, 0x100, 0, 100000, 1, 0x3F800000, 0x3FACCCCD, 0, 0, 0, 1,
			AmountAndTag, Arrow, bHasPlural ? 0x3001u : 0x3000u, 0x72410005, 0x00776F72, 300, 0x100, 0};
		if (bHasPlural)
		{
			Words.insert(Words.end(), {0x72410006, 0x73776F72});
		}
		Words.push_back(StackSizes);
		AcCore::FInboundMessage Message;
		const bool bDecoded = Worker.WorldState.Consume(reinterpret_cast<const uint8*>(Words.data()), Words.size() * sizeof(uint32), Message, 5.0)
			== AcCore::EInboundDecode::Decoded;
		Worker.Vendor.Id = 0x70000001;
		return bDecoded;
	}
	static uint32 RawStackSize(const FAcNativeSessionWorker& Worker)
	{
		return Worker.WorldState.GetVendor()->Items[0].Description->StackSize;
	}
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeVendorWorldNameTest,
	"Mattekar.NativeCore.Gameplay.Commerce.VendorWorldName",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeVendorWorldNameTest::RunTest(const FString& Parameters)
{
	using Access = FAcNativeVendorWorldNameTestAccess;
	TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeWorker();
	FAcNativeWorldName Answer;
	if (!TestTrue(TEXT("unlimited vendor stock decodes"), Access::VendorStock(*Worker, 0xFFFFFFFF, 0x03E80001)))
	{
		return false;
	}
	TestTrue(TEXT("vendor stock is named"), Worker->QueryWorldName(Access::Arrow, Answer));
	TestEqual(TEXT("unlimited stock displays its maximum stack"), Answer.StackSize, 1000u);
	TestEqual(TEXT("the display stack uses the plural name"), Answer.Name, FString(TEXT("Arrows")));
	TestEqual(TEXT("the authoritative description keeps its server count"), Access::RawStackSize(*Worker), 1u);
	TestTrue(TEXT("finite vendor stock decodes"), Access::VendorStock(*Worker, 0xFF000078, 0x03E80001));
	TestTrue(TEXT("finite stock is named"), Worker->QueryWorldName(Access::Arrow, Answer));
	TestEqual(TEXT("finite supply bounds the display stack"), Answer.StackSize, 120u);
	TestTrue(TEXT("stock without a plural decodes"), Access::VendorStock(*Worker, 0xFFFFFFFF, 0x03E80001, false));
	TestTrue(TEXT("stock without a plural is named"), Worker->QueryWorldName(Access::Arrow, Answer));
	TestEqual(TEXT("the native name query derives the missing plural"), Answer.Name, FString(TEXT("Arrows")));
	TestTrue(TEXT("non-stack vendor stock decodes"), Access::VendorStock(*Worker, 0xFFFFFFFF, 1));
	TestTrue(TEXT("non-stack stock is named"), Worker->QueryWorldName(Access::Arrow, Answer));
	TestEqual(TEXT("non-stack stock displays one"), Answer.StackSize, 1u);
	TestEqual(TEXT("one uses the singular name"), Answer.Name, FString(TEXT("Arrow")));
	return true;
}

#endif
