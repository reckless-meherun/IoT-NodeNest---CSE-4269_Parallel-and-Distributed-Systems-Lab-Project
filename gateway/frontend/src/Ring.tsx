type NodeInfo = { id: string; target: string };

type RingProps = {
  nodes: NodeInfo[];
  activeId?: string;
  hopPath?: string[];
  responsibleId?: string;
};

export function Ring({
  nodes,
  activeId,
  hopPath = [],
  responsibleId,
}: RingProps) {
  const size = 280;
  const cx = size / 2;
  const cy = size / 2;
  const r = 95;

  const hopSet = new Set(hopPath);
  const lastHop = hopPath.length ? hopPath[hopPath.length - 1] : undefined;

  const positions = nodes.map((n, i) => {
    const angle = (2 * Math.PI * i) / nodes.length - Math.PI / 2;
    return {
      ...n,
      x: cx + r * Math.cos(angle),
      y: cy + r * Math.sin(angle),
    };
  });

  // draw hop route as arrows between consecutive hop nodes (if they exist in nodes[])
  const posById = new Map(positions.map((p) => [p.id, p] as const));
  const hopSegments = hopPath
    .map((id, idx) => {
      if (idx === 0) return null;
      const a = posById.get(hopPath[idx - 1]);
      const b = posById.get(id);
      if (!a || !b) return null;
      return { a, b, key: `${hopPath[idx - 1]}->${id}` };
    })
    .filter(Boolean) as Array<{ a: (typeof positions)[number]; b: (typeof positions)[number]; key: string }>;

  return (
    <div style={{ display: "grid", placeItems: "center" }}>
      <svg width={size} height={size}>
        {/* defs for arrow head */}
        <defs>
          <marker
            id="arrow"
            markerWidth="10"
            markerHeight="10"
            refX="8"
            refY="3"
            orient="auto"
            markerUnits="strokeWidth"
          >
            <path d="M0,0 L10,3 L0,6 Z" fill="#d97757" />
          </marker>
        </defs>

        {/* base ring */}
        <circle cx={cx} cy={cy} r={r} fill="none" stroke="#e8e3dc" strokeWidth={2} />

        {/* hop route */}
        {hopSegments.map((s) => (
          <line
            key={s.key}
            x1={s.a.x}
            y1={s.a.y}
            x2={s.b.x}
            y2={s.b.y}
            stroke="#d97757"
            strokeWidth={2.5}
            opacity={0.85}
            markerEnd="url(#arrow)"
          />
        ))}

        {/* nodes */}
        {positions.map((p) => {
          const isActive = activeId === p.id;

          const isHop = hopSet.has(p.id);
          const isStartHop = hopPath.length > 0 && hopPath[0] === p.id;
          const isEndHop = lastHop === p.id;

          const isResponsible = responsibleId === p.id;

          // priority: responsible > active > hop > normal
          let fill = "#ffffff";
          let textFill = "#1f1f1f";
          let stroke = "#e8e3dc";
          let strokeWidth = 2;

          if (isHop) {
            fill = "#fff7f2";
            stroke = "#d97757";
            strokeWidth = 2.5;
          }

          if (isActive) {
            fill = "#d97757";
            textFill = "#ffffff";
            stroke = "#d97757";
            strokeWidth = 2.5;
          }

          if (isResponsible) {
            fill = "#ffffff";
            stroke = "#2f855a"; // green-ish outline for responsible
            strokeWidth = 3;
          }

          return (
            <g key={p.id}>
              <circle
                cx={p.x}
                cy={p.y}
                r={18}
                fill={fill}
                stroke={stroke}
                strokeWidth={strokeWidth}
              />
              {/* small badges */}
              {isStartHop && (
                <circle cx={p.x - 14} cy={p.y - 14} r={6} fill="#d97757" stroke="#ffffff" strokeWidth={2} />
              )}
              {isEndHop && (
                <circle cx={p.x + 14} cy={p.y - 14} r={6} fill="#d97757" stroke="#ffffff" strokeWidth={2} />
              )}
              {isResponsible && (
                <circle cx={p.x} cy={p.y + 22} r={5} fill="#2f855a" stroke="#ffffff" strokeWidth={2} />
              )}

              <text
                x={p.x}
                y={p.y + 4}
                textAnchor="middle"
                fontSize="12"
                fill={textFill}
                style={{ fontWeight: 700 }}
              >
                {p.id}
              </text>
            </g>
          );
        })}
      </svg>

      <div style={{ fontSize: 12, color: "#6b655d", textAlign: "center" }}>
        Ring of the Servers
        {hopPath.length > 0 && (
          <div style={{ marginTop: 4 }}>
            Route:{" "}
            <span style={{ fontWeight: 600, color: "#1f1f1f" }}>
              {hopPath.join(" → ")}
            </span>
          </div>
        )}
      </div>
    </div>
  );
}
