#include "AcMeshRepPrecompute.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

// Issue #1671: a passing shippable run prunes exactly the store's own unvisited entries and
// crashed-store temporaries; -Out may name a directory that holds anything else.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMeshRepPrecomputePruneNameTest,
	"Mattekar.MeshRep.PrecomputePruneNames",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAcMeshRepPrecomputePruneNameTest::RunTest(const FString&)
{
	using AcMeshRepPrecompute::IsPrunableOutputFile;
	TSet<FString> Visited;
	Visited.Add(TEXT("0123456789abcdef.mkrep"));

	TestFalse(TEXT("visited entry is kept"),
		IsPrunableOutputFile(TEXT("0123456789abcdef.mkrep"), Visited));
	TestTrue(TEXT("unvisited entry is pruned"),
		IsPrunableOutputFile(TEXT("fedcba9876543210.mkrep"), Visited));
	TestTrue(TEXT("store temporary is pruned, even of a visited entry"),
		IsPrunableOutputFile(TEXT("0123456789abcdef.mkrep.00001a2b.0000000c.tmp"), Visited));

	TestFalse(TEXT("version marker is kept"),
		IsPrunableOutputFile(AcMeshRepPrecompute::GetShippedTierVersionFileName(), Visited));
	TestFalse(TEXT("lookalike temporary is kept"),
		IsPrunableOutputFile(TEXT("notes.mkrep.backup.tmp"), Visited));
	TestFalse(TEXT("temporary without the pid/counter suffix is kept"),
		IsPrunableOutputFile(TEXT("fedcba9876543210.mkrep.tmp"), Visited));
	TestFalse(TEXT("temporary with a non-hex suffix is kept"),
		IsPrunableOutputFile(TEXT("fedcba9876543210.mkrep.0000zzzz.0000000c.tmp"), Visited));
	TestFalse(TEXT("short-hash entry is kept"),
		IsPrunableOutputFile(TEXT("abcdef.mkrep"), Visited));
	TestFalse(TEXT("uppercase-hash entry is kept (the store writes lowercase)"),
		IsPrunableOutputFile(TEXT("FEDCBA9876543210.mkrep"), Visited));
	TestFalse(TEXT("other extension is kept"),
		IsPrunableOutputFile(TEXT("fedcba9876543210.mkrep.bak"), Visited));
	return true;
}
#endif
