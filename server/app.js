const state = {
  jobs: [],
  nodes: [],
  activeView: "overview",
  pluginFilter: "",
  activeSecFilter: ""
};

const viewTitles = {
  overview: "Fleet Overview",
  jobs: "Active Jobs (JobLord)",
  decree: "Decree / Amend Job",
  nodes: "Node Registry"
};

function showToast(msg, isErr = false) {
  const el = document.getElementById("toast");
  el.textContent = msg;
  el.className = `toast show ${isErr ? "err" : "ok"}`;
  clearTimeout(el._timer);
  el._timer = setTimeout(() => {
    el.className = "toast";
  }, 3200);
}

function escapeHtml(str) {
  return String(str ?? "")
    .replace(/&/g, "&amp;")
    .replace(/</g, "&lt;")
    .replace(/>/g, "&gt;")
    .replace(/"/g, "&quot;");
}

function formatEpoch(sec) {
  if (!sec) return "-";
  return new Date(sec * 1000).toLocaleString();
}

function timeAgo(sec) {
  if (!sec) return "never";
  const diff = Math.max(0, Math.floor(Date.now() / 1000) - sec);
  if (diff < 60) return `${diff}s ago`;
  if (diff < 3600) return `${Math.floor(diff / 60)}m ago`;
  if (diff < 86400) return `${Math.floor(diff / 3600)}h ago`;
  return `${Math.floor(diff / 86400)}d ago`;
}

function isNodeOnline(lastSeen) {
  const now = Math.floor(Date.now() / 1000);
  return lastSeen > 0 && (now - lastSeen) <= 60;
}

// Navigation
function switchView(viewName) {
  state.activeView = viewName;
  document.querySelectorAll(".nav-btn").forEach(btn => {
    btn.classList.toggle("active", btn.dataset.view === viewName);
  });
  document.querySelectorAll(".view").forEach(v => {
    v.classList.toggle("active", v.id === `view-${viewName}`);
  });
  document.getElementById("viewTitle").textContent = viewTitles[viewName] || "Fleet Control";
}

document.querySelectorAll(".nav-btn").forEach(btn => {
  btn.addEventListener("click", () => switchView(btn.dataset.view));
});

document.querySelectorAll("[data-goto]").forEach(btn => {
  btn.addEventListener("click", () => switchView(btn.dataset.goto));
});

document.getElementById("quickDecreeBtn").addEventListener("click", () => {
  resetJobForm();
  switchView("decree");
});

// API Fetchers (same-origin attaches browser Basic Auth automatically)
async function apiFetch(url, opts = {}) {
  const res = await fetch(url, {
    credentials: "same-origin",
    ...opts,
    headers: {
      "Content-Type": "application/json",
      ...(opts.headers || {})
    }
  });
  if (!res.ok) {
    const errData = await res.json().catch(() => ({}));
    throw new Error(errData.error || `HTTP ${res.status}`);
  }
  return res.json();
}

async function syncAll() {
  try {
    const jobsUrl = state.pluginFilter
      ? `/api/jobs?plugin=${encodeURIComponent(state.pluginFilter)}`
      : "/api/jobs";
    const nodesUrl = state.activeSecFilter
      ? `/api/nodes?active_sec=${encodeURIComponent(state.activeSecFilter)}`
      : "/api/nodes";

    const [jobs, nodes] = await Promise.all([
      apiFetch(jobsUrl),
      apiFetch(nodesUrl)
    ]);

    state.jobs = jobs;
    state.nodes = nodes;

    document.getElementById("connDot").className = "dot";
    document.getElementById("connText").textContent = "Connected";
    renderAll();
  } catch (err) {
    document.getElementById("connDot").className = "dot offline";
    document.getElementById("connText").textContent = "Sync Error";
  }
}
function renderAll() {
  const activeNodes = state.nodes.filter(n => isNodeOnline(n.last_seen)).length;
  const plugins = new Set(state.jobs.map(j => j.task.plugin)).size;

  document.getElementById("navJobCount").textContent = state.jobs.length;
  document.getElementById("navNodeCount").textContent = state.nodes.length;
  document.getElementById("statJobs").textContent = state.jobs.length;
  document.getElementById("statNodes").textContent = state.nodes.length;
  document.getElementById("statActiveNodes").textContent = activeNodes;
  document.getElementById("statPlugins").textContent = plugins;

  const dl = document.getElementById("nodefpList");
  if (dl) {
    dl.innerHTML = state.nodes.map(n => `<option value="${escapeHtml(n.nodefp)}"></option>`).join("");
  }

  renderOverview();
  renderJobsTable();
  renderNodesTable();
}

function renderPropsBadges(props) {
  if (!props || props.length === 0) return `<span class="badge">*</span>`;
  return props.map(p => `<span class="badge">${escapeHtml(p.key)}=${escapeHtml(p.value)}</span>`).join("");
}

function renderTargetNodeBadge(nodefp) {
  return nodefp
    ? `<span class="badge badge-ok">${escapeHtml(nodefp)}</span>`
    : `<span class="badge">*</span>`;
}

function renderOverview() {
  const oNodes = document.getElementById("overviewNodesBody");
  if (state.nodes.length === 0) {
    oNodes.innerHTML = `<tr><td colspan="4" class="muted-cell">No nodes registered yet.</td></tr>`;
  } else {
    oNodes.innerHTML = state.nodes.slice(0, 5).map(n => {
      const online = isNodeOnline(n.last_seen);
      return `
        <tr>
          <td>${escapeHtml(n.nodefp)}</td>
          <td><span class="badge ${online ? "badge-ok" : "badge-stale"}">${online ? "ONLINE" : "IDLE"}</span></td>
          <td>${timeAgo(n.last_seen)}</td>
          <td>${renderPropsBadges(n.props)}</td>
        </tr>
      `;
    }).join("");
  }

  const oJobs = document.getElementById("overviewJobsBody");
  if (state.jobs.length === 0) {
    oJobs.innerHTML = `<tr><td colspan="6" class="muted-cell">No active jobs in queue.</td></tr>`;
  } else {
    oJobs.innerHTML = state.jobs.slice(0, 5).map(j => `
      <tr>
        <td>#${j.id}</td>
        <td>${renderTargetNodeBadge(j.nodefp)}</td>
        <td>${escapeHtml(j.task.plugin)}</td>
        <td>${escapeHtml(j.task.entry)}</td>
        <td>${renderPropsBadges(j.task.props)}</td>
        <td>${timeAgo(j.creation_date)}</td>
      </tr>
    `).join("");
  }
}

function renderJobsTable() {
  const tbody = document.getElementById("jobsTableBody");
  if (state.jobs.length === 0) {
    tbody.innerHTML = `<tr><td colspan="9" class="muted-cell">No matching jobs found.</td></tr>`;
    return;
  }

  tbody.innerHTML = state.jobs.map(j => {
    const t = j.task;
    const argsHtml = (t.args && t.args.length)
      ? t.args.map(a => `<span class="badge">${escapeHtml(a)}</span>`).join("")
      : "-";

    return `
      <tr>
        <td>#${j.id}</td>
        <td>${renderTargetNodeBadge(j.nodefp)}</td>
        <td><strong>${escapeHtml(t.plugin)}</strong></td>
        <td>${escapeHtml(t.entry)}</td>
        <td>${escapeHtml(t.url || "-")}</td>
        <td>${argsHtml}</td>
        <td>${renderPropsBadges(t.props)}</td>
        <td>${formatEpoch(j.creation_date)}</td>
        <td>
          <div class="inline-controls">
            <button class="btn btn-sm" data-amend-id="${j.id}">Amend</button>
            <button class="btn btn-danger btn-sm" data-revoke-id="${j.id}">Revoke</button>
          </div>
        </td>
      </tr>
    `;
  }).join("");

  tbody.querySelectorAll("[data-amend-id]").forEach(btn => {
    btn.addEventListener("click", () => startAmendJob(Number(btn.dataset.amendId)));
  });

  tbody.querySelectorAll("[data-revoke-id]").forEach(btn => {
    btn.addEventListener("click", () => revokeJob(Number(btn.dataset.revokeId)));
  });
}

function renderNodesTable() {
  const tbody = document.getElementById("nodesTableBody");
  if (state.nodes.length === 0) {
    tbody.innerHTML = `<tr><td colspan="6" class="muted-cell">No nodes found.</td></tr>`;
    return;
  }

  tbody.innerHTML = state.nodes.map(n => {
    const online = isNodeOnline(n.last_seen);
    return `
      <tr>
        <td><strong>${escapeHtml(n.nodefp)}</strong></td>
        <td><span class="badge ${online ? "badge-ok" : "badge-stale"}">${online ? "ONLINE" : "IDLE"}</span></td>
        <td>${renderPropsBadges(n.props)}</td>
        <td>${formatEpoch(n.registered_at)}</td>
        <td>${timeAgo(n.last_seen)}</td>
        <td>
          <button class="btn btn-danger btn-sm" data-remove-node="${escapeHtml(n.nodefp)}">Remove</button>
        </td>
      </tr>
    `;
  }).join("");

  tbody.querySelectorAll("[data-remove-node]").forEach(btn => {
    btn.addEventListener("click", () => removeNode(btn.dataset.removeNode));
  });
}
// Job Actions
async function revokeJob(id) {
  try {
    await apiFetch(`/api/jobs/${id}`, { method: "DELETE" });
    showToast(`Revoked job #${id}`);
    syncAll();
  } catch (err) {
    showToast(`Revoke failed: ${err.message}`, true);
  }
}

async function removeNode(nodefp) {
  try {
    await apiFetch(`/api/nodes/${encodeURIComponent(nodefp)}`, { method: "DELETE" });
    showToast(`Removed node ${nodefp}`);
    syncAll();
  } catch (err) {
    showToast(`Remove failed: ${err.message}`, true);
  }
}

document.getElementById("filterPluginBtn").addEventListener("click", () => {
  state.pluginFilter = document.getElementById("filterPluginInput").value.trim();
  syncAll();
});

document.getElementById("clearFilterBtn").addEventListener("click", () => {
  document.getElementById("filterPluginInput").value = "";
  state.pluginFilter = "";
  syncAll();
});

document.getElementById("revokePluginBtn").addEventListener("click", async () => {
  const plugin = document.getElementById("filterPluginInput").value.trim();
  if (!plugin) {
    showToast("Enter a plugin name in the filter box first.", true);
    return;
  }
  if (!confirm(`Revoke ALL jobs for plugin "${plugin}"?`)) return;
  try {
    const res = await apiFetch(`/api/jobs?plugin=${encodeURIComponent(plugin)}`, { method: "DELETE" });
    showToast(`Revoked ${res.deleted} job(s) for ${plugin}`);
    syncAll();
  } catch (err) {
    showToast(`Failed: ${err.message}`, true);
  }
});

document.getElementById("nukeJobsBtn").addEventListener("click", async () => {
  if (!confirm("Nuke ALL jobs from the database?")) return;
  try {
    const res = await apiFetch("/api/jobs", { method: "DELETE" });
    showToast(`Nuked ${res.deleted} job(s)`);
    syncAll();
  } catch (err) {
    showToast(`Nuke failed: ${err.message}`, true);
  }
});

// Node Filter Actions
document.getElementById("filterNodesBtn").addEventListener("click", () => {
  state.activeSecFilter = document.getElementById("activeSecInput").value.trim();
  syncAll();
});

document.getElementById("allNodesBtn").addEventListener("click", () => {
  document.getElementById("activeSecInput").value = "";
  state.activeSecFilter = "";
  syncAll();
});

const argsContainer = document.getElementById("argsContainer");
const propsContainer = document.getElementById("propsContainer");
const jsonPreview = document.getElementById("jsonPreview");

function addArgRow(val = "") {
  const row = document.createElement("div");
  row.className = "list-row";
  row.innerHTML = `<input type="text" class="arg-input" placeholder="--flag" value="${escapeHtml(val)}" /> <button type="button" class="btn btn-danger btn-sm">&times;</button>`;
  row.querySelector("input").addEventListener("input", updatePreview);
  row.querySelector("button").addEventListener("click", () => {
    row.remove();
    updatePreview();
  });
  argsContainer.appendChild(row);
  updatePreview();
}

function addPropRow(k = "", v = "") {
  const row = document.createElement("div");
  row.className = "list-row";
  row.innerHTML = `<input type="text" class="prop-key" placeholder="key (e.g. os)" value="${escapeHtml(k)}" /> <input type="text" class="prop-val" placeholder="value (e.g. windows)" value="${escapeHtml(v)}" /> <button type="button" class="btn btn-danger btn-sm">&times;</button>`;
  row.querySelectorAll("input").forEach(i => i.addEventListener("input", updatePreview));
  row.querySelector("button").addEventListener("click", () => {
    row.remove();
    updatePreview();
  });
  propsContainer.appendChild(row);
  updatePreview();
}

function buildTaskPayload() {
  const args = Array.from(argsContainer.querySelectorAll(".arg-input"))
    .map(el => el.value.trim())
    .filter(Boolean);

  const props = Array.from(propsContainer.querySelectorAll(".list-row"))
    .map(row => ({
      key: row.querySelector(".prop-key").value.trim(),
      value: row.querySelector(".prop-val").value.trim()
    }))
    .filter(kv => kv.key !== "");

  return {
    nodefp: document.getElementById("nodefp").value.trim(),
    plugin: document.getElementById("plugin").value.trim(),
    url: document.getElementById("url").value.trim(),
    entry: document.getElementById("entry").value.trim(),
    args,
    props
  };
}

function updatePreview() {
  jsonPreview.textContent = JSON.stringify(buildTaskPayload(), null, 2);
}

function resetJobForm() {
  document.getElementById("editJobId").value = "";
  document.getElementById("nodefp").value = "";
  document.getElementById("plugin").value = "";
  document.getElementById("url").value = "";
  document.getElementById("entry").value = "";
  argsContainer.innerHTML = "";
  propsContainer.innerHTML = "";
  addPropRow("os", "windows");

  document.getElementById("formCardTitle").textContent = "Decree New Job";
  document.getElementById("navDecreeLabel").textContent = "Decree Job";
  document.getElementById("submitJobBtn").textContent = "Decree Job";
  document.getElementById("cancelAmendBtn").classList.add("hidden");
  updatePreview();
}

function startAmendJob(id) {
  const job = state.jobs.find(j => j.id === id);
  if (!job) return;

  document.getElementById("editJobId").value = job.id;
  document.getElementById("nodefp").value = job.nodefp || "";
  document.getElementById("plugin").value = job.task.plugin || "";
  document.getElementById("url").value = job.task.url || "";
  document.getElementById("entry").value = job.task.entry || "";

  argsContainer.innerHTML = "";
  (job.task.args || []).forEach(a => addArgRow(a));

  propsContainer.innerHTML = "";
  (job.task.props || []).forEach(p => addPropRow(p.key, p.value));

  document.getElementById("formCardTitle").textContent = `Amend Job #${job.id}`;
  document.getElementById("navDecreeLabel").textContent = `Amend #${job.id}`;
  document.getElementById("submitJobBtn").textContent = `Save Changes to #${job.id}`;
  document.getElementById("cancelAmendBtn").classList.remove("hidden");

  updatePreview();
  switchView("decree");
}

document.getElementById("cancelAmendBtn").addEventListener("click", () => {
  resetJobForm();
  switchView("jobs");
});

document.getElementById("jobForm").addEventListener("submit", async (e) => {
  e.preventDefault();
  const editId = document.getElementById("editJobId").value;
  const payload = buildTaskPayload();

  try {
    if (editId) {
      await apiFetch(`/api/jobs/${editId}`, {
        method: "PUT",
        body: JSON.stringify(payload)
      });
      showToast(`Amended job #${editId}`);
    } else {
      const res = await apiFetch("/api/jobs", {
        method: "POST",
        body: JSON.stringify(payload)
      });
      showToast(`Decreed job #${res.id}`);
    }
    resetJobForm();
    await syncAll();
    switchView("jobs");
  } catch (err) {
    showToast(`Error: ${err.message}`, true);
  }
});

["nodefp", "plugin", "url", "entry"].forEach(id => {
  document.getElementById(id).addEventListener("input", updatePreview);
});
document.getElementById("addArgBtn").addEventListener("click", () => addArgRow());
document.getElementById("addPropBtn").addEventListener("click", () => addPropRow());
document.getElementById("globalRefreshBtn").addEventListener("click", syncAll);

// Boot
resetJobForm();
syncAll();
setInterval(syncAll, 5000);
