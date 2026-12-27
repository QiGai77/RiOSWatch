# Build an owner-configured project from RIO

A build is a Pi-reviewed, real Connect terminal task, not an AI-generated shell
command. Name an installed profile, e.g. `build app/debug` or `编译 app/debug`.
Use the paired foreground computer with the designated workspace open.

Set the gateway process's local `RIO_BUILD_PROFILES` environment variable to the
absolute path of an **owner-managed** JSON file outside the repository/workspace.
Use mode 0600 on POSIX; keep the file in a private user directory on Windows. The
configuration is never sent to the model and is not suitable for storing secrets.

Example (replace workspace and build command with your own trusted project):

```json
{
  "app/debug": {
    "workspace": "project",
    "argv": ["cmake", "--build", "build"],
    "cwd": ".",
    "timeout": 90
  }
}
```

The workspace name must match the selected paired Connect workspace. The build
profile name, workspace, argv, cwd and timeout are shown together in the bounded
watch review; overly long scopes fail closed. A changed profile invalidates the
existing review. After watch approval, the paired computer displays the resolved
binary and complete command and separately requires the operator's approval.
The build runs without shell interpolation. Build tools run with your OS
permissions, not within a sandbox: only use trusted local projects and commands.

Builds are never eligible for read-only auto-approval. Stop cancels the active
Connect process. On completion or failure the actual terminal output and exit
code are delivered as a hash-checked JSON task artifact. No reconnect
automatically resubmits a command.
