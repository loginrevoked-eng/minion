"""Database connection boundary for the server.

Application and repository code uses this facade instead of opening a driver
connection directly. SQLite is the configured backend today; other drivers can
implement the same small interface without changing the server entrypoint.
"""

from __future__ import annotations

import os
import sqlite3
from pathlib import Path
from typing import Any, Iterable, Sequence


class Database:
    """Small DB-API facade shared by the node server and dashboard."""

    def __init__(self, connection: Any) -> None:
        self._connection = connection

    @classmethod
    def connect(cls, url: str | None = None) -> "Database":
        database_url = url or os.environ.get("DATABASE_URL", "sqlite:///nodes.db")
        if not database_url.startswith("sqlite:///"):
            raise ValueError(
                "This deployment currently configures SQLite. Add a driver adapter "
                "for the selected DATABASE_URL scheme."
            )

        location = database_url.removeprefix("sqlite:///")
        path = Path(location)
        if not path.is_absolute():
            path = Path.cwd() / path
        path.parent.mkdir(parents=True, exist_ok=True)
        connection = sqlite3.connect(path, check_same_thread=False)
        connection.execute("PRAGMA foreign_keys=ON")
        connection.execute("PRAGMA journal_mode=WAL")
        return cls(connection)

    def execute(self, sql: str, parameters: Sequence[Any] = ()) -> Any:
        return self._connection.execute(sql, parameters)

    def executemany(self, sql: str, parameters: Iterable[Sequence[Any]]) -> Any:
        return self._connection.executemany(sql, parameters)

    def commit(self) -> None:
        self._connection.commit()

    def close(self) -> None:
        self._connection.close()
