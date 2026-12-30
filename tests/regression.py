#!/usr/bin/env python3
"""用法: python3 tests/regression.py ./build/dwm [exit status hidden iconic tags many preview tray occupied]

依赖: Python 3、cc、X11/XTest 开发库、Xvfb。使用仓库默认 config.h 的按键和托盘。
每个用例创建私有显示和临时目录；不运行真实自启或状态脚本。适用于 ASan/UBSan
构建；启用 LSan，并在 dwm 退出前检查预览窗口是否释放。
"""

from contextlib import contextmanager
import os
from pathlib import Path
import resource
import select
import signal
import subprocess as sp
import sys
import tempfile
import time

CASES = 'exit status hidden iconic tags many preview tray occupied'.split()


@contextmanager
def child(*args, **kwargs):
    proc = sp.Popen(args, **kwargs)
    try:
        yield proc
    finally:
        if proc.poll() is None:
            proc.terminate()
            try:
                proc.wait(2)
            except sp.TimeoutExpired:
                proc.kill()
                proc.wait(2)
        if proc.stdin:
            proc.stdin.close()
        if proc.stdout:
            proc.stdout.close()


def message(proc, timeout, wm=None):
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        if select.select([proc.stdout], [], [], 0.1)[0]:
            line = os.read(proc.stdout.fileno(), 64).strip()
            if not line:
                raise RuntimeError(f'{proc.args[0]} closed pipe (exit {proc.wait(2)})')
            return line
        if wm and wm.poll() is not None:
            raise RuntimeError(f'dwm exited early ({wm.returncode})')
    raise RuntimeError(f'timeout waiting for {proc.args[0]}')


def stub(path, body):
    path.parent.mkdir(exist_ok=True)
    path.write_text('#!/bin/sh\n' + body + '\n')
    path.chmod(0o700)


def run(case, work, driver, dwm):
    work.mkdir()
    stub(work / 'scripts/autostart.sh', 'exit 0')
    stub(work / 'bin/dwm_statusbar', '''printf '%s:%s:%s\\n' "$#" "$1" "$2" >> "$HOME/clicks"''')
    # FamilyWild, empty address/display number: Xvfb chooses the number at startup.
    auth = work / 'Xauthority'
    auth.write_bytes(b'\xff\xff\0\0\0\0\0\x12MIT-MAGIC-COOKIE-1\0\x10' + os.urandom(16))
    env = dict(PATH=os.defpath, HOME=str(work), TMPDIR=str(work), XAUTHORITY=str(auth),
               LANG='C.UTF-8', DWM='.', ASAN_OPTIONS='detect_leaks=1:halt_on_error=1',
               UBSAN_OPTIONS='halt_on_error=1:print_stacktrace=1')
    # Some Xvfb builds constrain XTest to a 1280-wide RandR head even on a wider root.
    with (work / 'xvfb.log').open('wb') as log, child(
            'Xvfb', '-displayfd', '1', '-nolisten', 'tcp', '-auth', auth, '-noreset',
            '-screen', '0', '1280x800x24', cwd=work, env=env, stdout=sp.PIPE, stderr=log) as server:
        number = message(server, 10)
        if not number.isdigit() or server.poll() is not None:
            raise RuntimeError('invalid Xvfb display')
        display = ':' + number.decode('ascii')
        env['PATH'] = str(work / 'bin')
        with child(driver, case, cwd=work, env=dict(env, TEST_DISPLAY=display),
                   stdin=sp.PIPE, stdout=sp.PIPE) as client:
            if message(client, 5) != b'ready':
                raise RuntimeError('driver startup failed')
            with child(dwm, cwd=work, env=dict(env, DISPLAY=display)) as wm:
                if message(client, 90 if case == 'many' else 30, wm) != b'quit':
                    raise RuntimeError('driver did not request exit')
                if wm.wait(30 if case == 'many' else 10) != 0:
                    raise RuntimeError(f'dwm exit {wm.returncode}')
                client.stdin.close()  # Keep client windows alive through dwm cleanup.
                if client.wait(5) != 0:
                    raise RuntimeError('post-exit check failed')
    if case == 'status':
        clicks = (work / 'clicks').read_bytes()
        if clicks != b'2:date:R\n2:cpu:L\n':
            raise RuntimeError(f'unexpected dwm_statusbar calls: {clicks!r}')


def main():
    cases = sys.argv[2:] or CASES
    if len(sys.argv) < 2 or not set(cases) <= set(CASES):
        sys.exit(__doc__)
    dwm = Path(sys.argv[1]).resolve(strict=True)
    resource.setrlimit(resource.RLIMIT_CORE, (0, 0))
    signal.signal(signal.SIGTERM, signal.default_int_handler)
    failed = False
    with tempfile.TemporaryDirectory(dir=Path.cwd()) as tmp:
        driver = Path(tmp) / 'driver'
        sp.run(['cc', '-std=c99', '-Wall', '-Wextra', Path(__file__).with_name('driver.c'),
                '-o', driver, '-lXtst', '-lX11'], check=True, timeout=30,
               env=dict(PATH=os.defpath, HOME=tmp, TMPDIR=tmp))
        for i, case in enumerate(cases):
            print(f'RUN  {case}', flush=True)
            work = Path(tmp) / str(i)
            try:
                run(case, work, driver, dwm)
            except (RuntimeError, OSError, sp.TimeoutExpired) as error:
                log = work / 'xvfb.log'
                if log.exists():
                    print(log.read_text(errors='replace'), file=sys.stderr, end='')
                print(f'FAIL {case}: {error}', file=sys.stderr, flush=True)
                failed = True
            else:
                print(f'PASS {case}', flush=True)
    return int(failed)


if __name__ == '__main__':
    sys.exit(main())
