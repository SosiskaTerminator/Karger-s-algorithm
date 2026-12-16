#include "graph_make.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <limits>
#include <map>
#include <mutex>
#include <numeric>
#include <random>
#include <sstream>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace {

using Matrix = std::vector<std::vector<int>>;

// На графах такого размера листовой перебор в рекурсии Штейна дешёвый,
// а сам перебор точный, поэтому вероятность успеха на листе равна 1.
constexpr int kLeaf = 4;

// У Шторера–Вагнера сложность O(n^3), больше не имеет смысла ждать.
constexpr int kStoerLimit = 1200;

constexpr long long kMemoryBudget = 512LL << 20;

enum class Method { basic, stein, stoer };

struct Options {
    std::string input = "in";
    std::string dump_dir = "gui";
    double delta = 0.05;      // допустимая вероятность не найти минимум
    long long trials = 0;     // 0 — посчитать по delta и размеру графа
    std::uint64_t seed = 0;   // 0 — взять случайный
    unsigned threads = 0;     // 0 — по числу ядер
    int s = -1;               // s >= 0 и t >= 0 — ищем разрез между s и t
    int t = -1;
    Method method = Method::stein;
    bool dump = false;
    bool quiet = false;
    bool ui = false;
    bool has_input = false;
};

const char* method_title(Method method) {
    if (method == Method::basic) return "классический Каргер";
    if (method == Method::stein) return "Каргер–Штейн";
    return "Шторер–Вагнер";
}

void usage() {
    std::cout <<
        "Использование: karger [файл] [флаги]\n"
        "\n"
        "Без файла открывается меню, по нему можно всё сделать мышкой в цифрах.\n"
        "Файл — список смежности в формате «u | v1 v2 ...» (как в in).\n"
        "\n"
        "Флаги:\n"
        "  --s=N --t=N   искать минимальный разрез между вершинами N и M\n"
        "  --method=X    stein (по умолчанию), basic или stoer\n"
        "  --delta=X     допустимая вероятность ошибки, по умолчанию 0.05\n"
        "  --trials=N    явное число независимых прогонов\n"
        "  --seed=N      зерно генератора (для воспроизводимости)\n"
        "  --threads=N   число потоков\n"
        "  --dump        записать gui/gui1 (граф) и gui/gui2 (без рёбер разреза)\n"
        "  --out=DIR     каталог для --dump, по умолчанию gui\n"
        "  --quiet       не печатать прогресс\n"
        "  --ui          открыть меню\n"
        "  -h, --help    эта справка\n"
        "\n"
        "Примеры:\n"
        "  karger in                          глобальный разрез, Каргер–Штейн\n"
        "  karger in --s=0 --t=7              разрез между вершинами 0 и 7\n"
        "  karger in --method=stoer           точный детерминированный ответ\n"
        "  karger in --method=basic           исходный алгоритм Каргера\n";
}

[[noreturn]] void die(const std::string& message) {
    std::cerr << "Ошибка: " << message << '\n';
    std::exit(1);
}

Options parse_args(const std::vector<std::string>& args) {
    Options options;
    for (std::size_t i = 1; i < args.size(); ++i) {
        const std::string arg = args[i];
        std::string value;

        const auto take = [&](const std::string& name) {
            if (arg == name) {
                if (i + 1 >= args.size()) die("флагу " + name + " нужно значение");
                value = args[++i];
                return true;
            }
            const std::string prefix = name + "=";
            if (arg.rfind(prefix, 0) == 0) {
                value = arg.substr(prefix.size());
                return true;
            }
            return false;
        };

        const auto number = [&](const std::string& name) {
            try {
                return std::stoll(value);
            } catch (const std::exception&) {
                die("флаг " + name + " ждёт число, получено «" + value + "»");
            }
            return 0LL;
        };

        const auto real = [&](const std::string& name) {
            try {
                return std::stod(value);
            } catch (const std::exception&) {
                die("флаг " + name + " ждёт число, получено «" + value + "»");
            }
            return 0.0;
        };

        if (arg == "-h" || arg == "--help") {
            usage();
            std::exit(0);
        } else if (take("--delta")) {
            options.delta = real("--delta");
        } else if (take("--trials")) {
            options.trials = number("--trials");
        } else if (take("--seed")) {
            options.seed = static_cast<std::uint64_t>(number("--seed"));
        } else if (take("--threads")) {
            options.threads = static_cast<unsigned>(number("--threads"));
        } else if (take("--s")) {
            options.s = static_cast<int>(number("--s"));
        } else if (take("--t")) {
            options.t = static_cast<int>(number("--t"));
        } else if (take("--method")) {
            if (value == "basic") {
                options.method = Method::basic;
            } else if (value == "stein") {
                options.method = Method::stein;
            } else if (value == "stoer") {
                options.method = Method::stoer;
            } else {
                die("неизвестный метод " + value + ", есть basic, stein и stoer");
            }
        } else if (take("--out")) {
            options.dump_dir = value;
        } else if (arg == "--dump") {
            options.dump = true;
        } else if (arg == "--quiet") {
            options.quiet = true;
        } else if (arg == "--ui") {
            options.ui = true;
        } else if (!arg.empty() && arg[0] == '-') {
            die("неизвестный флаг " + arg + " (см. --help)");
        } else {
            options.input = arg;
            options.has_input = true;
        }
    }
    return options;
}

class Graph {
public:
    explicit Graph(int n = 0) : weights_(n, std::vector<int>(n, 0)) {}

    int size() const { return static_cast<int>(weights_.size()); }

    const Matrix& matrix() const { return weights_; }

    long long total_weight() const {
        long long sum = 0;
        for (const auto& row : weights_) {
            sum += std::accumulate(row.begin(), row.end(), 0LL);
        }
        return sum / 2;
    }

    // Каждая пара вершин может встречаться в файле дважды (u|v и v|u).
    // Берём максимум из двух направлений: так сохраняются кратности,
    // а файл, где ребро указано только один раз, читается корректно.
    static Graph read(std::istream& in) {
        std::map<std::pair<int, int>, int> counts;
        std::vector<bool> described;
        int max_vertex = -1;
        std::string line;

        while (std::getline(in, line)) {
            const auto sep = line.find('|');
            if (sep == std::string::npos) continue;

            std::istringstream left(line.substr(0, sep));
            int u = 0;
            if (!(left >> u)) continue;
            if (u < 0) die("отрицательный номер вершины: " + std::to_string(u));

            max_vertex = std::max(max_vertex, u);
            if (static_cast<int>(described.size()) <= u) described.resize(u + 1, false);
            described[u] = true;

            std::istringstream right(line.substr(sep + 1));
            int v = 0;
            while (right >> v) {
                if (v < 0) die("отрицательный номер вершины: " + std::to_string(v));
                max_vertex = std::max(max_vertex, v);
                if (v != u) counts[{u, v}] += 1;
            }
        }

        Graph graph(max_vertex + 1);
        for (const auto& [edge, count] : counts) {
            const auto [u, v] = edge;
            const auto reverse = counts.find({v, u});
            const int weight = reverse == counts.end() ? count : std::max(count, reverse->second);
            graph.weights_[u][v] = weight;
            graph.weights_[v][u] = weight;
        }

        for (int v = 0; v <= max_vertex; ++v) {
            if (v >= static_cast<int>(described.size()) || !described[v]) {
                std::cerr << "Предупреждение: вершина " << v
                          << " не описана в файле и считается изолированной\n";
            }
        }

        return graph;
    }

    void write(std::ostream& out, const std::vector<char>* cut_side = nullptr) const {
        const int n = size();
        for (int i = 0; i < n; ++i) {
            out << i << " | ";
            for (int j = 0; j < n; ++j) {
                if (cut_side && (*cut_side)[i] != (*cut_side)[j]) continue;
                for (int k = 0; k < weights_[i][j]; ++k) out << j << ' ';
            }
            out << '\n';
        }
    }

private:
    Matrix weights_;
};

struct Cut {
    int value = std::numeric_limits<int>::max();
    std::vector<char> side;
};

// Рабочая копия графа на время одного стягивания. В матрице только живые
// супервершины: при рекурсии она сжимается, иначе копии на каждом узле стоят O(n^2).
// up[g] — индекс группы g в прежней (несжатой) нумерации, по этой цепочке
// результат на листе поднимается обратно до исходных вершин.
struct State {
    Matrix w;
    std::vector<long long> degree;
    std::vector<char> alive;
    std::vector<int> dead_to;
    std::vector<int> up;
    int count = 0;
    long long total = 0;
    int s_node = -1;
    int t_node = -1;

    State(const Matrix& source, int s, int t) : w(source) {
        const int n = static_cast<int>(w.size());
        degree.assign(n, 0);
        alive.assign(n, 1);
        dead_to.assign(n, -1);
        count = n;
        s_node = s;
        t_node = t;

        long long sum = 0;
        for (int i = 0; i < n; ++i) {
            degree[i] = std::accumulate(w[i].begin(), w[i].end(), 0LL);
            sum += degree[i];
        }
        total = sum / 2;
    }
};

// Вершина берётся с вероятностью, пропорциональной степени, ребро — пропорционально
// весу. Итог: каждое ребро (с учётом кратности) равновероятно. В режиме s-t вес
// между s_node и t_node исключается, поэтому этот разрез стянуть невозможно.
bool pick_edge(State& state, std::mt19937_64& rng, int& a, int& b) {
    const int n = static_cast<int>(state.w.size());
    const bool between = state.s_node >= 0 && state.t_node >= 0;
    const long long blocked = between ? state.w[state.s_node][state.t_node] : 0;
    const long long sum = 2 * state.total - 2 * blocked;
    if (sum <= 0) return false;

    long long pick = std::uniform_int_distribution<long long>(1, sum)(rng);
    long long acc = 0;
    int u = -1;
    for (int x = 0; x < n; ++x) {
        if (!state.alive[x]) continue;
        const long long share = state.degree[x]
            - (between && (x == state.s_node || x == state.t_node) ? blocked : 0);
        acc += share;
        if (pick <= acc) { u = x; break; }
    }
    if (u < 0) return false;

    const long long share_u = state.degree[u]
        - (between && (u == state.s_node || u == state.t_node) ? blocked : 0);
    long long pick_neighbour = std::uniform_int_distribution<long long>(1, share_u)(rng);
    acc = 0;
    int v = -1;
    for (int x = 0; x < n; ++x) {
        if (x == u || !state.alive[x]) continue;
        const bool forbidden = between
            && ((u == state.s_node && x == state.t_node) || (u == state.t_node && x == state.s_node));
        if (forbidden || state.w[u][x] == 0) continue;
        acc += state.w[u][x];
        if (pick_neighbour <= acc) { v = x; break; }
    }
    if (v < 0) return false;

    a = u;
    b = v;
    return true;
}

void merge_into(State& state, int a, int b) {
    const int n = static_cast<int>(state.w.size());
    state.total -= state.w[a][b];

    for (int x = 0; x < n; ++x) {
        if (x == a || x == b || state.w[b][x] == 0) continue;
        state.w[a][x] += state.w[b][x];
        state.w[x][a] = state.w[a][x];
    }

    state.w[a][b] = 0;
    state.w[b][a] = 0;
    for (int x = 0; x < n; ++x) {
        state.w[b][x] = 0;
        state.w[x][b] = 0;
    }

    state.degree[b] = 0;
    state.degree[a] = 0;
    for (int x = 0; x < n; ++x) state.degree[a] += state.w[a][x];

    state.alive[b] = 0;
    state.dead_to[b] = a;
    if (state.s_node == b) state.s_node = a;
    if (state.t_node == b) state.t_node = a;
    --state.count;
}

void compact(State& state) {
    const int m = static_cast<int>(state.w.size());
    std::vector<int> keep;
    keep.reserve(state.count);
    for (int g = 0; g < m; ++g) {
        if (state.alive[g]) keep.push_back(g);
    }
    const int k = static_cast<int>(keep.size());

    if (k == m) {
        state.up.resize(m);
        std::iota(state.up.begin(), state.up.end(), 0);
        return;
    }

    std::vector<int> position(m, -1);
    for (int i = 0; i < k; ++i) position[keep[i]] = i;

    state.up.assign(m, 0);
    for (int g = 0; g < m; ++g) {
        int x = g;
        while (position[x] < 0) x = state.dead_to[x];
        state.up[g] = position[x];
    }

    Matrix fresh(k, std::vector<int>(k, 0));
    for (int i = 0; i < k; ++i) {
        for (int j = 0; j < k; ++j) {
            fresh[i][j] = state.w[keep[i]][keep[j]];
        }
    }

    state.w = std::move(fresh);
    state.degree.assign(k, 0);
    for (int i = 0; i < k; ++i) {
        for (int j = 0; j < k; ++j) state.degree[i] += state.w[i][j];
    }
    state.alive.assign(k, 1);
    state.dead_to.assign(k, -1);
    if (state.s_node >= 0) state.s_node = position[state.s_node];
    if (state.t_node >= 0) state.t_node = position[state.t_node];
    state.count = k;
}

void contract_to(State& state, int target, std::mt19937_64& rng) {
    while (state.count > target) {
        int a = -1;
        int b = -1;
        if (!pick_edge(state, rng, a, b)) break;
        merge_into(state, a, b);
    }
    compact(state);
}

// Сторона на листе записана в его собственной нумерации; up переводит её
// в нумерацию уровня выше.
void lift_side(std::vector<char>& side, const std::vector<int>& up) {
    std::vector<char> out(up.size(), 0);
    for (int g = 0; g < static_cast<int>(up.size()); ++g) {
        out[g] = side[up[g]];
    }
    side = std::move(out);
}

// Точный минимум на маленьком графе: перебираем все разрезы, 2^(k - 1) - 1 вариантов.
int leaf_cut(State& state, int& mask_out) {
    const int m = static_cast<int>(state.w.size());
    std::vector<int> verts;
    for (int g = 0; g < m; ++g) {
        if (state.alive[g]) verts.push_back(g);
    }

    const int k = static_cast<int>(verts.size());
    mask_out = 0;
    if (k < 2) return 0;

    const bool between = state.s_node >= 0 && state.t_node >= 0;
    const int s_bit = between
        ? static_cast<int>(std::find(verts.begin(), verts.end(), state.s_node) - verts.begin())
        : -1;
    const int t_bit = between
        ? static_cast<int>(std::find(verts.begin(), verts.end(), state.t_node) - verts.begin())
        : -1;

    int best = std::numeric_limits<int>::max();
    int best_mask = 1;
    const int limit = 1 << (k - 1) - 1;

    for (int mask = 1; mask < limit - 1; ++mask) {
        if (between && (((mask >> s_bit) & 1) == 0 || ((mask >> t_bit) & 1) == 1)) continue;

        int value = 0;
        for (int i = 0; i < k; ++i) {
            for (int j = i + 1; j < k; ++j) {
                if (((mask >> i) & 1) == ((mask >> j) & 1)) continue;
                value += state.w[verts[i]][verts[j]];
            }
        }
        if (value < best) {
            best = value;
            best_mask = mask;
        }
    }

    mask_out = best_mask;
    return best;
}

Cut finish(State& state) {
    const int original = static_cast<int>(state.up.size());
    const int m = static_cast<int>(state.w.size());
    Cut cut;
    cut.side.assign(original, 0);

    int a = -1;
    int b = -1;
    if (state.s_node >= 0 && state.t_node >= 0
        && state.alive[state.s_node] && state.alive[state.t_node]) {
        a = state.s_node;
        b = state.t_node;
    } else {
        for (int g = 0; g < m; ++g) {
            if (!state.alive[g]) continue;
            if (a < 0) a = g; else if (b < 0) b = g;
        }
    }

    if (a < 0 || b < 0) {
        cut.value = 0;
        return cut;
    }

    cut.value = state.w[a][b];
    for (int v = 0; v < original; ++v) {
        cut.side[v] = state.up[v] == a ? 1 : 0;
    }
    return cut;
}

Cut basic_trial(const Graph& graph, std::mt19937_64& rng, int s, int t) {
    State state(graph.matrix(), s, t);
    contract_to(state, 2, rng);
    return finish(state);
}

// Рекурсивное стягивание Каргера–Штейна: две независимые попытки с n до 1+n/sqrt(2)
// вершин. Вероятность успеха O(1/log n) вместо O(1/n^2) у простого алгоритма.
void stein_rec(State state, std::mt19937_64& rng, Cut& best, bool& improved) {
    // Если стягивание не уменьшает граф (1 + n/sqrt2 >= n при малых n),
    // рекурсия не сходится, поэтому такой узел тоже решаем точным перебором.
    const int target = static_cast<int>(std::ceil(1.0 + state.count / std::sqrt(2.0)));

    if (state.count <= kLeaf || target >= state.count) {
        int mask = 0;
        const int value = leaf_cut(state, mask);
        improved = value < best.value;
        if (improved) {
            best.value = value;
            best.side.assign(state.count, 0);
            for (int g = 0; g < state.count; ++g) {
                best.side[g] = static_cast<char>((mask >> g) & 1);
            }
        }
        return;
    }

    State left = state;
    contract_to(left, target, rng);
    const std::vector<int> left_up = left.up;
    bool left_improved = false;
    stein_rec(std::move(left), rng, best, left_improved);
    if (left_improved) lift_side(best.side, left_up);

    State right = std::move(state);
    contract_to(right, target, rng);
    const std::vector<int> right_up = right.up;
    bool right_improved = false;
    stein_rec(std::move(right), rng, best, right_improved);
    if (right_improved) lift_side(best.side, right_up);

    improved = left_improved || right_improved;
}

Cut stein_trial(const Graph& graph, std::mt19937_64& rng, int s, int t) {
    Cut best;
    bool improved = false;
    stein_rec(State(graph.matrix(), s, t), rng, best, improved);
    return best;
}

// Шторер–Вагнер: детерминированный точный минимум за O(n^3), случайности нет совсем.
Cut stoer_wagner(const Matrix& source) {
    const int n = static_cast<int>(source.size());
    Matrix w = source;
    std::vector<char> alive(n, 1);
    std::vector<std::vector<int>> group(n);
    for (int i = 0; i < n; ++i) group[i].push_back(i);

    Cut best;
    best.value = std::numeric_limits<int>::max();
    best.side.assign(n, 0);

    for (int phase = 0; phase + 1 < n; ++phase) {
        std::vector<long long> weight(n, 0);
        std::vector<char> added(n, 0);
        const int left = n - phase;
        int prev = -1;
        int last = -1;

        for (int step = 0; step < left; ++step) {
            int next = -1;
            for (int v = 0; v < n; ++v) {
                if (!alive[v] || added[v]) continue;
                if (next < 0 || weight[v] > weight[next]) next = v;
            }
            if (next < 0) break;

            if (step + 1 == left) {
                last = next;
                const int value = static_cast<int>(weight[last]);
                if (value < best.value) {
                    best.value = value;
                    std::vector<char> side(n, 0);
                    for (int v : group[last]) side[v] = 1;
                    best.side = side;
                }
                break;
            }

            added[next] = 1;
            prev = next;
            for (int v = 0; v < n; ++v) {
                if (alive[v] && !added[v]) weight[v] += w[next][v];
            }
        }

        if (last < 0 || prev < 0) break;

        for (int v = 0; v < n; ++v) {
            if (v == prev || v == last) continue;
            w[prev][v] += w[last][v];
            w[v][prev] = w[prev][v];
        }
        w[prev][last] = 0;
        w[last][prev] = 0;
        alive[last] = 0;
        group[prev].insert(group[prev].end(), group[last].begin(), group[last].end());
        group[last].clear();
    }

    if (best.value == std::numeric_limits<int>::max()) best.value = 0;
    return best;
}

// Нижняя оценка вероятности успеха одного прогона Штейна.
// На листе вероятность 1, дальше p(n) >= 1 - (1 - keep * p(t))^2,
// где keep = t(t-1)/(n(n-1)) — шанс, что стягивание до t не тронет минимум.
double stein_success_bound(int n) {
    std::vector<double> p(n + 1, 1.0);

    for (int i = kLeaf + 1; i <= n; ++i) {
        const int t = static_cast<int>(std::ceil(1.0 + i / std::sqrt(2.0)));
        // Стягивание до t не уменьшает граф — узел решается точным перебором.
        if (t >= i) {
            p[i] = 1.0;
            continue;
        }

        const double keep = static_cast<double>(t) * (t - 1)
            / (static_cast<double>(i) * (i - 1));
        const double q = std::min(1.0, keep) * p[t];
        p[i] = std::min(1.0, 1.0 - (1.0 - q) * (1.0 - q));
    }
    return p[n];
}

Cut run_trial(const Graph& graph, Method method, int s, int t, std::mt19937_64& rng) {
    if (method == Method::stein) return stein_trial(graph, rng, s, t);
    return basic_trial(graph, rng, s, t);
}

struct Outcome {
    Cut cut;
    long long trials = 1;
    unsigned threads = 1;
    double seconds = 0;
    std::uint64_t seed = 0;
};

// Сколько проб нужно по умолчанию. У Каргера–Штейна вероятность успеха
// заметно выше, поэтому проб на порядки меньше.
long long default_trials(Method method, int n, double delta) {
    const double success = method == Method::stein
        ? stein_success_bound(n)
        : 2.0 / (static_cast<double>(n) * (n - 1));
    const double needed = std::log(1.0 / delta) / success;
    if (!(needed < 4.0e9)) return -1;
    return static_cast<long long>(std::ceil(needed));
}

// Одна проба классического Каргера — O(n^2). Столько работы заведомо
// не осилить: лучше сказать об этом сразу, чем показывать прогресс сутки.
constexpr long long kBasicWorkLimit = 200'000'000'000LL;

bool basic_is_heavy(int n, double delta) {
    const long long planned = default_trials(Method::basic, n, delta);
    if (planned < 0) return true;
    return planned * static_cast<long long>(n) * n > kBasicWorkLimit;
}

Outcome solve(const Graph& graph, const Options& options) {
    Outcome outcome;
    const int n = graph.size();
    const int s = options.s;
    const int t = options.t;

    if (options.method == Method::stoer) {
        if (s >= 0) die("Шторер–Вагнер считает только глобальный разрез, для s-t возьми stein");
        if (n > kStoerLimit) {
            die("для Шторера–Вагнера нужно n <= " + std::to_string(kStoerLimit)
                + ", иначе бери stein");
        }
        const auto started = std::chrono::steady_clock::now();
        outcome.cut = stoer_wagner(graph.matrix());
        outcome.seconds = std::chrono::duration<double>(
            std::chrono::steady_clock::now() - started).count();
        return outcome;
    }

    const double delta = std::min(std::max(options.delta, 1e-12), 0.999);
    long long trials = options.trials;
    if (trials <= 0) {
        trials = default_trials(options.method, n, delta);
        if (trials < 0) die("слишком много прогонов, задайте --trials вручную");
    }
    if (trials < 1) trials = 1;

    if (options.method == Method::basic
        && trials * static_cast<long long>(n) * n > kBasicWorkLimit) {
        die("классическому Каргеру на этом графе нужно " + std::to_string(trials)
            + " проб, это слишком долго; возьмите --method=stein");
    }

    unsigned threads = options.threads;
    if (threads == 0) threads = std::max(1u, std::thread::hardware_concurrency());

    // Каждый поток держит свои копии матрицы n×n (у Штейна в рекурсии
    // их несколько), поэтому потоков не больше, чем позволяет бюджет памяти.
    const long long copy_bytes = static_cast<long long>(n) * n * sizeof(int);
    const long long memory_threads = std::max(1LL, kMemoryBudget / std::max(1LL, 4 * copy_bytes));
    threads = static_cast<unsigned>(std::max(1LL, std::min<long long>(threads, memory_threads)));
    threads = static_cast<unsigned>(std::max(1LL, std::min<long long>(threads, trials)));

    std::uint64_t base_seed = options.seed;
    if (base_seed == 0) {
        const auto now = std::chrono::steady_clock::now().time_since_epoch().count();
        base_seed = std::random_device{}() ^ static_cast<std::uint64_t>(now);
    }

    // Значение и сторона разреза должны меняться вместе: иначе поток,
    // нашедший разрез похуже, может перезаписать сторону лучшего разреза.
    struct Best {
        std::mutex mutex;
        int value = 0;
        std::vector<char> side;
    } best_guard;
    best_guard.value = static_cast<int>(graph.total_weight());

    std::atomic<int> best_hint{best_guard.value};  // только для прогресса
    std::atomic<long long> done{0};
    std::atomic<long long> next{0};
    std::atomic<bool> stop{false};
    const int floor_value = s >= 0 ? 0 : 1;

    std::vector<std::thread> workers;
    workers.reserve(threads);
    const auto started = std::chrono::steady_clock::now();

    for (unsigned index = 0; index < threads; ++index) {
        workers.emplace_back([&]() {
            while (!stop.load(std::memory_order_relaxed)) {
                const long long task = next.fetch_add(1, std::memory_order_relaxed);
                if (task >= trials) return;

                // Зерно зависит от номера прогона, а не от потока:
                // результат воспроизводится при любом числе потоков.
                std::seed_seq seq{
                    static_cast<std::uint32_t>(base_seed),
                    static_cast<std::uint32_t>(base_seed >> 32),
                    static_cast<std::uint32_t>(task),
                    static_cast<std::uint32_t>(static_cast<std::uint64_t>(task) >> 32)
                };
                std::mt19937_64 rng(seq);

                Cut found = run_trial(graph, options.method, s, t, rng);

                if (found.value < best_hint.load(std::memory_order_relaxed)) {
                    std::lock_guard<std::mutex> lock(best_guard.mutex);
                    if (found.value < best_guard.value) {
                        best_guard.value = found.value;
                        best_guard.side = std::move(found.side);
                        best_hint.store(found.value, std::memory_order_relaxed);
                        if (found.value <= floor_value) stop.store(true, std::memory_order_relaxed);
                    }
                }

                done.fetch_add(1, std::memory_order_relaxed);
            }
        });
    }

    long long printed = -1;
    while (!options.quiet && done.load() < trials && !stop.load()) {
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
        const long long finished = done.load();
        if (finished == printed) continue;
        printed = finished;

        const double elapsed = std::chrono::duration<double>(
            std::chrono::steady_clock::now() - started).count();
        const double rate = elapsed > 0 ? finished / elapsed : 0.0;
        const double eta = rate > 0 ? (trials - finished) / rate : 0.0;

        std::cout << '\r' << finished << "/" << trials
                  << " (" << std::fixed << std::setprecision(1)
                  << (100.0 * static_cast<double>(finished) / static_cast<double>(trials)) << "%)"
                  << " rate=" << std::setprecision(0) << rate << "/s"
                  << " ETA=" << std::setprecision(1) << eta << "s"
                  << " best=" << best_hint.load() << std::flush;
    }

    for (auto& worker : workers) worker.join();
    if (!options.quiet) std::cout << '\n';

    if (best_guard.side.empty()) {
        std::mt19937_64 rng(base_seed + 1);
        Cut cut = run_trial(graph, options.method, s, t, rng);
        best_guard.value = cut.value;
        best_guard.side = std::move(cut.side);
    }

    outcome.cut.value = best_guard.value;
    outcome.cut.side = std::move(best_guard.side);
    outcome.trials = trials;
    outcome.threads = threads;
    outcome.seed = base_seed;
    outcome.seconds = std::chrono::duration<double>(
        std::chrono::steady_clock::now() - started).count();
    return outcome;
}

bool dump_cut(const Graph& graph, const std::vector<char>& side, const std::string& dir) {
    std::error_code error;
    const std::filesystem::path folder = path_of(dir);
    std::filesystem::create_directories(folder, error);

    std::ofstream full(folder / "gui1");
    std::ofstream cut(folder / "gui2");
    if (!full || !cut) return false;

    graph.write(full);
    graph.write(cut, &side);
    return true;
}

void draw_cut() {
    int code = std::system("python gui\\graph_draw.py gui\\gui1 gui\\gui2");
    if (code != 0) code = std::system("py gui\\graph_draw.py gui\\gui1 gui\\gui2");
    if (code != 0) {
        std::cout << "Отрисовка не запустилась, запусти вручную: "
                     "python gui\\graph_draw.py gui\\gui1 gui\\gui2\n";
    }
}

void print_outcome(const Graph& graph, const Options& options, const Outcome& outcome) {
    std::cout << "Граф: " << options.input
              << " | вершин: " << graph.size()
              << " | рёбер с кратностями: " << graph.total_weight() << '\n';

    if (options.method == Method::stoer) {
        std::cout << "Метод: " << method_title(options.method) << " (без случайности)\n";
    } else {
        std::cout << "Метод: " << method_title(options.method)
                  << " | прогонов: " << outcome.trials
                  << " | потоков: " << outcome.threads
                  << " | seed: " << outcome.seed << '\n';
    }

    if (options.s >= 0) {
        std::cout << "Минимальный s-t разрез (s=" << options.s
                  << ", t=" << options.t << "): " << outcome.cut.value << '\n';
    } else {
        std::cout << "Минимальный разрез: " << outcome.cut.value << '\n';
    }

    std::cout << std::fixed << std::setprecision(3) << "Время: " << outcome.seconds << " с\n";
}

std::string trim(const std::string& text) {
    const auto first = text.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) return "";
    const auto last = text.find_last_not_of(" \t\r\n");
    return text.substr(first, last - first + 1);
}

bool parse_double(const std::string& text, double& value) {
    std::string copy = text;
    std::replace(copy.begin(), copy.end(), ',', '.');
    try {
        size_t used = 0;
        value = std::stod(copy, &used);
        return used == copy.size();
    } catch (const std::exception&) {
        return false;
    }
}

std::string read_line(const std::string& prompt) {
    std::cout << prompt << std::flush;
    std::string line;
    if (!std::getline(std::cin, line)) return "";
    return trim(line);
}

std::string ask_text(const std::string& prompt, const std::string& fallback) {
    const std::string line = read_line(
        fallback.empty() ? prompt + ": " : prompt + " [" + fallback + "]: ");
    return line.empty() ? fallback : line;
}

int ask_int(const std::string& prompt, int fallback, int lo, int hi) {
    while (true) {
        const std::string line = ask_text(prompt, std::to_string(fallback));
        double value = 0;
        if (parse_double(line, value) && value == static_cast<int>(value)
            && value >= lo && value <= hi) {
            return static_cast<int>(value);
        }
        std::cout << "Нужно целое от " << lo << " до " << hi << '\n';
        if (std::cin.eof()) return fallback;
    }
}

double ask_real(const std::string& prompt, double fallback, double lo, double hi) {
    while (true) {
        std::ostringstream text;
        text << fallback;
        const std::string line = ask_text(prompt, text.str());
        double value = 0;
        if (parse_double(line, value) && value >= lo && value <= hi) return value;
        std::cout << "Нужно число от " << lo << " до " << hi << '\n';
        if (std::cin.eof()) return fallback;
    }
}

bool ask_yes(const std::string& prompt) {
    return read_line(prompt + " (1 — да, Enter — нет): ") == "1";
}

std::string ask_file(const std::string& fallback) {
    while (true) {
        const std::string path = ask_text("Файл с графом", fallback);
        std::ifstream file(path_of(path));
        if (file) return path;
        std::cout << "Не открывается «" << path << "»\n";
        if (std::cin.eof()) return path;
    }
}

Method ask_method(bool between) {
    std::cout <<
        "  1 — Каргер–Штейн: рекурсивное стягивание, прогонов в сотни раз меньше\n"
        "  2 — классический Каргер: простой, но прогонов порядка n^2\n";
    if (!between) {
        std::cout << "  3 — Шторер–Вагнер: детерминированный и точный, только глобальный разрез\n";
    }

    while (true) {
        const int choice = ask_int("Метод", 1, 1, between ? 2 : 3);
        if (choice == 1) return Method::stein;
        if (choice == 2) return Method::basic;
        return Method::stoer;
    }
}

std::string default_file() {
    if (std::filesystem::exists(path_of("in"))) return "in";
    if (std::filesystem::exists(path_of("graph.txt"))) return "graph.txt";
    return "in";
}

void ui_search(bool between, const std::string& start_path) {
    Options options;
    options.input = ask_file(start_path);
    options.method = ask_method(between);
    options.quiet = true;

    std::ifstream file(path_of(options.input));
    const Graph graph = Graph::read(file);
    const int n = graph.size();
    std::cout << "Вершин: " << n << ", рёбер с кратностями: " << graph.total_weight() << '\n';
    if (n < 2) {
        std::cout << "Вершин меньше двух, любой разрез равен 0\n";
        return;
    }

    if (between) {
        options.s = ask_int("Вершина s", 0, 0, n - 1);
        options.t = ask_int("Вершина t", n - 1, 0, n - 1);
        while (options.t == options.s) {
            std::cout << "s и t должны различаться\n";
            options.t = ask_int("Вершина t", options.s == 0 ? 1 : 0, 0, n - 1);
        }
    }

    if (options.method == Method::stoer && n > kStoerLimit) {
        std::cout << "У Шторера–Вагнера n <= " << kStoerLimit
                  << ", переключаюсь на Каргера–Штейна\n";
        options.method = Method::stein;
    }

    if (options.method != Method::stoer) {
        options.delta = ask_real("Допустимая вероятность ошибки (0..1)", 0.05, 1e-9, 0.999);
        options.threads = static_cast<unsigned>(ask_int("Потоков (0 — все ядра)", 0, 0, 256));
    }

    if (options.method == Method::basic && basic_is_heavy(n, options.delta)) {
        std::cout << "Классическому Каргеру здесь нужно "
                  << default_trials(options.method, n, options.delta)
                  << " проб — это слишком долго, переключаюсь на Каргера–Штейна\n";
        options.method = Method::stein;
        options.trials = 0;
    }

    const Outcome outcome = solve(graph, options);
    print_outcome(graph, options, outcome);

    if (options.method != Method::stoer) {
        std::cout << "Вероятность ошибки не больше " << options.delta << '\n';
    }

    if (ask_yes("Сохранить картинку разреза?")) {
        if (!dump_cut(graph, outcome.cut.side, "gui")) {
            std::cout << "Не удалось записать gui\\gui1 и gui\\gui2\n";
        } else {
            draw_cut();
        }
    }
}

void ui_compare(const std::string& start_path) {
    Options base;
    base.input = ask_file(start_path);
    base.quiet = true;
    base.seed = static_cast<std::uint64_t>(ask_int("Зерно для всех методов", 7, 1, 2000000000));

    std::ifstream file(path_of(base.input));
    const Graph graph = Graph::read(file);
    const int n = graph.size();
    std::cout << "Вершин: " << n << ", рёбер с кратностями: " << graph.total_weight() << '\n';
    if (n < 2) {
        std::cout << "Вершин меньше двух, любой разрез равен 0\n";
        return;
    }
    base.delta = ask_real("Допустимая вероятность ошибки (0..1)", 0.05, 1e-9, 0.999);

    for (Method method : {Method::stein, Method::basic, Method::stoer}) {
        if (method == Method::stoer && n > kStoerLimit) {
            std::cout << method_title(method) << ": пропускаю, n > " << kStoerLimit << '\n';
            continue;
        }
        if (method == Method::basic && basic_is_heavy(n, base.delta)) {
            std::cout << method_title(method) << ": пропускаю, проб потребовалось бы "
                      << default_trials(method, n, base.delta) << " — это слишком долго\n";
            continue;
        }
        Options options = base;
        options.method = method;
        const Outcome outcome = solve(graph, options);

        std::cout << std::fixed << std::setprecision(3) << outcome.seconds << " с | "
                  << method_title(method) << ": ответ " << outcome.cut.value;
        if (method == Method::stoer) {
            std::cout << ", без случайности\n";
        } else {
            std::cout << ", прогонов " << outcome.trials
                      << ", потоков " << outcome.threads << '\n';
        }
    }
}

void ui_generate() {
    const int n = ask_int("Сколько вершин", 30, 1, 4000);
    const double p = ask_real("Вероятность ребра (0..1)", 0.3, 0.0, 1.0);
    const bool connect = ask_yes("Достроить путь, чтобы граф был связным?");

    std::uint64_t seed = 0;
    const std::string seed_text = ask_text("Зерно (Enter — случайное)", "");
    if (!seed_text.empty()) {
        try {
            seed = std::stoull(seed_text);
        } catch (const std::exception&) {
            std::cout << "Зерно не число, беру случайное\n";
        }
    }
    if (seed == 0) seed = random_seed();

    const std::string path = ask_text("Куда записать", "graph.txt");
    Adjacency adj = generate_graph(n, p, seed);
    if (connect) make_connected(adj, seed + 1);

    if (!write_graph(path, adj)) {
        std::cout << "Не удалось записать " << path << '\n';
        return;
    }
    std::cout << "Записано " << count_edges(adj) << " рёбер в " << path << ", seed " << seed << '\n';

    if (ask_yes("Посчитать разрез на этом графе?")) ui_search(false, path);
}

void ui_menu() {
    std::cout <<
        "\n=== Минимальный разрез: алгоритм Каргера ===\n"
        "  1 — глобальный минимальный разрез\n"
        "  2 — минимальный разрез между s и t\n"
        "  3 — сгенерировать случайный граф\n"
        "  4 — сравнить методы на одном графе\n"
        "  5 — справка по флагам\n"
        "  0 — выход\n";
}

int run_ui(const std::string& program) {
    std::error_code error;
    const std::filesystem::path exe = std::filesystem::absolute(path_of(program), error);
    if (!error) {
        std::filesystem::path dir = exe.parent_path();
        if (dir.filename() == "build") dir = dir.parent_path();
        if (std::filesystem::exists(dir / "gui")) {
            std::filesystem::current_path(dir, error);
            if (!error) std::cout << "Папка проекта: " << dir.string() << '\n';
        }
    }

    const std::string fallback = default_file();
    while (true) {
        ui_menu();
        const std::string choice = read_line("Пункт: ");
        if (std::cin.eof()) return 0;
        if (choice == "0") return 0;
        if (choice == "1") ui_search(false, fallback);
        else if (choice == "2") ui_search(true, fallback);
        else if (choice == "3") ui_generate();
        else if (choice == "4") ui_compare(fallback);
        else if (choice == "5") usage();
        else if (!choice.empty()) std::cout << "Нет такого пункта\n";
    }
}

}  // namespace

int main(int argc, char** argv) {
#ifdef _WIN32
    // Консоль по умолчанию не в UTF-8, и русский текст превращается в «Р“СЂР°С„».
    SetConsoleOutputCP(CP_UTF8);
    SetConsoleCP(CP_UTF8);
#endif

    std::vector<std::string> args;
    args.reserve(static_cast<std::size_t>(argc));
    for (int i = 0; i < argc; ++i) args.push_back(to_utf8(argv[i]));

    const Options options = parse_args(args);

    if (options.ui || !options.has_input) {
        return run_ui(args[0]);
    }

    std::ifstream file(path_of(options.input));
    if (!file) die("не удалось открыть файл " + options.input);

    const Graph graph = Graph::read(file);
    const int n = graph.size();

    if (n < 2) {
        std::cout << "Вершин меньше двух, минимальный разрез: 0\n";
        return 0;
    }
    if (n > 4000) {
        die("матричная версия рассчитана на n <= 4000 (сейчас " + std::to_string(n) + ")");
    }

    if ((options.s >= 0) != (options.t >= 0)) {
        die("нужно указать и --s, и --t");
    }
    if (options.s >= 0) {
        if (options.s == options.t) die("s и t должны различаться");
        if (options.s >= n || options.t >= n) {
            die("s и t должны быть меньше числа вершин (" + std::to_string(n) + ")");
        }
    }

    const Outcome outcome = solve(graph, options);
    print_outcome(graph, options, outcome);

    if (options.dump && !dump_cut(graph, outcome.cut.side, options.dump_dir)) {
        die("не удалось записать файлы в " + options.dump_dir);
    }

    return 0;
}
