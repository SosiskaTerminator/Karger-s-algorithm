import math
import os
import random
import re
import sys
import webbrowser

line_pattern = re.compile(r"^\s*([^\|\s]+)\s*\|\s*(.*)$")
token_pattern = re.compile(r"[^\s\|,;:\[\]\(\)]+")

WIDTH = 860
HEIGHT = 760
GAP = 40


def load_edges(filepath):
    counts = {}
    with open(filepath, "r", encoding="utf-8") as f:
        for line in f:
            m = line_pattern.match(line.rstrip())
            if not m:
                continue

            vertex = m.group(1).strip()
            if not vertex or not m.group(2).strip():
                continue

            for nb in token_pattern.findall(m.group(2)):
                nb = nb.strip()
                if not nb or nb == vertex:
                    continue
                key = (vertex, nb)
                counts[key] = counts.get(key, 0) + 1

    merged = {}
    for (a, b), c in counts.items():
        key = tuple(sorted((a, b)))
        merged[key] = max(merged.get(key, 0), c)

    return [(a, b, c) for (a, b), c in merged.items()]


def layout(nodes, edges, iterations):
    n = len(nodes)
    index = {v: i for i, v in enumerate(nodes)}
    pairs = {(index[a], index[b]) for a, b, _ in edges if index[a] != index[b]}

    rng = random.Random(12345)
    pos = [[rng.random(), rng.random()] for _ in range(n)]

    k = 1.0 / math.sqrt(n)
    temperature = 0.12

    for _ in range(iterations):
        dx = [[0.0, 0.0] for _ in range(n)]
        for i in range(n):
            xi, yi = pos[i]
            for j in range(i + 1, n):
                vx = xi - pos[j][0]
                vy = yi - pos[j][1]
                d2 = vx * vx + vy * vy
                if d2 < 1e-9:
                    vx = (rng.random() - 0.5) / 1000
                    vy = (rng.random() - 0.5) / 1000
                    d2 = vx * vx + vy * vy
                force = k * k / d2
                dx[i][0] += vx * force
                dx[i][1] += vy * force
                dx[j][0] -= vx * force
                dx[j][1] -= vy * force

        for a, b in pairs:
            vx = pos[a][0] - pos[b][0]
            vy = pos[a][1] - pos[b][1]
            d = math.sqrt(vx * vx + vy * vy) or 1e-6
            force = d / k
            dx[a][0] -= vx * force
            dx[a][1] -= vy * force
            dx[b][0] += vx * force
            dx[b][1] += vy * force

        for i in range(n):
            d = math.sqrt(dx[i][0] ** 2 + dx[i][1] ** 2)
            if d < 1e-9:
                continue
            step = min(d, temperature)
            pos[i][0] += dx[i][0] / d * step
            pos[i][1] += dx[i][1] / d * step
        temperature *= 0.985

    xs = [p[0] for p in pos]
    ys = [p[1] for p in pos]
    span = max(max(xs) - min(xs), max(ys) - min(ys)) or 1.0
    margin = 50
    scale = (min(WIDTH, HEIGHT) - 2 * margin) / span

    left = (WIDTH - (max(xs) - min(xs)) * scale) / 2
    top = (HEIGHT - (max(ys) - min(ys)) * scale) / 2
    return [(left + (x - min(xs)) * scale, top + (y - min(ys)) * scale) for x, y in pos]


def escape(text):
    return (text.replace("&", "&amp;").replace("<", "&lt;").replace(">", "&gt;"))


def panel(pos, nodes, edges, x0, title, node_fill, edge_color, cut, tiny):
    index = {v: i for i, v in enumerate(nodes)}
    out = ['<g transform="translate({},0)">'.format(x0)]
    out.append('<text class="title" x="{}" y="24">{}</text>'.format(WIDTH / 2, escape(title)))

    for u, v, c in edges:
        if (u, v) in cut:
            continue
        width = min(0.4 + 0.35 * c, 2.2)
        out.append('<line x1="{:.1f}" y1="{:.1f}" x2="{:.1f}" y2="{:.1f}" stroke="{}" '
                   'stroke-width="{:.1f}" stroke-opacity="0.45"/>'
                   .format(pos[index[u]][0], pos[index[u]][1], pos[index[v]][0], pos[index[v]][1],
                           edge_color, width))

    for u, v in cut:
        weight = next(c for a, b, c in edges if (a, b) == (u, v))
        out.append('<line x1="{:.1f}" y1="{:.1f}" x2="{:.1f}" y2="{:.1f}" class="cut" stroke-width="{:.1f}"/>'
                   .format(pos[index[u]][0], pos[index[u]][1], pos[index[v]][0], pos[index[v]][1],
                           min(1.6 + 0.7 * weight, 5.0)))

    labels = {v: escape(v) for v in nodes}
    if tiny:
        radius = {v: 4.5 for v in nodes}
    else:
        radius = {v: max(9.0, 3.6 + 3.4 * len(v)) for v in nodes}

    for v in nodes:
        x, y = pos[index[v]]
        out.append('<circle cx="{:.1f}" cy="{:.1f}" r="{:.1f}" fill="{}"/>'
                   .format(x, y, radius[v], node_fill[v]))
    if not tiny:
        for v in nodes:
            x, y = pos[index[v]]
            out.append('<text class="label" x="{:.1f}" y="{:.1f}">{}</text>'
                       .format(x, y + 3.4, labels[v]))

    out.append("</g>")
    return out


def main():
    args = [a for a in sys.argv[1:] if not a.startswith("--")]
    if len(args) != 2:
        print("Использование: python graph_draw.py <полный граф> <граф без разреза> [--out=cut.svg] [--no-open]",
              file=sys.stderr)
        return 1

    file1, file2 = args
    out_path = next((a.split("=", 1)[1] for a in sys.argv[1:] if a.startswith("--out=")), "cut.svg")
    no_open = "--no-open" in sys.argv[1:]

    edges1 = load_edges(file1)
    edges2 = load_edges(file2)
    if not edges1 and not edges2:
        print("Оба графа пустые или нет подходящих строк", file=sys.stderr)
        return 1

    nodes = sorted({x for u, v, _ in edges1 + edges2 for x in (u, v)})
    whole = {(u, v) for u, v, _ in edges1}
    rest = {(u, v) for u, v, _ in edges2}
    cut = whole - rest
    cut_weight = sum(c for u, v, c in edges1 if (u, v) in cut)

    side = {v: 0 for v in nodes}
    neighbour = {}
    for a, b, _ in edges2:
        neighbour.setdefault(a, []).append(b)
        neighbour.setdefault(b, []).append(a)
    palette = ["#dfeeff", "#ffe2cc", "#e2f5da", "#f3ddf1"]
    group = 0
    for start in nodes:
        if side[start] != 0:
            continue
        group += 1
        side[start] = group
        stack = [start]
        while stack:
            x = stack.pop()
            for y in neighbour.get(x, []):
                if side[y] == 0:
                    side[y] = group
                    stack.append(y)
    node_fill = {v: palette[(side[v] - 1) % len(palette)] for v in nodes}

    tiny = len(nodes) > 40
    iterations = 200 if len(nodes) > 60 else 450
    pos = layout(nodes, edges1 + edges2, iterations)

    body = ['<svg xmlns="http://www.w3.org/2000/svg" width="{}" height="{}" viewBox="0 0 {} {}">'
            .format(2 * WIDTH + GAP, HEIGHT + 60, 2 * WIDTH + GAP, HEIGHT + 60),
            '<style>'
            '.title { font: 15px "Segoe UI", sans-serif; fill: #333; text-anchor: middle; }'
            '.label { font: 11px "Segoe UI", sans-serif; fill: #222; text-anchor: middle; }'
            '.cut { stroke: #d62728; stroke-dasharray: 7 4; }'
            '.note { font: 14px "Segoe UI", sans-serif; fill: #444; }'
            'circle { stroke: #555; stroke-width: 0.8; }'
            '</style>',
            '<rect width="100%" height="100%" fill="white"/>'
            ]
    body += panel(pos, nodes, edges1, 0, os.path.basename(file1) + ": весь граф",
                  node_fill, "#7f8b99", cut, tiny)
    body += panel(pos, nodes, edges2, WIDTH + GAP, os.path.basename(file2) + ": без рёбер разреза",
                  node_fill, "#b98a68", set(), tiny)
    body.append('<text class="note" x="{}" y="{}">Красный пунктир — рёбра минимального разреза: '
                'суммарный вес {}, различных пар {}; цвет вершин — две стороны разреза</text>'
                .format((2 * WIDTH + GAP) / 2, HEIGHT + 38, cut_weight, len(cut)))
    body.append("</svg>")

    with open(out_path, "w", encoding="utf-8") as f:
        f.write("\n".join(body))

    print("сохранено:", os.path.abspath(out_path))
    if not no_open:
        webbrowser.open("file:///" + os.path.abspath(out_path).replace("\\", "/"))
    return 0


if __name__ == "__main__":
    sys.exit(main())
