import { DeviceTable } from './DeviceComponents.jsx';

export default function ActivityPanel({ nodes, loading, onOpen }) {
  return <section className="panel full-panel">
    <div className="panel-heading"><div><h2>Recent check-ins</h2><p>Devices ordered by their latest reported activity.</p></div></div>
    <DeviceTable nodes={nodes} loading={loading} onOpen={onOpen} />
  </section>;
}
