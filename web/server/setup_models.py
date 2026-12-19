from datetime import datetime
from enum import Enum
from typing import Literal
from pydantic import BaseModel, Field


class AutorunScope(str, Enum):
    USER_WIDE = "user_wide"
    MACHINE_WIDE = "machine_wide"
    NONE = ""


class AutorunEntry(BaseModel):
    installed: bool = False
    scope: AutorunScope = AutorunScope.NONE
    error_code: int = 0


class AutorunMethods(BaseModel):
    registry: AutorunEntry = Field(default_factory=AutorunEntry)
    startup_folder: AutorunEntry = Field(default_factory=AutorunEntry)
    scheduled_task: AutorunEntry = Field(default_factory=AutorunEntry)


class NodeAutorun(AutorunMethods):
    is_admin: bool = False


class AutorunReportData(BaseModel):
    node_alias: str
    is_admin: bool = False
    autorun: AutorunMethods = Field(default_factory=AutorunMethods)


class AutorunEnvelope(BaseModel):
    op: Literal["autorun"] = "autorun"
    data: AutorunReportData


class UninstallReportData(BaseModel):
    node_alias: str
    uninstalled: bool = True


class UninstallEnvelope(BaseModel):
    op: Literal["uninstall"] = "uninstall"
    data: UninstallReportData


class SetupAckResponse(BaseModel):
    error: str | None = None


class Node(BaseModel):
    alias: str
    machid: str
    autorun: NodeAutorun = Field(default_factory=NodeAutorun)
    lseen: datetime
