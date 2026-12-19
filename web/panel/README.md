# CNC dashboard

This is a React/Vite frontend for the FastAPI routes under `/api`. It does not
own or connect to the database; the API remains the data source.

Build the panel and run the combined TCP server and dashboard from the repository root:

```powershell
cd panel
npm run build
cd ..
python server/app.py
```

The dashboard is served at `http://127.0.0.1:8080` and the node TCP service
listens on port `9000`. The panel build is served directly by FastAPI. To use
Vite during development, run the backend and then:

```powershell
cd panel
npm run dev
```

Open the URL Vite prints (normally `http://127.0.0.1:5173`). Vite proxies
`/api` to `http://127.0.0.1:8080`. Set `VITE_API_ORIGIN` if the dashboard API
listens elsewhere. Set `DATABASE_URL` to choose the configured database URL;
the current driver adapter supports SQLite.

The sign-in screen is available at `/login`. The current API does not expose
authentication, so the form is a visual frontend only and does not secure the
dashboard or API.
