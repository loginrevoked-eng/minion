import asyncio
import json
import sqlite3

from pydantic import ValidationError

from chan import ChannelError, ChannelSession, ChannelUpgradeRequest, UPGRADE_TYPE
from setup_models import AutorunEnvelope, NodeAutorun, SetupAckResponse, UninstallEnvelope
from extdb import ExtensionTable
from dbnode import NodeTable
from query_models import ExtensionPayload, GetExtensionsQuery
from reg_models import RegisterEnvelope, RegisterErrorResponse, RegisterResponse


class NodeServer:
    def __init__(
        self,
        host: str,
        port: int,
        db: sqlite3.Connection,
        server_private_key: str,
        server_public_keys: list[str],
    ) -> None:
        self.host = host
        self.port = port
        self.db = db
        self.db.execute("PRAGMA journal_mode=WAL")
        self.db.execute("PRAGMA foreign_keys=ON")

        self.nodes = NodeTable(self.db)
        self.extensions = ExtensionTable(self.db)
        self.server_private_key = server_private_key
        self.server_public_keys = server_public_keys
        self._server: asyncio.Server | None = None

    async def start(self) -> None:
        self._server = await asyncio.start_server(
            self._handle_client,
            host=self.host,
            port=self.port,
        )
        print(f"[*] NodeServer listening on {self.host}:{self.port}")
        async with self._server:
            await self._server.serve_forever()

    async def stop(self) -> None:
        if self._server is not None:
            self._server.close()
            await self._server.wait_closed()

    async def _handle_client(
        self,
        reader: asyncio.StreamReader,
        writer: asyncio.StreamWriter,
    ) -> None:
        peer = writer.get_extra_info("peername")
        session = ChannelSession(db=self.db, server_private_key=self.server_private_key)

        try:
            # 1. Plaintext JSON line phase until ChannelUpgradeRequest arrives
            while True:
                raw_line = await reader.readline()
                if not raw_line:
                    return

                line = raw_line.decode("utf-8").strip()
                if not line:
                    continue

                msg = json.loads(line)

                if msg.get("type") == UPGRADE_TYPE:
                    upgrade_req = ChannelUpgradeRequest.model_validate(msg)
                    if not await session.process_upgrade(upgrade_req, writer):
                        print(f"[!] Rejected ChannelUpgrade from {peer}: {upgrade_req.node_alias}")
                        return
                    break

                reply_json = await self.handle_plain(msg)
                if reply_json is not None:
                    writer.write((reply_json + "\n").encode("utf-8"))
                    await writer.drain()

            # 2. Ed25519 challenge-response handshake
            node_alias = await session.handshake(reader, writer)
            self.nodes.touch_lseen(node_alias)
            print(f"[+] Channel established for '{node_alias}' ({peer})")

            # 3. Signed binary frame loop
            while True:
                raw_payload = await session.recv_frame(reader)
                msg = json.loads(raw_payload.decode("utf-8"))
                self.nodes.touch_lseen(node_alias)

                reply_json = await self.handle_channel(node_alias, msg)
                if reply_json is not None:
                    await session.send_frame(writer, reply_json.encode("utf-8"))

        except (asyncio.IncompleteReadError, ConnectionResetError):
            print(f"[-] Disconnected: {session.node_alias or peer}")
        except ChannelError as exc:
            print(f"[!] Channel error ({peer}): {exc}")
        except (json.JSONDecodeError, ValidationError) as exc:
            print(f"[!] Protocol validation error ({peer}): {exc}")
        finally:
            writer.close()
            await writer.wait_closed()

    async def handle_plain(self, msg: dict) -> str | None:
        op = msg.get("op")

        if op == "register":
            req = RegisterEnvelope.model_validate(msg)
            machid = req.data.machine_id or ""
            pub_key = req.data.public_key or ""
            if not pub_key:
                return RegisterErrorResponse(error="Missing public_key").model_dump_json()

            alias = getattr(req.data, "node_alias", None) or f"node-{machid[:8] or 'anon'}"
            self.nodes.upsert_registration(alias=alias, machid=machid, public_key=pub_key)

            resp = RegisterResponse(
                node_alias=alias,
                server_public_keys=self.server_public_keys,
            )
            return resp.model_dump_json(by_alias=True)

        if op == "autorun":
            env = AutorunEnvelope.model_validate(msg)
            if self.nodes.get(env.data.node_alias) is None:
                return SetupAckResponse(error=f"Unknown node: {env.data.node_alias}").model_dump_json()

            autorun = NodeAutorun(
                is_admin=env.data.is_admin,
                registry=env.data.autorun.registry,
                startup_folder=env.data.autorun.startup_folder,
                scheduled_task=env.data.autorun.scheduled_task,
            )
            self.nodes.update_autorun(env.data.node_alias, autorun)
            return SetupAckResponse().model_dump_json()

        if op == "uninstall":
            env = UninstallEnvelope.model_validate(msg)
            self.nodes.delete(env.data.node_alias)
            return SetupAckResponse().model_dump_json()

        return SetupAckResponse(error=f"Unknown op: {op}").model_dump_json()

    async def handle_channel(self, node_alias: str, msg: dict) -> str | None:
        if msg.get("query") == "GetExtensions":
            query = GetExtensionsQuery.model_validate(msg)
            if query.params.node_alias != node_alias:
                raise ChannelError(
                    f"Query alias mismatch: authenticated as '{node_alias}', requested '{query.params.node_alias}'"
                )

            queued = self.extensions.pop_next(node_alias)
            payload = queued.to_payload() if queued is not None else ExtensionPayload()
            return payload.model_dump_json()

        return None


if __name__ == "__main__":
    db = sqlite3.connect("nodes.db")
    server = NodeServer(
        host="0.0.0.0",
        port=9000,
        db=db,
        server_private_key="9d61b19deffd5a60ba844af492ec2cc44449c5697b326919703bac031cae7f60",
        server_public_keys=["<SERVER_ED25519_PUBKEY>"],
    )
    asyncio.run(server.start())
