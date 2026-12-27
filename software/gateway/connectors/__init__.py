"""Opt-in, read-only service connectors for the RiOS owner gateway.

No authorization or network traffic is performed by import or discovery.
Only the trusted gateway may call dispatch, after exact owner approval.
"""
from .registry import ConnectorRegistry, ConnectorError, ACTIONS, tool_schemas
from .transport import HttpTransport

__all__ = ["ConnectorRegistry", "ConnectorError", "ACTIONS", "tool_schemas", "HttpTransport"]
