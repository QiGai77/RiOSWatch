"""Record the tested Git revision; changed or unexpected source inputs are never release evidence."""
import subprocess
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


def snapshot():
    head = subprocess.check_output(['git', 'rev-parse', 'HEAD'], cwd=ROOT, text=True).strip()
    # Generated local reports, captures and tools are normally untracked. A
    # tracked change (staged or unstaged) means we cannot attest the revision.
    status = subprocess.run(['git', 'diff', '--quiet', 'HEAD', '--'], cwd=ROOT)
    if status.returncode not in (0, 1):
        raise RuntimeError('Could not verify source revision')
    untracked = subprocess.check_output(['git','ls-files','--others','--exclude-standard','-z'],cwd=ROOT)
    # Only known generated reports are allowed outside ignored build trees.
    allowed = {b'software/tasks50.json', b'software/host-evidence.zip'}
    unexpected = set(untracked.split(b'\0')) - allowed - {b''}
    return dict(checkout=head, tracked_dirty=status.returncode == 1 or bool(unexpected))
