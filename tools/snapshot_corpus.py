#!/usr/bin/env python3
"""Copies Handy's recordings and their transcripts into a stable corpus folder.

Handy prunes %APPDATA%/com.pais.handy/recordings while it runs, so tests that
read from there break whenever a file they name disappears. This snapshot is
additive: it copies every recording that still has a transcript in history.db
into corpus/ (git-ignored — it is the user's own voice) and merges the
transcripts into corpus/transcripts.json. It never deletes, so the corpus only
grows; re-run it whenever Handy has new recordings worth keeping.

Usage:
    python tools/snapshot_corpus.py [--handy <dir>] [--out corpus]
"""

import argparse
import json
import os
import shutil
import sqlite3
import sys
from pathlib import Path

REPO = Path(__file__).resolve().parent.parent
CORPUS = REPO / "corpus"
TRANSCRIPTS = "transcripts.json"


def load_corpus(corpus: Path = CORPUS) -> dict:
    """{file name: Handy's transcript} for every recording present in the corpus."""
    index = corpus / TRANSCRIPTS
    if not index.exists():
        return {}
    transcripts = json.loads(index.read_text(encoding="utf-8"))
    return {name: text for name, text in transcripts.items() if (corpus / name).exists()}


def reference_recording(corpus: Path = CORPUS) -> Path:
    """The one recording the single-file tests use: the longest in the corpus.

    Chosen by size rather than by name so the tests keep working on a corpus
    snapshotted on another machine, where the file names differ.
    """
    names = load_corpus(corpus)
    if not names:
        sys.exit(f"error: the corpus at {corpus} is empty — run python tools/snapshot_corpus.py")
    return max((corpus / name for name in names), key=lambda p: (p.stat().st_size, p.name))


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--handy", default=str(Path(os.environ.get("APPDATA", "")) / "com.pais.handy"))
    parser.add_argument("--out", default=str(CORPUS))
    args = parser.parse_args()

    handy = Path(args.handy)
    out = Path(args.out)
    db = handy / "history.db"
    if not db.exists():
        sys.exit(f"error: Handy history database not found at {db}")

    connection = sqlite3.connect(f"file:{db}?mode=ro", uri=True)
    try:
        rows = connection.execute(
            "select file_name, transcription_text from transcription_history").fetchall()
    finally:
        connection.close()

    out.mkdir(parents=True, exist_ok=True)
    index = out / TRANSCRIPTS
    transcripts = json.loads(index.read_text(encoding="utf-8")) if index.exists() else {}

    added = 0
    for name, text in rows:
        source = handy / "recordings" / name
        if not source.exists() or not text.strip():
            continue
        target = out / name
        if not target.exists():
            shutil.copy2(source, target)
            added += 1
        transcripts[name] = text

    index.write_text(json.dumps(transcripts, indent=2, sort_keys=True) + "\n", encoding="utf-8")
    present = load_corpus(out)
    print(f"corpus: {out}  ({added} new, {len(present)} recordings with transcripts)")
    return 0 if present else 1


if __name__ == "__main__":
    sys.exit(main())
