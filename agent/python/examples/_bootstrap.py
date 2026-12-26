"""Locates the built EngineAgent Python extension package for example scripts."""

import pathlib
import sys


def add_sdk_to_path() -> pathlib.Path:
    root = pathlib.Path(__file__).resolve().parents[3]
    for relative in (
        "build/Debug/python",
        "build/Release/python",
        "build/python",
    ):
        candidate = root / relative
        if (candidate / "engine_agent" / "__init__.py").exists():
            if str(candidate) not in sys.path:
                sys.path.insert(0, str(candidate))
            return root
    raise RuntimeError(
        "EngineAgent Python extension build output not found; build the "
        "engine_agent_py CMake target first"
    )
