"""How many export steps fit in this PC's free memory, and what a step short of memory looks like (#8044).

Each step declares its peak (ExportStep.memory_mib). A step starts beside others only while its own
peak, and what the running steps have yet to grow to theirs, fit in the memory that is free: a PC with
8 GB works through the steps one or two at a time instead of paging. One step always runs, whatever is free.
"""
from __future__ import annotations

from tools import commit_charge
from tools.rendition import process_speed

_MIB = 1 << 20
# Left to Windows and the player's other programs.
RESERVE_BYTES = 1024 * _MIB
# A step that ends with less than this free ran short of memory, whatever its exit code says.
EXHAUSTED_BYTES = 256 * _MIB
# datpipe's own code (Program.OutOfMemoryExitCode), then Windows' and .NET's: STATUS_NO_MEMORY,
# STATUS_COMMITMENT_LIMIT, E_OUTOFMEMORY.
OUT_OF_MEMORY_EXIT_CODES = frozenset({12, 0xC0000017, 0xC000012D, 0x8007000E})
PLAYER_MESSAGE = ("Your PC ran out of free memory while Setup prepared the game files. "
                  "Close other programs, then try again. The work already done is kept.")


class MemoryBudget:
    """The memory the running steps claim, against what they hold and what is free."""

    def __init__(self):
        self.claimed = 0

    def fits(self, step) -> bool:
        """Whether `step` may start now. Unknown memory (0) leaves it to the CPU limit."""
        if not self.claimed:
            return True
        free = commit_charge.available_worker_memory()
        if not free:
            return True
        still_to_grow = max(0, self.claimed - process_speed.descendants_private_bytes())
        return still_to_grow + step.memory_mib * _MIB <= free - RESERVE_BYTES

    def claim(self, step) -> None:
        self.claimed += step.memory_mib * _MIB

    def release(self, step) -> None:
        self.claimed -= step.memory_mib * _MIB


def ran_out(exit_code: int) -> bool:
    """Whether a step that ended with `exit_code` failed for want of memory."""
    if not exit_code:
        return False
    return exit_code & 0xFFFFFFFF in OUT_OF_MEMORY_EXIT_CODES or 0 < commit_charge.available_worker_memory() < EXHAUSTED_BYTES
