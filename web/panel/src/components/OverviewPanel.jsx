import { DeviceTable } from './DeviceComponents.jsx';

export default function OverviewPanel({ nodes, loading, onOpen, autorun, issues, summary, onNavigate }) {
  const health = autorun.length ? Math.round(((autorun.length - issues) / autorun.length) * 100) : 0;
  return <section className="overview-grid">
    <div className="panel device-panel">
      <div className="panel-heading"><div><h2>Recent devices</h2><p>Latest device activity</p></div><button className="text-button" onClick={() => onNavigate('devices')}>View all <span>→</span></button></div>
      <DeviceTable nodes={nodes.slice(0, 6)} loading={loading} onOpen={onOpen} compact />
    </div>
    <div className="panel health-panel">
      <div className="panel-heading"><div><h2>Auto-start health</h2><p>Configuration reported by devices</p></div><span className="health-icon">⌁</span></div>
      <div className="health-score"><strong>{health}<small>%</small></strong><span>healthy devices</span></div>
      <div className="health-meter"><span style={{ width: `${health}%` }} /></div>
      <div className="health-breakdown"><div><span><i className="legend-dot green-dot" /> All configured</span><strong>{Math.max(0, autorun.length - issues)}</strong></div>
        <div><span><i className="legend-dot amber-dot" /> Needs attention</span><strong>{issues}</strong></div></div>
      <button className="health-link" onClick={() => onNavigate('health')}>Review auto-start status <span>→</span></button>
    </div>
    <div className="panel extension-panel">
      <div className="panel-heading"><div><h2>Extension records</h2><p>Current server queue</p></div><span className="health-icon violet-icon">◈</span></div>
      <div className="extension-stats"><div><span className="extension-number blue-text">{summary?.pending_extensions ?? '—'}</span><span>Pending</span></div>
        <div><span className="extension-number green-text">{summary?.dispatched_extensions ?? '—'}</span><span>Dispatched</span></div>
        <div><span className="extension-number gray-text">{summary?.inactive_extensions ?? '—'}</span><span>Inactive</span></div></div>
      <button className="health-link" onClick={() => onNavigate('extensions')}>View records <span>→</span></button>
    </div>
  </section>;
}
