#if WITH_DEV_AUTOMATION_TESTS

#include "IPythonScriptPlugin.h"
#include "Misc/AutomationTest.h"

// Issue #4428: the editor crashed in Python's cyclic GC. A bound engine method
// (builtin_function_or_method_with_closure) derives from PyCFunction_Type and inherited its weak list offset, which lay
// past the end of the smaller object, so the collector read whatever the allocator had left there as a weak reference
// list. The engine fork's fix/python-closure-weakref-offset gives the type its own. The checks run in that order so a
// regression fails the test before the last one can crash the editor.
static const TCHAR* BoundMethodChecks = TEXT(R"PY(
import gc, weakref, unreal

method = unreal.Vector(1.0, 2.0, 3.0).length
kind = type(method)
assert kind.__weakrefoffset__ + 8 <= kind.__basicsize__, (
    f'{kind.__name__}: weak list at {kind.__weakrefoffset__} past its {kind.__basicsize__} bytes')
for other in {type(value) for value in gc.get_objects()}:
    offset = other.__weakrefoffset__
    if offset > 0 and not other.__itemsize__ and not other.__flags__ & (1 << 9):
        assert offset + 8 <= other.__basicsize__, f'{other.__module__}.{other.__name__}: weak list past the object'

# A weak reference to a bound method lives and dies with it.
ref = weakref.ref(method)
assert ref() is method
del method
gc.collect()
assert ref() is None, 'a dead bound method left its weak reference alive'

# The crash: bound methods past the plugin's 256-entry free list, each in a cycle only the collector frees.
vector = unreal.Vector(1.0, 2.0, 3.0)
for _ in range(4):
    filler = [bytes([0xff]) * 31 for _ in range(4096)]
    del filler
    for _ in range(1024):
        cycle = [vector.length]
        cycle.append(cycle)
    gc.collect()
)PY");

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcPythonBoundMethodWeakRefTest, "Mattekar.Editor.Python.BoundMethodWeakRefs",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcPythonBoundMethodWeakRefTest::RunTest(const FString&)
{
	IPythonScriptPlugin* Python = IPythonScriptPlugin::Get();
	if (!TestTrue(TEXT("Python is initialized"), Python && Python->IsPythonInitialized()))
	{
		return false;
	}
	FPythonCommandEx Command{};
	Command.ExecutionMode = EPythonCommandExecutionMode::ExecuteFile;
	Command.FileExecutionScope = EPythonFileExecutionScope::Private;
	Command.Command = BoundMethodChecks;
	if (!Python->ExecPythonCommandEx(Command))
	{
		AddError(Command.CommandResult.IsEmpty() ? TEXT("The bound method checks failed; see the Output Log.") : Command.CommandResult);
		return false;
	}
	return true;
}

#endif
