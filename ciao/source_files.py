"""Shared source-package/public-export filter. Never exports local agent state."""
from pathlib import Path
import os

EXCLUDED_DIRS={'.git','work','ci-work','dist','build','.claude','.codex','.agents','.vs','.vscode','__pycache__'}
EXCLUDED_NAMES={'AGENTS.md','README_AI.md','CLAUDE.md','GEMINI.md','SKILL.md','toolchain-ci.txt'}

def source_files(root,public=False,exclude_roots=()):
    root=Path(root)
    excluded={Path(path).resolve() for path in exclude_roots}
    for folder,dirs,files in os.walk(root):
        dirs[:]=sorted(d for d in dirs if d not in EXCLUDED_DIRS and (Path(folder)/d).resolve() not in excluded)
        for name in sorted(files):
            path=Path(folder)/name;relative=path.relative_to(root)
            if name in EXCLUDED_NAMES or name.endswith(('.pfx','.p12','.pem','.key','.log')):continue
            if public and relative.parts[:2]==('ciao','vendor'):continue
            yield path,relative
