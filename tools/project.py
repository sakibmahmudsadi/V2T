"""Paths the tests and tools share: the project root and the speech model.

The model path comes from your own config.json, so no script names a folder
that exists on one computer only. V2T_MODEL overrides it.
"""

import json
import os
import sys
from pathlib import Path

REPO = Path(__file__).resolve().parent.parent


def model_path() -> Path:
    override = os.environ.get("V2T_MODEL")
    if override:
        return Path(override)
    config = REPO / "config.json"
    if not config.exists():
        sys.exit("error: no config.json - copy config.example.json to config.json and set "
                 "model_path to your .gguf file")
    path = json.loads(config.read_text(encoding="utf-8")).get("model_path", "")
    if not path:
        sys.exit("error: config.json has no model_path")
    return Path(path)


if __name__ == "__main__":
    print(model_path())
