import { CONFIG } from '../Config.jsx';

const NAVIGATION = [
  { section: 'Monitor', items: [
    ['overview', '◫', 'Overview'],
    ['devices', '▦', 'Devices', 'nodes'],
    ['health', '⌁', 'Auto-start health'],
    ['activity', '◷', 'Recent activity'],
  ] },
  { section: 'Data', items: [
    ['extensions', '◈', 'Extension records', 'extensions'],
  ] },
];

export default function Sidebar({ activeView, onNavigate, summary, extensions, error }) {
  const counts = { nodes: summary?.total_nodes ?? '—', extensions: extensions.length };
  return (
    <aside className="sidebar">
      <a className="brand" href="#overview" onClick={() => onNavigate('overview')}>
        <span className="brand-mark"><span /></span><span className="brand-name">{CONFIG.appName}</span>
      </a>
      {NAVIGATION.map(({ section, items }) => (
        <nav className="nav-group" aria-label={section} key={section}>
          <div className="workspace-label">{section}</div>
          {items.map(([view, glyph, label, countKey]) => (
            <button
              className={`nav-link ${activeView === view ? 'selected' : ''}`}
              key={view}
              onClick={() => onNavigate(view)}
              aria-current={activeView === view ? 'page' : undefined}
            >
              <span className="nav-glyph" aria-hidden="true">{glyph}</span><span>{label}</span>
              {countKey && <span className="nav-count">{counts[countKey]}</span>}
            </button>
          ))}
        </nav>
      ))}
      <div className="sidebar-bottom">
        <div className="connection-card">
          <span className={`connection-dot ${error ? 'offline' : ''}`} />
          <div><strong>{error ? 'API unavailable' : 'API connected'}</strong><span>{error ? 'Check your server' : 'Live inventory'}</span></div>
        </div>
        <div className="sidebar-foot">{CONFIG.appName} <span>·</span> {CONFIG.dashboardName.toUpperCase()}</div>
      </div>
    </aside>
  );
}

