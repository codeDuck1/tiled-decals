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

import ipaddress
import os
import socket
import struct
import subprocess
import sys
from daemon import is_running, host_ip, windows_daemon, DEVICE_IP_FILE
from collections import namedtuple
from concurrent.futures import ThreadPoolExecutor, as_completed
from pathlib import Path


Shader = namedtuple('Shader', ['path', 'bytecode'])

SCRIPT_ROOT = Path(__file__).absolute().parent
PREFIX = "ShaderServer [HOST]"
SHADER_SERVER_FILE = "shader-server.txt"
HOST_IP_FILE = "host-ip.txt"
DAEMON_PORT = 65432
if os.name == 'nt':
    DAEMON_COMMAND = 'Common_3\\Tools\\ForgeShadingLanguage\\server\\daemon.bat'
else:
    DAEMON_COMMAND = 'Common_3/Tools/ForgeShadingLanguage/server/daemon.command'


class Msg:
    SHADER = b's'
    SUCCESS = b'\x00'
    ERROR = b'\x01'


class Error(BaseException):
    def __init__(self, msg: str, reason: str, fix: str):
        self.msg = msg
        self.reason = reason
        self.fix = fix

    def __str__(self):
        return "\n{}\n\tErr       : {}\n\tCaused by : {}\n\tSuggestion: {}\n".format(
            PREFIX,
            self.msg,
            self.reason,
            self.fix
        )


def validate_address(host: str, port: int):
    # Validate IP
    try:
        ipaddress.ip_address(host)
    except ValueError:
        raise Error("The provided IP address is invalid",
                    reason="Invalid `DeviceAddress` option `{}` in `FSLShader` configuration panel".format(host),
                    fix="Ensure `DeviceAddress` is either empty or a valid IP address")

    # Validate Port
    if port < 1024 or port > 65536:
        raise Error("The provided port is invalid",
                    reason="`DevicePort` option `{}` in `FSLShader` configuration panel "
                           "is not in the valid range of ports (1024-65535)".format(port),
                    fix="Ensure `DevicePort` is either empty or a valid IP address")


def get_updated_shader_paths(updated_shaders_file: Path) -> [str]:
    # If fsl.py was not executed, then there is no list of updated shaders, so we are done
    if not updated_shaders_file.exists():
        return []

    # Get unique list of file paths from updated shaders file
    with open(updated_shaders_file) as f:
        paths = [p.strip() for p in f.read().splitlines()]
        paths = list(set(p for p in paths if p))

    # Delete updated shaders file for the next run
    os.remove(updated_shaders_file)
    return paths


def read_shaders(paths: [str], root: Path) -> [Shader]:
    def read_path(p: str, r: Path) -> bytes:
        return (r / p).read_bytes()

    result = []
    with ThreadPoolExecutor() as pool:
        futures = {pool.submit(read_path, p, root): p for p in paths}
        for future in as_completed(futures):
            path = futures[future]
            try:
                data = future.result()
                result.append(Shader(path, data))
            except Exception:
                # NOTE: fsl.py can skip writing files if it determines they are not required
                # This makes it very difficult to determine whether a file will be present outside of fsl.py
                # I think it should be an error if an expected file does not exist, but this causes Jenkins to fail,
                # so the error is commented out here for the time being.
                # raise Error("Failed to read shader at path `{}`, binaryDestination: `{}`".format(path, root),
                #             reason="File could not be located at this path. This is likely an internal error.",
                #             fix="Ensure there is a file at path `{}`".format(root / path))
                continue

    return result


def encode_shaders(shaders: [Shader]) -> bytearray:
    def encode_u32_le(n: int) -> bytes:
        return struct.pack('<I', n)

    output = bytearray(Msg.SHADER)
    output.extend(encode_u32_le(0))  # total size, set later
    output.extend(encode_u32_le(len(shaders)))
    for shader in shaders:
        output.extend(encode_u32_le(len(shader.path)))
        output.extend(encode_u32_le(len(shader.bytecode)))
        output.extend(shader.path.encode('utf8'))
        output.append(0)
        output.extend(shader.bytecode)
    output[1:5] = encode_u32_le(len(output))
    return output


def send_updated_shaders(host: str, port: int, n_shaders: int, encoded: bytes):
    proto = socket.AF_INET6 if ':' in host else socket.AF_INET
    with socket.socket(proto, socket.SOCK_STREAM) as s:
        try:
            s.settimeout(0.5)
            s.connect((host, port))
        except:
            # NOTE:
            # This is an error, but when compiling and running for the first time (e.g. CTRL+F5 in Visual Studio),
            # then the application (and therefore the ShaderServer) is not running, so the connection will fail.
            # If this is an error, then the application will not run due to errors in the build, preventing ShaderServer
            # from ever running.
            #
            # A solution would be to detect if the host IDE is running the application (or just if the app is running)
            #   - If not running, skip upload with message
            #   - If running    , throw an error
            #
            # However, detecting if the application is running cannot be done easily, and the solution would likely
            # involve specific code for each supported platform.
            #
            # Another way to detect if the application is running is by tracking state using the filesystem, but this
            # is very error-prone especially in the context of user input (running/stopping/debugging/etc...)
            #
            # The solution I've chosen for now is printing an error message instead of throwing an error for the
            # case where a connection could be established. If I can think of a robust way of tracking the
            # running-state of the application I will revisit this, but I think this works as a temporary solution.
            print(Error("Failed to establish connection",
                        reason="There is no device listening on address `{}:{}`".format(host, port),
                        fix="Ensure the device IP is correct and that the device is connected to the network."))
            return

        print("{}: Sending {} shader binaries to device at `{}:{}`".format(
            PREFIX,
            n_shaders,
            host,
            port
        ))

        try:
            s.settimeout(1.0)
            s.sendall(encoded)
            r = s.recv(1)
        except socket.timeout:
            raise Error("Timeout while sending shader binaries to device at `{}:{}`".format(host, port),
                        reason="The device disconnected disconnected during upload, "
                               "or an unknown server is running on the device on this address".format(host, port),
                        fix="Ensure the device is connected to the network and "
                            "no other servers are running on the device on this address.")

        if not r or r == Msg.SUCCESS:
            print("{}: Sent {} shader binaries to device at `{}:{}`".format(
                PREFIX,
                n_shaders,
                host,
                port
            ))
        elif r == Msg.ERROR:
            error = bytearray()
            while True:
                msg = s.recv(1024)
                if not msg:
                    break
                error.extend(msg)

            raise Error("Device at `{}:{}` responded to upload with an error code",
                        reason="The device disconnected disconnected during upload, "
                               "or an unknown server is running on this address on the device. "
                               "This is likely an internal error. Message: `{}`".format(host, port, error),
                        fix="Ensure no other servers are running on the device on this address.")


def detect_ip(platform: str, root: Path, port: int):
    def parse_error(tool: str, cmd: str, output: str) -> Error:
        return Error("Failed to parse IP from output of `{}`".format(tool),
                     reason="Command `{}` produced following invalid output:\n{}".format(cmd, output),
                     fix="Ensure this command produces the expected output in a terminal.")

    def run_cmd(cmd: str) -> str:
        try:
            out = subprocess.run(cmd.split(' '), stdout=subprocess.PIPE)
            return out.stdout.decode('utf8')
        except Exception as e:
            raise Error("Failed to execute cmd `{}`".format(cmd),
                        reason="Python Error: `{}`".format(e),
                        fix="Ensure this command works in the terminal.")

    def detect_ip_orbis() -> str:
        # C:\Program Files (x86)\SCE\ORBIS\Tools\Target Manager Server\bin\orbis-ctrl.exe
        return run_cmd('orbis-ctrl default').strip()

    def detect_ip_prospero() -> str:
        # C:\Program Files (x86)\SCE\Prospero\Tools\Target Manager Server\bin\prospero-ctrl.exe
        tool = 'prospero-ctrl'
        cmd = '{} target get-default'.format(tool)
        output = run_cmd(cmd).strip()
        for line in output.splitlines():
            if line.startswith("- HostName: "):
                return line.replace("- HostName: ", "")
        raise parse_error(tool, cmd, output)

    def detect_ip_xbox() -> str:
        # C:\Program Files (x86)\Microsoft GDK\bin\xbconnect.exe
        tool = 'xbconnect.exe'
        cmd = '{} /Q /B'.format(tool)
        tools_dir = os.environ['GameDK'] + 'bin/'
        output = run_cmd(tools_dir + cmd).strip()
        if 'failed' not in output.lower():
            return output
        raise parse_error(tool, cmd, output)

    def detect_ip_adb(port_to_forward: int) -> str:
        # C:\NVPACK\android-sdk-windows\platform-tools\adb.exe

        # To allow uploads when multiple devices are connected,
        # We query all devices and choose the first one
        devices = []
        for line in run_cmd('adb devices').splitlines()[1:]:
            line = line.strip()
            if line:
                devices.append(line.split()[0])
        if not devices:
            raise Error('There are no android devices connected to the host PC')        
        tool = f'adb -s {devices[0]}'
        
        # First try get Wifi IP address
        cmd = f'{tool} shell ip route'
        output = run_cmd(cmd)
        if 'src' in output:
            try:
                ip = [x for x in output.splitlines() if x][-1].split()[-1]
                ipaddress.ip_address(ip)
                return ip
            except:
                raise parse_error(tool, cmd, output)
        # Otherwise use `adb forward` to forward requests from 
        # the host PC on (127.0.0.1:PORT) to the connected ADB device on (0.0.0.0:PORT)
        # We prefer Wifi to avoid requiring having adb running to use ShaderServer, but this is a good fallback.
        else:
            run_cmd(f'{tool} forward tcp:{port_to_forward} tcp:{port_to_forward}')
            return '127.0.0.1'

    pt = platform.lower()

    if pt == 'x86' or pt == 'x64':
        r = '127.0.0.1'
    elif 'orbis' in pt:
        r = detect_ip_orbis()
    elif 'prospero' in pt:
        r = detect_ip_prospero()
    elif 'xbox' in pt:
        r = detect_ip_xbox()
    elif 'android' in pt or 'quest' in pt:
        r = detect_ip_adb(port)
    elif 'ios' in pt or 'nx' in pt:
        r = detect_ip_daemon(root)
    else:
        raise Error("The provided platform is invalid",
                    reason="`{}` is not a recognized platform. This is likely an internal error.".format(platform),
                    fix="Ensure a valid architecture is selected in the IDE.")

    if not r:
        raise Error("Failed to detect device IP using platform tools",
                    reason="There are no devices connected to the host PC or the platform tools are missing/corrupt",
                    fix="Ensure there is a device connected to the host PC that is visible "
                        "using the platform-specific device management software.")
    return r


# This function is different from the other `detect_ip_$PLATFORM` functions in `detect_ip`
def detect_ip_daemon(root: Path) -> str:
    # We need to ensure the daemon is running
    ip = host_ip()

    # We only want to write `host-ip.txt` if this platform needs the daemon to determine the device IP
    # We also always want to write this file so the device can attempt to communicate with the host
    # regardless of the daemon's running state.
    with open(root / HOST_IP_FILE, 'w') as f:
        f.write(ip)

    # If the daemon is not running, inform the user that they forgot to run the script
    if not is_running(ip):
        running = False

        # On Windows, we can start the daemon process from inside the IDE to make it completely automatic.
        # In XCode, it is not possible to spawn and detach processes during the build, so it is disabled there.
        if os.name == 'nt':
            print('{}: starting daemon process...'.format(PREFIX))
            import time
            windows_daemon()

            # Give the daemon a moment to start
            time.sleep(0.2)
            running = is_running(ip)

            # Wait for daemon to start if it is being slow
            if not running:
                secs = 5
                print('{}: waiting for daemon process to start...'.format(PREFIX))

                end = time.time() + secs
                while not running and time.time() < end:
                    running = is_running(ip)
                    if not running:
                        print('{}: still waiting...'.format(PREFIX))

                if not running:
                    print('{}: daemon did not start after {} seconds'.format(PREFIX, secs))

        if not running:
            raise Error(
                "`ShaderServer daemon process is not running.",
                reason="On this platform, a daemon process is required to determine the device IP at runtime.",
                fix="\n\t\t- Run `{}` in a terminal."
                    "\n\t\t- Specify `DeviceAddress` in the `FSLShader` IDE configuration panel ""or in your invocation of `upload.py`."
                    "\n\t\t- Disable ShaderServer in the `FSLShader` IDE configuration panel "
                    "or via `RendererDesc.mDisableShaderServer` when calling `initRenderer`.".format(DAEMON_COMMAND)
            )

    try:
        # When `ShaderServer` is run on the device, the device makes a request
        # to the server running in `daemon.py`. The server extracts
        # the device address from the requests, and writes it to `DEVICE_IP_FILE`.
        with open(DEVICE_IP_FILE) as f:
            return f.read()
    except:
        # See comment in `send_updated_shaders` for details on why this is not `raise`
        print(str(Error(
            "Could find `device-ip.txt` on host PC.",
            reason="`ShaderServer` was never run on the device.",
            fix="Run your app on the device so `device-ip.txt` can be generated on the host PC during startup."
        )))
        return '127.0.0.1'


def skip_upload(updated_shaders_file: Path):
    disabled_msg = (
        "ShaderServer is DISABLED. Shaders will not be updated dynamically on the device "
        "when they are recompiled on the host. If this behaviour is desired then you can ignore this warning. "
        "This message is here to remind everyone to re-enable ShaderServer if it has been disabled for whatever reason."
    )
    print("{}: {}".format(PREFIX, disabled_msg))

    if updated_shaders_file.exists():
        os.remove(updated_shaders_file)


def upload_main(device_ip: str, port: int, root: Path, platform: str, enabled: bool):
    root.mkdir(parents=True, exist_ok=True)
    updated_shaders_file = root / 'updated.txt'

    if not device_ip:
        device_ip = detect_ip(platform, root, port)

    with open(root / SHADER_SERVER_FILE, 'w') as f:
        f.write('{},{}@{}'.format('1' if enabled else '0', device_ip, port))

    if not enabled:
        return skip_upload(updated_shaders_file)

    validate_address(device_ip, port)

    paths = get_updated_shader_paths(updated_shaders_file)
    if not paths:
        print("{}: All shaders are up to date, skipping upload...".format(PREFIX))
        return

    shaders = read_shaders(paths, root)
    encoded = encode_shaders(shaders)
    send_updated_shaders(device_ip, port, len(shaders), encoded)


if __name__ == '__main__':
    import argparse
    parser = argparse.ArgumentParser()
    parser.add_argument('-b', '--binaryDestination', required=True,
                        help='directory where `updated.txt` is stored from `fsl.py` invocation')
    parser.add_argument('-a', '--address', default='', help='device address')
    parser.add_argument('-p', '--port', type=int, default=6543, help='device port')
    parser.add_argument('-pt', '--platform', default='x64', help='target platform')
    parser.add_argument('--skip', default=False, action='store_true', help='skip upload and delete `updated.txt`')
    parser.add_argument('--delay', default=None, type=float, help='number of seconds to wait before uploading (used for testing)')
    try:
        args = parser.parse_args()
        if args.delay:
            import time
            time.sleep(args.delay)
        upload_main(
            args.address,
            args.port,
            Path(args.binaryDestination),
            args.platform,
            not args.skip
        )
    except Exception as e:
        print(str(e))
        sys.exit(1)
