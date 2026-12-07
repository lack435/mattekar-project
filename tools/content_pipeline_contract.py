"""Shared DAT prerequisites and editor reconcile result code."""

REQUIRED_DATS = (
    "client_portal.dat",
    "client_cell_1.dat",
    "client_highres.dat",
    "client_local_English.dat",
)

# The cookless editor reconcile deliberately defers while the editor holds the Local set.
# Its scheduled caller treats this as a clean no-op, but must not package unreconciled map blobs.
EDITOR_RECONCILE_DEFERRED = 3
