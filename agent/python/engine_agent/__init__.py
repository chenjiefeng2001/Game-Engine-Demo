"""EngineAgent Python native SDK.

The compiled extension module (`engine_agent._engine_agent_py`) wraps the
in-process EngineAgent C ABI (stable ABI v1.x) and exposes zero-copy frame
observation views implementing both the Python Buffer Protocol and DLPack.
"""

from ._engine_agent_py import *  # noqa: F401,F403
from ._engine_agent_py import __doc__ as _extension_doc  # noqa: F401
