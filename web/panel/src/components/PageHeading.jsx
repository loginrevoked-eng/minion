import { CONFIG } from '../Config.jsx';

export default function PageHeading({ title, description, live = false }) {
  return <section className="page-heading">
    <div><div className="eyebrow">{CONFIG.appName.toUpperCase()} MANAGEMENT</div><h1>{title}</h1><p>{description}</p></div>
    {live && <div className="heading-meta"><span className="live-indicator"><i /> Live status</span><span className="heading-divider" /><span>Refreshes every {CONFIG.refreshIntervalMs / 1000} seconds</span></div>}
  </section>;
}

