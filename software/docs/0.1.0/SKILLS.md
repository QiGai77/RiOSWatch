# Owner-selected skills

RiOS reads **only** the named local `SKILL.md` when the owner explicitly
invokes a skill. It does not discover arbitrary user directories, fetch a
skill from a repository, automatically execute a script, inspect referenced
files, or grant additional Agent permissions.

On the Gateway computer choose a dedicated directory of enabled, trusted
skill documents, one safe alias per folder:

```text
enabled-skills/
  pcb/
    SKILL.md
  docs/
    SKILL.md
```

Set `RIO_SKILLS_DIR` to that absolute directory before starting the
Gateway. On the watch, Tools → **Skills** lists up to eight actual names
with a scrollable list; Ask RIO opens the existing conversation screen.
The owner-authenticated `GET /v1/skills/status` exposes bounded name
metadata only (up to 16), never file contents. The watch projection caches
directory metadata for five seconds; invocation revalidates the selected
file. No provider calls happen while listing.

Say or type `skill pcb review this board` (also `/skill pcb ...` or
`技能 pcb ...`). The Gateway reads the selected UTF-8 document (max 8 KiB)
and encloses it with the explicit task as turn-specific Pi guidance. The
selected document's text goes to the configured model provider and may be
recorded in its durable conversation history; do not place credentials or
unrelated private data in SKILL.md.

The **original user request**, not the skill text, still supplies exact
tool targets to the Gateway's existing owner approval checks. A skill
cannot authorize an extra file, terminal command, device input, MCP tool,
message send or scheduled action. Missing, malformed, symlinked, oversized
or changed-during-open documents fail closed. This version imports the
guidance text only; support for executing trusted scripts, hooks, scheduled
skill tasks or installing external repositories is not implied.

The test suite uses an actual Pi Durable fixture to verify an explicit
skill is applied, skill-only invented file targets are rejected, ordinary
conversation does not load skills, and metadata does not disclose the
document. It also checks traversal, symlinks and size limits without
using personal files or live model calls.
