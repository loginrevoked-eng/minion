import { EmptyState, HealthCell, LoadingRows } from './DeviceComponents.jsx';

export default function HealthPanel({ autorun, nodes, loading, onOpen }) {
  return <section className="panel full-panel">
    <div className="panel-heading"><div><h2>Auto-start health</h2><p>Installation state reported by each enrolled node.</p></div></div>
    <div className="health-table-wrap"><table className="data-table"><thead><tr><th>DEVICE</th><th>ADMIN</th><th>REGISTRY</th><th>STARTUP FOLDER</th><th>SCHEDULED TASK</th><th>ISSUES</th></tr></thead>
      <tbody>{loading ? <LoadingRows columns={6} /> : autorun.map((item) => {
        const node = nodes.find((entry) => entry.node_alias === item.node_alias);
        const issueCount = Object.values(item.errors || {}).filter((code) => Number(code) > 0).length;
        return <tr key={item.node_alias}><td><button className="device-name-button" onClick={() => node && onOpen(node)}>{item.node_alias}</button></td>
          <td>{item.is_admin ? 'Yes' : 'No'}</td><td><HealthCell ok={item.registry_ok} /></td><td><HealthCell ok={item.startup_ok} /></td>
          <td><HealthCell ok={item.task_ok} /></td><td>{issueCount ? <span className="issue-badge">{issueCount} issue{issueCount === 1 ? '' : 's'}</span> : <span className="no-issue">None</span>}</td></tr>;
      })}</tbody></table>
      {!loading && autorun.length === 0 && <EmptyState title="No auto-start reports yet" detail="Auto-start health appears after a device registers." />}
    </div>
  </section>;
}
