import re
from dataclasses import dataclass, field
from datetime import datetime, timezone
from typing import Any

from db import Database
from query_models import ExtensionPayload

_IDENTIFIER_RE = re.compile(r"^[A-Za-z_][A-Za-z0-9_]*$")


@dataclass
class ExtensionRow:
    plugin_name: str
    plugin_url: str
    renew: bool = False
    id: int | None = None
    created_at: str = field(default_factory=lambda: datetime.now(timezone.utc).isoformat())

    @staticmethod
    def schema(tablename: str = "extensions") -> str:
        if not _IDENTIFIER_RE.match(tablename):
            raise ValueError(f"Invalid SQL table name: '{tablename}'")
        return f"""
        CREATE TABLE IF NOT EXISTS {tablename} (
            id INTEGER PRIMARY KEY AUTOINCREMENT,
            plugin_name TEXT NOT NULL,
            plugin_url TEXT NOT NULL,
            renew INTEGER NOT NULL DEFAULT 0,
            created_at TEXT NOT NULL
        )
        """.strip()

    @classmethod
    def from_tuple(cls, row: tuple[Any, ...]) -> "ExtensionRow":
        return cls(
            id=int(row[0]),
            plugin_name=row[1],
            plugin_url=row[2],
            renew=bool(row[3]),
            created_at=row[4],
        )

    def to_payload(self) -> ExtensionPayload:
        return ExtensionPayload(
            plugin_name=self.plugin_name,
            plugin_url=self.plugin_url,
            renew=self.renew,
        )


class ExtensionTable:
    TABLE_NAME = "extensions"
    COLUMNS = "id, plugin_name, plugin_url, renew, created_at"

    def __init__(self, db: Database) -> None:
        self.db = db
        self.create_table()

    def create_table(self) -> None:
        self.db.execute(ExtensionRow.schema(self.TABLE_NAME))
        self.db.commit()

    def put(self, row: ExtensionRow) -> ExtensionRow:
        cur = self.db.execute(
            f"""
            INSERT INTO {self.TABLE_NAME} (plugin_name, plugin_url, renew, created_at)
            VALUES (?, ?, ?, ?)
            """,
            (
                row.plugin_name,
                row.plugin_url,
                int(row.renew),
                row.created_at,
            ),
        )
        self.db.commit()
        row.id = cur.lastrowid
        return row

    def get(self, row_id: int) -> ExtensionRow | None:
        cur = self.db.execute(
            f"SELECT {self.COLUMNS} FROM {self.TABLE_NAME} WHERE id = ? LIMIT 1",
            (row_id,),
        )
        raw = cur.fetchone()
        return ExtensionRow.from_tuple(raw) if raw else None

    def pop_next(self) -> ExtensionRow | None:
        cur = self.db.execute(
            f"""
            DELETE FROM {self.TABLE_NAME}
            WHERE id = (
                SELECT id FROM {self.TABLE_NAME}
                ORDER BY id ASC
                LIMIT 1
            )
            RETURNING {self.COLUMNS}
            """
        )
        raw = cur.fetchone()
        self.db.commit()
        return ExtensionRow.from_tuple(raw) if raw else None

    def list_all(self) -> list[ExtensionRow]:
        cur = self.db.execute(f"SELECT {self.COLUMNS} FROM {self.TABLE_NAME} ORDER BY id ASC")
        return [ExtensionRow.from_tuple(r) for r in cur.fetchall()]

    def delete(self, row_id: int) -> bool:
        cur = self.db.execute(f"DELETE FROM {self.TABLE_NAME} WHERE id = ?", (row_id,))
        self.db.commit()
        return cur.rowcount > 0

    def clear(self) -> int:
        cur = self.db.execute(f"DELETE FROM {self.TABLE_NAME}")
        self.db.commit()
        return cur.rowcount
