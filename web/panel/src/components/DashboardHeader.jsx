import { timeAgo } from '../lib/api.js';

export default function DashboardHeader({ title, lastUpdated, refreshing, onRefresh }) {
  return (
    <header className="topbar">
      <div className="breadcrumbs"><span>Workspace</span><b>/</b><strong>{title}</strong></div>
      <div className="topbar-actions">
        <span className="updated-label">{lastUpdated ? `Updated ${timeAgo(lastUpdated)}` : 'Waiting for API'}</span>
        <button className="refresh-button" onClick={onRefresh} disabled={refreshing}>
          <span className={refreshing ? 'spin' : ''}>↻</span> Refresh
        </button>
        <div className="avatar" aria-label="Workspace">W</div>
      </div>
    </header>
  );
}
