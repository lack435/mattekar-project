# VTank Fellowship Manager recruit

The installed VTank Fellowship Manager resolves
bf83247053610d8db10e0ab54e80f1c1 through the private
[Hooks lookup](native-decal-skill-receiver.md). The stock resolver returns
CM_Fellowship::Event_Recruit. A generated peer's XP request to a stock leader
triggered this lookup and stock attempted the invite. The peer's invite
preference refused delivery in the witness.

The installed delegate declares a void x86 stdcall callback taking one
32-bit target object id. The native callback uses that delegate ABI and sends
the id through the existing [typed FellowshipRecruit action](decal-fellowship-hooks.md).
The action owns the session and target checks and sends the ordinary recruit
request. The authoritative server messages determine invite and roster state.
