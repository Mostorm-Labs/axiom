"""Windows verification shell for the independent, installed Native C ABI client."""
from importlib.util import module_from_spec, spec_from_file_location
import json
from pathlib import Path
import re
import subprocess
import sys
from threading import Timer

HERE = Path(__file__).resolve().parent


def load(name, filename):
    spec = spec_from_file_location(name, HERE / filename)
    module = module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


abi = load('abi', 'native-client.py')
# Only the standard-library handle primitives are shared. No W5 worker,
# owner, SDK JS wrapper, live gateway or MCP service is used by this client.
io = load('winio', 'windows_files.py')


class WindowsRuntime(abi.Runtime):
    def __init__(self):
        self.child = subprocess.Popen([HERE / 'driver.exe', HERE / 'axiom.dll'],
                                      stdin=subprocess.PIPE, stdout=subprocess.PIPE)
        self.opened = False

    def exchange(self, action, request=None, payload=b''):
        header = json.dumps(request, separators=(',', ':')).encode() if request is not None else b''
        frame = action.encode() + abi.U32.pack(len(header)) + abi.U32.pack(len(payload))
        # Windows select() cannot wait for anonymous pipes. A missed deadline
        # stops the child. No timed-out operation is sent a second time.
        timer = Timer(60, self.child.kill)
        timer.start()
        try:
            self.child.stdin.write(frame + header + payload)
            self.child.stdin.flush()

            def read(size):
                data = self.child.stdout.read(size)
                if len(data) != size:
                    raise RuntimeError('NATIVE_OUTCOME_UNKNOWN')
                return data

            def field():
                size = abi.U32.unpack(read(4))[0]
                if size > 128 * 1024 * 1024:
                    raise ValueError('NATIVE_RESPONSE_TOO_LARGE')
                return read(size)

            status = abi.U32.unpack(read(4))[0]
            reply, output = field(), field()
            if status:
                raise RuntimeError('NATIVE_TRANSPORT_FAILURE:' + str(status))
            return (json.loads(reply) if reply else None), output
        finally:
            timer.cancel()
            timer.join()


def main():
    revision, expected = sys.argv[1:]
    if not re.fullmatch('[0-9a-f]{40}', revision) or not re.fullmatch('[0-9a-f]{64}', expected):
        raise ValueError('EXPECTED_IDENTITY_REQUIRED')
    grant = dict(op='identify', directory=str(HERE / 'projects'))
    with io.directory(grant, leaf_access=io.GENERIC_WRITE, share=3) as (root, stamp):
        grant.update(stamp, op='create')

        def read(name):
            return bytes(io.read_file(root, name, abi.LIMIT))

        def publish(name, data):
            published = False

            def mark():
                nonlocal published
                published = True
            try:
                io.create_file(root, dict(grant, name=name), data, mark)
                io.check(io.flush(root))
                if read(name) != data:
                    raise ValueError('PUBLISHED_BYTES_MISMATCH')
            except Exception as error:
                if published:
                    raise RuntimeError('PUBLISH_OUTCOME_UNKNOWN') from error
                raise

        source = read('new.axiom')
        if abi.digest(source) != expected or {p.name for p in (HERE / 'projects').iterdir()} != {'new.axiom'}:
            raise ValueError('FRESH_VERIFIED_INPUT_REQUIRED')
        runtime = WindowsRuntime()
        try:
            project, png, report = abi.edit(runtime, source, revision)
        finally:
            runtime.abort()
        if (runtime.child.returncode != 0 or report['build']['sdkVersion'] != '2.11.0.0'
                or report['build']['platform'] != 'windows' or read('new.axiom') != source):
            raise ValueError('CLIENT_IDENTITY_OR_INPUT_CHANGED')
        publish('independent.png', png)
        publish('independent.axiom', project)
        try:
            publish('independent.axiom', project)
        except FileExistsError:
            pass
        else:
            raise ValueError('OVERWRITE_ACCEPTED')
        if read('independent.axiom') != project or read('new.axiom') != source:
            raise ValueError('READBACK_FAILED')
        print(json.dumps({**report, 'duplicateRejected': True}))


if __name__ == '__main__':
    main()
