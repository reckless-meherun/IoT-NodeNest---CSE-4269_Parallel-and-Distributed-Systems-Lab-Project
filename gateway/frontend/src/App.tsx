import { useEffect, useMemo, useState } from "react";
import { apiGet, apiLookup, apiPut, apiStats, health } from "./api";
import "./App.css";
import { Ring } from "./Ring";
import logo from './assets/NodeNestLogo.png';

type EventItem = {
  ts: number;
  kind: "PUT" | "GET" | "LOOKUP";
  key: string;
  target: string;
  ok: boolean;
  message: string;
  hop_path?: string[];
  responsible_node?: string;
  value?: string;
};

const DEFAULT_NODES = [
  { id: "10", target: "localhost:50051" },
  { id: "30", target: "localhost:50052" },
  { id: "90", target: "localhost:50053" },
  { id: "150", target: "localhost:50054" },
];

export default function App() {
  // "entry" node you send requests to
  const [entryTarget, setEntryTarget] = useState(DEFAULT_NODES[0].target);

  // Device form
  const [deviceId, setDeviceId] = useState("thermo-7");
  const [deviceType, setDeviceType] = useState("Thermometer");
  const [location, setLocation] = useState("Lab-2");
  const [temp, setTemp] = useState("27.1");

  // Query
  const [queryKey, setQueryKey] = useState("thermo-7");

  // Results
  const [lastResult, setLastResult] = useState<any>(null);
  const [lastHopPath, setLastHopPath] = useState<string[]>([]);
  const [lastResponsible, setLastResponsible] = useState<string | undefined>(undefined);

  const [events, setEvents] = useState<EventItem[]>([]);
  const [gatewayOk, setGatewayOk] = useState<boolean | null>(null);

  // Network stats (optional; depends on your endpoint output)
  const [stats, setStats] = useState<any>(null);

  const payloadJson = useMemo(() => {
    return JSON.stringify(
      { type: deviceType, location, temp: Number(temp) },
      null,
      0
    );
  }, [deviceType, location, temp]);


  function pushEvent(e: EventItem) {
    setEvents((prev) => [e, ...prev].slice(0, 30));
  }

  useEffect(() => {
    (async () => {
      try {
        const r = await health();
        setGatewayOk(!!r?.ok);
      } catch {
        setGatewayOk(false);
      }
    })();
  }, []);

  async function refreshStats() {
    try {
      const r = await apiStats(entryTarget);
      setStats(r);
    } catch {
      setStats(null);
    }
  }

  useEffect(() => {
    refreshStats();
    // eslint-disable-next-line react-hooks/exhaustive-deps
  }, [entryTarget]);

  async function onRegister() {
    const key = deviceId.trim();
    if (!key) return;

    const started = performance.now();
    const r = await apiPut(entryTarget, key, payloadJson);
    const ms = performance.now() - started;

    setLastResult({ ...r, _latency_ms: ms.toFixed(1) });
    setLastHopPath(r.hop_path ?? []);
    setLastResponsible(r.responsible_node);

    pushEvent({
      ts: Date.now(),
      kind: "PUT",
      key,
      target: entryTarget,
      ok: !!(r.ok ?? r.put_ok),
      message: `${r.message} (${ms.toFixed(1)} ms)`,
      hop_path: r.hop_path,
      responsible_node: r.responsible_node,
    });

    refreshStats();
  }

  async function onGet() {
    const key = queryKey.trim();
    if (!key) return;

    const started = performance.now();
    const r = await apiGet(entryTarget, key);
    const ms = performance.now() - started;

    setLastResult({ ...r, _latency_ms: ms.toFixed(1) });
    setLastHopPath(r.hop_path ?? []);
    setLastResponsible(r.responsible_node);

    pushEvent({
      ts: Date.now(),
      kind: "GET",
      key,
      target: entryTarget,
      ok: !!r.found,
      message: `${r.message} (${ms.toFixed(1)} ms)`,
      hop_path: r.hop_path,
      responsible_node: r.responsible_node,
      value: r.value,
    });
  }

  async function onLookup() {
    const key = queryKey.trim();
    if (!key) return;

    const started = performance.now();
    const r = await apiLookup(entryTarget, key);
    const ms = performance.now() - started;

    setLastResult({ ...r, _latency_ms: ms.toFixed(1) });
    setLastHopPath(r.hop_path ?? []);
    setLastResponsible(r.responsible_node ?? "");

    pushEvent({
      ts: Date.now(),
      kind: "LOOKUP",
      key,
      target: entryTarget,
      ok: true,
      message: `${r.message} (${ms.toFixed(1)} ms)`,
      hop_path: r.hop_path,
      responsible_node: r.responsible_node,
    });
  }

  return (
    <div className="page">
      <header className="topbar">
        <div className="brand">
          <img className="logo" src={logo} alt="NodeNest logo" />
          <div>
            <div className="title">NodeNest</div>
            <div className="subtitle">
              IoT Registry on a Chord DHT
            </div>
          </div>
        </div>

        <div className="status">
          <span className={`pill ${gatewayOk ? "ok" : "bad"}`}>
            Gateway: {gatewayOk === null ? "…" : gatewayOk ? "OK" : "DOWN"}
          </span>

          <select
            className="select"
            value={entryTarget}
            onChange={(e) => setEntryTarget(e.target.value)}
          >
            {DEFAULT_NODES.map((n) => (
              <option key={n.target} value={n.target}>
                Entry node: {n.id} ({n.target})
              </option>
            ))}
          </select>
        </div>
      </header>

      <main className="grid">
        {/* Panel 1: Device Registry */}
        <section className="card">
          <h2>Device Registry</h2>
          <p className="muted">Register a device (PUT) into the distributed registry.</p>
          <Ring
            nodes={DEFAULT_NODES.map((n) => ({ id: n.id, target: n.target }))}
            activeId={DEFAULT_NODES.find((n) => n.target === entryTarget)?.id}
            hopPath={lastHopPath}
            responsibleId={lastResponsible}
          />

          <div className="formRow">
            <label>Device ID</label>
            <input value={deviceId} onChange={(e) => setDeviceId(e.target.value)} />
          </div>

          <div className="formRow">
            <label>Type</label>
            <select value={deviceType} onChange={(e) => setDeviceType(e.target.value)}>
              <option>Thermometer</option>
              <option>Motion Sensor</option>
              <option>Light Sensor</option>
              <option>Door Lock</option>
              <option>Camera</option>
            </select>
          </div>

          <div className="formRow">
            <label>Location</label>
            <input value={location} onChange={(e) => setLocation(e.target.value)} />
          </div>

          <div className="formRow">
            <label>Temp</label>
            <input value={temp} onChange={(e) => setTemp(e.target.value)} />
          </div>

          <div className="formRow">
            <label>Payload JSON</label>
            <textarea value={payloadJson} readOnly rows={3} />
          </div>

          <div className="actions">
            <button className="primary" onClick={onRegister}>Register (PUT)</button>
          </div>
        </section>

        {/* Panel 2: Query Console */}
        <section className="card">
          <h2>Query Console</h2>
          <p className="muted">Lookup route and fetch stored metadata.</p>

          <div className="formRow">
            <label>Device ID</label>
            <input value={queryKey} onChange={(e) => setQueryKey(e.target.value)} />
          </div>

          <div className="actions">
            <button onClick={onLookup}>Lookup Route</button>
            <button className="primary" onClick={onGet}>Get Device Data</button>
          </div>

          <div className="result">
            <div className="resultHeader">Last response</div>
            <pre>{lastResult ? JSON.stringify(lastResult, null, 2) : "—"}</pre>
          </div>
        </section>

        {/* Panel 3: Network / Events */}
        <section className="card">
          <h2>Network Activity</h2>
          <p className="muted">Recent operations (acts like an IoT platform event feed).</p>

          <div className="mini">
            <button onClick={refreshStats}>Refresh stats</button>
            <span className="muted">
              {stats
                ? `nodes=${stats.node_list?.length ??
                stats.nodes_size ??
                (Array.isArray(stats.nodes) ? stats.nodes.length : stats.nodes) ??
                "?"
                }`
                : ""}


            </span>
          </div>

          <div className="events">
            {events.length === 0 ? (
              <div className="muted">No events yet — do a PUT/GET/LOOKUP.</div>
            ) : (
              events.map((e) => (
                <div key={e.ts} className="event">
                  <div className="eventTop">
                    <span className={`tag ${e.kind.toLowerCase()}`}>{e.kind}</span>
                    <span className="mono">{e.key}</span>
                    <span className="muted">via {e.target}</span>
                  </div>
                  <div className="eventMsg">{e.message}</div>
                  {e.hop_path?.length ? (
                    <div className="hop mono">hop: {e.hop_path.join(" → ")}</div>
                  ) : null}
                </div>
              ))
            )}
          </div>
        </section>
      </main>
    </div>
  );
}
