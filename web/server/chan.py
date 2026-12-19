import asyncio
import base64
import os
import struct
from typing import Any, Literal

from cryptography.exceptions import InvalidSignature
from cryptography.hazmat.primitives import serialization
from cryptography.hazmat.primitives.asymmetric.ed25519 import (
    Ed25519PrivateKey,
    Ed25519PublicKey,
)
from pydantic import BaseModel, ValidationError

ED25519_SIG_LEN = 64
ED25519_KEY_LEN = 32
SERVER_REJECT_SIG = b"REJECT!\x00"
UPGRADE_TYPE = "ChannelUpgrade"
UPGRADE_VERSION = 1


class ChannelError(Exception):
    pass


class ChannelUpgradeRequest(BaseModel):
    type: Literal["ChannelUpgrade"] = "ChannelUpgrade"
    version: int = 1
    node_alias: str


class ChannelUpgradeAck(BaseModel):
    type: Literal["ChannelUpgrade"] = "ChannelUpgrade"
    version: int = 1
    accepted: bool


def load_ed25519_public_key(key_str: str) -> Ed25519PublicKey:
    key_str = key_str.strip()
    if "-----BEGIN" in key_str:
        key = serialization.load_pem_public_key(key_str.encode("utf-8"))
        if not isinstance(key, Ed25519PublicKey):
            raise ChannelError("PEM key is not Ed25519")
        return key

    if key_str.startswith("ssh-ed25519 "):
        key = serialization.load_ssh_public_key(key_str.encode("utf-8"))
        if not isinstance(key, Ed25519PublicKey):
            raise ChannelError("SSH key is not Ed25519")
        return key

    if len(key_str) == ED25519_KEY_LEN * 2 and all(
        c in "0123456789abcdefABCDEF" for c in key_str
    ):
        return Ed25519PublicKey.from_public_bytes(bytes.fromhex(key_str))

    decoded = base64.b64decode(key_str)
    if len(decoded) == 51:
        return Ed25519PublicKey.from_public_bytes(decoded[19 : 19 + ED25519_KEY_LEN])
    if len(decoded) == ED25519_KEY_LEN:
        return Ed25519PublicKey.from_public_bytes(decoded)

    raise ChannelError(f"Unsupported Ed25519 public key format ({len(decoded)} bytes)")


def load_ed25519_private_key(key_str: str) -> Ed25519PrivateKey:
    key_str = key_str.strip()
    if "-----BEGIN" in key_str:
        key = serialization.load_pem_private_key(key_str.encode("utf-8"), password=None)
        if not isinstance(key, Ed25519PrivateKey):
            raise ChannelError("PEM private key is not Ed25519")
        return key

    if len(key_str) == ED25519_KEY_LEN * 2 and all(
        c in "0123456789abcdefABCDEF" for c in key_str
    ):
        return Ed25519PrivateKey.from_private_bytes(bytes.fromhex(key_str))

    decoded = base64.b64decode(key_str)
    if len(decoded) >= ED25519_KEY_LEN:
        return Ed25519PrivateKey.from_private_bytes(decoded[:ED25519_KEY_LEN])

    raise ChannelError(f"Decoded Ed25519 private key too short ({len(decoded)} bytes)")


class ChannelSession:
    def __init__(self, db: Any, server_private_key: Ed25519PrivateKey | str) -> None:
        self.db = db
        self.server_priv = (
            load_ed25519_private_key(server_private_key)
            if isinstance(server_private_key, str)
            else server_private_key
        )
        self.node_alias: str = ""
        self.client_pubkey: Ed25519PublicKey | None = None
        self.established: bool = False

    def client_pub(self, alias: str) -> Ed25519PublicKey | None:
        query = "SELECT public_key FROM nodes WHERE alias = ? LIMIT 1"

        if hasattr(self.db, "execute") and not hasattr(self.db, "commit"):
            row = self.db.execute(query, (alias,)).fetchone()
        else:
            try:
                from sqlalchemy import text

                row = self.db.execute(
                    text("SELECT public_key FROM nodes WHERE alias = :alias LIMIT 1"),
                    {"alias": alias},
                ).fetchone()
            except ImportError:
                row = self.db.execute(query, (alias,)).fetchone()

        if not row or not row[0]:
            return None
        return load_ed25519_public_key(row[0])

    async def process_upgrade(
        self, upgrade_msg: dict[str, Any] | ChannelUpgradeRequest, writer: asyncio.StreamWriter
    ) -> bool:
        """Validates `ChannelUpgradeRequest` and writes `ChannelUpgradeAck`."""
        try:
            req = (
                upgrade_msg
                if isinstance(upgrade_msg, ChannelUpgradeRequest)
                else ChannelUpgradeRequest.model_validate(upgrade_msg)
            )
            accepted = (
                req.version == UPGRADE_VERSION
                and bool(req.node_alias)
                and self.client_pub(req.node_alias) is not None
            )
            ack = ChannelUpgradeAck(version=req.version, accepted=accepted)
        except ValidationError:
            ack = ChannelUpgradeAck(version=UPGRADE_VERSION, accepted=False)

        writer.write((ack.model_dump_json() + "\n").encode("utf-8"))
        await writer.drain()
        return ack.accepted

    async def handshake(
        self, reader: asyncio.StreamReader, writer: asyncio.StreamWriter
    ) -> str:
        """Runs the server side of TcpServer::run_channel_handshake."""
        # 1. Read client's initial handshake: [4B BE len][node_alias]
        header = await reader.readexactly(4)
        (alias_len,) = struct.unpack(">I", header)
        if alias_len == 0 or alias_len > 256:
            await self._reject(writer, "Invalid alias length")

        alias_bytes = await reader.readexactly(alias_len)
        self.node_alias = alias_bytes.decode("utf-8")

        # 2. Look up client's public key in DB
        self.client_pubkey = self.client_pub(self.node_alias)
        if self.client_pubkey is None:
            await self._reject(writer, f"Unknown or unregistered node: {self.node_alias}")

        # 3. Send signed challenge: [4B BE challenge_len][challenge_nonce][64B server_sig]
        nonce = os.urandom(32)
        server_sig = self.server_priv.sign(nonce)
        challenge_pkt = struct.pack(">I", len(nonce)) + nonce + server_sig
        writer.write(challenge_pkt)
        await writer.drain()

        # 4. Read client's signed response: [4B BE sig_len (64)][64B client_sig]
        resp_header = await reader.readexactly(4)
        (sig_len,) = struct.unpack(">I", resp_header)
        if sig_len != ED25519_SIG_LEN:
            await self._reject(writer, f"Unexpected client signature length: {sig_len}")

        client_sig = await reader.readexactly(ED25519_SIG_LEN)
        transcript = nonce + alias_bytes

        try:
            self.client_pubkey.verify(client_sig, transcript)
        except InvalidSignature:
            await self._reject(writer, "Client challenge signature verification failed")

        # 5. Send final verdict: [64B server_verdict_sig]
        verdict_sig = self.server_priv.sign(b"OK:" + nonce)
        writer.write(verdict_sig)
        await writer.drain()

        self.established = True
        return self.node_alias

    def seal(self, plaintext: bytes) -> bytes:
        if not self.established:
            raise ChannelError("Cannot seal frame before handshake is established")
        sig = self.server_priv.sign(plaintext)
        return struct.pack(">I", len(plaintext)) + plaintext + sig

    def open(self, frame: bytes) -> bytes:
        if not self.established or self.client_pubkey is None:
            raise ChannelError("Cannot open frame before handshake is established")

        if frame.startswith(SERVER_REJECT_SIG):
            raise ChannelError("Received rejection frame")

        if len(frame) < 4 + ED25519_SIG_LEN:
            raise ChannelError(f"Frame too short: {len(frame)} bytes")

        (payload_len,) = struct.unpack(">I", frame[:4])
        if len(frame) != 4 + payload_len + ED25519_SIG_LEN:
            raise ChannelError("Frame length mismatch")

        payload = frame[4 : 4 + payload_len]
        sig = frame[4 + payload_len :]

        try:
            self.client_pubkey.verify(sig, payload)
        except InvalidSignature as exc:
            raise ChannelError("Client frame signature verification failed") from exc

        return payload

    async def recv_frame(self, reader: asyncio.StreamReader) -> bytes:
        header = await reader.readexactly(4)
        (payload_len,) = struct.unpack(">I", header)
        rest = await reader.readexactly(payload_len + ED25519_SIG_LEN)
        return self.open(header + rest)

    async def send_frame(
        self, writer: asyncio.StreamWriter, plaintext: bytes
    ) -> None:
        writer.write(self.seal(plaintext))
        await writer.drain()

    async def _reject(self, writer: asyncio.StreamWriter, reason: str) -> None:
        writer.write(SERVER_REJECT_SIG)
        await writer.drain()
        raise ChannelError(reason)
