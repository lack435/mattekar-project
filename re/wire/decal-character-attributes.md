# Decal character attributes and skill selector count

The paired public-interface sweep reads six IAttributeInfo children and the
character's effective attribute. Stock returns names and buffed values; native
has stubs for both and for EffectiveAttribute. The stock names follow the SDK
selectors: Strength (1), Endurance (2), Quickness (3), Coordination (4), Focus
(5), Self (6). They match the existing native formula-name mapping.

Creation is the decoded attribute's initial level. Base adds its purchased
ranks. Exp preserves the existing signed 32-bit presentation of experience
spent. Buffed and EffectiveAttribute use the current primary-attribute
enchantment calculation over the accepted qualities. That calculation has no
portal formula dependency. A newly requested attribute child snapshots the
same accepted record and derived value, preserving the existing child ownership
behavior. A later request sees subsequent updates.

The retained stock character has 38 described skill records but SkillCount
reports 55. The installed SDK's highest skill selector is Summoning (54), with
holes in its named enum. The matching extent is the native projection rule
inferred from those observations: SkillCount describes the numeric selector
extent, including those holes, rather than counting present quality records.
It does not make a missing skill record available through Skill or alter the
separate legacy IACHooks skill/advancement APIs.

The first public sweep's attribute values are unbuffed 9999. This establishes
the missing callable surface; nonzero modifier behavior is additionally covered
through generated description and enchantment messages in the native fixture.
Private paired records remain under
`Y:\AC\Reports\6814\20261204-paired-v3\`.
