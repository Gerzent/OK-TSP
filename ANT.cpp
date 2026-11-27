#include <iostream>
#include <fstream>
#include <sstream>
#include <vector>
#include <string>
#include <cmath>
#include <limits>
#include <random>
#include <iomanip>
#include <map>
#include <algorithm>
#include <filesystem>

using namespace std;
namespace fs = std::filesystem;

struct Config
{
    // Przełącznik zbioru danych:
    // false -> folder "instancje"  (pliki .txt)
    // true  -> folder "instancje2" (pliki .tsp)
    bool useInstancje2 = false;

    // Parametry wyboru ścieżki przez mrówkę
    double trust = 1.0; // alpha - waga feromonu
    double greed = 4.0; // beta  - waga widoczności (1 / dystans)

    // Parametry kolonii i feromonów
    int maxAnts = 30;              // maksymalna liczba mrówek (numAnts = min(numNodes, maxAnts))
    int numIterations = 100;       // liczba iteracji algorytmu
    double evaporationRate = 0.2;  // współczynnik parowania feromonu (0.0 - 1.0)
    double initialPheromone = 1.0; // początkowy poziom feromonu na krawędziach
    double minPheromone = 1e-6;    // minimalny poziom feromonu (zabezpieczenie przed wyzerowaniem)
    double eliteWeight = 3.0;      // waga wzmocnienia najlepszej dotychczasowej trasy (0 = brak elityzmu)
    double greedPhermone = 10.0;   // początkowy bonus feromonowy na trasie zachłannej

    // Ustawienia plików i limitów
    int maxNodes = 1000; // pomijaj instancje powyżej tej liczby wierzchołków
    string solutionsPath = "solutions";
    string outputPrefix = "wyniki"; // pliki będą zapisywane jako wyniki1.txt, wyniki2.txt, ...
} const parametersConfig;

struct Node
{
    int id;
    double x, y;
};

double calculateDistance(const Node &a, const Node &b)
{
    double dx = a.x - b.x;
    double dy = a.y - b.y;
    return sqrt(dx * dx + dy * dy);
}

struct Edge
{
    double pheromonLevel = parametersConfig.initialPheromone;
    double distance = 0.0;
    double heuristic = 0.0; // przeliczona raz wartość: (1 / distance)^greed
    double weight = 0.0;    // przeliczona raz na iterację waga: (pheromonLevel^trust) * heuristic
};

class Ant
{
public:
    vector<int> path;
    double tourLength = 0.0;

    void walkGraph(const vector<vector<Edge>> &edges, int numNodes, int startingNode, mt19937 &rng)
    {
        path.clear();
        path.reserve(numNodes + 1);
        tourLength = 0.0;
        vector<bool> visited(numNodes + 1, false);
        int current = startingNode;
        visited[current] = true;
        path.push_back(current);

        vector<int> candidates;
        vector<double> weights;
        candidates.reserve(numNodes);
        weights.reserve(numNodes);

        for (int step = 1; step < numNodes; step++)
        {
            candidates.clear();
            weights.clear();
            double totalWeight = 0.0;

            const auto &row = edges[current];
            for (int next = 1; next <= numNodes; next++)
            {
                if (!visited[next])
                {
                    double weight = row[next].weight;
                    candidates.push_back(next);
                    weights.push_back(weight);
                    totalWeight += weight;
                }
            }

            // Roulette-wheel selection (losowość ważona)
            int chosenNode = candidates.back();
            if (totalWeight > 0.0)
            {
                uniform_real_distribution<double> dist(0.0, totalWeight);
                double randomNumber = dist(rng);
                double cumulative = 0.0;
                for (size_t i = 0; i < candidates.size(); i++)
                {
                    cumulative += weights[i];
                    if (randomNumber <= cumulative)
                    {
                        chosenNode = candidates[i];
                        break;
                    }
                }
            }

            visited[chosenNode] = true;
            path.push_back(chosenNode);
            tourLength += row[chosenNode].distance;
            current = chosenNode;
        }

        tourLength += edges[current][startingNode].distance; // powrót do początku
        path.push_back(startingNode);
    }
};

// Wczytywanie najlepszych znanych rozwiązań z pliku "solutions"
map<string, double> loadSolutions(const string &solutionsPath)
{
    map<string, double> solutions;
    ifstream file(solutionsPath);
    if (!file.is_open())
    {
        cerr << "Ostrzeżenie: Nie udało się otworzyć pliku z rozwiązaniami: " << solutionsPath << "\n";
        return solutions;
    }

    string line;
    while (getline(file, line))
    {
        size_t colonPos = line.find(':');
        if (colonPos == string::npos)
            continue;

        string name = line.substr(0, colonPos);
        // Usunięcie białych znaków z nazwy
        name.erase(0, name.find_first_not_of(" \t\r\n"));
        name.erase(name.find_last_not_of(" \t\r\n") + 1);

        string valPart = line.substr(colonPos + 1);
        stringstream ss(valPart);
        double optVal = 0.0;
        if (ss >> optVal)
        {
            solutions[name] = optVal;
        }
    }
    return solutions;
}

// Wczytywanie instancji TSPLIB (.tsp) lub prostego formatu (.txt)
bool loadInstance(const string &filepath, vector<Node> &nodes, int &numNodes)
{
    ifstream inputFile(filepath);
    if (!inputFile.is_open())
        return false;

    string firstToken;
    if (!(inputFile >> firstToken))
        return false;

    // Przypadek 1: Prosty format (pierwszy token to liczba wierzchołków, jak w folderze instancje/)
    bool isNumber = !firstToken.empty() && all_of(firstToken.begin(), firstToken.end(), ::isdigit);
    if (isNumber)
    {
        numNodes = stoi(firstToken);
        nodes.assign(numNodes + 1, Node{});
        for (int i = 1; i <= numNodes; i++)
        {
            if (!(inputFile >> nodes[i].id >> nodes[i].x >> nodes[i].y))
                return false;
        }
        return true;
    }

    // Przypadek 2: Format TSPLIB (z nagłówkami DIMENSION, EDGE_WEIGHT_TYPE, NODE_COORD_SECTION)
    inputFile.seekg(0);
    string line;
    numNodes = 0;
    string weightType = "EUC_2D";
    bool inCoordSection = false;

    while (getline(inputFile, line))
    {
        // Usunięcie znaków końca linii
        if (!line.empty() && line.back() == '\r')
            line.pop_back();

        if (line.find("DIMENSION") != string::npos)
        {
            size_t colon = line.find(':');
            string numStr = (colon != string::npos) ? line.substr(colon + 1) : line.substr(9);
            stringstream ss(numStr);
            ss >> numNodes;
        }
        else if (line.find("EDGE_WEIGHT_TYPE") != string::npos)
        {
            size_t colon = line.find(':');
            string typeStr = (colon != string::npos) ? line.substr(colon + 1) : line.substr(16);
            stringstream ss(typeStr);
            ss >> weightType;
        }
        else if (line.find("NODE_COORD_SECTION") != string::npos)
        {
            inCoordSection = true;
            break;
        }
        else if (line.find("EDGE_WEIGHT_SECTION") != string::npos)
        {
            // Instancja z jawną macierzą wag zamiast współrzędnych (EXPLICIT)
            return false;
        }
    }

    if (!inCoordSection || numNodes <= 0)
        return false;

    nodes.assign(numNodes + 1, Node{});
    for (int i = 1; i <= numNodes; i++)
    {
        if (!(inputFile >> nodes[i].id >> nodes[i].x >> nodes[i].y))
            return false;
    }

    return true;
}

double greedyTSP(const vector<vector<Edge>> &edges, int numNodes, vector<int> &greedyTour)
{
    vector<bool> visited(numNodes + 1, false);

    greedyTour.clear();
    greedyTour.reserve(numNodes + 1);
    double totalDistance = 0.0;

    int current = 1;
    visited[current] = true;
    greedyTour.push_back(current);

    for (int step = 1; step < numNodes; step++)
    {
        int nearestNode = -1;
        double minDistance = numeric_limits<double>::max();

        for (int i = 1; i <= numNodes; i++)
        {
            if (!visited[i])
            {
                double dist = edges[current][i].distance;
                if (dist < minDistance)
                {
                    minDistance = dist;
                    nearestNode = i;
                }
            }
        }

        visited[nearestNode] = true;
        greedyTour.push_back(nearestNode);
        totalDistance += minDistance;
        current = nearestNode;
    }

    totalDistance += edges[current][1].distance;
    greedyTour.push_back(1);
    return totalDistance;
}

void addPheromone(vector<vector<Edge>> &edges, vector<int> &path, double pheromone)
{
    for (size_t step = 0; step + 1 < path.size(); step++)
    {
        int u = path[step];
        int v = path[step + 1];
        edges[u][v].pheromonLevel += pheromone;
        edges[v][u].pheromonLevel += pheromone;
    }
}

// Algorytm mrówkowy (ACO)
double antTSP(vector<vector<Edge>> &edges, int numNodes, double greedyLength, mt19937 &rng, vector<int> &greedyPath, vector<int> &bestPath)
{
    int numAnts = min(numNodes, parametersConfig.maxAnts);
    int numIterations = parametersConfig.numIterations;
    double evaporationRate = parametersConfig.evaporationRate;
    double Q = greedyLength; // skalowanie Q do rzędu wielkości trasy

    // Inicjalizacja początkowego poziomu feromonu i wartości heurystyki (1/d)^greed
    for (int i = 1; i <= numNodes; i++)
    {
        for (int j = 1; j <= numNodes; j++)
        {
            edges[i][j].pheromonLevel = parametersConfig.initialPheromone;
            if (i != j)
            {
                edges[i][j].heuristic = pow(1.0 / max(edges[i][j].distance, 1e-9), parametersConfig.greed);
            }
        }
    }

    // rozwiązanie greed: dodajemy feromony na krawędziach trasy zachłannej
    addPheromone(edges, greedyPath, parametersConfig.greedPhermone);

    vector<Ant> ants(numAnts);
    bestPath.clear();
    double bestLength = numeric_limits<double>::infinity();
    uniform_int_distribution<int> startNodeDist(1, numNodes);

    for (int iter = 0; iter < numIterations; iter++)
    {
        // Przeliczenie wag krawędzi raz na całą iterację (zamiast robić pow() dla każdej mrówki osobno)
        for (int i = 1; i <= numNodes; i++)
        {
            for (int j = i + 1; j <= numNodes; j++)
            {
                double w = pow(edges[i][j].pheromonLevel, parametersConfig.trust) * edges[i][j].heuristic;
                edges[i][j].weight = w;
                edges[j][i].weight = w;
            }
        }

        // 1. Budowanie tras przez mrówki
        for (int t = 0; t < numAnts; t++)
        {
            int randomNode = startNodeDist(rng);
            ants[t].walkGraph(edges, numNodes, randomNode, rng);

            if (ants[t].tourLength < bestLength)
            {
                bestLength = ants[t].tourLength;
                bestPath = ants[t].path;
            }
        }

        // 2. Parowanie feromonu
        for (int i = 1; i <= numNodes; i++)
        {
            for (int j = 1; j <= numNodes; j++)
            {
                edges[i][j].pheromonLevel *= (1.0 - evaporationRate);
                if (edges[i][j].pheromonLevel < parametersConfig.minPheromone)
                {
                    edges[i][j].pheromonLevel = parametersConfig.minPheromone;
                }
            }
        }

        // 3. Nowe feromony od wszystkich mrówek
        for (int t = 0; t < numAnts; t++)
        {
            double deposit = Q / ants[t].tourLength;

            addPheromone(edges, ants[t].path, deposit);
        }

        // 4. Wzmocnienie elitarne najlepszej dotychczasowej trasy (Elitist Ant)
        if (!bestPath.empty() && parametersConfig.eliteWeight > 0.0)
        {
            double eliteDeposit = parametersConfig.eliteWeight * (Q / bestLength);
            addPheromone(edges, bestPath, eliteDeposit);
        }
    }

    return bestLength;
}

// Zwraca pierwszą wolną nazwę pliku: wyniki1.txt, wyniki2.txt, wyniki3.txt, ...
string getNextOutputFilename(const string &prefix, const string &ext = ".txt")
{
    int index = 1;
    while (fs::exists(prefix + to_string(index) + ext))
    {
        index++;
    }
    return prefix + to_string(index) + ext;
}

int main()
{
    const string folderPath = parametersConfig.useInstancje2 ? "instancje2" : "instancje";
    const string expectedExt = parametersConfig.useInstancje2 ? ".tsp" : ".txt";
    const string &solutionsPath = parametersConfig.solutionsPath;
    const string outputPath = getNextOutputFilename(parametersConfig.outputPrefix);
    const int MAX_NODES = parametersConfig.maxNodes;

    map<string, double> solutions = loadSolutions(solutionsPath);
    if (solutions.empty() && fs::exists(folderPath + "/solutions"))
    {
        solutions = loadSolutions(folderPath + "/solutions");
    }

    if (!fs::exists(folderPath) || !fs::is_directory(folderPath))
    {
        cerr << "Błąd: Folder '" << folderPath << "' nie istnieje!\n";
        return 1;
    }

    // Zbieranie listy plików z wybranego folderu (instancje -> .txt, instancje2 -> .tsp)
    vector<fs::path> instanceFiles;
    for (const auto &entry : fs::directory_iterator(folderPath))
    {
        if (entry.is_regular_file() && entry.path().extension() == expectedExt)
        {
            string fname = entry.path().filename().string();
            if (fname.find("Zone.Identifier") == string::npos)
            {
                instanceFiles.push_back(entry.path());
            }
        }
    }

    sort(instanceFiles.begin(), instanceFiles.end());

    ofstream outFile(outputPath);
    if (!outFile.is_open())
    {
        cerr << "Błąd: Nie można utworzyć pliku wynikowego: " << outputPath << "\n";
        return 1;
    }

    // Nagłówek tabeli w pliku i w konsoli
    auto printHeader = [](ostream &os)
    {
        os << left << setw(15) << "Instancja"
           << right << setw(8) << "N"
           << setw(14) << "Optimum"
           << setw(14) << "Greedy"
           << setw(12) << "Blad_Gr[%]"
           << setw(14) << "ANT"
           << setw(12) << "Blad_ANT[%]"
           << setw(14) << "Poprawa[%]" << "\n";
        os << string(103, '-') << "\n";
    };

    printHeader(cout);
    printHeader(outFile);

    random_device rd;
    mt19937 rng(rd());

    for (const auto &filePath : instanceFiles)
    {
        string instanceName = filePath.stem().string(); // nazwa bez .tsp (np. "berlin52")
        vector<Node> nodes;
        int numNodes = 0;

        if (!loadInstance(filePath.string(), nodes, numNodes))
        {
            // Pomijamy instancje bez NODE_COORD_SECTION (np. EXPLICIT)
            continue;
        }

        if (numNodes > MAX_NODES)
        {
            // Pomijamy bardzo duże instancje, które przekroczyłyby pamięć/czas
            continue;
        }

        // Budowa macierzy krawędzi (indeksowanie 1..numNodes)
        vector<vector<Edge>> edges(numNodes + 1, vector<Edge>(numNodes + 1));
        for (int i = 1; i <= numNodes; i++)
        {
            for (int j = 1; j <= numNodes; j++)
            {
                edges[i][j].distance = calculateDistance(nodes[i], nodes[j]);
            }
        }

        vector<int> greedyTour;
        double greedyLength = greedyTSP(edges, numNodes, greedyTour);

        vector<int> antBestPath;
        double antLength = antTSP(edges, numNodes, greedyLength, rng, greedyTour, antBestPath);

        double optLength = -1.0;
        double greedyErrorPct = 0.0;
        double antErrorPct = 0.0;
        if (solutions.count(instanceName))
        {
            optLength = solutions[instanceName];
            if (optLength > 0)
            {
                greedyErrorPct = ((greedyLength - optLength) / optLength) * 100.0;
                antErrorPct = ((antLength - optLength) / optLength) * 100.0;
            }
        }

        double improvementPct = ((greedyLength - antLength) / greedyLength) * 100.0;

        auto printRow = [&](ostream &os)
        {
            os << left << setw(15) << instanceName
               << right << setw(8) << numNodes
               << fixed << setprecision(2);

            if (optLength > 0)
                os << setw(14) << optLength;
            else
                os << setw(14) << "brak";

            os << setw(14) << greedyLength;

            if (optLength > 0)
                os << setw(11) << greedyErrorPct << "%";
            else
                os << setw(12) << "-";

            os << setw(14) << antLength;

            if (optLength > 0)
                os << setw(11) << antErrorPct << "%";
            else
                os << setw(12) << "-";

            os << setw(13) << improvementPct << "%\n";
        };

        printRow(cout);
        printRow(outFile);
        outFile.flush();
    }

    outFile.close();
    cout << "\nZakończono! Wszystkie wyniki zostały zapisane do pliku: " << outputPath << "\n";

    return 0;
}
