#!/usr/bin/env python3
"""Calibrate macOS sandbox observations; optionally inspect one owned process.

This is a test-only diagnostic. sandbox_check is a private OS interface and
the checks below do not establish a complete sandbox or a browser result.
"""
import argparse
import ctypes
import json
import os
from pathlib import Path
import socket
import subprocess
import sys
import tempfile
import time


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--source', type=Path, required=True, help='existing source sentinel')
    parser.add_argument('--candidate', type=Path, required=True, help='existing installed candidate sentinel')
    parser.add_argument('--user-root', type=Path, required=True)
    parser.add_argument('--candidate-root', type=Path, required=True)
    parser.add_argument('--inspect-pid', type=int, help='PID of an explicitly owned test process')
    parser.add_argument('--expected-executable', type=Path, help='exact executable for --inspect-pid')
    args = parser.parse_args()
    if sys.platform != 'darwin':
        parser.error('macOS is required')
    if (args.inspect_pid is None) != (args.expected_executable is None):
        parser.error('--inspect-pid and --expected-executable must be supplied together')
    source = args.source.resolve(strict=True)
    candidate = args.candidate.resolve(strict=True)
    user_root = args.user_root.resolve(strict=True)
    candidate_root = args.candidate_root.resolve(strict=True)
    if (not source.is_file() or not candidate.is_file() or not source.is_relative_to(user_root)
            or source.is_relative_to(candidate_root) or not candidate.is_relative_to(candidate_root)
            or not candidate_root.is_relative_to(user_root)):
        raise ValueError('invalid existing calibration paths')
    for value in (str(user_root),str(candidate_root)):
        if any(c in value for c in ('"','\\','\n','\r')):
            raise ValueError('unsupported sandbox path')
    profile = (f'(version 1)(allow default)(deny file-read-data (subpath "{user_root}"))'
               f'(allow file-read-data (subpath "{candidate_root}"))'
               f'(deny file-write* (subpath "{user_root}"))'
               f'(allow file-write* (subpath "{candidate_root}"))'
               '(deny network-outbound)(allow network-outbound (remote ip "localhost:*"))')
    sandbox = ctypes.CDLL('/usr/lib/system/libsystem_sandbox.dylib',use_errno=True)
    check = sandbox.sandbox_check
    check.argtypes = (ctypes.c_int,ctypes.c_char_p,ctypes.c_int)
    check.restype = ctypes.c_int
    def path_check(pid,operation,path):
        result=check(pid,operation.encode(),1,ctypes.c_char_p(os.fsencode(path)))
        if result not in (0,1):
            raise OSError(ctypes.get_errno(),'sandbox_check path failed')
        return result
    def network_check(pid):
        result=check(pid,b'network-outbound',0)
        if result not in (0,1):
            raise OSError(ctypes.get_errno(),'sandbox_check network failed')
        return result
    baseline={'sourceRead':path_check(os.getpid(),'file-read-data',source),
              'candidateRead':path_check(os.getpid(),'file-read-data',candidate),
              'networkGeneric':network_check(os.getpid())}
    if baseline != {'sourceRead':0,'candidateRead':0,'networkGeneric':0}:
        raise ValueError('unsandboxed calibration control failed')
    actual={}
    for name,path in [('sourceRead',source),('candidateRead',candidate)]:
        actual[name]=subprocess.run(['/usr/bin/sandbox-exec','-p',profile,'/bin/cat',str(path)],
                                    stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL,timeout=5).returncode
    if actual['sourceRead']==0 or actual['candidateRead']!=0:
        raise ValueError('actual file-read calibration failed')
    child=subprocess.Popen(['/usr/bin/sandbox-exec','-p',profile,'/bin/sleep','10'])
    try:
        observed=None
        for _ in range(100):
            if child.poll() is not None:
                raise RuntimeError('calibration child exited early')
            observed={'sourceRead':path_check(child.pid,'file-read-data',source),
                      'candidateRead':path_check(child.pid,'file-read-data',candidate),
                      'networkGeneric':network_check(child.pid)}
            if observed=={'sourceRead':1,'candidateRead':0,'networkGeneric':1}:
                break
            time.sleep(.01)
        if observed!={'sourceRead':1,'candidateRead':0,'networkGeneric':1}:
            raise ValueError('per-process calibration failed')
    finally:
        child.terminate()
        child.wait(timeout=5)
    # Use files created only for this probe. Opening O_WRONLY without writing or
    # truncating tests the real OS decision while leaving their bytes intact.
    task_out=(source.parent/'out').resolve(strict=True)
    if not task_out.is_relative_to(user_root) or task_out.is_relative_to(candidate_root):
        raise ValueError('invalid task-local write-control directory')
    with tempfile.TemporaryDirectory(prefix='w14-outside-',dir=task_out) as denied_dir, \
         tempfile.TemporaryDirectory(prefix='w14-inside-',dir=candidate_root) as allowed_dir:
        denied=Path(denied_dir)/'sentinel';allowed=Path(allowed_dir)/'sentinel'
        denied.write_bytes(b'sentinel');allowed.write_bytes(b'sentinel')
        writer=subprocess.Popen(['/usr/bin/sandbox-exec','-p',profile,'/bin/sleep','10'])
        try:
            write_checks=None
            for _ in range(100):
                if writer.poll() is not None:
                    raise RuntimeError('write calibration child exited early')
                write_checks={'outside':path_check(writer.pid,'file-write-data',denied),
                              'inside':path_check(writer.pid,'file-write-data',allowed)}
                if write_checks=={'outside':1,'inside':0}:
                    break
                time.sleep(.01)
            if write_checks!={'outside':1,'inside':0}:
                raise ValueError('per-process write calibration failed')
        finally:
            writer.terminate();writer.wait(timeout=5)
        program='import os,sys; fd=os.open(sys.argv[1],os.O_WRONLY); os.close(fd)'
        env={**os.environ,'HOME':str(candidate_root),'PYTHONDONTWRITEBYTECODE':'1','PYTHONNOUSERSITE':'1'}
        def try_open(path):
            return subprocess.run(['/usr/bin/sandbox-exec','-p',profile,sys.executable,'-c',program,str(path)],
                                  cwd=candidate_root,env=env,stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL,timeout=5).returncode
        write_actual={'outside':try_open(denied),'inside':try_open(allowed)}
        if write_actual['outside']==0 or write_actual['inside']!=0:
            raise ValueError('actual file-write calibration failed')
        if denied.read_bytes()!=b'sentinel' or allowed.read_bytes()!=b'sentinel':
            raise ValueError('write-control contents changed')
    # Test actual sockets under the same profile, without sending packets to the
    # documentation-only remote address when Seatbelt denies connect().
    with socket.socket() as listener:
        listener.bind(('127.0.0.1',0));listener.listen()
        program=('import socket,sys; s=socket.socket(); s.settimeout(2); '
                 's.connect((sys.argv[1],int(sys.argv[2]))); print("connected")')
        command=['/usr/bin/sandbox-exec','-p',profile,sys.executable,'-c',program]
        env={**os.environ,'HOME':str(candidate_root),'PYTHONDONTWRITEBYTECODE':'1','PYTHONNOUSERSITE':'1'}
        def connect(host,port):
            return subprocess.run([*command,host,str(port)],cwd=candidate_root,env=env,
                                  capture_output=True,text=True,timeout=5)
        local=connect('127.0.0.1',listener.getsockname()[1])
        remote=connect('192.0.2.1',80)
        if local.returncode!=0 or remote.returncode==0 or 'Operation not permitted' not in remote.stderr:
            raise ValueError('network calibration failed')
    result={'baseline':baseline,'actualFileReadExit':actual,'sandboxCheck':observed,
            'actualFileWriteExit':write_actual,'sandboxWriteCheck':write_checks,
            'socketControl':{'loopback':'connected','nonLoopback':'denied'},
            'scope':'controlled child, two existing paths and one network control; private SPI'}
    if args.inspect_pid is not None:
        expected=args.expected_executable.resolve(strict=True)
        libproc=ctypes.CDLL('/usr/lib/libproc.dylib',use_errno=True)
        procpath=libproc.proc_pidpath
        procpath.argtypes=(ctypes.c_int,ctypes.c_void_p,ctypes.c_uint32)
        procpath.restype=ctypes.c_int
        def executable():
            buffer=ctypes.create_string_buffer(4096)
            if procpath(args.inspect_pid,buffer,len(buffer))<=0:
                raise OSError(ctypes.get_errno(),'cannot inspect target process')
            return Path(os.fsdecode(buffer.value)).resolve(strict=True)
        if executable()!=expected:
            raise ValueError('target executable mismatch')
        target={'sourceRead':path_check(args.inspect_pid,'file-read-data',source),
                'networkGeneric':network_check(args.inspect_pid)}
        if executable()!=expected:
            raise ValueError('target process changed during inspection')
        result['target']=target
        result['targetCaveat']='PID identity and two generic checks do not establish a complete browser or descendant policy'
    print(json.dumps(result,indent=2))


if __name__ == '__main__':
    main()
