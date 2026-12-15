import os
import random
import re
import subprocess
import sys
import tempfile

root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
exe = os.path.join(root, "build", "karger.exe")
if len(sys.argv) > 1:
    exe = sys.argv[1]

TRIALS = 300


def write_graph(path, n, edges, one_direction=False):
    lines = [[i, []] for i in range(n)]
    for a, b, c in edges:
        lines[a][1].extend([b] * c)
        if not one_direction:
            lines[b][1].extend([a] * c)
    with open(path, "w", encoding="utf-8") as f:
        for v, nb in lines:
            f.write("{} | {}\n".format(v, " ".join(map(str, nb))))


def read_graph(path):
    edges = []
    seen = {}
    for line in open(path, encoding="utf-8"):
        if "|" not in line:
            continue
        left, right = line.split("|", 1)
        u = int(left.strip())
        for token in right.split():
            v = int(token)
            if v <= u:
                continue
            key = (u, v)
            seen[key] = seen.get(key, 0) + 1
    for (u, v), c in seen.items():
        edges.append((u, v, c))
    return edges


def brute_cut(n, edges, s=None, t=None):
    best = None
    for mask in range(1, (1 << n) - 1):
        if s is not None:
            if not ((mask >> s) & 1) or ((mask >> t) & 1):
                continue
        total = 0
        for a, b, c in edges:
            if ((mask >> a) & 1) != ((mask >> b) & 1):
                total += c
        if best is None or total < best:
            best = total
    return best


def run(path, extra=None, trials=TRIALS):
    args = [exe, path, "--seed", "7", "--quiet"]
    if trials is not None:
        args.extend(["--trials", str(trials)])
    if extra:
        args.extend(extra)
    res = subprocess.run(args, capture_output=True, text=True)
    if res.returncode != 0:
        raise RuntimeError(res.stderr.strip() or "код возврата " + str(res.returncode))
    out = res.stdout
    cut = int(re.search(r"разрез(?: \(s=\d+, t=\d+\))?: (\d+)", out).group(1))
    total = int(re.search(r"рёбер с кратностями: (\d+)", out).group(1)) if "рёбер" in out else None
    trials = int(re.search(r"прогонов: (\d+)", out).group(1)) if "прогонов" in out else 1
    return cut, total, trials


def connected(n, edges):
    adj = {i: [] for i in range(n)}
    for a, b, _ in edges:
        adj[a].append(b)
        adj[b].append(a)
    seen = {0}
    stack = [0]
    while stack:
        x = stack.pop()
        for y in adj[x]:
            if y not in seen:
                seen.add(y)
                stack.append(y)
    return len(seen) == n


def random_graph(rng, n, extra_edges):
    edges = []
    for v in range(1, n):
        edges.append((rng.randrange(v), v, rng.randint(1, 3)))
    for _ in range(extra_edges):
        a = rng.randrange(n)
        b = rng.randrange(n)
        if a != b:
            edges.append((min(a, b), max(a, b), rng.randint(1, 3)))
    merged = {}
    for a, b, c in edges:
        key = (min(a, b), max(a, b))
        merged[key] = merged.get(key, 0) + c
    return [(a, b, c) for (a, b), c in merged.items()]


def cases():
    yield "цикл C5", 5, [(i, (i + 1) % 5, 1) for i in range(5)]
    yield "цикл C9", 9, [(i, (i + 1) % 9, 1) for i in range(9)]
    yield "путь P6", 6, [(i, i + 1, 1) for i in range(5)]
    yield "K6", 6, [(i, j, 1) for i in range(6) for j in range(i + 1, 6)]
    yield "K3,3", 6, [(i, 3 + j, 1) for i in range(3) for j in range(3)]
    yield "треугольники через мост", 6, [
        (0, 1, 1), (1, 2, 1), (0, 2, 1),
        (3, 4, 1), (4, 5, 1), (3, 5, 1),
        (2, 3, 1),
    ]
    yield "треугольник с кратностями", 3, [(0, 1, 2), (1, 2, 2), (0, 2, 2)]
    yield "две вершины, 5 рёбер", 2, [(0, 1, 5)]
    yield "петерсен", 10, [
        (0, 1, 1), (1, 2, 1), (2, 3, 1), (3, 4, 1), (4, 0, 1),
        (0, 5, 1), (1, 6, 1), (2, 7, 1), (3, 8, 1), (4, 9, 1),
        (5, 7, 1), (7, 9, 1), (9, 6, 1), (6, 8, 1), (8, 5, 1),
    ]
    yield "звезда K1,7", 8, [(0, i, 1) for i in range(1, 8)]
    yield "взвешенный цикл", 6, [
        (0, 1, 3), (1, 2, 1), (2, 3, 3), (3, 4, 1), (4, 5, 3), (5, 0, 1),
    ]


def main():
    rng = random.Random(2026)
    todo = list(cases())
    for _ in range(12):
        n = rng.randint(4, 10)
        todo.append(("случайный граф n=" + str(n), n, random_graph(rng, n, rng.randint(2, 8))))
    for _ in range(4):
        n = rng.randint(11, 13)
        todo.append(("случайный граф n=" + str(n), n, random_graph(rng, n, rng.randint(3, 10))))

    tmp = tempfile.mkdtemp(prefix="karger_test_")
    path = os.path.join(tmp, "graph.txt")
    failed = 0
    checks = 0

    for name, n, edges in todo:
        edges = [(min(a, b), max(a, b), c) for a, b, c in edges]
        merged = {}
        for a, b, c in edges:
            key = (a, b)
            merged[key] = merged.get(key, 0) + c
        edges = [(a, b, c) for (a, b), c in merged.items()]

        expected = brute_cut(n, edges)

        for mode in ("симметричный", "односторонний"):
            write_graph(path, n, edges, one_direction=(mode == "односторонний"))
            got, total, _ = run(path)
            ok = got == expected
            failed += 0 if ok else 1
            checks += 1
            print("{:5} {:28} {:<14} {:11} ожидалось {:3} получено {:3}  рёбер {}".format(
                "ok" if ok else "FAIL", name, mode, "штейн", expected, got, total))

        write_graph(path, n, edges)
        for method in ("basic", "stoer"):
            got, _, _ = run(path, ["--method=" + method])
            ok = got == expected
            failed += 0 if ok else 1
            checks += 1
            print("{:5} {:28} {:<14} {:11} ожидалось {:3} получено {:3}".format(
                "ok" if ok else "FAIL", name, "симметричный", method, expected, got))

        pairs = [(0, n - 1)]
        if n > 4:
            pairs.append((rng.randrange(n), rng.randrange(n)))
        for s, t in pairs:
            if s == t:
                continue
            want = brute_cut(n, edges, s, t)
            for method in ("stein", "basic"):
                got, _, _ = run(path, ["--method=" + method, "--s=" + str(s), "--t=" + str(t)])
                ok = got == want
                failed += 0 if ok else 1
                checks += 1
                print("{:5} {:28} {:<14} {:11} ожидалось {:3} получено {:3}  s={} t={}".format(
                    "ok" if ok else "FAIL", name, method, "s-t", want, got, s, t))

    name, n, edges = "все разрезы + gui", 8, random_graph(rng, 8, 6)
    write_graph(path, n, edges)
    expected = brute_cut(n, edges)
    dump_dir = os.path.join(tmp, "dump")
    got, _, _ = run(path, ["--dump", "--out=" + dump_dir])
    full = read_graph(os.path.join(dump_dir, "gui1"))
    cut = read_graph(os.path.join(dump_dir, "gui2"))
    full_map = {(a, b): c for a, b, c in full}
    cut_map = {(a, b): c for a, b, c in cut}
    removed = sum(full_map.get(e, 0) - cut_map.get(e, 0) for e in full_map)
    ok = got == expected and removed == got and connected(n, cut) is False
    failed += 0 if ok else 1
    checks += 1
    print("{:5} {:28} {:<14} ожидалось {:3} получено {:3}  вырезано {}".format(
        "ok" if ok else "FAIL", name, "gui1/gui2", expected, got, removed))

    name, n, edges = "повторяемость", 12, random_graph(rng, 12, 8)
    write_graph(path, n, edges)
    answers = set()
    for threads in ("1", "2", "4", "8"):
        got, _, _ = run(path, ["--threads=" + threads])
        answers.add(got)
    ok = len(answers) == 1
    failed += 0 if ok else 1
    checks += 1
    print("{:5} {:28} {:<14} ожидалось {:3} получено {}".format(
        "ok" if ok else "FAIL", name, "потоки 1..8", "одно", sorted(answers)))

    name, n, edges = "выигрыш штейна", 14, random_graph(rng, 14, 10)
    write_graph(path, n, edges)
    st = run(path, trials=None)[2]
    bs = run(path, trials=None, extra=["--method=basic"])[2]
    ok = st < bs
    failed += 0 if ok else 1
    checks += 1
    print("{:5} {:28} {:<14} штейн {:4}, каргер {:5}".format(
        "ok" if ok else "FAIL", name, "прогонов", st, bs))

    print()
    print("провалено:", failed, "из", checks)
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
