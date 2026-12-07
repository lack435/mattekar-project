"""ac1_shmem facade: the offline/live shared-memory reader for the AC bridge.

The implementation is split across ac1_shmem_{constants,model,checks,util,
mapping}; this module keeps the ac1_shmem name and re-exports every symbol so
callers that `import ac1_shmem as ac` and read `ac.<symbol>` are unchanged."""
from __future__ import annotations

import os as _os
import sys as _sys
_HERE = _os.path.dirname(_os.path.abspath(__file__))
if _HERE not in _sys.path:
    _sys.path.insert(0, _HERE)

try:  # package import (tools.harness.*)
    from tools.harness.ac1_shmem_constants import *  # noqa: F401,F403
    from tools.harness.ac1_shmem_constants import (  # noqa: F401
        _LEGACY_EVENTS_OFF, _LEGACY_HEADER_SIZE, _LEGACY_RESULTS_OFF,
    )
    from tools.harness.ac1_shmem_model import *  # noqa: F401,F403
    from tools.harness.ac1_shmem_model import (  # noqa: F401
        _frame_sequence_advanced, _legacy_slot_index, _seq_ge,
    )
    from tools.harness.ac1_shmem_checks import *  # noqa: F401,F403
    from tools.harness.ac1_shmem_util import *  # noqa: F401,F403
    from tools.harness.ac1_shmem_util import (  # noqa: F401
        _parse_ui_event,
    )
    from tools.harness.ac1_shmem_mapping import *  # noqa: F401,F403
except ImportError:  # pragma: no cover - flat/script import
    from ac1_shmem_constants import *  # noqa: F401,F403
    from ac1_shmem_constants import (  # noqa: F401
        _LEGACY_EVENTS_OFF, _LEGACY_HEADER_SIZE, _LEGACY_RESULTS_OFF,
    )
    from ac1_shmem_model import *  # noqa: F401,F403
    from ac1_shmem_model import (  # noqa: F401
        _frame_sequence_advanced, _legacy_slot_index, _seq_ge,
    )
    from ac1_shmem_checks import *  # noqa: F401,F403
    from ac1_shmem_util import *  # noqa: F401,F403
    from ac1_shmem_util import (  # noqa: F401
        _parse_ui_event,
    )
    from ac1_shmem_mapping import *  # noqa: F401,F403
