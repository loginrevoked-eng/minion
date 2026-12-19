import { useMemo, useState } from 'react';

export function useDeviceFilters(nodes) {
  const [query, setQuery] = useState('');
  const [status, setStatus] = useState('all');
  const [health, setHealth] = useState('all');
  const [sort, setSort] = useState('recent');

  const filteredNodes = useMemo(() => {
    const search = query.trim().toLocaleLowerCase();
    return nodes.filter((node) => {
      const matchesStatus = status === 'all' || node.status === status;
      const matchesSearch = !search || [node.node_alias, node.client_id, node.last_ip]
        .some((value) => value?.toLocaleLowerCase().includes(search));
      const errors = [node.registry_error_code, node.startup_error_code, node.task_error_code]
        .filter((code) => code && code !== 0).length;
      const configured = node.registry_installed || node.startup_installed || node.task_installed;
      const matchesHealth = health === 'all'
        || (health === 'issues' && (errors > 0 || !configured))
        || (health === 'configured' && configured && errors === 0);
      return matchesStatus && matchesSearch && matchesHealth;
    }).sort((left, right) => {
      if (sort === 'oldest') return new Date(left.last_seen_at) - new Date(right.last_seen_at);
      if (sort === 'name') return left.node_alias.localeCompare(right.node_alias, undefined, { numeric: true });
      if (sort === 'name-desc') return right.node_alias.localeCompare(left.node_alias, undefined, { numeric: true });
      return new Date(right.last_seen_at) - new Date(left.last_seen_at);
    });
  }, [nodes, query, status, health, sort]);

  return {
    query, setQuery,
    status, setStatus,
    health, setHealth,
    sort, setSort,
    filteredNodes,
  };
}
