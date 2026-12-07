# Decal SetIdleTime

Installed VTank references HooksWrapper.SetIdleTime(double), which calls
IACHooks.SetIdleTime. The argument is a local input-idle logout threshold in
seconds. It does not reset the last-input timestamp, set AFK, or send a game
action.

## Retail behavior

In Decal.dll 2.9.8.3, IACHooks vtable slot 15 (DLL RVA 0x264C0) reads a target
pointer from DLL RVA 0x45B64. If that pointer is null, it returns S_FALSE.
Otherwise it makes the target's eight bytes writable with VirtualProtect,
stores the incoming double, restores the original protection and returns S_OK.
The COM stack is balanced (ret 0xC).

One passive read on a generated hidden sim-only stock character resolved the
target to acclient.exe RVA 0x3CEB70 (VA 0x7CEB70), whose value was 1200.0.
One bounded public-SDK control then observed:

| Call | HRESULT | Target value after return |
|---|---|---|
| SetIdleTime(1210.5) | S_OK | 1210.5 |
| SetIdleTime(1200.0), restoring the original value | S_OK | 1200.0 |

The setter emitted no ClientDispatch game action. The observer retained normal
background traffic separately. This short control did not wait for idle logout
or exercise zero, negative or nonfinite retail values.

The client idle tick compares elapsed input-idle time with this threshold;
[the existing global notes](../offsets/globals.md) describe the timer and
last-input timestamp. The injected bridge's idle guard already suppresses the
ordinary 20-minute logout by periodically refreshing that timestamp near the
default limit. Changing the threshold and refreshing the timestamp are distinct
operations.

## Native compatibility boundary

The native session has no input-idle logout timer. Its in-world application
deadline is unlimited; transport, login and explicit logoff deadlines serve
other purposes. SetIdleTime therefore remains a successful local compatibility
no-op for finite, nonnegative values, recorded in the host's action diagnostics.
It does not need an action-channel request or a protocol version change.

The existing host guard returns E_INVALIDARG for a negative or nonfinite value.
This guard is native policy, not a measured retail rejection rule. User- and
server-initiated logout retain their ordinary behavior. A future input-idle
logout feature would need to revisit this compatibility boundary.
