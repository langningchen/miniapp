#!/usr/bin/env python3
"""Smoke test for the rebuilt libanki C ABI (run on the build host).

Copies a collection database to a temporary directory, loads the shared
library through ctypes, and exercises the same JSON contract JSAnki uses.

Usage:
    python3 tools/smoke_test.py --lib target/release/libanki.so --db /path/to/anki_collection.db

The database argument is required for the full review flow; without it only
collection creation and deck listing are checked.
"""

import argparse
import ctypes
import json
import os
import shutil
import sys
import tempfile


class Bridge:
    def __init__(self, path):
        self.lib = ctypes.CDLL(os.path.abspath(path))
        p = ctypes.c_void_p
        i64 = ctypes.c_longlong
        u8 = ctypes.c_ubyte
        i32 = ctypes.c_int
        cp = ctypes.c_char_p

        self.lib.anki_init.argtypes = [cp, cp]
        self.lib.anki_init.restype = p
        self.lib.anki_destroy.argtypes = []
        self.lib.anki_destroy.restype = i32
        self.lib.anki_free_string.argtypes = [p]
        self.lib.anki_free_string.restype = None
        self.lib.anki_debug_state.argtypes = []
        self.lib.anki_debug_state.restype = p
        self.lib.anki_get_decks.argtypes = []
        self.lib.anki_get_decks.restype = p
        for name in [
            "anki_get_due_cards",
            "anki_get_due_counts",
            "anki_get_next_card",
            "anki_get_card",
            "anki_suspend_card",
            "anki_bury_card",
            "anki_unbury_card",
            "anki_unbury_deck",
            "anki_rebuild_filtered_deck",
            "anki_empty_filtered_deck",
            "anki_get_deck_collapsed",
        ]:
            fn = getattr(self.lib, name)
            fn.argtypes = [i64]
            fn.restype = p
        self.lib.anki_answer_card.argtypes = [i64, u8]
        self.lib.anki_answer_card.restype = p
        self.lib.anki_undo_answer.argtypes = []
        self.lib.anki_undo_answer.restype = p
        self.lib.anki_set_deck_collapsed.argtypes = [i64, i32]
        self.lib.anki_set_deck_collapsed.restype = p
        for name in ["anki_sync_login", "anki_sync_normal", "anki_sync_full", "anki_sync_upload"]:
            fn = getattr(self.lib, name)
            fn.argtypes = [cp, cp, cp] if name == "anki_sync_login" else [cp, cp]
            fn.restype = p

    def call(self, name, *args):
        fn = getattr(self.lib, name)
        pointer = fn(*args)
        if not pointer:
            raise RuntimeError(name + " returned null")
        try:
            raw = ctypes.string_at(pointer).decode("utf-8")
        finally:
            self.lib.anki_free_string(pointer)
        result = json.loads(raw)
        return result


def expect_ok(result, what):
    assert result.get("ok") is True, f"{what} failed: {result}"
    return result.get("data")


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--lib", default="target/release/libanki.so")
    parser.add_argument("--db", default="")
    args = parser.parse_args()

    checks = []
    with tempfile.TemporaryDirectory(prefix="libanki-smoke-") as tmp:
        db_path = os.path.join(tmp, "anki_collection.db")
        if args.db:
            shutil.copy2(args.db, db_path)
            for suffix in ("-wal", "-shm"):
                if os.path.exists(args.db + suffix):
                    shutil.copy2(args.db + suffix, db_path + suffix)
        else:
            # No source db: init should create a fresh schema-18 collection.
            pass

        bridge = Bridge(args.lib)
        try:
            init = bridge.call("anki_init", db_path.encode(), b"zh-CN")
            expect_ok(init, "anki_init")
            checks.append("init ok")

            state = expect_ok(bridge.call("anki_debug_state"), "debug_state")
            assert isinstance(state.get("days_elapsed"), int), state
            checks.append(f"debug_state days_elapsed={state['days_elapsed']}")

            decks = expect_ok(bridge.call("anki_get_decks"), "get_decks")
            assert isinstance(decks, list) and decks, "no decks returned"
            for deck in decks:
                for key in ("id", "name", "depth", "collapsed", "newCount", "learnCount", "reviewCount"):
                    assert key in deck, f"deck missing {key}: {deck}"
            checks.append(f"get_decks returned {len(decks)} decks")

            if not args.db:
                undo = bridge.call("anki_undo_answer")
                assert undo.get("ok") is False and undo.get("error") == "UndoEmpty", undo
                checks.append("undo_answer empty -> UndoEmpty")
                print("PASS (fresh collection):", "; ".join(checks))
                return

            # Find a deck with due cards and a usable queued card.
            chosen = None
            card = None
            for deck in decks:
                counts = expect_ok(bridge.call("anki_get_due_counts", deck["id"]), "due_counts")
                total = counts["new"] + counts["learn"] + counts["review"]
                if total <= 0:
                    continue
                next_card = bridge.call("anki_get_next_card", deck["id"])
                assert next_card.get("ok") is True, next_card
                if isinstance(next_card.get("data"), dict) and next_card["data"].get("id"):
                    chosen = deck
                    card = next_card["data"]
                    break
            assert chosen is not None and card is not None, "no deck with a queued card found"
            checks.append(f"due_counts/next_card deck={chosen['id']} card={card['id']}")

            for key in (
                "id", "ctype", "deck_name", "deck_id", "question", "answer", "css",
                "reps", "lapses", "ivl", "due", "queue",
            ):
                assert key in card, f"card missing {key}: {card}"
            for key in ("new_count", "learning_count", "review_count"):
                assert key in card, f"next_card missing {key}: {card}"
            assert isinstance(card["question"], str) and isinstance(card["answer"], str)
            checks.append("next_card shape ok")

            card_id = card["id"]
            single = expect_ok(bridge.call("anki_get_card", card_id), "get_card")
            assert single["id"] == card_id, single
            assert "question" in single and "deck_name" in single
            checks.append("get_card shape ok")

            due_cards = expect_ok(bridge.call("anki_get_due_cards", chosen["id"]), "get_due_cards")
            assert isinstance(due_cards, list), due_cards
            assert any(item.get("id") == card_id for item in due_cards), "queued card missing from due list"
            checks.append(f"get_due_cards returned {len(due_cards)} cards")

            counts = expect_ok(bridge.call("anki_get_due_counts", chosen["id"]), "due_counts")
            assert all(isinstance(counts[k], int) and counts[k] >= 0 for k in ("new", "learn", "review")), counts
            checks.append(f"get_due_counts={counts}")

            before = expect_ok(bridge.call("anki_get_card", card_id), "get_card before answer")
            answer = expect_ok(bridge.call("anki_answer_card", card_id, 3), "answer_card")
            assert answer["card_id"] == card_id, answer
            assert isinstance(answer["next_ivl_days"], int), answer
            assert isinstance(answer["next_text"], str) and answer["next_text"], answer
            checks.append(f"answer_card ok next_ivl_days={answer['next_ivl_days']} next_text={answer['next_text']!r}")

            after = expect_ok(bridge.call("anki_get_card", card_id), "get_card after answer")
            assert after["reps"] > before["reps"], (before["reps"], after["reps"])
            checks.append("answer updated reps")

            next_after = bridge.call("anki_get_next_card", chosen["id"])
            assert next_after.get("ok") is True, next_after
            if isinstance(next_after.get("data"), dict) and next_after["data"].get("id"):
                assert next_after["data"]["id"] != card_id, "queue did not advance after answer"
                checks.append("queue advanced after answer")

            undo = bridge.call("anki_undo_answer")
            expect_ok(undo, "undo_answer")
            restored = expect_ok(bridge.call("anki_get_card", card_id), "get_card after undo")
            assert restored["reps"] == before["reps"], (before["reps"], restored["reps"])
            checks.append("undo_answer restored reps")

            # Bury/unbury card flow.
            expect_ok(bridge.call("anki_bury_card", card_id), "bury_card")
            expect_ok(bridge.call("anki_unbury_card", card_id), "unbury_card")
            checks.append("bury_card + unbury_card ok")

            # Unbury whole deck.
            expect_ok(bridge.call("anki_unbury_deck", chosen["id"]), "unbury_deck")
            checks.append("unbury_deck ok")

            # Suspend then restore via unbury_card (official restore API).
            expect_ok(bridge.call("anki_suspend_card", card_id), "suspend_card")
            expect_ok(bridge.call("anki_unbury_card", card_id), "restore suspended card")
            checks.append("suspend_card + unbury_card ok")

            # Deck collapse read/write.
            expect_ok(bridge.call("anki_set_deck_collapsed", chosen["id"], 1), "set_deck_collapsed")
            collapsed = expect_ok(bridge.call("anki_get_deck_collapsed", chosen["id"]), "get_deck_collapsed")
            assert collapsed["collapsed"] is True, collapsed
            expect_ok(bridge.call("anki_set_deck_collapsed", chosen["id"], 0), "set_deck_collapsed")
            collapsed = expect_ok(bridge.call("anki_get_deck_collapsed", chosen["id"]), "get_deck_collapsed")
            assert collapsed["collapsed"] is False, collapsed
            checks.append("deck collapse read/write ok")

            # Empty/filtered operations on a normal deck should report an error, not crash.
            bad = bridge.call("anki_empty_filtered_deck", chosen["id"])
            assert bad.get("ok") is False and bad.get("error"), bad
            checks.append("empty_filtered_deck rejects normal deck")

            # Invalid ease is rejected.
            bad = bridge.call("anki_answer_card", card_id, 9)
            assert bad.get("ok") is False and "ease" in bad.get("error", ""), bad
            checks.append("invalid ease rejected")

            # Uninitialized/invalid operations must not crash.
            assert bridge.lib.anki_destroy() == 0
            checks.append("destroy ok")
        finally:
            bridge.lib.anki_destroy()

        # After destroy, calls should report a clean error, and a bad path
        # should surface the token JSAnki maps to a friendly message.
        not_initialized = bridge.call("anki_debug_state")
        assert not_initialized.get("ok") is False, not_initialized
        bad_init = bridge.call("anki_init", b"/proc/libanki-no-such-dir/collection.db", b"zh-CN")
        assert bad_init.get("ok") is False and "open collection failed" in bad_init.get("error", ""), bad_init
        assert bridge.lib.anki_destroy() == 0
        checks.append("uninitialized + bad init errors ok")

        print("PASS:", "; ".join(checks))


if __name__ == "__main__":
    sys.exit(main())
