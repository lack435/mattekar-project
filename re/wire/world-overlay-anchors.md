# World overlay anchors

Native and retail-backed Remastered use the same world-overlay anchor policy.
The primary mesh supplies the top centre for nameplates and creature combat
text, and the quarter-height point for falling player combat text. Followers,
held equipment and effects do not contribute. Missing geometry uses the
existing human-height fallback.

Runtime skeletal culling bounds grow when a newly admitted animation reaches
outside the previous box. Restored outfits also include the shared rig's
current culling box when they build. Those boxes describe animation history,
not a stable reference height. A normal Cheer followed by an outfit rebuild
can therefore move an idle actor's overlay without changing its pose.

Before the first culling-bound growth, retain that mesh's original bounds as
transient asset user data. Overlay anchors use the retained box, transformed
by the primary component, while rendering continues to use the grown box.
Later growth never replaces the retained box. A mesh that has never grown
uses its current reference bounds. The rule is geometry-based and applies
equally to humanoids and nonhuman creatures; it adds no backend-specific
screen offset or wire/shared-memory field.
