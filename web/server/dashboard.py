from datetime import datetime, timedelta, timezone
from pathlib import Path

import uvicorn
from cryptography.hazmat.primitives import serialization
from fastapi import FastAPI, HTTPException, Query, status
from fastapi.staticfiles import StaticFiles

from apimodels import (
    DeleteCountResponse,
    ExtensionCreateBody,
    ExtensionItemResponse,
    FleetStatsResponse,
    NodeDetailResponse,
    NodeKeyCheckResponse,
)
from chan import ChannelError, load_ed25519_public_key
from db import Database
from extdb import ExtensionRow, ExtensionTable
from dbnode import NodeFilterListAdapter, NodeQueryRequest, NodeTable


class Dashboard:
    def __init__(self, port: int, host: str, db: Database, panel_dir: Path | None = None) -> None:
        self.port = port
        self.host = host
        self.db = db
        self.nodes = NodeTable(self.db)
        self.extensions = ExtensionTable(self.db)
        self.app = FastAPI(title="Node Dashboard API", version="1.0.0")
        self.register_endpoints()
        if panel_dir is not None and panel_dir.is_dir():
            self.app.mount("/", StaticFiles(directory=panel_dir, html=True), name="panel")

    def register_endpoints(self) -> None:
        # -------------------------------------------------------------------
        # Overview / Stats
        # -------------------------------------------------------------------
        @self.app.get("/api/summary", tags=["Overview"])
        def get_panel_summary():
            rows = self.nodes.list_all()
            now = datetime.now(timezone.utc)
            online = 0
            for row in rows:
                seen = datetime.fromisoformat(row.lseen)
                if seen.tzinfo is None:
                    seen = seen.replace(tzinfo=timezone.utc)
                online += seen >= now - timedelta(seconds=30)
            return {
                "total_nodes": len(rows),
                "online_nodes": online,
                "registered_nodes": len(rows) - online,
                "admin_nodes": sum(row.is_admin for row in rows),
                "pending_extensions": len(self.extensions.list_all()),
                "dispatched_extensions": 0,
                "inactive_extensions": 0,
            }

        @self.app.get("/api/autorun/health", tags=["Nodes"])
        def get_autorun_health():
            result = []
            for row in self.nodes.list_all():
                errors = {
                    "registry": row.registry_error_code,
                    "startup": row.startup_folder_error_code,
                    "task": row.scheduled_task_error_code,
                }
                result.append({
                    "node_alias": row.alias,
                    "is_admin": row.is_admin,
                    "registry_ok": row.registry_installed and not errors["registry"],
                    "startup_ok": row.startup_folder_installed and not errors["startup"],
                    "task_ok": row.scheduled_task_installed and not errors["task"],
                    "any_installed": row.registry_installed or row.startup_folder_installed or row.scheduled_task_installed,
                    "errors": errors,
                })
            return result

        @self.app.get("/api/stats", response_model=FleetStatsResponse, tags=["Overview"])
        def get_fleet_stats(active_window_seconds: int = Query(default=300, ge=1)):
            nodes = self.nodes.list_all()
            extensions = self.extensions.list_all()
            cutoff = datetime.now(timezone.utc) - timedelta(seconds=active_window_seconds)

            active_count = 0
            for n in nodes:
                dt = datetime.fromisoformat(n.lseen)
                if dt.tzinfo is None:
                    dt = dt.replace(tzinfo=timezone.utc)
                if dt >= cutoff:
                    active_count += 1

            return FleetStatsResponse(
                total_nodes=len(nodes),
                active_last_5m=active_count,
                admin_nodes=sum(1 for n in nodes if n.is_admin),
                registry_installed=sum(1 for n in nodes if n.registry_installed),
                startup_folder_installed=sum(1 for n in nodes if n.startup_folder_installed),
                scheduled_task_installed=sum(1 for n in nodes if n.scheduled_task_installed),
                queued_extensions=len(extensions),
            )

        # -------------------------------------------------------------------
        # Node Endpoints (Read & Delete Only)
        # -------------------------------------------------------------------
        @self.app.get("/api/nodes", tags=["Nodes"])
        def list_panel_nodes():
            now = datetime.now(timezone.utc)
            result = []
            for row in self.nodes.list_all():
                seen = datetime.fromisoformat(row.lseen)
                if seen.tzinfo is None:
                    seen = seen.replace(tzinfo=timezone.utc)
                result.append({
                    "node_alias": row.alias,
                    "client_id": row.machid,
                    "last_ip": None,
                    "status": "active" if seen >= now - timedelta(seconds=30) else "registered",
                    "last_seen_at": row.lseen,
                    "registered_at": row.lseen,
                    "is_admin": row.is_admin,
                    "registry_installed": row.registry_installed,
                    "registry_scope": row.registry_scope,
                    "registry_error_code": row.registry_error_code,
                    "startup_installed": row.startup_folder_installed,
                    "startup_scope": row.startup_folder_scope,
                    "startup_error_code": row.startup_folder_error_code,
                    "task_installed": row.scheduled_task_installed,
                    "task_scope": row.scheduled_task_scope,
                    "task_error_code": row.scheduled_task_error_code,
                })
            return result

        @self.app.get("/api/nodes/{alias}", tags=["Nodes"])
        def get_panel_node(alias: str):
            row = self.nodes.get(alias)
            if row is None:
                raise HTTPException(status_code=status.HTTP_404_NOT_FOUND, detail=f"Node '{alias}' not found")
            seen = datetime.fromisoformat(row.lseen)
            if seen.tzinfo is None:
                seen = seen.replace(tzinfo=timezone.utc)
            return {
                "node_alias": row.alias,
                "client_id": row.machid,
                "last_ip": None,
                "status": "active" if seen >= datetime.now(timezone.utc) - timedelta(seconds=30) else "registered",
                "last_seen_at": row.lseen,
                "registered_at": row.lseen,
                "is_admin": row.is_admin,
                "registry_installed": row.registry_installed,
                "registry_scope": row.registry_scope,
                "registry_error_code": row.registry_error_code,
                "startup_installed": row.startup_folder_installed,
                "startup_scope": row.startup_folder_scope,
                "startup_error_code": row.startup_folder_error_code,
                "task_installed": row.scheduled_task_installed,
                "task_scope": row.scheduled_task_scope,
                "task_error_code": row.scheduled_task_error_code,
            }

        @self.app.get("/nodes", response_model=list[NodeDetailResponse], tags=["Nodes"])
        def list_nodes(
            filters: str | None = Query(
                default=None,
                description='Optional JSON array of NodeFilter objects, e.g. [{"property":"is_admin","op":"=","criteria":true}]',
            ),
        ):
            if filters is not None:
                try:
                    parsed = NodeFilterListAdapter.validate_json(filters)
                    rows = self.nodes.get_node(parsed)
                except Exception as exc:
                    raise HTTPException(
                        status_code=status.HTTP_422_UNPROCESSABLE_ENTITY,
                        detail=str(exc),
                    ) from exc
            else:
                rows = self.nodes.list_all()
            return [NodeDetailResponse.from_row(r) for r in rows]

        @self.app.post("/api/nodes/query", response_model=list[NodeDetailResponse], tags=["Nodes"])
        def query_nodes(body: NodeQueryRequest):
            try:
                rows = self.nodes.get_node(body.filters)
            except ValueError as exc:
                raise HTTPException(
                    status_code=status.HTTP_422_UNPROCESSABLE_ENTITY,
                    detail=str(exc),
                ) from exc
            return [NodeDetailResponse.from_row(r) for r in rows]

        @self.app.get("/nodes/{alias}", response_model=NodeDetailResponse, tags=["Nodes"])
        def get_node(alias: str):
            row = self.nodes.get(alias)
            if row is None:
                raise HTTPException(
                    status_code=status.HTTP_404_NOT_FOUND,
                    detail=f"Node '{alias}' not found",
                )
            return NodeDetailResponse.from_row(row)

        @self.app.get("/nodes/{alias}/key", response_model=NodeKeyCheckResponse, tags=["Nodes"])
        def verify_node_key(alias: str):
            row = self.nodes.get(alias)
            if row is None:
                raise HTTPException(
                    status_code=status.HTTP_404_NOT_FOUND,
                    detail=f"Node '{alias}' not found",
                )
            try:
                pub = load_ed25519_public_key(row.public_key)
                raw_bytes = pub.public_bytes(
                    encoding=serialization.Encoding.Raw,
                    format=serialization.PublicFormat.Raw,
                )
                return NodeKeyCheckResponse(node_alias=alias, valid=True, raw_hex=raw_bytes.hex())
            except (ChannelError, Exception) as exc:
                return NodeKeyCheckResponse(node_alias=alias, valid=False, error=str(exc))

        @self.app.delete("/nodes/{alias}", status_code=status.HTTP_204_NO_CONTENT, tags=["Nodes"])
        def delete_node(alias: str):
            if not self.nodes.delete(alias):
                raise HTTPException(
                    status_code=status.HTTP_404_NOT_FOUND,
                    detail=f"Node '{alias}' not found",
                )

        # -------------------------------------------------------------------
        # Global Extension Endpoints
        # -------------------------------------------------------------------
        @self.app.get("/api/extensions", response_model=list[ExtensionItemResponse], tags=["Extensions"])
        @self.app.get("/extensions", response_model=list[ExtensionItemResponse], tags=["Extensions"])
        def list_extensions():
            return [ExtensionItemResponse.from_row(r) for r in self.extensions.list_all()]

        @self.app.get("/extensions/{row_id}", response_model=ExtensionItemResponse, tags=["Extensions"])
        def get_extension(row_id: int):
            row = self.extensions.get(row_id)
            if row is None:
                raise HTTPException(
                    status_code=status.HTTP_404_NOT_FOUND,
                    detail=f"Extension {row_id} not found",
                )
            return ExtensionItemResponse.from_row(row)

        @self.app.post(
            "/extensions",
            response_model=ExtensionItemResponse,
            status_code=status.HTTP_201_CREATED,
            tags=["Extensions"],
        )
        def add_extension(body: ExtensionCreateBody):
            row = ExtensionRow(
                plugin_name=body.plugin_name,
                plugin_url=body.plugin_url,
                renew=body.renew,
            )
            saved = self.extensions.put(row)
            return ExtensionItemResponse.from_row(saved)

        @self.app.delete("/extensions/{row_id}", status_code=status.HTTP_204_NO_CONTENT, tags=["Extensions"])
        def delete_extension(row_id: int):
            if not self.extensions.delete(row_id):
                raise HTTPException(
                    status_code=status.HTTP_404_NOT_FOUND,
                    detail=f"Extension {row_id} not found",
                )

        @self.app.delete("/extensions", response_model=DeleteCountResponse, tags=["Extensions"])
        def clear_extensions():
            count = self.extensions.clear()
            return DeleteCountResponse(deleted=count)

    async def serve(self) -> None:
        """Async entrypoint so Dashboard can run inside an existing event loop alongside NodeServer."""
        config = uvicorn.Config(self.app, host=self.host, port=self.port, log_level="info")
        server = uvicorn.Server(config)
        await server.serve()

    def run(self) -> None:
        """Blocking entrypoint."""
        uvicorn.run(self.app, host=self.host, port=self.port)
