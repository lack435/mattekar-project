"""Restart PIE around editor work that cannot run in a play session, and put the review view back.

Through the editor console (or editor MCP ExecConsole), with the view framed in PIE:

    py <repo>/ue/Tools/pie_restart_review.py restart
    py <repo>/ue/Tools/pie_restart_review.py restart "import import_tomb_room as t; t.materials(t.payload())"
    py <repo>/ue/Tools/pie_restart_review.py status

or from editor Python, pie_restart_review.restart(work) with a callable. The editor and the game
client keep running. The rendered view is bookmarked in absolute centimetres (position, rotation,
FOV), PIE stops, the work runs (an import, a material graph rebuild: #2522), PIE starts again in
the level viewport, and once the bridge is back in world and the cells around the view have
stopped streaming in, the view is put back and handed to the free camera (ac.Cine.Free) at that
exact pose, so the reviewer can fly on at once; `ac.Cine.Free 0` returns to the follow camera.
The client owns the character, so its position and facing survive the restart untouched.

A failing work step is reported (work_error) and PIE still restarts at the bookmark. Read the
`PIE_RESTART {json}` lines, not the console dispatch result; `ready` is the end state.
"""
import json
from pathlib import Path
import sys
import time
import traceback

import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
import art_preview_session as preview

STATE = "_mattekar_pie_restart_review"
STOP_S, START_S, CONNECT_S, STREAM_S, FREE_S = 60, 120, 180, 90, 5
# The cells around the view count as loaded once the static meshes near it stop growing: within
# 1% (or 3) across three seconds, as flames and occupants come and go while a room stands still.
NEAR_CM, STEADY_SAMPLES, SAMPLE_S = 6000.0, 6, 0.5


def steady(samples):
    return (len(samples) == STEADY_SAMPLES and min(samples) > 0 and
            max(samples) - min(samples) <= max(3, max(samples) // 100))


def level_editor():
    return unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)


def nearby_meshes(current, bookmark):
    """Visible static mesh components whose origin lies within NEAR_CM of the bookmarked view."""
    origin = preview.xyz(unreal.GameplayStatics.get_world_origin_location(current))
    camera = [a - b for a, b in zip(bookmark["position_cm"], origin)]
    count = 0
    for actor in unreal.GameplayStatics.get_all_actors_of_class(current, unreal.Actor):
        for component in actor.get_components_by_class(unreal.StaticMeshComponent):
            if component.static_mesh and component.is_visible():
                location = preview.xyz(component.get_world_location())
                if sum((a - b) ** 2 for a, b in zip(location, camera)) <= NEAR_CM ** 2:
                    count += 1
    return count


class Restart:
    def __init__(self, work=None, label="restart"):
        self.work = work
        self.label = label
        self.state = "idle"
        self.error = None
        self.work_error = None
        self.bookmark = None
        self.camera_file = None
        self.deadline = 0
        self.next_try = 0
        self.samples = []
        self.started = 0
        self.seconds = {}
        self.tick_handle = None
        self.ticking = False

    def begin(self, bookmark=None):
        current = preview.world()
        if not current:
            raise ValueError("Start PIE and frame the view first")
        self.bookmark = bookmark or preview.camera_bookmark(current)
        preview.check_bookmark(self.bookmark)
        self.started = time.monotonic()
        level_editor().editor_request_end_play()
        self.enter("stopping", STOP_S)
        self.tick_handle = unreal.register_slate_post_tick_callback(self.tick)
        self.report()
        return self

    def enter(self, state, timeout):
        self.seconds[self.state] = round(time.monotonic() - self.started, 1)
        self.state = state
        self.deadline = time.monotonic() + timeout
        self.next_try = 0

    def tick(self, _delta):
        # The work (an import saving packages, a material compile) pumps Slate, which runs this
        # post-tick callback again; a nested pass must not advance the state a second time.
        if self.ticking:
            return
        self.ticking = True
        try:
            self.advance()
        except Exception as error:
            self.finish("failed", str(error))
        finally:
            self.ticking = False

    def advance(self):
        now = time.monotonic()
        if self.state == "stopping":
            if preview.world():
                if now >= self.deadline:
                    raise RuntimeError("PIE did not stop within %d seconds" % STOP_S)
                return
            self.enter("working", 0)
        elif self.state == "working":
            if self.work:
                try:
                    self.work()
                except Exception:
                    self.work_error = traceback.format_exc(limit=8)
                    print("PIE_RESTART work failed; restarting PIE anyway\n" + self.work_error)
            level_editor().editor_request_begin_play()
            self.enter("starting", START_S)
        elif self.state == "starting":
            if not preview.world():
                if now >= self.deadline:
                    raise RuntimeError("PIE did not start within %d seconds (is a level viewport open?)" % START_S)
                return
            self.enter("connecting", CONNECT_S)
        elif self.state == "connecting":
            current = preview.world()
            if not current:
                raise RuntimeError("PIE ended while the view was being restored")
            if preview.camera_at(current, self.bookmark):
                self.samples = []
                self.enter("streaming", STREAM_S)
                return
            if now >= self.deadline:
                raise RuntimeError("The bridge did not take the bookmarked view within %d seconds; "
                                   "is the client in world? (AC_CINE in the editor log)" % CONNECT_S)
            if now >= self.next_try:
                # Refused until the bridge is back in world; the still also hides the follow
                # camera's start-up framing while the room streams in.
                self.camera_file = preview.hold_camera(current, self.bookmark, "pie_restart_camera.json")
                self.next_try = now + 2
        elif self.state == "streaming":
            current = preview.world()
            if not current:
                raise RuntimeError("PIE ended while the view was being restored")
            if now < self.next_try:
                return
            self.next_try = now + SAMPLE_S
            self.samples = (self.samples + [nearby_meshes(current, self.bookmark)])[-STEADY_SAMPLES:]
            settled = steady(self.samples)
            if settled or now >= self.deadline:
                if not settled:
                    print("PIE_RESTART streaming still changing after %d seconds; restoring anyway" % STREAM_S)
                # The free camera starts exactly where the held still is.
                unreal.SystemLibrary.execute_console_command(current, "ac.Cine.Free 1")
                self.enter("restoring", FREE_S)
        elif self.state == "restoring":
            current = preview.world()
            if current and preview.camera_at(current, self.bookmark):
                self.finish("ready")
            elif now >= self.deadline:
                raise RuntimeError("The free camera did not start at the bookmark (AC_CINE in the editor log)")

    def finish(self, state, error=None):
        if self.tick_handle is not None:
            unreal.unregister_slate_post_tick_callback(self.tick_handle)
            self.tick_handle = None
        if self.camera_file:
            # A hold lasts until ac.Cine.Stop; on success the free camera has already replaced it.
            current = preview.world()
            if state != "ready" and current:
                unreal.SystemLibrary.execute_console_command(current, "ac.Cine.Stop")
            self.camera_file.unlink(missing_ok=True)
            self.camera_file = None
        self.seconds[self.state] = round(time.monotonic() - self.started, 1)
        self.state = state
        self.error = error
        self.report()

    def status(self):
        return {"label": self.label, "state": self.state, "error": self.error, "work_error": self.work_error,
                "bookmark": self.bookmark, "nearby_meshes": self.samples[-1:] or None, "seconds": self.seconds}

    def report(self):
        print("PIE_RESTART " + json.dumps(self.status(), ensure_ascii=True))


def busy():
    previous = getattr(unreal, STATE, None)
    return previous if previous and previous.tick_handle is not None else None


def restart(work=None, label="restart", bookmark=None):
    """Bookmark the view (or take `bookmark`, taken before the caller released a held camera), stop
    PIE, run work(), start PIE and restore the view. Returns the Restart."""
    if busy():
        raise ValueError("A PIE restart is already running; wait for ready")
    candidate = Restart(work, label)
    candidate.begin(bookmark)
    setattr(unreal, STATE, candidate)
    return candidate


def current():
    session = getattr(unreal, STATE, None)
    if not session:
        raise ValueError("No PIE restart has run in this editor")
    return session


def main():
    action = sys.argv[1] if len(sys.argv) > 1 else "status"
    try:
        if action == "restart":
            statement = " ".join(sys.argv[2:]).strip()
            work = (lambda: exec(statement, {"__name__": "pie_restart_work"})) if statement else None
            restart(work, statement or "restart")
        elif action == "status":
            current().report()
        else:
            raise ValueError("usage: pie_restart_review.py restart [python statement] | status")
    except Exception as error:
        print("PIE_RESTART " + json.dumps({"state": "failed", "error": str(error)}, ensure_ascii=True))


if __name__ == "__main__":
    main()
