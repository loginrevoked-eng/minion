export default function DeviceFilters({ filters }) {
  return <div className="table-controls">
    <label className="search-box"><span aria-hidden="true">⌕</span>
      <input value={filters.query} onChange={(event) => filters.setQuery(event.target.value)} placeholder="Search name or client ID" aria-label="Search devices by name or client ID" />
    </label>
    <select value={filters.status} onChange={(event) => filters.setStatus(event.target.value)} aria-label="Filter by device status">
      <option value="all">All statuses</option><option value="active">Active</option><option value="registered">Registered</option>
    </select>
    <select value={filters.health} onChange={(event) => filters.setHealth(event.target.value)} aria-label="Filter by auto-start health">
      <option value="all">All auto-start</option><option value="configured">Configured</option><option value="issues">Needs attention</option>
    </select>
    <select value={filters.sort} onChange={(event) => filters.setSort(event.target.value)} aria-label="Sort devices">
      <option value="recent">Most recent</option><option value="oldest">Least recent</option><option value="name">Name A–Z</option><option value="name-desc">Name Z–A</option>
    </select>
  </div>;
}
