# SPDX-License-Identifier: GPL-2.0-or-later
"""A one-client SSH fixture. It accepts a fixed token and never executes commands."""
from __future__ import annotations

from pathlib import Path
import secrets
import socket
import threading
import traceback

import paramiko


class Loopback(paramiko.ServerInterface):
    def __init__(self, workdir: Path):
        self.token = secrets.token_hex(8)
        self.banner = f"Konsole-SSH-{self.token}"
        self.key = paramiko.RSAKey.generate(2048)
        self.client = None
        self.transport = None
        self.listener = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        self.listener.bind(("127.0.0.1", 0))
        self.port = self.listener.getsockname()[1]
        self.listener.settimeout(20)
        self.listener.listen(1)
        self.ready = threading.Event()
        self.proof: dict = {}
        (workdir / "fixture_config").write_text("# No user or system configuration.\n", encoding="ascii")
        (workdir / "fixture_known_hosts").write_text(
            f"[127.0.0.1]:{self.port} {self.key.get_name()} {self.key.get_base64()}\n", encoding="ascii"
        )
        self.thread = threading.Thread(target=self.run, daemon=True)

    def arguments(self) -> list[str]:
        arguments = ["-F", "fixture_config", "-t", "-p", str(self.port)]
        for opt in (
            "ConnectTimeout=5", "BatchMode=yes", "StrictHostKeyChecking=yes",
            "UserKnownHostsFile=fixture_known_hosts", "GlobalKnownHostsFile=none",
            "IdentitiesOnly=yes", "IdentityFile=none", "IdentityAgent=none",
            "PreferredAuthentications=none", "PasswordAuthentication=no",
            "KbdInteractiveAuthentication=no", "ForwardAgent=no", "UpdateHostKeys=no",
        ):
            arguments += ["-o", opt]
        return arguments + [f"probe{self.token}@127.0.0.1", self.token]

    def check_auth_none(self, username):
        if username != "probe" + self.token:
            return paramiko.AUTH_FAILED
        self.proof["auth"] = "none"
        return paramiko.AUTH_SUCCESSFUL

    def check_channel_request(self, kind, chanid):
        return paramiko.OPEN_SUCCEEDED if kind == "session" and chanid == 0 else paramiko.OPEN_FAILED_ADMINISTRATIVELY_PROHIBITED

    def check_channel_pty_request(self, channel, term, width, height, pixelwidth, pixelheight, modes):
        self.proof.update(pty=[width, height], term=term.decode("ascii", errors="replace"))
        return True

    def check_channel_exec_request(self, channel, command):
        if command != self.token.encode("ascii"):
            return False
        self.proof["command_verified"] = True
        self.ready.set()
        return True

    def run(self) -> None:
        try:
            self.client, peer = self.listener.accept()
            self.proof["peer"] = peer[0]
            self.listener.close()
            self.transport = paramiko.Transport(self.client)
            self.transport.add_server_key(self.key)
            self.transport.start_server(server=self)
            channel = self.transport.accept(6)
            if channel is None or not self.ready.wait(6):
                raise TimeoutError("SSH test client did not request a command")
            channel.sendall(f"\x1b[32m{self.banner}\x1b[0m\r\n".encode("ascii"))
            channel.send_exit_status(0)
            channel.shutdown_write()
            channel.settimeout(0.25)
            # Let ssh.exe finish draining its PTY before disconnecting.
            try:
                channel.recv(1)
            except socket.timeout:
                pass
            channel.close()
            self.proof["sent"] = self.banner
        except Exception:
            self.proof["error"] = traceback.format_exc()
        finally:
            if self.transport:
                self.transport.close()
            if self.client:
                self.client.close()
            self.listener.close()

    def __enter__(self):
        self.thread.start()
        return self

    def __exit__(self, *_):
        self.listener.close()
        self.thread.join(5)
        if self.thread.is_alive():
            if self.transport:
                self.transport.close()
            if self.client:
                self.client.close()
            self.thread.join(1)
