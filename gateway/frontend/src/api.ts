export type PutResp = {
  ok: boolean;
  put_ok?: boolean;
  message: string;
  responsible_node: string;
  hop_path: string[];
  target: string;
  key?: string;
  key_id?: number;
  value?: string;
  found?: boolean;
};

export type StatsResp = {
  nodes: number;
  avg_hops: number;
  avg_latency_ms: number;
  node_list?: Array<{ node_id: string; active: boolean; succ: string; pred: string }>;
};

export type NodeRow = {
  node_id: number;
  host: string;
  port: number;
  target: string;
};


export async function health() {
  const r = await fetch("/health");
  return r.json();
}

export async function apiStats(target: string) {
  const r = await fetch(`/api/stats?target=${encodeURIComponent(target)}`);
  return r.json();
}

export async function apiPut(target: string, key: string, value: string) {
  const r = await fetch(`/api/put?target=${encodeURIComponent(target)}`, {
    method: "POST",
    headers: { "Content-Type": "application/json" },
    body: JSON.stringify({ key, value }),
  });
  return r.json();
}

export async function apiGet(target: string, key: string) {
  const r = await fetch(`/api/get?target=${encodeURIComponent(target)}&key=${encodeURIComponent(key)}`);
  return r.json();
}

export async function apiLookup(target: string, key: string) {
  const r = await fetch(`/api/lookup?target=${encodeURIComponent(target)}&key=${encodeURIComponent(key)}`);
  return r.json();
}

export async function apiFinger(target: string) {
  const r = await fetch(`/api/finger?target=${encodeURIComponent(target)}`);
  return r.json();
}

export async function apiNodes(): Promise<{ ok: boolean; nodes: NodeRow[] }> {
  const r = await fetch("/api/nodes");
  return r.json();
}

export async function apiAddNode(
  node_id: number,
  host: string,
  port: number
): Promise<{ ok: boolean; nodes: NodeRow[]; error?: string }> {
  const r = await fetch("/api/nodes", {
    method: "POST",
    headers: { "Content-Type": "application/json" },
    body: JSON.stringify({ node_id, host, port }),
  });
  return r.json();
}

export async function apiDeleteNode(
  node_id: number
): Promise<{ ok: boolean; nodes: NodeRow[]; error?: string }> {
  const r = await fetch(`/api/nodes/${encodeURIComponent(String(node_id))}`, {
    method: "DELETE",
  });
  return r.json();
}

export async function apiReloadAll() {
  const r = await fetch("/api/reload_all", { method: "POST" });
  return r.json();
}

export async function apiFingersAll() {
  const r = await fetch("/api/fingers_all");
  return r.json();
}
