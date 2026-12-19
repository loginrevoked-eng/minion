import re
from dataclasses import dataclass, field
from datetime import datetime, timezone
from enum import Enum
from typing import Any

from pydantic import BaseModel, Field, TypeAdapter, model_validator

from db import Database
from setup_models import AutorunEntry, AutorunScope, Node, NodeAutorun


class FilterOp(str, Enum):
    EQ = "="
    NEQ = "!="
    LT = "<"
    LTE = "<="
    GT = ">"
    GTE = ">="
    LIKE = "LIKE"
    IN = "IN"


class ColKind(str, Enum):
    TEXT = "text"
    BOOL = "bool"
    INT = "int"
    ENUM = "enum"
    TIMESTAMP = "timestamp"


ALLOWED_OPS_BY_KIND: dict[ColKind, tuple[FilterOp, ...]] = {
    ColKind.TEXT: (FilterOp.EQ, FilterOp.NEQ, FilterOp.LIKE, FilterOp.IN),
    ColKind.BOOL: (FilterOp.EQ, FilterOp.NEQ),
    ColKind.INT: (
        FilterOp.EQ,
        FilterOp.NEQ,
        FilterOp.LT,
        FilterOp.LTE,
        FilterOp.GT,
        FilterOp.GTE,
        FilterOp.IN,
    ),
    ColKind.ENUM: (FilterOp.EQ, FilterOp.NEQ, FilterOp.IN),
    ColKind.TIMESTAMP: (
        FilterOp.EQ,
        FilterOp.NEQ,
        FilterOp.LT,
        FilterOp.LTE,
        FilterOp.GT,
        FilterOp.GTE,
    ),
}

_IDENTIFIER_RE = re.compile(r"^[A-Za-z_][A-Za-z0-9_]*$")


@dataclass(frozen=True)
class NodeTableCol:
    name: str
    sql_type: str
    kind: ColKind
    aliases: tuple[str, ...] = ()
    constraints: str = "NOT NULL"
    default_sql: str | None = None

    @property
    def allowed_ops(self) -> tuple[FilterOp, ...]:
        return ALLOWED_OPS_BY_KIND[self.kind]

    def ddl(self) -> str:
        """Generates the column's SQLite CREATE TABLE definition."""
        parts = [self.name, self.sql_type]
        if self.constraints:
            parts.append(self.constraints)
        if self.default_sql is not None:
            parts.append(f"DEFAULT {self.default_sql}")
        return " ".join(parts)

    def normalize(self, value: Any) -> Any:
        """Normalizes a Python value into its SQLite-bindable representation."""
        if value is None:
            return None
        if isinstance(value, Enum):
            value = value.value
        if self.kind == ColKind.BOOL:
            if isinstance(value, str):
                lowered = value.strip().lower()
                if lowered in {"1", "true", "yes"}:
                    return 1
                if lowered in {"0", "false", "no"}:
                    return 0
            return int(bool(value))
        if self.kind == ColKind.INT:
            return int(value)
        if self.kind == ColKind.TIMESTAMP and isinstance(value, datetime):
            return value.isoformat()
        return str(value)

    def validate_op(self, op: FilterOp) -> None:
        if op not in self.allowed_ops:
            allowed_vals = tuple(o.value for o in self.allowed_ops)
            raise ValueError(
                f"Operator '{op.value}' is not valid for column '{self.name}' ({self.kind.value}). "
                f"Allowed: {allowed_vals}"
            )

    def build_clause(self, op: FilterOp, criteria: Any) -> tuple[str, tuple[Any, ...]]:
        """Validates `op` and compiles `(sql_where_fragment, params)` for this column."""
        self.validate_op(op)

        if criteria is None:
            if op == FilterOp.EQ:
                return f"{self.name} IS NULL", ()
            if op == FilterOp.NEQ:
                return f"{self.name} IS NOT NULL", ()
            raise ValueError(f"Operator '{op.value}' cannot be used with None on '{self.name}'")

        if op == FilterOp.IN:
            if not isinstance(criteria, (list, tuple, set)) or not criteria:
                raise ValueError(f"'IN' operator on '{self.name}' requires a non-empty list")
            items = tuple(self.normalize(v) for v in criteria)
            placeholders = ", ".join("?" for _ in items)
            return f"{self.name} IN ({placeholders})", items

        return f"{self.name} {op.value} ?", (self.normalize(criteria),)


NODE_COLUMNS: tuple[NodeTableCol, ...] = (
    NodeTableCol("alias", "TEXT", ColKind.TEXT, constraints="PRIMARY KEY"),
    NodeTableCol("machid", "TEXT", ColKind.TEXT),
    NodeTableCol("public_key", "TEXT", ColKind.TEXT),
    NodeTableCol("is_admin", "INTEGER", ColKind.BOOL, aliases=("autorun.is_admin",), default_sql="0"),
    NodeTableCol(
        "registry_installed",
        "INTEGER",
        ColKind.BOOL,
        aliases=("autorun.registry.installed",),
        default_sql="0",
    ),
    NodeTableCol(
        "registry_scope",
        "TEXT",
        ColKind.ENUM,
        aliases=("autorun.registry.scope",),
        default_sql="''",
    ),
    NodeTableCol(
        "registry_error_code",
        "INTEGER",
        ColKind.INT,
        aliases=("autorun.registry.error_code",),
        default_sql="0",
    ),
    NodeTableCol(
        "startup_folder_installed",
        "INTEGER",
        ColKind.BOOL,
        aliases=("autorun.startup_folder.installed",),
        default_sql="0",
    ),
    NodeTableCol(
        "startup_folder_scope",
        "TEXT",
        ColKind.ENUM,
        aliases=("autorun.startup_folder.scope",),
        default_sql="''",
    ),
    NodeTableCol(
        "startup_folder_error_code",
        "INTEGER",
        ColKind.INT,
        aliases=("autorun.startup_folder.error_code",),
        default_sql="0",
    ),
    NodeTableCol(
        "scheduled_task_installed",
        "INTEGER",
        ColKind.BOOL,
        aliases=("autorun.scheduled_task.installed",),
        default_sql="0",
    ),
    NodeTableCol(
        "scheduled_task_scope",
        "TEXT",
        ColKind.ENUM,
        aliases=("autorun.scheduled_task.scope",),
        default_sql="''",
    ),
    NodeTableCol(
        "scheduled_task_error_code",
        "INTEGER",
        ColKind.INT,
        aliases=("autorun.scheduled_task.error_code",),
        default_sql="0",
    ),
    NodeTableCol("lseen", "TEXT", ColKind.TIMESTAMP),
)

COLUMN_REGISTRY: dict[str, NodeTableCol] = {
    key: col
    for col in NODE_COLUMNS
    for key in (col.name, *col.aliases)
}


class NodeFilter(BaseModel):
    property: str
    op: FilterOp = FilterOp.EQ
    criteria: Any

    @model_validator(mode="after")
    def validate_column_and_op(self) -> "NodeFilter":
        col = COLUMN_REGISTRY.get(self.property)
        if col is None:
            raise ValueError(f"Unknown node filter property: '{self.property}'")
        col.validate_op(self.op)
        if self.op == FilterOp.IN and (not isinstance(self.criteria, (list, tuple, set)) or not self.criteria):
            raise ValueError(f"'IN' operator on '{self.property}' requires a non-empty list")
        return self

    @property
    def column(self) -> NodeTableCol:
        return COLUMN_REGISTRY[self.property]

    def sql_clause(self) -> tuple[str, tuple[Any, ...]]:
        return self.column.build_clause(self.op, self.criteria)

    def sql(self, tablename: str = "nodes", columns: str = "*") -> tuple[str, tuple[Any, ...]]:
        if not _IDENTIFIER_RE.match(tablename):
            raise ValueError(f"Invalid SQL table name: '{tablename}'")
        clause, params = self.sql_clause()
        return f"SELECT {columns} FROM {tablename} WHERE {clause} ORDER BY lseen DESC", params

    @classmethod
    def combine_sql(
        cls,
        filters: list["NodeFilter"],
        tablename: str = "nodes",
        columns: str = "*",
    ) -> tuple[str, tuple[Any, ...]]:
        if not _IDENTIFIER_RE.match(tablename):
            raise ValueError(f"Invalid SQL table name: '{tablename}'")
        if not filters:
            return f"SELECT {columns} FROM {tablename} ORDER BY lseen DESC", ()

        clauses: list[str] = []
        params: list[Any] = []
        for f in filters:
            clause, f_params = f.sql_clause()
            clauses.append(clause)
            params.extend(f_params)

        where_sql = " AND ".join(clauses)
        return f"SELECT {columns} FROM {tablename} WHERE {where_sql} ORDER BY lseen DESC", tuple(params)


NodeFilterListAdapter = TypeAdapter(list[NodeFilter])


class NodeQueryRequest(BaseModel):
    filters: list[NodeFilter] = Field(default_factory=list)


@dataclass
class NodeRow:
    alias: str
    machid: str
    public_key: str
    is_admin: bool = False

    registry_installed: bool = False
    registry_scope: str = ""
    registry_error_code: int = 0

    startup_folder_installed: bool = False
    startup_folder_scope: str = ""
    startup_folder_error_code: int = 0

    scheduled_task_installed: bool = False
    scheduled_task_scope: str = ""
    scheduled_task_error_code: int = 0

    lseen: str = field(default_factory=lambda: datetime.now(timezone.utc).isoformat())

    @staticmethod
    def schema(tablename: str = "nodes") -> str:
        if not _IDENTIFIER_RE.match(tablename):
            raise ValueError(f"Invalid SQL table name: '{tablename}'")
        col_defs = ",\n    ".join(col.ddl() for col in NODE_COLUMNS)
        return f"CREATE TABLE IF NOT EXISTS {tablename} (\n    {col_defs}\n)"

    def to_tuple(self) -> tuple[Any, ...]:
        """Serializes all fields into a SQLite-bindable tuple matching `NODE_COLUMNS`."""
        return (
            self.alias,
            self.machid,
            self.public_key,
            int(self.is_admin),
            int(self.registry_installed),
            self.registry_scope,
            self.registry_error_code,
            int(self.startup_folder_installed),
            self.startup_folder_scope,
            self.startup_folder_error_code,
            int(self.scheduled_task_installed),
            self.scheduled_task_scope,
            self.scheduled_task_error_code,
            self.lseen,
        )

    @classmethod
    def from_tuple(cls, row: tuple[Any, ...]) -> "NodeRow":
        return cls(
            alias=row[0],
            machid=row[1],
            public_key=row[2],
            is_admin=bool(row[3]),
            registry_installed=bool(row[4]),
            registry_scope=row[5] or "",
            registry_error_code=int(row[6]),
            startup_folder_installed=bool(row[7]),
            startup_folder_scope=row[8] or "",
            startup_folder_error_code=int(row[9]),
            scheduled_task_installed=bool(row[10]),
            scheduled_task_scope=row[11] or "",
            scheduled_task_error_code=int(row[12]),
            lseen=row[13],
        )

    def to_model(self) -> Node:
        """Converts this flat SQLite row into your nested Pydantic `Node` model."""
        return Node(
            alias=self.alias,
            machid=self.machid,
            autorun=NodeAutorun(
                is_admin=self.is_admin,
                registry=AutorunEntry(
                    installed=self.registry_installed,
                    scope=AutorunScope(self.registry_scope),
                    error_code=self.registry_error_code,
                ),
                startup_folder=AutorunEntry(
                    installed=self.startup_folder_installed,
                    scope=AutorunScope(self.startup_folder_scope),
                    error_code=self.startup_folder_error_code,
                ),
                scheduled_task=AutorunEntry(
                    installed=self.scheduled_task_installed,
                    scope=AutorunScope(self.scheduled_task_scope),
                    error_code=self.scheduled_task_error_code,
                ),
            ),
            lseen=datetime.fromisoformat(self.lseen),
        )


class NodeTable:
    TABLE_NAME = "nodes"
    COLUMNS = ", ".join(col.name for col in NODE_COLUMNS)

    def __init__(self, db: Database) -> None:
        self.db = db
        self.create_table()

    def create_table(self) -> None:
        self.db.execute(NodeRow.schema(self.TABLE_NAME))
        self.db.commit()

    def _put_sql(self) -> str:
        placeholders = ", ".join("?" for _ in NODE_COLUMNS)
        update_assignments = ", ".join(
            f"{col.name} = excluded.{col.name}"
            for col in NODE_COLUMNS
            if col.name != "alias"
        )
        return (
            f"INSERT INTO {self.TABLE_NAME} ({self.COLUMNS}) "
            f"VALUES ({placeholders}) "
            f"ON CONFLICT(alias) DO UPDATE SET {update_assignments}"
        )

    def put(self, row: NodeRow) -> NodeRow:
        """Inserts a new `NodeRow` or updates all columns if `alias` already exists."""
        self.db.execute(self._put_sql(), row.to_tuple())
        self.db.commit()
        return row

    def put_many(self, rows: list[NodeRow]) -> int:
        """Batch-upserts a list of `NodeRow` records in a single transaction."""
        if not rows:
            return 0
        self.db.executemany(self._put_sql(), [r.to_tuple() for r in rows])
        self.db.commit()
        return len(rows)

    def get(self, alias: str) -> NodeRow | None:
        cur = self.db.execute(
            f"SELECT {self.COLUMNS} FROM {self.TABLE_NAME} WHERE alias = ? LIMIT 1",
            (alias,),
        )
        row = cur.fetchone()
        return NodeRow.from_tuple(row) if row else None

    def get_node(self, filters: list[NodeFilter] | str) -> list[NodeRow]:
        """Queries nodes matching a list of `NodeFilter` models or a raw JSON string."""
        if isinstance(filters, str):
            parsed_filters = NodeFilterListAdapter.validate_json(filters)
        else:
            parsed_filters = [
                f if isinstance(f, NodeFilter) else NodeFilter.model_validate(f)
                for f in filters
            ]

        query, params = NodeFilter.combine_sql(
            parsed_filters,
            tablename=self.TABLE_NAME,
            columns=self.COLUMNS,
        )
        cur = self.db.execute(query, params)
        return [NodeRow.from_tuple(row) for row in cur.fetchall()]

    def list_all(self) -> list[NodeRow]:
        cur = self.db.execute(
            f"SELECT {self.COLUMNS} FROM {self.TABLE_NAME} ORDER BY lseen DESC"
        )
        return [NodeRow.from_tuple(row) for row in cur.fetchall()]

    def upsert_registration(self, alias: str, machid: str, public_key: str) -> NodeRow:
        now = datetime.now(timezone.utc).isoformat()
        self.db.execute(
            f"""
            INSERT INTO {self.TABLE_NAME} (alias, machid, public_key, lseen)
            VALUES (?, ?, ?, ?)
            ON CONFLICT(alias) DO UPDATE SET
                machid = excluded.machid,
                public_key = excluded.public_key,
                lseen = excluded.lseen
            """,
            (alias, machid, public_key, now),
        )
        self.db.commit()
        return self.get(alias)  # type: ignore[return-value]

    def update_autorun(self, alias: str, autorun: NodeAutorun) -> None:
        now = datetime.now(timezone.utc).isoformat()
        self.db.execute(
            f"""
            UPDATE {self.TABLE_NAME} SET
                is_admin = ?,
                registry_installed = ?,
                registry_scope = ?,
                registry_error_code = ?,
                startup_folder_installed = ?,
                startup_folder_scope = ?,
                startup_folder_error_code = ?,
                scheduled_task_installed = ?,
                scheduled_task_scope = ?,
                scheduled_task_error_code = ?,
                lseen = ?
            WHERE alias = ?
            """,
            (
                int(autorun.is_admin),
                int(autorun.registry.installed),
                autorun.registry.scope.value,
                autorun.registry.error_code,
                int(autorun.startup_folder.installed),
                autorun.startup_folder.scope.value,
                autorun.startup_folder.error_code,
                int(autorun.scheduled_task.installed),
                autorun.scheduled_task.scope.value,
                autorun.scheduled_task.error_code,
                now,
                alias,
            ),
        )
        self.db.commit()

    def touch_lseen(self, alias: str) -> None:
        now = datetime.now(timezone.utc).isoformat()
        self.db.execute(
            f"UPDATE {self.TABLE_NAME} SET lseen = ? WHERE alias = ?",
            (now, alias),
        )
        self.db.commit()

    def delete(self, alias: str) -> bool:
        cur = self.db.execute(
            f"DELETE FROM {self.TABLE_NAME} WHERE alias = ?",
            (alias,),
        )
        self.db.commit()
        return cur.rowcount > 0
