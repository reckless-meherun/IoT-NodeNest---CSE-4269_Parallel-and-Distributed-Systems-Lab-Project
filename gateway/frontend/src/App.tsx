import { useEffect, useMemo, useState } from "react";
import {
  apiAddNode,
  apiDeleteNode,
  apiGet,
  apiLookup,
  apiNodes,
  apiPut,
  apiStats,
  health,
  type NodeRow,
} from "./api";

import "./App.css";
import { Ring } from "./Ring";
import logo from './assets/NodeNestLogo.png';
import { apiFingersAll, apiReloadAll } from "./api";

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
  type UINode = { id: string; target: string; host: string; port: number };

  const [nodes, setNodes] = useState<UINode[]>([]);
  const [nodesErr, setNodesErr] = useState<string | null>(null);

  const [statsNodeCount, setStatsNodeCount] = useState<number | null>(null);
  const [fingerTables, setFingerTables] = useState<any[]>([]);
  const [fingerLoading, setFingerLoading] = useState(false);

  const [newNodeId, setNewNodeId] = useState("200");
  const [newHost, setNewHost] = useState("127.0.0.1");
  const [newPort, setNewPort] = useState("50055");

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
    const t0 = performance.now();
    try {
      const r = await apiStats(entryTarget); // you already have apiStats
      const t1 = performance.now();

      // If stats returns nodes, update visible nodes count
      // Try common shapes: r.nodes, r.ring.nodes, r.stats.nodes
      const nodesFromStats =
        (r?.nodes as any[]) ??
        (r?.ring?.nodes as any[]) ??
        (r?.stats?.nodes as any[]) ??
        null;

      if (Array.isArray(nodesFromStats)) {
        setStatsNodeCount(nodesFromStats.length);
      }

      // Always push a visible event so user sees it worked
      pushEvent({
        kind: "STATS",
        key: "-",
        via: entryTarget,
        message: `Stats refreshed (${(t1 - t0).toFixed(1)} ms)`,
        hop: "",
      });
    } catch (e: any) {
      pushEvent({
        kind: "STATS",
        key: "-",
        via: entryTarget,
        message: `Stats refresh failed: ${e?.message ?? "unknown error"}`,
        hop: "",
      });
    }
  }

  useEffect(() => {
    refreshStats();
    // eslint-disable-next-line react-hooks/exhaustive-deps
  }, [entryTarget]);

  async function refreshNodes() {
    try {
      const r = await apiNodes();
      const rows: NodeRow[] = r?.nodes ?? [];
      const ui: UINode[] = rows
        .slice()
        .sort((a, b) => a.node_id - b.node_id)
        .map((n) => ({ id: String(n.node_id), target: n.target, host: n.host, port: n.port }));

      setNodes(ui);
      setNodesErr(null);

      if (ui.length > 0 && !ui.some((n) => n.target === entryTarget)) {
        setEntryTarget(ui[0].target);
      }
    } catch (e: any) {
      setNodes([]);
      setNodesErr(e?.message ?? "Failed to load nodes");
    }
  }

  useEffect(() => {
    refreshNodes();
    // eslint-disable-next-line react-hooks/exhaustive-deps
  }, []);

  async function refreshFingers() {
    setFingerLoading(true);
    try {
      const r = await apiFingersAll();
      setFingerTables(r?.tables ?? []);
    } finally {
      setFingerLoading(false);
    }
  }

  async function applyMembership() {
    const r = await apiReloadAll();
    pushEvent({
      ts: Date.now(),
      kind: "LOOKUP",
      key: "reload",
      target: "gateway",
      ok: !!r?.ok,
      message: "ReloadConfig sent to all nodes",
    } as any);

    await refreshStats();   // will also refresh fingers
  }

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

  async function onAddNode() {
    const r = await apiAddNode(Number(newNodeId), newHost, Number(newPort));
    if (!r?.ok) {
      setNodesErr(r?.error ?? "Failed to add node");
      return;
    }

    await apiReloadAll();
    await refreshNodes();
    await refreshFingers();
  }


  async function onDeleteNode(nid: number) {
    setNodesErr("");

    // 1) delete from nodes.txt via gateway
    const r = await apiDeleteNode(nid);
    if (!r?.ok) {
      setNodesErr(r?.error ?? "Failed to delete node");
      return;
    }

    // 2) IMPORTANT: force all remaining nodes to re-read nodes.txt + rebuild finger tables
    const rr = await apiReloadAll();
    if (!rr?.ok) {
      setNodesErr("Reload failed");
      // continue anyway
    }

    // 3) update UI
    await refreshNodes();
    await refreshFingers();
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

          <select className="select" value={entryTarget} onChange={(e) => setEntryTarget(e.target.value)}>
            {(nodes.length ? nodes : [{ id: "10", target: "localhost:50051", host: "localhost", port: 50051 }]).map((n) => (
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
            nodes={(nodes.length ? nodes : [{ id: "10", target: "localhost:50051", host: "localhost", port: 50051 }]).map((n) => ({ id: n.id, target: n.target }))}
            activeId={(nodes.length ? nodes : [{ id: "10", target: "localhost:50051", host: "localhost", port: 50051 }]).find((n) => n.target === entryTarget)?.id}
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
            <button className="primary" onClick={onRegister}>Register</button>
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
        <section className="card networkCard">
          <h2>Network Activity</h2>
          <p className="muted">Recent Operations of the IoT Platform).</p>
          <div className="networkScroll">

            <div className="mini">
              <button onClick={refreshStats}>Refresh Statistics</button>
              <div className="muted">
                nodes={statsNodeCount ?? nodes.length}
              </div>

            </div>

            <div className="nodeManager">
              <div className="nodeManagerHeader">
                <div className="nodeManagerTitle">Servers</div>
                <div style={{ display: "flex", gap: 8 }}>
                  <button className="small" onClick={refreshNodes}>Reload Servers</button>
                  <button className="small primary" onClick={applyMembership}>Apply Membership</button>
                </div>
              </div>


              {nodesErr ? <div className="nodeError mono">{nodesErr}</div> : null}

              <div className="nodeForm">
                <input className="mono" value={newNodeId} onChange={(e) => setNewNodeId(e.target.value)} placeholder="node_id" />
                <input className="mono" value={newHost} onChange={(e) => setNewHost(e.target.value)} placeholder="host" />
                <input className="mono" value={newPort} onChange={(e) => setNewPort(e.target.value)} placeholder="port" />
                <button className="small primary" onClick={onAddNode}>Add</button>
              </div>

              <div className="nodeList">
                {(nodes.length ? nodes : []).map((n) => (
                  <div key={n.id} className="nodeRow">
                    <span className="mono">{n.id}</span>
                    <span className="muted mono">{n.target}</span>
                    <button className="small danger" onClick={() => onDeleteNode(Number(n.id))}>
                      Delete
                    </button>
                  </div>
                ))}
              </div>

              {/* <div className="muted" style={{ marginTop: 8 }}>
                Note: adding/removing a node updates <span className="mono">nodes.txt</span>. You still need to start/stop the actual node process for that ID.
              </div> */}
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
          </div>
        </section>
      </main>

      <section className="bottomArea">
        <div className="bottomHeader">
          <h2>Finger Tables</h2>
          <button className="small" onClick={refreshFingers}>
            {fingerLoading ? "Loading..." : "Refresh finger tables"}
          </button>
        </div>

        <div className="fingerGrid">
          {fingerTables.length === 0 ? (
            <div className="muted">No finger tables yet (nodes down or not reachable).</div>
          ) : (
            fingerTables.map((t) => (
              <div key={t.target} className="fingerCard">
                <div className="fingerTop">
                  <div className="mono"><b>Node {t.self_id ?? "?"}</b></div>
                  <div className="muted mono">{t.target}</div>
                </div>

                {!t.ok ? (
                  <div className="mono" style={{ color: "#b42318" }}>
                    {t.error ?? "error"}
                  </div>
                ) : (
                  <>
                    <div className="mono muted">pred: {t.pred} | succ: {t.succ} | m={t.m}</div>
                    <div className="fingerList mono">
                      {(t.fingers ?? []).map((f: any) => (
                        <div key={f.index} className="fingerRow">
                          <span>i={f.index}</span>
                          <span>start={f.start}</span>
                          <span>node={f.node_id}</span>
                        </div>
                      ))}
                    </div>
                  </>
                )}
              </div>
            ))
          )}
        </div>
      </section>

    </div>
  );
}
