"""Record the tested Git revision; changed or unexpected source inputs are never release evidence."""
import os
import subprocess
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


def snapshot():
    # Git ls-files defaults to paths relative to the current subdirectory.
    # Use the actual repository root, so the allowlist has one stable coordinate
    # system and changes outside software/ cannot escape the source check.
    repo = ROOT.parent
    head = subprocess.check_output(['git', 'rev-parse', 'HEAD'], cwd=repo, text=True).strip()
    tracked = subprocess.check_output(['git', 'diff', '--name-only', '-z', 'HEAD', '--'], cwd=repo)
    untracked = subprocess.check_output(['git','ls-files','--full-name','--others','--exclude-standard','-z'],cwd=repo)
    # Only these known/generated reports outside ignored build trees are allowed.
    allowed = {b'software/tasks50.json', b'software/host-evidence.zip'}
    unexpected = set(untracked.split(b'\0')) - allowed - {b''}
    changed = set(tracked.split(b'\0')) - {b''}
    out=dict(checkout=head, tracked_dirty=bool(changed or unexpected))
    if out['tracked_dirty']:
        # Repository-relative names only, no file content or credentials. Keep the
        # diagnostic bounded so a failure is actionable without flooding logs.
        out['dirty_paths']=[os.fsdecode(path) for path in sorted(changed|unexpected)[:20]]
    return out
