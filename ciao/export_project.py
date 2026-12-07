"""Export a clean publication tree; preserves upstream source/licence notices."""
from pathlib import Path
import shutil,sys
from source_files import source_files
root=Path(__file__).resolve().parents[1]
destination=Path(sys.argv[1]).resolve()
if destination==root or root in destination.parents:raise SystemExit('Choose a separate export directory.')
destination.mkdir(parents=True,exist_ok=True)
count=0
for path,relative in source_files(root,public=True):
    target=destination/relative;target.parent.mkdir(parents=True,exist_ok=True)
    shutil.copy2(path,target);count+=1
print(f'Exported {count} files to {destination}; agent state and vendor downloads excluded.')
