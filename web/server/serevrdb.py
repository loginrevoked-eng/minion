from dataclasses import dataclass
from datetime import datetime, timezone

from cryptography.hazmat.primitives import serialization
from cryptography.hazmat.primitives.asymmetric.ed25519 import Ed25519PrivateKey

from db import Database

@dataclass
class ServerKeyRow:
    id: int
    private_key: str
    public_key: str
    is_active: bool
    created_at: str


class ServerKeyTable:
    TABLE_NAME = "server_keys"

    def __init__(self, db: Database) -> None:
        self.db = db
        self.create_table()

    def create_table(self) -> None:
        self.db.execute(
            f"""
            CREATE TABLE IF NOT EXISTS {self.TABLE_NAME} (
                id INTEGER PRIMARY KEY AUTOINCREMENT,
                private_key TEXT NOT NULL,
                public_key TEXT NOT NULL,
                is_active INTEGER NOT NULL DEFAULT 1,
                created_at TEXT NOT NULL
            )
            """
        )
        self.db.commit()

    def ensure_keys(self) -> tuple[str, list[str]]:
        """Loads `(active_private_key, all_public_keys)` from SQLite, generating a keypair if empty."""
        pub_rows = self.db.execute(
            f"SELECT public_key FROM {self.TABLE_NAME} ORDER BY id ASC"
        ).fetchall()
        priv_row = self.db.execute(
            f"SELECT private_key FROM {self.TABLE_NAME} WHERE is_active = 1 ORDER BY id DESC LIMIT 1"
        ).fetchone()

        if priv_row and pub_rows:
            return priv_row[0], [r[0] for r in pub_rows]

        # Auto-generate an Ed25519 keypair on first run if table is empty
        priv = Ed25519PrivateKey.generate()
        priv_hex = priv.private_bytes(
            encoding=serialization.Encoding.Raw,
            format=serialization.PrivateFormat.Raw,
            encryption_algorithm=serialization.NoEncryption(),
        ).hex()
        pub_hex = priv.public_key().public_bytes(
            encoding=serialization.Encoding.Raw,
            format=serialization.PublicFormat.Raw,
        ).hex()

        now = datetime.now(timezone.utc).isoformat()
        self.db.execute(
            f"""
            INSERT INTO {self.TABLE_NAME} (private_key, public_key, is_active, created_at)
            VALUES (?, ?, 1, ?)
            """,
            (priv_hex, pub_hex, now),
        )
        self.db.commit()
        return priv_hex, [pub_hex]

    def get_active_private_key(self) -> str:
        priv, _ = self.ensure_keys()
        return priv

    def get_public_keys(self) -> list[str]:
        _, pubs = self.ensure_keys()
        return pubs

    def list_public_keys(self) -> list[ServerKeyRow]:
        rows = self.db.execute(
            f"SELECT id, private_key, public_key, is_active, created_at FROM {self.TABLE_NAME} ORDER BY id ASC"
        ).fetchall()
        return [
            ServerKeyRow(
                id=int(r[0]),
                private_key=r[1],
                public_key=r[2],
                is_active=bool(r[3]),
                created_at=r[4],
            )
            for r in rows
        ]
