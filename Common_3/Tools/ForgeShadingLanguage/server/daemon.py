# Copyright (c) 2017-2023 The Forge Interactive Inc.
#
# This file is part of The-Forge
# (see https://github.com/ConfettiFX/The-Forge).
#
# Licensed to the Apache Software Foundation (ASF) under one
# or more contributor license agreements.  See the NOTICE file
# distributed with this work for additional information
# regarding copyright ownership.  The ASF licenses this file
# to you under the Apache License, Version 2.0 (the
# "License"); you may not use this file except in compliance
# with the License.  You may obtain a copy of the License at
#
#   http://www.apache.org/licenses/LICENSE-2.0
#
# Unless required by applicable law or agreed to in writing,
# software distributed under the License is distributed on an
# "AS IS" BASIS, WITHOUT WARRANTIES OR CONDITIONS OF ANY
# KIND, either express or implied.  See the License for the
# specific language governing permissions and limitations
# under the License.

import os
import sys
import socket
import time
from pathlib import Path

DAEMON_PORT = 65432
SCRIPT = Path(__file__).absolute()
DEVICE_IP_FILE = Path.home() / ".the-forge-shader-server-device-ip.txt"
KILL_FILE = Path.home() / '.kill-the-forge-shader-server'


def host_ip():
    (_, _, ips) = socket.gethostbyname_ex(socket.gethostname())
    # Prefer 192.168 addresses by sorting and taking the last one
    return sorted(ips)[-1]


def is_running(address: str, timeout: float = 0.1) -> bool:
    s = socket.socket(socket.AF_INET, socket.SOCK_STREAM, 0)
    try:
        s.settimeout(timeout)
        s.connect((address, DAEMON_PORT))
        return True
    except Exception as e:
        return False


def server(address: str):
    proto = socket.AF_INET6 if ':' in address else socket.AF_INET
    s = socket.socket(proto, socket.SOCK_STREAM, 0)
    s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    s.settimeout(0.5)
    s.bind((address, DAEMON_PORT))
    s.listen(-1)
    while not KILL_FILE.exists():
        try:
            (conn, addr) = s.accept()
        except socket.timeout:
            continue
        except Exception as e:
            continue

        conn.close()
        if addr[0] == address:
            continue

        with open(DEVICE_IP_FILE, 'w') as f:
            f.write(addr[0])

    print('ShaderServer [HOST]: daemon process was killed successfully')
    KILL_FILE.unlink(missing_ok=True)


def daemonize():
    try:
        pid = os.fork()
        if pid > 0:
            sys.exit(0)
    except OSError as e:
        print("fork #1 failed: %d (%s)" % (e.errno, e.strerror))
        sys.exit(1)

    # decouple from parent environment
    os.chdir('/')
    os.setsid()
    os.umask(0)

    # do second fork
    try:
        pid = os.fork()
        if pid > 0:
            sys.exit(0)
    except OSError as e:
        print("fork #2 failed: %d (%s)" % (e.errno, e.strerror))

    sys.stdout.flush()
    sys.stderr.flush()


def windows_daemon():
    import subprocess
    flags = 0
    flags |= 0x00000008  # DETACHED_PROCESS
    flags |= 0x00000200  # CREATE_NEW_PROCESS_GROUP
    flags |= 0x08000000  # CREATE_NO_WINDOW
    subprocess.Popen([sys.executable, str(SCRIPT)], close_fds=True, creationflags=flags)


if __name__ == '__main__':
    ip = host_ip()
    running = is_running(ip)

    if len(sys.argv) > 1:
        if sys.argv[1] == 'start':
            if running:
                print('ShaderServer [HOST]: daemon is already running')
                sys.exit(0)
            else:
                print('ShaderServer [HOST]: starting daemon process...')
                if os.name == 'nt':
                    windows_daemon()
                    sys.exit(0)
                else:
                    daemonize()
        elif sys.argv[1] == 'kill':
            if running:
                KILL_FILE.touch(exist_ok=True)
            else:
                print('ShaderServer [HOST]: daemon is not running')
            # Jenkins has issues with calling `daemon.py` after calling `daemon.py kill` in quick succession
            # so we wait here based on an arg that we pass into the Jenkins scripts
            if len(sys.argv) > 2 and sys.argv[2] == '--wait':
                time.sleep(5)
            sys.exit(0)
        else:
            print(f'ShaderServer [HOST]: invalid subcommand `{sys.argv[1]}`, must be `start` or `kill`')
            sys.exit(0)
    elif running:
        print('ShaderServer [HOST]: daemon is already running')
        sys.exit(0)

    if KILL_FILE.exists():
        KILL_FILE.unlink()

    print(f'ShaderServer [HOST]: listening on `{ip}:{DAEMON_PORT}`...')
    server(ip)
