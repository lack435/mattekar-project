# Retail screen notices

The world viewport has a separate presentation for transient game text
(`gmSpewBoxUI`). It is not a chat tab. The same message can also be routed
to chat according to that window's filters. See [chat](ui-chat.md).

The notice handler at VA `0x4D6D00` queues only chat type `0x1A`. The
bridge publishes this type with the screen-text flag. The update at
`0x4D6A50` formats the queued notice, assigns opaque yellow, and inserts
the row at index zero. If it is equal to the previous first row, that
row is removed before the insertion so the new notice starts its own
timer. After insertion, excess rows drop off the bottom.

The installed viewport layout `0x2100000F` places element `0x10000046`
at y = 20 with edges `3132`, horizontally centered. Its base is
`0x21000011` / `0x10000048`. The list (`0x10000049`) is 450 x 72 pixels
and holds four instances of the 450 x 18 text template `0x1000004A`.
Its centering, font and text insets come from the installed template. The
notice draws over the world and behind the gameplay windows, so the
default top-center vitals can cover the middle of the text.

A stock D3D9 readback after a healing-kit refusal for untrained Healing showed the
first notice at full intensity in the first rendered frame and at 4.951 s.
It was absent at 5.051 s with no intermediate fade measured. The hosted
notice holds for five seconds and then disappears.
