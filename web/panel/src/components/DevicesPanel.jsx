import DeviceFilters from './DeviceFilters.jsx';
import { DeviceTable } from './DeviceComponents.jsx';

export default function DevicesPanel({ nodes, loading, onOpen, filters }) {
  return <section className="panel full-panel">
    <div className="panel-heading device-toolbar"><div><h2>All devices</h2><p>{filters.filteredNodes.length} device{filters.filteredNodes.length === 1 ? '' : 's'} shown</p></div>
      <DeviceFilters filters={filters} /></div>
    <DeviceTable nodes={nodes} loading={loading} onOpen={onOpen} />
  </section>;
}
