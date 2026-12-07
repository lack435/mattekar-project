# Decal UI element geometry

The installed x86 Decal SDK declares `IACHooks.UIElementLookup(long id, long* value)`
and `IACHooks.UIElementRegionRect(long id, RECT* value)`. A stock observer called
the rectangle accessor only after lookup returned `S_OK` and a nonzero value.
A missing lookup is not safe to follow with a stock rectangle call.

The stock client returned the following rectangles at 1024 x 768.

| Element | ID | Left | Top | Right | Bottom |
| --- | --- | ---: | ---: | ---: | ---: |
| Chat | `0x10000601` | 0 | 668 | 409 | 767 |
| Vitals | `0x100005FA` | 432 | 0 | 591 | 57 |
| Radar | `0x100006D2` | 904 | 0 | 1023 | 139 |

The last row touches pixel 1023, and the chat touches pixel 767. The native adapter
uses inclusive right and bottom edges for this SDK call. The stock run measured
the visible default placement. The witness did not read through the lookup value
or establish the stock response for a hidden element or an unknown ID.

Native uses the visible host box in Original View, including its drag and resize
preview, and the visible panel frame in Remastered. The Vitals ID reports the
active Vitals layout in either view. Coordinates use the native Decal overlay
region with origin (0, 0) and follow its scale when the viewport exceeds the
overlay limit. UE publishes geometry independently of sidecar graphics and at
the end of the retail UI domain's placement tick.

A shown supported element returns `S_OK` with a stable, distinct, process-local
opaque lookup value. Plugins use the element ID to read its rectangle. The value
has no retail object layout. An unavailable supported element returns `S_FALSE`
and a zeroed result. Unsupported IDs retain `E_NOTIMPL`. The projection implements
this read surface for Chat, Vitals, and Radar.

Panels (`0x100005FF`) answers in Original View only (E_NOTIMPL in Remastered). A
closed Panels window answers its placed box, not `S_FALSE`. That is inferred,
not measured: Mag-Tools' `/mt fellow create` reads the Panels box and then posts
F12 to open the window, clicking at offsets from that box (#7090).
