from pydantic import BaseModel, Field

from setup_models import Node
from extdb import ExtensionRow
from dbnode import NodeRow
from query_models import ExtensionPayload


class NodeDetailResponse(Node):
    public_key: str

    @classmethod
    def from_row(cls, row: NodeRow) -> "NodeDetailResponse":
        base = row.to_model()
        return cls(**base.model_dump(), public_key=row.public_key)


class NodeKeyCheckResponse(BaseModel):
    node_alias: str
    valid: bool
    raw_hex: str | None = None
    error: str | None = None


class ExtensionCreateBody(ExtensionPayload):
    plugin_name: str = Field(..., min_length=1)
    plugin_url: str = Field(..., min_length=1)
    renew: bool = False


class ExtensionItemResponse(BaseModel):
    id: int
    plugin_name: str
    plugin_url: str
    renew: bool
    created_at: str

    @classmethod
    def from_row(cls, row: ExtensionRow) -> "ExtensionItemResponse":
        assert row.id is not None
        return cls(
            id=row.id,
            plugin_name=row.plugin_name,
            plugin_url=row.plugin_url,
            renew=row.renew,
            created_at=row.created_at,
        )


class DeleteCountResponse(BaseModel):
    deleted: int


class FleetStatsResponse(BaseModel):
    total_nodes: int
    active_last_5m: int
    admin_nodes: int
    registry_installed: int
    startup_folder_installed: int
    scheduled_task_installed: int
    queued_extensions: int
