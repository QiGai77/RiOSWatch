# RiOS MCP: owner-configured local tools

The optional MCP capability runs on the Gateway computer, not on the ESP32.
RiOS uses the official pinned Python MCP SDK 2.4.1, which handles modern
2026-07-28 and legacy protocol negotiation. See the official
[versioning specification](https://modelcontextprotocol.io/specification/2026-07-28/basic/versioning)
and [stdio client guide](https://py.sdk.modelcontextprotocol.io/client/transports/).

Install on the owner Gateway environment only:
```sh
python -m pip install -r requirements-mcp.txt
```

Create an owner-controlled JSON file with absolute paths to a **preinstalled,
trusted** local stdio server. Example configuration (replace the sample paths
and tool name with your own):
```json
{
  "tools": {
    "lookup": {
      "command": "/absolute/path/to/python",
      "args": ["/absolute/path/to/trusted_mcp_server.py"],
      "cwd": "/absolute/path/to/approved/workspace",
      "tool": "search",
      "argument": "query"
    }
  }
}
```
Set `RIO_MCP_CONFIG` to its absolute file path before starting the Gateway.
On POSIX, make the configuration owner-writable only (e.g. mode 0600).
For a zero-argument tool set `argument` to null. Specify at most eight aliases.
Windows uses a real absolute .exe (not a batch or shell command).

Ask Pi using the configured alias and a literal user-owned argument:
`mcp lookup:PCB` (or `mcp lookup` for a zero-argument tool). The watch
displays the alias, exact server-side tool name when different, and argument.
The owner must explicitly approve the immutable proposal. These actions are
**never** eligible for the read-only auto-approval whitelist. Only then does
the Gateway start the named server, inspect the exact named tool's input
schema and call it. A bounded textual/structured JSON result becomes an
ordinary task attachment and Pi gets verified terminal metadata, not an
unapproved copy of artifact contents.

The Connectors screen shows MCP as not configured, not checked, verified
(after an actual approved call for the current configuration), or unavailable
when the pinned SDK/configuration is unavailable. Polling never starts an MCP
process. The Gateway checks configuration drift before execution, bounds
tool results and service time, cancels the SDK operation when a task is
stopped, and refuses unsupported content/schema. The subprocess is owner-local:
this is **not** an OS sandbox and a trusted server can cause side effects.
The tool's self-reported read-only annotation never grants permission.
The configuration cannot be set by the model or via an untrusted tool result;
do not include Gateway/LLM secrets or arbitrary installers in its argv.

Initial scope: local stdio, one fixed string argument or no arguments per
named tool, no sampling/elicitation/roots extensions, remote MCP URLs,
automatic install, unrestricted arbitrary schema arguments, or MCP Apps.
The regression fixture uses actual SDK subprocesses, real authenticated local
Gateway tasks, the real Pi Durable fixture runtime, and no personal accounts
or paid model calls.
