import { useState } from 'react';
import { CONFIG } from './Config.jsx';
import ActivityPanel from './components/ActivityPanel.jsx';
import DashboardHeader from './components/DashboardHeader.jsx';
import { DeviceTable, NodeDetails, StatCard } from './components/DeviceComponents.jsx';
import DevicesPanel from './components/DevicesPanel.jsx';
import ExtensionsPanel from './components/ExtensionsPanel.jsx';
import HealthPanel from './components/HealthPanel.jsx';
import OverviewPanel from './components/OverviewPanel.jsx';
import PageHeading from './components/PageHeading.jsx';
import Sidebar from './components/Sidebar.jsx';
import './components/dashboard.css';
import { useDashboardData } from './hooks/useDashboardData.js';
import { useDeviceFilters } from './hooks/useDeviceFilters.js';

const VIEW_TITLES = {
  overview: 'Overview',
  devices: 'Devices',
  health: 'Auto-start health',
  activity: 'Recent activity',
  extensions: 'Extension records',
};

export default function App() {
  const [activeView, setActiveView] = useState('overview');
  const [selectedNode, setSelectedNode] = useState(null);
  const dashboard = useDashboardData();
  const filters = useDeviceFilters(dashboard.nodes);
  const issues = dashboard.autorun.filter((item) => !item.any_installed || Object.values(item.errors || {}).some(Boolean)).length;

  async function openDetails(node) {
    try {
      setSelectedNode(await dashboard.loadNode(node.node_alias));
    } catch {
      setSelectedNode(node);
    }
  }

  let page;
  switch (activeView) {
    case 'devices':
      page = <DevicesPanel nodes={filters.filteredNodes} loading={dashboard.loading} onOpen={openDetails} filters={filters} />;
      break;
    case 'health':
      page = <HealthPanel autorun={dashboard.autorun} nodes={dashboard.nodes} loading={dashboard.loading} onOpen={openDetails} />;
      break;
    case 'activity':
      page = <ActivityPanel nodes={filters.filteredNodes} loading={dashboard.loading} onOpen={openDetails} />;
      break;
    case 'extensions':
      page = <ExtensionsPanel extensions={dashboard.extensions} />;
      break;
    default:
      page = <OverviewPanel nodes={filters.filteredNodes} loading={dashboard.loading} onOpen={openDetails}
        autorun={dashboard.autorun} issues={issues} summary={dashboard.summary} onNavigate={setActiveView} />;
  }

  return <div className="app-shell">
    <Sidebar activeView={activeView} onNavigate={setActiveView} summary={dashboard.summary}
      extensions={dashboard.extensions} error={dashboard.error} />
    <main className="main-content">
      <DashboardHeader title={VIEW_TITLES[activeView]} lastUpdated={dashboard.lastUpdated}
        refreshing={dashboard.refreshing} onRefresh={() => dashboard.refresh({ quiet: true })} />
      <div className="page-content">
        {dashboard.error && <div className="error-banner" role="alert"><span>!</span>
          <div><strong>Couldn’t load dashboard data</strong><small>{dashboard.error}</small></div>
          <button onClick={() => dashboard.refresh()}>Retry</button>
        </div>}
        {['overview', 'devices'].includes(activeView) && <>
          <PageHeading title={VIEW_TITLES[activeView]} description="Monitor enrolled devices and their latest check-ins." live />
          <section className="stats-grid" aria-label="Device summary">
            <StatCard label="Total devices" value={dashboard.summary?.total_nodes} note="In your organization" icon="▦" tone="blue" />
            <StatCard label="Online now" value={dashboard.summary?.online_nodes} note={`Seen in the last ${CONFIG.onlineWindowSeconds} seconds`} icon="⌁" tone="green" />
            <StatCard label="Registered" value={dashboard.summary?.registered_nodes} note="Awaiting first check-in" icon="＋" tone="violet" />
            <StatCard label="Administrators" value={dashboard.summary?.admin_nodes} note="Running with elevated access" icon="◇" tone="amber" />
          </section>
        </>}
        {page}
        <footer className="page-footer"><span>{CONFIG.appName}</span><span>Inventory synced from the dashboard API</span></footer>
      </div>
    </main>
    <NodeDetails node={selectedNode} onClose={() => setSelectedNode(null)} />
  </div>;
}
