#include <math.h>
#include <future>
#include <iostream>
#include <vector>
#include <memory>
#include <unordered_set>
#include <fstream>
#include <random>
#include <algorithm>
#include <string>
#include <sstream>
#include <atomic>
#include <chrono>
#include <thread>
#include <iomanip>

#define LOG 0
using std::cout,std::vector;

std::random_device rd; 
std::mt19937 gen(rd()); 


int get_rand(int min, int max){
    static thread_local std::random_device rnd; 
    static thread_local std::mt19937 safety_gen(rnd()); 
    std::uniform_int_distribution<> dist(min, max);
    return dist(safety_gen);
}
class Graph{
    
    vector<vector<int>> matrix;
    std::unordered_set<size_t> blocked_vertexes;
    
public:
    Graph(){};
    Graph(std::fstream& file){
        std::vector<std::pair<int, int>> edges;
        int max_vertex = -1;
        std::string line;

        while (std::getline(file, line)){
            size_t sep = line.find('|');
            if (sep == std::string::npos) continue;

            std::istringstream left(line.substr(0, sep));
            int u;
            if (!(left >> u)) continue;
            max_vertex = std::max(max_vertex, u);

            std::istringstream right(line.substr(sep + 1));
            int v;
            while (right >> v){
                max_vertex = std::max(max_vertex, v);
                edges.push_back({u, v});
            }
        }

        for (int i = 0; i <= max_vertex; i++){
            add_vertex();
        }
        for (auto& [u, v] : edges){
            if (std::find(matrix[u].begin(), matrix[u].end(), v) == matrix[u].end()){
                add_edge(u, v);
            }
        }
    }
    ~Graph(){
       // cout<<"call terminate\n";
    };
    Graph(int start_size) : matrix(start_size){}
    Graph(int start_size,float p) : matrix(start_size){generate(p);}
    
   

    int rnd(int max = 0){ // USELESS
        if (max == 0){max = matrix.size();}
        return (rand()%(max+1));
    } 

    int get_count_vertex(){
        return matrix.size()- blocked_vertexes.size();
    }
    
    int get_edges_count(){ //for all Graph
        int count = 0;
        for (int i = 0; i < matrix.size();i++){
            if(blocked_vertexes.find(i) == blocked_vertexes.end()){
                count+=matrix[i].size();
            }
        }
        return count / 2;
        
    }
    
    int get_edges_count(int u){ // for vertex
        if(blocked_vertexes.find(u) != blocked_vertexes.end()){return 0;}
        return u<matrix.size()?matrix[u].size():0;
    }
    
    void add_vertex(){
        vector<int> temp;
        matrix.push_back(temp);
    }
    
    void add_edge(int u, int v){
        if (u >= (int)matrix.size() or v >= (int)matrix.size()) {
            cout<<"Edge ("<<u<<" "<<v<<") cannot be added, out of range\n";
            return;
        }
        matrix[u].push_back(v);
        matrix[v].push_back(u);
        
    }
    
    void erase_vertex(int u){
        if(u < 0 or u >= (int)matrix.size()) return;
        blocked_vertexes.insert(u);
    }

    void check_loop(int u){
        //cout<<"\nlen "<<u<<' ' <<matrix[u].size()<<'\n';
        for(auto i = 0;i < matrix[u].size();){
            if (matrix[u][i] == u){matrix[u].erase(matrix[u].begin()+i); continue;}
            //cout<<"\nmatrix[u][v] = "<<matrix[u][i]<<'\n';
            i++;
        }
    }

    void pull(int u, int v){//  ...--> (u) <-- (v) <--...     (-->)      ...--> (u) <-- ...    
        if(blocked_vertexes.find(u) != blocked_vertexes.end() or blocked_vertexes.find(v) != blocked_vertexes.end()){
            cout<<"Cannot pull "<<u<<" and "<<v<<'\n';
            throw std::runtime_error("Vertexes were deleted before");
        }
        if (u == v) return;

        //cout<<"\npull "<<u<<" and "<<v<<'\n';
        vector<int> merged;
        merged.reserve(matrix[v].size());
        for (int i : matrix[v]){
            if(blocked_vertexes.find(i) != blocked_vertexes.end()){
                continue;
            }
            for (int k = 0; k < (int)matrix[i].size(); k++){
                if(matrix[i][k] == v){matrix[i][k] = u;}
            }
            merged.push_back(i);
        }
        matrix[u].insert(matrix[u].end(), merged.begin(), merged.end());
        erase_vertex(v);
        check_loop(u);
        matrix[u].erase(
            std::remove_if(matrix[u].begin(), matrix[u].end(),
                [this](int x){
                    return blocked_vertexes.find(x) != blocked_vertexes.end();
                }),
            matrix[u].end());
    }
   
    void make_min_graph(){
        vector<int> vertexes;
        for(auto i =0;i<matrix.size();i++){
            vertexes.push_back(i);
        }
        vector<int> rand_vertexes;
        for(int i = 0; i < matrix.size();i++){
            std::uniform_int_distribution<> r(0, vertexes.size()-1);
            int pos = r(gen);
            rand_vertexes.push_back(vertexes[pos]);
            vertexes.erase(vertexes.begin() + pos);
        }
        for(int i = 0; i < matrix.size()-1;i++){
            add_edge(rand_vertexes[i],rand_vertexes[i+1]);
        }
        
    }
   
    void generate(float p){
        make_min_graph();

    // 3. Задаем ПРАВИЛО ИГРЫ (распределение Бернулли). 
    
        std::bernoulli_distribution d(p); 
        for(int i = 0; i < matrix.size();i++){
            for (int  j = 0; j < matrix.size(); j++)
            {
                if(i == j) continue;
                if (d(gen)) add_edge(i,j);

            }
            
        }
    }
    

    int pull_random(){
        if (get_count_vertex() <= 2) return 1;
        //std::uniform_int_distribution<> r(0, matrix.size()-1);
        int size = matrix.size()-1;
        int u,v;
        while (1)
        {
            u = get_rand(0,size);
            if(blocked_vertexes.find(u) == blocked_vertexes.end()) break;
        }
        int size_u = matrix[u].size()-1;
        while (1)
        {
            v = matrix[u][get_rand(0,size_u)];
            if(blocked_vertexes.find(v) == blocked_vertexes.end() && u != v) break;
        }
        pull(u,v);    
        return 0;
    }

    int run_Karger(){
        while (get_count_vertex() > 2)
        {
            pull_random();
        }
        
        return get_edges_count();
    }
    
    Graph* copy(){
        Graph* tmp = new Graph();
        tmp->matrix = matrix;
        tmp->blocked_vertexes = blocked_vertexes;
        return tmp;

    }
   
    void printMatrix(std::fstream& file){
        //cout<<"\n = = = MATRIX = = = \n";
        for(int i =0;i<matrix.size();i++){
            if(blocked_vertexes.find(i) != blocked_vertexes.end()){
            continue;
            }
            file<<i<<" | ";
            //cout<<i<<" | ";
            for(int j = 0;j<matrix[i].size();j++){
                
                   // cout<<matrix[i][j]<<" ";
                    file<<matrix[i][j]<<" ";
                
            }
            //cout<<"\n";
            file<<"\n";
        }
        //cout<<"\n = = = END = = = \n";
    }
   
    void printMatrix(){
        cout<<"\n = = = MATRIX = = = \n";
        for(int i =0;i<matrix.size();i++){
            if(blocked_vertexes.find(i) != blocked_vertexes.end()){
            continue;
            }
            
            cout<<i<<" | ";
            for(int j = 0;j<matrix[i].size();j++){
                
                    cout<<matrix[i][j]<<" ";
                
                
            }
            cout<<"\n";
            
        }
        cout<<"\n = = = END = = = \n";
    }
    

};


#define streams 10
int main_pullsModel(){ // pulls model
    std::fstream file1("gui/gui1",std::ios::out);
    std::fstream file2("gui/gui2",std::ios::out);
    std::fstream inGraph("in",std::ios::in);


    int n = 100;
    float probability_correct = 0.90;
    int launch_counts = (n*n / 2) * log(1.0 / (1.0 - probability_correct));
    cout<<"For result with probability >= "<< probability_correct<<" need "
    << launch_counts<<" launchs in "<<(launch_counts / streams)+1<<" pulls \n";
    cout<<"press enter for start or Ctrl+C for interapt ";
    std::cin.get();
    
    //Graph y(n,0.5);
    
    
    Graph y(inGraph);
    y.printMatrix();
    //y.printMatrix(file1);
    
    std::vector<std::future<int>> futures;
    std::vector<Graph*> copies;
        
        
    for (int i = 0; i < streams; ++i){
        Graph* g = y.copy();
        copies.push_back(g);
        futures.push_back(std::async(std::launch::async, &Graph::run_Karger,g));    
    }

    int done = 0;
    while (done < launch_counts)
    {
        for (auto& f : futures){
            if (f.wait_for(std::chrono::milliseconds(0)) == std::future_status::ready)
            ++done;

        }   
    }
    



    static int min_result_before = y.get_edges_count();
    for(int pool = 0; pool < (launch_counts / streams)+1; pool++){
        
        std::vector<std::future<int>> futures;
        std::vector<Graph*> copies;
        
        // запускаем все потоки
        for (int i = 0; i < streams; ++i){
            Graph* g = y.copy();
            copies.push_back(g);
            futures.push_back(std::async(std::launch::async, &Graph::run_Karger,g));
        }
    
    
        bool ready[streams] = {false};
        bool allready = true;
        short i =0;
    
        while (1)
        {   
            int done = 0;
            for (auto& f : futures){
                if (f.wait_for(std::chrono::milliseconds(0)) == std::future_status::ready)
                ++done;
            }
            //cout<<"Готово "<<done<<" из "<<streams<<"\n";
            if (done == futures.size()) { break; }

        }
    

    
        std::vector<int> results;
        results.push_back(min_result_before);
        for (auto& f : futures){
            results.push_back(f.get());
        }
        for (int r = 0; r < results.size(); r++){
            if(results[r] == 0){cout<<r<<" in pool "<<pool<<'\n';}
        }
        if(results.empty()){cout<<"empty res\n";}
        min_result_before = *(std::min_element(results.begin(),results.end()));
        int max_el = *(std::max_element(results.begin(),results.end()));
        for (int k = 0; k < streams; k++){
            delete copies[k];
        }

        cout<<"Пул "<<pool<<" завершил работу ["<<min_result_before<<' '<<max_el<<"] \n";
    }
    cout<<"Результат "<<min_result_before<<'\n';



    
    file1.close();
    file2.close();
             
    return 0;
}


int main2() { //stream model

    std::fstream inGraph("in",std::ios::in);
    int n = 100;
    float p = 0.5;
    float probability_correct = 0.90;
    int total = (n*n/2) * std::log(1.0 / (1.0 - probability_correct));
    
    
    cout<<"For result with probability >= "<< probability_correct<<" need "
    << total<<" launchs in "<<(total / streams)+1<<" pulls \n";
    cout<<"press enter for start or Ctrl+C for interapt ";
    std::cin.get();
    Graph base(inGraph);

    std::atomic<int> best{base.get_edges_count()};
    std::atomic<int> next_task{0};
    const int nthreads = std::max(1u, std::thread::hardware_concurrency());
    cout<<"\ncount threads: "<<nthreads<<'\n';
    auto worker = [&]() {
        //свой генератор на поток — нет гонок
        //thread_local std::mt19937 rng(std::random_device{}());
        while (true) {
            int t = next_task.fetch_add(1, std::memory_order_relaxed);
            
            if (t >= total) break;

            Graph g = base;                   // копия (копия-конструктор)
            int cut = g.run_Karger();

            int cur = best.load(std::memory_order_relaxed);
            while (cut < cur &&
                   !best.compare_exchange_weak(cur, cut, std::memory_order_relaxed)) {}
        }
    };

    std::vector<std::thread> threads;
    for (int i = 0; i < nthreads; ++i) threads.emplace_back(worker);
    for (auto& th : threads) th.join();

    std::cout << "Best: " << best.load()
              << " (cut = " << best.load()/2 << ")\n";  // см. п.5
}



int main_fastModel() {
    std::fstream inGraph("in",std::ios::in);
    int n = 100;
    float p = 0.5;
    float probability_correct = 0.90;
    int total = (n*n / 2) * std::log(1.0 / (1.0 - probability_correct));
    cout<<"For result with probability >= "<< probability_correct<<" need "
    << total<<" launchs in "<<(total / streams)+1<<" pulls \n";
    cout<<"press enter for start or Ctrl+C for interapt ";
    std::cin.get();
    Graph base(inGraph);

    std::atomic<int> best{base.get_edges_count()};
    std::atomic<int> next_task{0};
    std::atomic<int> done{0};                    // <-- счётчик выполненных

    const int nthreads = std::max(1u, std::thread::hardware_concurrency());
    cout<<"load therads: "<<nthreads<<'\n';
    auto worker = [&]() {
        //thread_local std::mt19937 rng(std::random_device{}());
        while (true) {
            int t = next_task.fetch_add(1, std::memory_order_relaxed);
            if (t >= total) break;

            Graph g = base;
            int cut = g.run_Karger();

            int cur = best.load(std::memory_order_relaxed);
            while (cut < cur &&
                   !best.compare_exchange_weak(cur, cut, std::memory_order_relaxed)) {}

            done.fetch_add(1, std::memory_order_relaxed);   // <-- +1 задача
        }
    };

    std::vector<std::thread> threads;
    for (int i = 0; i < nthreads; ++i) threads.emplace_back(worker);

    // --- Печать прогресса из main, пока потоки работают ---
    auto t_start = std::chrono::steady_clock::now();
    int last_done = -1;
    while (done.load() < total) {
        std::this_thread::sleep_for(std::chrono::milliseconds(200));

        int d = done.load();
        if (d == last_done) continue;              // ничего не изменилось — не спамим
        last_done = d;

        auto now = std::chrono::steady_clock::now();
        double elapsed = std::chrono::duration<double>(now - t_start).count();
        double rate = d / elapsed;                  // задач/сек
        double eta  = rate > 0 ? (total - d) / rate : 0;

        std::cout << "\r" << d << "/" << total
                  << "  (" << std::fixed << std::setprecision(1)
                  << (100.0 * d / total) << "%)"
                  << "  rate=" << std::setprecision(0) << rate << "/s"
                  << "  ETA="  << std::setprecision(1) << eta << "s"
                  << "  best=" << best.load()
                  << "  cuts=" << best.load()/2
                  << std::flush;
    }
    std::cout << "\n";

    for (auto& th : threads) th.join();

    std::cout << "Итого: " << total << " прогонов, "
              << "лучший разрез = " << best.load() << "\n";
              
    return 0;
}

int main(){


    cout<<"Выберите схему запуска:\n\t1) pulls\n\t2) true-multithreading\n";
    
    int choice = 0;
    std::cin>>choice;
    switch (choice)
    {
    case 1:
        main_pullsModel();
        break;
    
    case 2:
        main_fastModel();
        break;
    default:
        break;
    }
    return 0;
}