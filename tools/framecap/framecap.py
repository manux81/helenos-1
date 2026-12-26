#!/usr/bin/env python3
#
# Copyright (c) 2026 Manuele Conti
# All rights reserved.
#
# Redistribution and use in source and binary forms, with or without
# modification, are permitted provided that the following conditions
# are met:
#
# - Redistributions of source code must retain the above copyright
#   notice, this list of conditions and the following disclaimer.
# - Redistributions in binary form must reproduce the above copyright
#   notice, this list of conditions and the following disclaimer in the
#   documentation and/or other materials provided with the distribution.
# - The name of the author may not be used to endorse or promote products
#   derived from this software without specific prior written permission.
#
# THIS SOFTWARE IS PROVIDED BY THE AUTHOR ``AS IS'' AND ANY EXPRESS OR
# IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED WARRANTIES
# OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE DISCLAIMED.
# IN NO EVENT SHALL THE AUTHOR BE LIABLE FOR ANY DIRECT, INDIRECT,
# INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT
# NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
# DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
# THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
# (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF
# THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
#
"""Look for incomplete pictures on the screen of HelenOS running in QEMU.

Start QEMU with -qmp unix:/tmp/qmp,server,nowait and a USB tablet. The program
clicks somewhere (e.g. an item in a menu that opens a window) and then lets the
virtual machine run only for a few milliseconds between saving its screen. Its
clock is stopped meanwhile. Each pixel has to look as it did at the beginning or
as it does at the end.

Example: framecap.py /tmp/qmp 210 128 --ignore 0,0,1024,28 --ignore 0,28,420,260

Needs numpy.
"""

import argparse
import json
import os
import socket
import sys
import tempfile
import time

import numpy as np


class Machine:
    def __init__(self, path):
        sock = socket.socket(socket.AF_UNIX)
        sock.connect(path)
        self.file = sock.makefile('rw')
        self.file.readline()
        self.run('qmp_capabilities')
        self.tmp = os.path.join(tempfile.mkdtemp(), 'screen.ppm')

    def run(self, command, **args):
        self.file.write(json.dumps({'execute': command, 'arguments': args}) + '\n')
        self.file.flush()
        while True:
            reply = json.loads(self.file.readline())
            if 'error' in reply:
                sys.exit(f"{command}: {reply['error']['desc']}")
            if 'return' in reply:
                return

    def screen(self):
        self.run('screendump', filename=self.tmp)
        with open(self.tmp, 'rb') as f:
            assert f.readline() == b'P6\n'
            width, height = map(int, f.readline().split())
            f.readline()
            data = np.frombuffer(f.read(), np.uint8)
        return data.reshape(height, width, 3).astype(np.int16)

    def move(self, x, y, shape):
        self.run('input-send-event', events=[
            {'type': 'abs', 'data': {'axis': a, 'value': int(v * 32767 / size)}}
            for a, v, size in (('x', x, shape[1]), ('y', y, shape[0]))])

    def button(self, down):
        self.run('input-send-event', events=[
            {'type': 'btn', 'data': {'button': 'left', 'down': down}}])


def main():
    parser = argparse.ArgumentParser(description=__doc__,
        formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('socket')
    parser.add_argument('x', type=int)
    parser.add_argument('y', type=int)
    parser.add_argument('--count', type=int, default=400, help='number of pictures')
    parser.add_argument('--slice', type=float, default=3, help='time between them in ms')
    parser.add_argument('--ignore', action='append', default=[], metavar='X0,Y0,X1,Y1')
    parser.add_argument('--tolerance', type=int, default=200, help='number of pixels')
    args = parser.parse_args()

    vm = Machine(args.socket)
    vm.move(args.x, args.y, vm.screen().shape)
    time.sleep(0.6)
    frames = [vm.screen()]
    vm.button(True)
    time.sleep(0.12)
    vm.button(False)

    for _ in range(args.count):
        vm.run('stop')
        frames.append(vm.screen())
        vm.run('cont')
        time.sleep(args.slice / 1000)

    first, last = frames[0], frames[-1]
    mask = np.ones(first.shape[:2], bool)
    for rect in args.ignore:
        x0, y0, x1, y1 = map(int, rect.split(','))
        mask[y0:y1, x0:x1] = False

    incomplete = black = 0
    for frame in frames:
        other = (np.abs(frame - first).sum(2) > 6) & (np.abs(frame - last).sum(2) > 6) & mask
        incomplete += other.sum() > args.tolerance
        black = max(black, int((other & (frame.sum(2) == 0)).sum()))

    print(f'{len(frames)} pictures, {incomplete} incomplete, at most {black} black pixels')
    return 1 if incomplete > 0 else 0


if __name__ == '__main__':
    sys.exit(main())
