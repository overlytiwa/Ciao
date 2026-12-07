"""Package/export boundaries, including an in-tree CI or custom build folder."""
from pathlib import Path
import sys,tempfile,unittest
sys.path.insert(0,str(Path(__file__).resolve().parents[1]))
from source_files import source_files

class SourcePackageTests(unittest.TestCase):
    def test_package_boundaries(self):
        with tempfile.TemporaryDirectory() as folder:
            root=Path(folder)/'Ciao';root.mkdir()
            fixtures=['main.cpp','LICENSE','README.md','ciao/vendor/pinned.tar.gz',
                'AGENTS.md','README_AI.md','pairing.pem','signing.pfx',
                'ci-work/deps-src/library.c','work/build/app.exe',
                'custom-output/deps-src/library.c','.codex/state.json']
            for name in fixtures:
                path=root/name;path.parent.mkdir(parents=True,exist_ok=True);path.write_bytes(b'fixture')
            def names(**kwargs):return {relative.as_posix() for _,relative in source_files(root,**kwargs)}
            expected={'main.cpp','LICENSE','README.md','ciao/vendor/pinned.tar.gz'}
            self.assertEqual(names(exclude_roots=[root/'custom-output']),expected)
            self.assertEqual(names(public=True,exclude_roots=[root/'custom-output']),expected-{'ciao/vendor/pinned.tar.gz'})
            # An outer work directory may contain the source checkout itself.
            self.assertIn('main.cpp',names(exclude_roots=[Path(folder)]))

if __name__=='__main__':unittest.main()
