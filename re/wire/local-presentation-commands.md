# Local presentation commands

These commands change presentation without a server action. The native typed
chat path offers the complete line to Decal first. When the plugins leave the
line unhandled, the native command parser may publish a typed UI request; UE
applies it on the game thread. The request uses the native session's existing
ordered UI-event stream, not the shared-memory protocol or a text sentinel.

## Frame rate

The installed 2015 client registers `framerate` at handler VA `0x5715A0`.
With no arguments, the handler flips the byte at `0x871904` and calls the
framerate-display notice fanout at `0x47A450`. Arguments produce a usage
notice and leave the display alone. A live stock check on a generated
character observed the display flag change from zero to one and back to zero.

Fresh D3D9 backbuffer captures with the stock flag both off and on showed
no numeric frame-rate text. The title stayed `Asheron's Call`, and toggling
added no chat line. Original View therefore adds no display for this command.

Native `/framerate` and `@framerate` toggle a Remastered HUD readout of the
UE presentation rate. The native session does not own renderer state. Its
`FAcNativeFrameRateToggle` event projects to the internal
`EAcUiEventKind::FrameRateToggle`, and `UAcFrameRateDomain` owns the toggle
and Slate text. It counts presentation frames and sums their positive,
finite delta times over at least 0.25 seconds, then displays frames / seconds
with one decimal place. Unequal frame times are time-weighted. The readout
exists in Shipping and uses neither engine statistics nor debug drawing.

The text is centered eight Slate units below the viewport top, above HUD
elements and below windows, with no hit testing. Original View suppresses
it while retaining the shared toggle; returning to Remastered shows it if
still enabled. Leaving the world resets the toggle. This is a session
display toggle, not a saved player option or frame-rate limit.

The retail-backed route continues through stock's handler. Native requests
that reach a reader after the world has gone away affect no viewport.
