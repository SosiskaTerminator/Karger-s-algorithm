#include "graph_make.h"

#include <algorithm>
#include <exception>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

using namespace std;

namespace {

double read_number(const string& line, bool& ok) {
    string text = line;
    replace(text.begin(), text.end(), ',', '.');
    try {
        size_t used = 0;
        const double value = stod(text, &used);
        ok = used == text.size();
        return value;
    } catch (const exception&) {
        ok = false;
        return 0.0;
    }
}

string trim(const string& text) {
    const auto first = text.find_first_not_of(" \t\r\n");
    if (first == string::npos) {
        return "";
    }
    const auto last = text.find_last_not_of(" \t\r\n");
    return text.substr(first, last - first + 1);
}

}

int ask_vertices(int fallback) {
    cout << "Сколько вершин? [" << fallback << "]: " << flush;

    string line;
    while (getline(cin, line)) {
        line = trim(line);
        if (line.empty()) {
            return fallback;
        }
        bool ok = false;
        const double value = read_number(line, ok);
        const int n = static_cast<int>(value);
        if (ok && n >= 1 && n <= 4000 && value == n) {
            return n;
        }
        cout << "Нужно целое от 1 до 4000, ещё раз: " << flush;
    }
    return fallback;
}

double ask_probability(double fallback) {
    cout << "Вероятность ребра (0..1) [" << fallback << "]: " << flush;

    string line;
    while (getline(cin, line)) {
        line = trim(line);
        if (line.empty()) {
            return fallback;
        }
        bool ok = false;
        const double value = read_number(line, ok);
        if (ok && value >= 0.0 && value <= 1.0) {
            return value;
        }
        cout << "Нужно число от 0 до 1, ещё раз: " << flush;
    }
    return fallback;
}

int main(int argc, char** argv) {
#ifdef _WIN32
    SetConsoleOutputCP(CP_UTF8);
    SetConsoleCP(CP_UTF8);
#endif

    string out = "graph.txt";
    uint64_t seed = 0;
    bool connect_flag = false;
    bool quiet = false;
    vector<string> positional;

    vector<string> args;
    args.reserve(argc > 0 ? static_cast<size_t>(argc - 1) : 0);
    for (int i = 1; i < argc; ++i) args.push_back(to_utf8(argv[i]));

    for (const string& arg : args) {
        if (arg == "-h" || arg == "--help") {
            cout << "Использование: graph_make [вершин] [вероятность] [флаги]\n\n"
                    "  graph_make 200 0.1        случайный граф на 200 вершин\n"
                    "  graph_make                спросит параметры\n\n"
                    "Флаги:\n"
                    "  --out=FILE    куда писать, по умолчанию graph.txt\n"
                    "  --seed=N      зерно генератора, 0 — случайное\n"
                    "  --connect     достроить путь, чтобы граф был связным\n"
                    "  --quiet       не печатать сводку\n";
            return 0;
        }

        if (arg.rfind("--out=", 0) == 0) {
            out = arg.substr(6);
        } else if (arg.rfind("--seed=", 0) == 0) {
            try {
                seed = stoull(arg.substr(7));
            } catch (const exception&) {
                cerr << "Флаг --seed ждёт число, получено «" << arg.substr(7) << "»\n";
                return 1;
            }
        } else if (arg == "--connect") {
            connect_flag = true;
        } else if (arg == "--quiet") {
            quiet = true;
        } else if (!arg.empty() && arg[0] == '-') {
            cerr << "Неизвестный флаг " << arg << " (см. --help)\n";
            return 1;
        } else {
            positional.push_back(arg);
        }
    }

    int n = 100;
    double p = 0.1;
    bool have_n = false;
    bool have_p = false;

    if (positional.size() > 0) {
        bool ok = false;
        const double value = read_number(positional[0], ok);
        if (!ok) {
            cerr << "Число вершин — целое, получено «" << positional[0] << "»\n";
            return 1;
        }
        n = static_cast<int>(value);
        have_n = true;
    }
    if (positional.size() > 1) {
        bool ok = false;
        p = read_number(positional[1], ok);
        if (!ok) {
            cerr << "Вероятность — число, получено «" << positional[1] << "»\n";
            return 1;
        }
        have_p = true;
    }

    if (!have_n) {
        n = ask_vertices(n);
    }
    if (!have_p) {
        p = ask_probability(p);
    }

    if (n < 1 || n > 4000) {
        cerr << "Вершин должно быть от 1 до 4000 (матричная версия Каргера)\n";
        return 1;
    }
    if (p < 0.0 || p > 1.0) {
        cerr << "Вероятность должна быть от 0 до 1\n";
        return 1;
    }

    if (seed == 0) {
        seed = random_seed();
    }

    Adjacency adj = generate_graph(n, p, seed);
    if (connect_flag) {
        make_connected(adj, seed + 1);
    }

    if (!write_graph(out, adj)) {
        cerr << "Не удалось записать файл " << out << '\n';
        return 1;
    }

    if (!quiet) {
        cout << "Граф: " << n << " вершин, " << count_edges(adj) << " рёбер"
             << ", p = " << p << ", seed = " << seed << '\n';
        cout << "Записан в " << out << ". Запуск: build\\karger.exe " << out << '\n';
    }
    return 0;
}
