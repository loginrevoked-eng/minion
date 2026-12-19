import { formatDate, statusTone, timeAgo } from '../lib/api.js';

export function StatCard({ label, value, note, icon, tone = 'blue' }) {
  return <article className="stat-card"><div className={`stat-icon ${tone}`} aria-hidden="true">{icon}</div>
    <div className="stat-copy"><span className="stat-label">{label}</span><strong className="stat-value">{value ?? '—'}</strong><span className="stat-note">{note}</span></div>
  </article>;
}

export function StatusPill({ status }) {
  return <span className={`status-pill ${statusTone(status)}`}><i />{status || 'unknown'}</span>;
}

function AutorunPill({ node }) {
  const count = [node.registry_installed, node.startup_installed, node.task_installed].filter(Boolean).length;
  const errors = [node.registry_error_code, node.startup_error_code, node.task_error_code].filter((code) => code && code !== 0).length;
  const label = errors ? `${errors} issue${errors === 1 ? '' : 's'}` : `${count}/3 configured`;
  return <span className={`autorun-pill ${errors ? 'warn' : count ? 'ok' : 'muted'}`}>{label}</span>;
}

export function DeviceTable({ nodes, loading, onOpen, compact = false }) {
  return <div className="table-wrap"><table className="data-table">
    <thead><tr><th>DEVICE</th><th>STATUS</th>{!compact && <th>LAST ADDRESS</th>}<th>LAST CHECK-IN</th><th>AUTO-START</th><th /></tr></thead>
    <tbody>{loading ? <LoadingRows columns={compact ? 5 : 6} /> : nodes.map((node) => (
      <tr key={node.node_alias}>
        <td><div className="device-cell"><span className="device-avatar">{(node.node_alias || '?').slice(0, 1).toUpperCase()}</span><div>
          <button className="device-name-button" onClick={() => onOpen(node)}>{node.node_alias}</button><small>{node.client_id || 'No client ID'}</small>
        </div></div></td>
        <td><StatusPill status={node.status} /></td>
        {!compact && <td className="mono-cell">{node.last_ip || '—'}</td>}
        <td><div className="checkin-cell"><strong>{timeAgo(node.last_seen_at)}</strong><small>{formatDate(node.last_seen_at)}</small></div></td>
        <td><AutorunPill node={node} /></td>
        <td><button className="row-action" onClick={() => onOpen(node)} aria-label={`View ${node.node_alias} details`}>→</button></td>
      </tr>
    ))}</tbody>
  </table>
  {!loading && nodes.length === 0 && <EmptyState title="No devices found" detail="Try changing your search or filters." />}</div>;
}

export function NodeDetails({ node, onClose }) {
  if (!node) return null;
  const entries = [
    ['Registry', node.registry_installed, node.registry_scope, node.registry_error_code],
    ['Startup folder', node.startup_installed, node.startup_scope, node.startup_error_code],
    ['Scheduled task', node.task_installed, node.task_scope, node.task_error_code],
  ];
  return <div className="modal-backdrop" role="presentation" onMouseDown={(event) => { if (event.target === event.currentTarget) onClose(); }}>
    <section className="details-modal" role="dialog" aria-modal="true" aria-labelledby="detail-title">
      <div className="modal-heading"><div><span className="eyebrow">DEVICE DETAILS</span><h2 id="detail-title">{node.node_alias}</h2></div>
        <button className="icon-button" onClick={onClose} aria-label="Close details">×</button></div>
      <div className="detail-grid">
        <div><span>Client ID</span><strong>{node.client_id || '—'}</strong></div><div><span>Status</span><strong><StatusPill status={node.status} /></strong></div>
        <div><span>Last address</span><strong>{node.last_ip || '—'}</strong></div><div><span>Administrator</span><strong>{node.is_admin ? 'Yes' : 'No'}</strong></div>
        <div><span>Last check-in</span><strong>{formatDate(node.last_seen_at)}</strong></div><div><span>Registered</span><strong>{formatDate(node.registered_at)}</strong></div>
      </div>
      <div className="modal-section-title">Auto-start methods</div><div className="autorun-list">
        {entries.map(([label, installed, scope, error]) => <div className="autorun-row" key={label}>
          <span className={`check-mark ${installed && !error ? 'pass' : error ? 'fail' : ''}`}>{error ? '!' : installed ? '✓' : '–'}</span>
          <div className="autorun-row-copy"><strong>{label}</strong><span>{scope || 'Not configured'}</span></div>
          {error ? <code className="error-code">Error {error}</code> : null}
        </div>)}
      </div>
    </section>
  </div>;
}

export function HealthCell({ ok }) {
  return <span className={`health-cell ${ok ? 'good' : 'not-set'}`}><i>{ok ? '✓' : '–'}</i>{ok ? 'Healthy' : 'Not set'}</span>;
}

export function LoadingRows({ columns }) {
  return Array.from({ length: 4 }, (_, row) => <tr className="skeleton-row" key={row}>{Array.from({ length: columns }, (_, col) => <td key={col}><span /></td>)}</tr>);
}

export function EmptyState({ title, detail }) {
  return <div className="empty-state"><span>⌕</span><strong>{title}</strong><small>{detail}</small></div>;
}
