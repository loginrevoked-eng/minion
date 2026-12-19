from typing import Any, Literal
from pydantic import BaseModel, ConfigDict, Field


class RegisterRequestData(BaseModel):
    model_config = ConfigDict(extra="allow")

    machine_id: str | None = None
    public_key: str | None = None
    version: str | None = None


class RegisterEnvelope(BaseModel):
    op: Literal["register"] = "register"
    data: RegisterRequestData


class RegisterResponse(BaseModel):
    model_config = ConfigDict(populate_by_name=True)

    node_alias: str = Field(..., serialization_alias="node-alias", validation_alias="node-alias")
    server_public_keys: list[str] = Field(..., serialization_alias="server-public-keys", validation_alias="server-public-keys")
    error: str | None = None


class RegisterErrorResponse(BaseModel):
    error: str
