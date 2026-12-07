"""Skills: every shared Claude skill has a Codex discovery wrapper that points back at it."""

import re
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
SHARED = ROOT / ".claude/skills"
WRAPPERS = ROOT / ".agents/skills"


def _skill_names(directory):
    return sorted(path.parent.name for path in directory.glob("*/SKILL.md"))


class SkillWrapperMirrorTest(unittest.TestCase):
    def test_wrapper_set_matches_shared_set(self):
        # Mirror check (#2691): adaptive-music shipped without a wrapper, so Codex never saw it.
        self.assertEqual(_skill_names(WRAPPERS), _skill_names(SHARED))

    def test_each_wrapper_names_and_links_its_shared_skill(self):
        for name in _skill_names(WRAPPERS):
            with self.subTest(skill=name):
                wrapper = WRAPPERS / name / "SKILL.md"
                text = wrapper.read_text(encoding="utf-8")
                # Codex reads only the leading frontmatter block, so the name must sit inside it.
                frontmatter = re.match(r"---\n(.*?)\n---\n", text, re.DOTALL)
                self.assertIsNotNone(frontmatter, "wrapper must open with a --- frontmatter block")
                self.assertEqual(re.search(r"^name: (\S+)$", frontmatter.group(1), re.MULTILINE).group(1), name)
                link = re.search(r"\]\(([^)]+/SKILL\.md)\)", text).group(1)
                self.assertEqual((wrapper.parent / link).resolve(), (SHARED / name / "SKILL.md").resolve())


if __name__ == "__main__":
    unittest.main()
