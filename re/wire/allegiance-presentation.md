# Retail allegiance presentation

The retail allegiance panel reads the native core's latest [AllegianceUpdate
profile](social-events.md#allegiance-profile). It takes membership counts,
relationships, and member names, levels, ranks and XP from the profile.
The root is the monarch. The local member's parent is the patron and
members with the local character as parent are the direct vassals.

The reader pairs that profile with a complete retail snapshot for the
same character and bridge epoch. Both views must agree on the monarch,
patron, membership counts, and direct vassals. Each displayed member must
also match the retail rank, gender and heritage used to select the title.
The snapshot supplies title text, display order and fields omitted by the
profile version. It also supplies the generation and identity used by
[retail actions](social-actions.md#allegiance) and the pending swear
confirmation with its server context.

Until a complete pair is available, the panel uses the retail snapshot.
An in-progress snapshot write cannot publish a new pair. Reconnects,
player identity changes and message ring resets invalidate the native view.
The retail source can be selected with `ac.DomainSource.Allegiance bridge`
or `-MattekarAllegianceSource=bridge`.
