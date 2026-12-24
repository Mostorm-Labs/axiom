"""Small compiler probe for cache semantics. Uses no project dependencies."""
import os
from pathlib import Path
import subprocess
import tempfile


def check(launcher):
    with tempfile.TemporaryDirectory() as tmp:
        root = Path(tmp)
        env = dict(os.environ, CCACHE_DIR=str(root / 'objects'), CCACHE_CONFIGPATH='/dev/null',
                   CCACHE_NODIRECT='true', CCACHE_COMPILERCHECK='content')
        def run(*args):
            return subprocess.check_output(args, env=env, cwd=root, text=True)
        def hits():
            return int(dict(line.split() for line in run(launcher, '--print-stats').splitlines())['preprocessed_cache_hit'])
        def compile(flag='0', cached=True):
            run(*([launcher] if cached else []), 'c++', '-DFLAG='+flag, '-c', 'a.cpp', '-o', 'a.o')
            return (root / 'a.o').read_bytes()
        (root / 'a.cpp').write_text('#include "generated.h"\nint f(){return VALUE + FLAG;}\n')
        header = root / 'generated.h'
        header.write_text('#define VALUE 1\n')
        cold = compile()
        assert hits() == 0 and compile() == cold == compile(cached=False) and hits() == 1
        header.write_text('#define VALUE 7\n')
        changed = compile()
        assert changed != cold and hits() == 1
        assert compile('1') != changed and hits() == 1
        env['CCACHE_COMPILERCHECK'] = 'string:new-toolchain'
        assert compile() == changed and hits() == 1
        for obj in (root / 'objects').glob('*/*/*'):
            if len(obj.name) > 24:
                obj.write_bytes(b'corrupt')
        assert compile() == changed and hits() == 1
        print(run(launcher, '-s'))


if __name__ == '__main__':
    import sys
    check(str(Path(sys.argv[1]).resolve()))
