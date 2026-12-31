"""Use the pinned Rust age binding on the admitted Windows producer."""
import hashlib
import importlib.util
from pathlib import Path
import stat
import sys

PYD_SHA256 = '4084e82b6cd0d130951f801d28aede903251bee3a9a73c4e2aec68fa23342e92'


def library():
    binary = Path(sys.prefix) / 'Lib/site-packages/pyrage/pyrage.pyd'
    info = binary.lstat()
    if (not stat.S_ISREG(info.st_mode) or info.st_nlink != 1
            or getattr(info, 'st_file_attributes', 0) & stat.FILE_ATTRIBUTE_REPARSE_POINT):
        raise ValueError('Unsafe Windows age library')
    with binary.open('rb') as source:
        if hashlib.file_digest(source, 'sha256').hexdigest() != PYD_SHA256:
            raise ValueError('Windows age library digest mismatch')
    spec = importlib.util.spec_from_file_location('pyrage', binary)
    if spec is None or spec.loader is None:
        raise ValueError('Missing Windows age library')
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def encrypt(source, target, recipient):
    module = library()
    recipient = module.x25519.Recipient.from_str(recipient)
    out = target.open('xb')
    try:
        with out, source.open('rb') as inp:
            module.encrypt_io(inp, out, [recipient])
    except BaseException:
        target.unlink(missing_ok=True)
        raise


if __name__ == '__main__':
    try:
        if len(sys.argv) != 4:
            raise ValueError('Invalid Windows age library invocation')
        encrypt(Path(sys.argv[1]), Path(sys.argv[2]), sys.argv[3])
    except Exception:
        sys.exit('Windows encrypted handoff failed')
