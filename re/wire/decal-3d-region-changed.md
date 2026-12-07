# Decal AC3DRegionChanged

The installed x86 Decal Automation interface declares
`IACHooksEvents.AC3DRegionChanged(left, top, right, bottom)` at DISPID 7.
All coordinates are signed 32-bit integers (`VT_I4`). `IDispatch::Invoke`
receives them in the order bottom, right, top, left.

Use the effective rectangle that the native overlay already applies and that
`IACHooks.AC3DRegionRect` returns. Its origin is `(0, 0)`. Publish a callback
synchronously after updating the getter on a valid size change. An unchanged
size or an empty request leaves the rectangle and its callback count unchanged.

During the generated native baseline, restoring and resizing the editor
changed the active region from 1682x903 to 1963x919, then 1602x717 and back to
1682x903. The SDK observer could read each new rectangle. It received no
region callbacks on that baseline. Private evidence:
AC/Reports/6787/20261204-htpc-region.

Stock deliberate-resize timing is unverified. The paired stock startup capture
recorded six notifications, including repeated rectangles of 800x600 and
1024x768. That startup sequence leaves the live resize trigger and ordering
unverified. The native rule follows its existing effective size update.
