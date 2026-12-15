#pragma once

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <numeric>
#include <random>
#include <string>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

using Adjacency = std::vector<std::vector<int>>;

inline std::filesystem::path path_of(const std::string& text) {
    return std::filesystem::u8path(text);
}

// Аргументы командной строки Windows приходят в ANSI-кодировке,
// а весь остальной текст в программе — в UTF-8.
inline std::string to_utf8(const std::string& text) {
#ifdef _WIN32
    if (text.empty()) return text;

    const int wide_size = MultiByteToWideChar(CP_ACP, 0, text.c_str(), -1, nullptr, 0);
    if (wide_size <= 0) return text;
    std::wstring wide(wide_size, L'\0');
    MultiByteToWideChar(CP_ACP, 0, text.c_str(), -1, wide.data(), wide_size);

    const int utf8_size = WideCharToMultiByte(CP_UTF8, 0, wide.c_str(), -1, nullptr, 0, nullptr, nullptr);
    if (utf8_size <= 1) return text;
    std::string result(utf8_size - 1, '\0');
    WideCharToMultiByte(CP_UTF8, 0, wide.c_str(), -1, result.data(), utf8_size, nullptr, nullptr);
    return result;
#else
    return text;
#endif
}

inline std::uint64_t random_seed() {
    const auto now = std::chrono::steady_clock::now().time_since_epoch().count();
    return std::random_device{}() ^ static_cast<std::uint64_t>(now);
}

// G(n, p): между каждой парой вершин ребро с вероятностью p.
inline Adjacency generate_graph(int n, double p, std::uint64_t seed = 0) {
    Adjacency adj(n < 0 ? 0 : n);
    if (adj.empty()) {
        return adj;
    }
    if (seed == 0) {
        seed = random_seed();
    }

    std::mt19937_64 rng(seed);
    std::bernoulli_distribution coin(p <= 0.0 ? 0.0 : (p >= 1.0 ? 1.0 : p));

    for (int i = 0; i < n; ++i) {
        for (int j = i + 1; j < n; ++j) {
            if (!coin(rng)) {
                continue;
            }
            adj[i].push_back(j);
            adj[j].push_back(i);
        }
    }
    return adj;
}

// Достраивает случайный путь, чтобы граф заведомо был связным.
inline void make_connected(Adjacency& adj, std::uint64_t seed = 0) {
    const int n = static_cast<int>(adj.size());
    if (n < 2) {
        return;
    }
    if (seed == 0) {
        seed = random_seed();
    }
    std::mt19937_64 rng(seed);

    std::vector<int> order(n);
    std::iota(order.begin(), order.end(), 0);
    std::shuffle(order.begin(), order.end(), rng);

    for (int i = 0; i + 1 < n; ++i) {
        const int u = order[i];
        const int v = order[i + 1];
        if (std::find(adj[u].begin(), adj[u].end(), v) != adj[u].end()) {
            continue;
        }
        adj[u].push_back(v);
        adj[v].push_back(u);
    }
}

inline int count_edges(const Adjacency& adj) {
    int total = 0;
    for (const auto& neighbours : adj) {
        total += static_cast<int>(neighbours.size());
    }
    return total / 2;
}

// Пишет граф в формате «u | v1 v2 ...», который читает karger.
inline bool write_graph(const std::string& path, const Adjacency& adj) {
    std::ofstream file(std::filesystem::u8path(path));
    if (!file) {
        return false;
    }
    for (int i = 0; i < static_cast<int>(adj.size()); ++i) {
        file << i << " |";
        for (int v : adj[i]) {
            file << ' ' << v;
        }
        file << '\n';
    }
    return true;
}

// Спрашивает у пользователя параметры; пустой ввод оставляет значение по умолчанию.
int ask_vertices(int fallback);
double ask_probability(double fallback);
