from typing import Any, Literal
from pydantic import BaseModel, Field, field_validator


class BaseQuery(BaseModel):
    query: str
    params: dict[str, Any] = Field(default_factory=dict)


class QueryResult(BaseModel):
    data: dict[str, Any] = Field(default_factory=dict)
    error: str | None = None


class GetExtensionsParams(BaseModel):
    node_alias: str


class GetExtensionsQuery(BaseQuery):
    query: Literal["GetExtensions"] = "GetExtensions"
    params: GetExtensionsParams


class ExtensionPayload(BaseModel):
    plugin_name: str = ""
    plugin_url: str = ""
    renew: bool = False

    @field_validator("plugin_name")
    @classmethod
    def validate_plugin_name(cls, value: str) -> str:
        if not value:
            return value
        if "/" in value or "\\" in value or "." in value or value in {".", ".."}:
            raise ValueError(
                "plugin_name must be a plain identifier without path separators or file extensions"
            )
        return value
