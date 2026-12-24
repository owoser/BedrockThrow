# SPDX-License-Identifier: GPL-3.0-only
"""Guard the one-frame transition between a queued menu and its modal screen."""
from __future__ import annotations

from pathlib import Path
import re
import unittest

ROOT = Path(__file__).resolve().parents[1]
SOURCE = ROOT / "src-client/ui/Overlay.cpp"


def function_body(source: str, signature: str) -> str:
    start = source.index(signature)
    opening = source.index("{", start)
    depth = 0
    for index in range(opening, len(source)):
        if source[index] == "{":
            depth += 1
        elif source[index] == "}":
            depth -= 1
            if depth == 0:
                return source[start : index + 1]
    raise AssertionError(f"unterminated function: {signature}")


class OverlayQueuedInputTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls) -> None:
        cls.source = SOURCE.read_text(encoding="utf-8")

    def assert_queued_guard_precedes_modal_handling(self, signature: str, later_tokens: tuple[str, ...]) -> None:
        body = function_body(self.source, signature)
        lock = body.index("std::lock_guard lock(guard);")
        queued = re.search(
            r"if \(win\.queued\) \{\s*e\.cancel\(\);\s*return true;\s*\}",
            body,
        )
        self.assertIsNotNone(queued)
        closed = body.index("if (!modal) return false;")
        self.assertLess(lock, queued.start())
        self.assertLess(queued.end(), closed)
        for token in later_tokens:
            self.assertLess(queued.end(), body.index(token))

    def test_mouse_is_cancelled_while_menu_is_queued(self) -> None:
        self.assert_queued_guard_precedes_modal_handling(
            "bool mouse(ll::event::MouseInputEvent& e)",
            ("e.actionButtonId()", "win.x =", "e.buttonData()", "win.hit("),
        )

    def test_key_is_cancelled_while_menu_is_queued(self) -> None:
        self.assert_queued_guard_precedes_modal_handling(
            "bool key(ll::event::KeyInputEvent& e)",
            ("e.isDown()", "e.keyCode()", "controls->load()", "win.close = true"),
        )

    def test_closed_overlay_still_passes_input_to_the_game(self) -> None:
        sequence = re.compile(
            r"if \(win\.queued\) \{\s*e\.cancel\(\);\s*return true;\s*\}"
            r"\s*if \(!modal\) return false;"
        )
        for signature in (
            "bool mouse(ll::event::MouseInputEvent& e)",
            "bool key(ll::event::KeyInputEvent& e)",
        ):
            self.assertIsNotNone(sequence.search(function_body(self.source, signature)))

    def test_queued_state_is_created_by_open_and_kept_in_capture_predicate(self) -> None:
        opened = function_body(self.source, "void open(uint32_t session)")
        self.assertIn("if (modal || win.queued) return;", opened)
        self.assertIn("win.queued = true;", opened)
        captured = function_body(self.source, "bool capturesInput()")
        self.assertIn("return modal || win.queued;", captured)


if __name__ == "__main__":
    unittest.main()
